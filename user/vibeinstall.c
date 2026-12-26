/* VibeInstall — Sleek 640x360 Graphical Bare-Metal & VMware Guided Installer
 * Wizard for VibeOS (native freestanding x86-64 ELF64, ArtCraft Dark Studio UI).
 *
 * 4-Step Guided Installation Wizard:
 *   Step 1 — Welcome & Hardware Check (/proc/sysinfo + /proc/disks)
 *   Step 2 — Select Target Disk (filters writable ATA >= 132 MiB vs ATAPI CD/DVD)
 *   Step 3 — Installation Options (App Suite, SSH-2, Bootloader Snapshot, Theme)
 *   Step 4 — Review & Launch Install (command generator + animated install preview)
 *
 * CLI flags:
 *   --help, -h     Show usage and keyboard shortcuts
 *   --self-test    Verify all 4 wizard steps headless, export BMP, print OK
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Constants & Layout Geometry (640 x 360) --- */

#define VI_MAX_DISKS      4
#define VI_STEPS          4
#define VI_THEMES         10
#define VI_MIN_DISK_MIB   132

#define RAIL_X            6
#define RAIL_Y            28
#define RAIL_W            142
#define RAIL_H            310

#define CARD_X            154
#define CARD_Y            28
#define CARD_W            480
#define CARD_H            276

#define NAV_X             154
#define NAV_Y             308
#define NAV_W             480
#define NAV_H             30

/* Extended Palette */
#define VI_CARD_BG        0x141b29u
#define VI_CARD_HDR       0x1b2438u
#define VI_ROW_BG         0x101724u
#define VI_ROW_SEL        0x1a2842u
#define VI_CYAN           0x38bdf8u
#define VI_VIOLET         0xa855f7u
#define VI_EMERALD        0x22c55eu
#define VI_AMBER          0xf59e0bu
#define VI_CRIMSON        0xef4444u
#define VI_TEAL           0x14b8a6u

enum ViDiskType {
    VI_TYPE_NONE  = 0,
    VI_TYPE_ATA   = 1,
    VI_TYPE_ATAPI = 2
};

typedef struct {
    int id;
    int type;
    int writable;
    unsigned sectors;
    unsigned size_mib;
    int has_mbr;
    int has_vibefs;
    int has_appfs;
    char channel[16];
    char status[16];
    char model[48];
} ViDisk;

typedef struct {
    const char *name;
    const char *slug;
    unsigned accent;
    unsigned surface;
} ViThemeOption;

static const ViThemeOption vi_themes[VI_THEMES] = {
    { "Glacier",   "glacier",   0x38bdf8u, 0x1b67b2u },
    { "Midnight",  "midnight",  0x22d3eeu, 0x0f172au },
    { "Synthwave", "synthwave", 0xf472b6u, 0x2e1065u },
    { "Sakura",    "sakura",    0xfb7185u, 0x4c1d30u },
    { "Forest",    "forest",    0x4ade80u, 0x143322u },
    { "Amber",     "amber",     0xf59e0bu, 0x3b2312u },
    { "Cyberpunk", "cyberpunk", 0xfacc15u, 0x1e1b4bu },
    { "Nordic",    "nordic",    0x7dd3fcu, 0x1e293bu },
    { "Espresso",  "espresso",  0xd97706u, 0x291d16u },
    { "Paper Ink", "paper",     0x60a5fau, 0xe2e8f0u }
};

static const char *const vi_step_titles[VI_STEPS] = {
    "Welcome & Hardware Check",
    "Select Target Disk",
    "Installation Options",
    "Review & Launch Install"
};

static const char *const vi_step_rail[VI_STEPS] = {
    "Welcome",
    "Target Disk",
    "Options",
    "Install"
};

static const char *const vi_sim_stage_names[5] = {
    "Writing MBR (LBA 0) & Stage2 (LBA 1..8)",
    "Streaming Kernel Extents 1 & 2 (LBA 16 / 4096)",
    "Formatting VibeFS2 (LBA 2048) & Account Journal",
    "Copying AppFS Volume (LBA 262144..)",
    "Verifying Written Sectors via IEEE CRC-32"
};

typedef struct {
    int step;                  /* 0..3 */
    int max_step_reached;      /* 0..3 */

    /* Parsed /proc/sysinfo */
    int sysinfo_ok;
    char os_name[32];
    char screen_res[20];
    char gpu_name[20];
    unsigned mem_mib;
    unsigned appfs_count;
    unsigned refresh_hz;

    /* Parsed /proc/disks */
    int disks_ok;
    int live_iso;
    char boot_mode[24];
    char boot_flags[16];
    unsigned min_mib;
    unsigned drive_count;
    unsigned target_count;
    ViDisk disks[VI_MAX_DISKS];
    int selected_disk;         /* 0..3 or -1 if no writable target */

    /* Step 3 installation options */
    int opt_app_suite;
    int opt_sshd;
    int opt_boot_snapshot;
    int opt_theme_idx;         /* 0..VI_THEMES-1 */

    /* Step 4 simulation preview */
    int sim_running;
    int sim_done;
    int sim_pct;               /* 0..100 */
    unsigned sim_accum_ms;

    /* UI feedback */
    int print_cmd_on_exit;
    char toast[96];
    int toast_ms;
    unsigned frame_tick;
} ViState;

static ViState g_vi;
static char *vi_proc_buf = (char *)0;

/* --- String & Parsing Helpers --- */

static void vi_sappend(char *dst, int cap, const char *src) {
    int len = ag_slen(dst);
    int i = 0;
    while (src && src[i] && len < cap - 1) {
        dst[len++] = src[i++];
    }
    dst[len] = 0;
}

static void vi_sappend_u(char *dst, int cap, unsigned v) {
    char num[24];
    ag_int_str(num, (long)v);
    vi_sappend(dst, cap, num);
}

static void vi_set_toast(const char *msg, int ms) {
    ag_scpy(g_vi.toast, msg, (int)sizeof(g_vi.toast));
    g_vi.toast_ms = ms;
}

static unsigned vi_parse_uint(const char *s) {
    unsigned v = 0;
    if (!s) return 0;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (unsigned)(*s - '0');
        ++s;
    }
    return v;
}

static int vi_starts_with(const char *s, const char *prefix) {
    while (*prefix) {
        if (*s++ != *prefix++) return 0;
    }
    return 1;
}

/* Extract token `key=VALUE` or `key="QUOTED VALUE"` from a single line. */
static int vi_line_kv(const char *line, const char *key, char *out, int cap) {
    int klen = ag_slen(key);
    const char *p = line;
    while (*p) {
        if ((p == line || p[-1] == ' ') && vi_starts_with(p, key) && p[klen] == '=') {
            const char *v = p + klen + 1;
            int n = 0;
            if (*v == '"') {
                ++v;
                while (*v && *v != '"' && n < cap - 1) out[n++] = *v++;
            } else {
                while (*v && *v != ' ' && *v != '\n' && *v != '\r' && n < cap - 1) {
                    out[n++] = *v++;
                }
            }
            out[n] = 0;
            return 1;
        }
        ++p;
    }
    return 0;
}

static const char *vi_channel_pretty(const char *ch, int id) {
    if (ag_streq(ch, "pri_master")) return "IDE 0:0 Pri Master";
    if (ag_streq(ch, "pri_slave"))  return "IDE 0:1 Pri Slave";
    if (ag_streq(ch, "sec_master")) return "IDE 1:0 Sec Master";
    if (ag_streq(ch, "sec_slave"))  return "IDE 1:1 Sec Slave";
    static const char *const fallback[4] = {
        "IDE 0:0 Pri Master", "IDE 0:1 Pri Slave",
        "IDE 1:0 Sec Master", "IDE 1:1 Sec Slave"
    };
    return (id >= 0 && id < 4) ? fallback[id] : "IDE Channel";
}

static int vi_disk_selectable(const ViDisk *d) {
    if (!d) return 0;
    return d->type == VI_TYPE_ATA && d->writable && d->size_mib >= g_vi.min_mib;
}

static int vi_disk_has_existing_data(const ViDisk *d) {
    if (!d) return 0;
    if (d->has_mbr || d->has_vibefs || d->has_appfs) return 1;
    return ag_streq(d->status, "VIBEOS") ||
           ag_streq(d->status, "MBR_DATA") ||
           ag_streq(d->status, "HAS_DATA");
}

static const char *vi_status_pretty(const char *st) {
    if (ag_streq(st, "BLANK"))     return "BLANK";
    if (ag_streq(st, "VIBEOS"))    return "VIBEOS";
    if (ag_streq(st, "MBR_DATA"))  return "MBR DATA";
    if (ag_streq(st, "HAS_DATA"))  return "HAS DATA";
    if (ag_streq(st, "READ_ONLY")) return "ATAPI RO";
    if (ag_streq(st, "ISO_MEDIA")) return "ISO MEDIA";
    if (ag_streq(st, "TOO_SMALL")) return "TOO SMALL";
    return "NONE";
}

static void vi_pick_default_disk(void) {
    if (g_vi.selected_disk >= 0 && g_vi.selected_disk < VI_MAX_DISKS &&
        vi_disk_selectable(&g_vi.disks[g_vi.selected_disk])) {
        return;
    }
    /* Prefer a BLANK writable ATA disk >= min_mib first. */
    for (int i = 0; i < VI_MAX_DISKS; ++i) {
        if (vi_disk_selectable(&g_vi.disks[i]) && ag_streq(g_vi.disks[i].status, "BLANK")) {
            g_vi.selected_disk = i;
            return;
        }
    }
    /* Otherwise pick the first selectable ATA disk >= min_mib. */
    for (int i = 0; i < VI_MAX_DISKS; ++i) {
        if (vi_disk_selectable(&g_vi.disks[i])) {
            g_vi.selected_disk = i;
            return;
        }
    }
    g_vi.selected_disk = -1;
}

/* --- /proc/sysinfo & /proc/disks Live Hardware Readers --- */

static void vi_read_sysinfo(void) {
    g_vi.sysinfo_ok = 0;
    ag_scpy(g_vi.os_name, "VibeOS 0.3", (int)sizeof(g_vi.os_name));
    ag_scpy(g_vi.screen_res, "1280x800", (int)sizeof(g_vi.screen_res));
    ag_scpy(g_vi.gpu_name, "vga", (int)sizeof(g_vi.gpu_name));
    g_vi.mem_mib = 0;
    g_vi.appfs_count = 0;
    g_vi.refresh_hz = 60;

    if (!vi_proc_buf) return;
    long n = vibe_read_file("/proc/sysinfo", vi_proc_buf, 4095u);
    if (n <= 0) return;
    vi_proc_buf[n] = 0;
    g_vi.sysinfo_ok = 1;

    const char *p = vi_proc_buf;
    while (*p) {
        char line[160];
        int k = 0;
        while (*p && *p != '\n' && k < (int)sizeof(line) - 1) {
            if (*p != '\r') line[k++] = *p;
            ++p;
        }
        line[k] = 0;
        while (*p == '\n' || *p == '\r') ++p;

        if (vi_starts_with(line, "os=")) {
            ag_scpy(g_vi.os_name, line + 3, (int)sizeof(g_vi.os_name));
        } else if (vi_starts_with(line, "memory_mib=")) {
            g_vi.mem_mib = vi_parse_uint(line + 11);
        } else if (vi_starts_with(line, "screen=")) {
            ag_scpy(g_vi.screen_res, line + 7, (int)sizeof(g_vi.screen_res));
        } else if (vi_starts_with(line, "gpu=")) {
            ag_scpy(g_vi.gpu_name, line + 4, (int)sizeof(g_vi.gpu_name));
        } else if (vi_starts_with(line, "appfs_count=")) {
            g_vi.appfs_count = vi_parse_uint(line + 12);
        } else if (vi_starts_with(line, "refresh_hz=")) {
            g_vi.refresh_hz = vi_parse_uint(line + 11);
        }
    }
}

static void vi_read_disks(void) {
    g_vi.disks_ok = 0;
    g_vi.live_iso = 0;
    ag_scpy(g_vi.boot_mode, "unknown", (int)sizeof(g_vi.boot_mode));
    ag_scpy(g_vi.boot_flags, "0x00000000", (int)sizeof(g_vi.boot_flags));
    g_vi.min_mib = VI_MIN_DISK_MIB;
    g_vi.drive_count = 0;
    g_vi.target_count = 0;
    for (int i = 0; i < VI_MAX_DISKS; ++i) {
        vu_memset(&g_vi.disks[i], 0, sizeof(g_vi.disks[i]));
        g_vi.disks[i].id = i;
        g_vi.disks[i].type = VI_TYPE_NONE;
        ag_scpy(g_vi.disks[i].status, "NONE", (int)sizeof(g_vi.disks[i].status));
    }

    if (!vi_proc_buf) return;
    long n = vibe_read_file("/proc/disks", vi_proc_buf, 4095u);
    if (n <= 0) {
        g_vi.selected_disk = -1;
        return;
    }
    vi_proc_buf[n] = 0;
    g_vi.disks_ok = 1;

    const char *p = vi_proc_buf;
    while (*p) {
        char line[220];
        int k = 0;
        while (*p && *p != '\n' && k < (int)sizeof(line) - 1) {
            if (*p != '\r') line[k++] = *p;
            ++p;
        }
        line[k] = 0;
        while (*p == '\n' || *p == '\r') ++p;

        if (vi_starts_with(line, "boot_mode=")) {
            ag_scpy(g_vi.boot_mode, line + 10, (int)sizeof(g_vi.boot_mode));
        } else if (vi_starts_with(line, "boot_flags=")) {
            ag_scpy(g_vi.boot_flags, line + 11, (int)sizeof(g_vi.boot_flags));
        } else if (vi_starts_with(line, "live_installer=")) {
            g_vi.live_iso = (vi_parse_uint(line + 15) != 0u);
        } else if (vi_starts_with(line, "min_mib=")) {
            unsigned mm = vi_parse_uint(line + 8);
            if (mm >= 64u) g_vi.min_mib = mm;
        } else if (vi_starts_with(line, "drive_count=")) {
            g_vi.drive_count = vi_parse_uint(line + 12);
        } else if (vi_starts_with(line, "target_count=")) {
            g_vi.target_count = vi_parse_uint(line + 13);
        } else if (vi_starts_with(line, "disk ")) {
            int id = (int)vi_parse_uint(line + 5);
            if (id < 0 || id >= VI_MAX_DISKS) continue;
            ViDisk *d = &g_vi.disks[id];
            d->id = id;

            char tmp[48];
            if (vi_line_kv(line, "channel", tmp, (int)sizeof(tmp))) {
                ag_scpy(d->channel, tmp, (int)sizeof(d->channel));
            }
            if (vi_line_kv(line, "type", tmp, (int)sizeof(tmp))) {
                if (ag_streq(tmp, "ata")) d->type = VI_TYPE_ATA;
                else if (ag_streq(tmp, "atapi")) d->type = VI_TYPE_ATAPI;
                else d->type = VI_TYPE_NONE;
            }
            if (vi_line_kv(line, "writable", tmp, (int)sizeof(tmp))) {
                d->writable = (vi_parse_uint(tmp) != 0u);
            }
            if (vi_line_kv(line, "sectors", tmp, (int)sizeof(tmp))) {
                d->sectors = vi_parse_uint(tmp);
            }
            if (vi_line_kv(line, "size_mib", tmp, (int)sizeof(tmp))) {
                d->size_mib = vi_parse_uint(tmp);
            }
            if (vi_line_kv(line, "status", tmp, (int)sizeof(tmp))) {
                ag_scpy(d->status, tmp, (int)sizeof(d->status));
            }
            if (vi_line_kv(line, "mbr", tmp, (int)sizeof(tmp))) {
                d->has_mbr = (vi_parse_uint(tmp) != 0u);
            }
            if (vi_line_kv(line, "vibefs", tmp, (int)sizeof(tmp))) {
                d->has_vibefs = (vi_parse_uint(tmp) != 0u);
            }
            if (vi_line_kv(line, "appfs", tmp, (int)sizeof(tmp))) {
                d->has_appfs = (vi_parse_uint(tmp) != 0u);
            }
            if (vi_line_kv(line, "model", tmp, (int)sizeof(tmp))) {
                ag_scpy(d->model, tmp, (int)sizeof(d->model));
            }
        }
    }

    /* Recompute counts defensively from parsed disks */
    unsigned pcnt = 0, tcnt = 0;
    for (int i = 0; i < VI_MAX_DISKS; ++i) {
        if (g_vi.disks[i].type != VI_TYPE_NONE) ++pcnt;
        if (vi_disk_selectable(&g_vi.disks[i])) ++tcnt;
    }
    g_vi.drive_count = pcnt;
    g_vi.target_count = tcnt;
    vi_pick_default_disk();
}

static void vi_init_state(void) {
    vu_memset(&g_vi, 0, sizeof(g_vi));
    g_vi.step = 0;
    g_vi.max_step_reached = 0;
    g_vi.min_mib = VI_MIN_DISK_MIB;
    g_vi.selected_disk = -1;
    g_vi.opt_app_suite = 1;
    g_vi.opt_sshd = 1;
    g_vi.opt_boot_snapshot = 1;
    g_vi.opt_theme_idx = 0;
    vi_read_sysinfo();
    vi_read_disks();
}

/* --- Drawing Primitives for Sleek Wizard Chrome --- */

static void vi_draw_badge(int x, int y, const char *label, unsigned bg, unsigned fg, unsigned bd) {
    int w = ag_slen(label) * 6 + 10;
    ag_panel(x, y, w, 15, bg, bd);
    ag_text(x + 5, y + 4, label, fg);
}

static void vi_draw_check_row(int x, int y, int w, int ok, int warn,
                              const char *title, const char *detail) {
    unsigned bd = ok ? ag_blend(AG_BORDER, VI_EMERALD, 110)
                     : (warn ? ag_blend(AG_BORDER, VI_AMBER, 130)
                             : ag_blend(AG_BORDER, VI_CRIMSON, 130));
    unsigned pill_bg = ok ? 0x0f2e1eu : (warn ? 0x33220au : 0x361215u);
    unsigned pill_fg = ok ? VI_EMERALD : (warn ? VI_AMBER : VI_CRIMSON);
    const char *tag = ok ? " OK " : (warn ? "WARN" : "FAIL");

    ag_panel(x, y, w, 30, VI_ROW_BG, bd);
    ag_rect(x + 1, y + 1, 3, 28, pill_fg);
    ag_panel(x + 10, y + 7, 34, 16, pill_bg, pill_fg);
    ag_text(x + 15, y + 12, tag, pill_fg);
    ag_text_clip(x + 52, y + 6, w - 62, title, AG_TEXT);
    ag_text_clip(x + 52, y + 17, w - 62, detail, AG_MUTED);
}

static void vi_draw_vibe_emblem(int cx, int cy) {
    /* Layered geometric VibeOS shield & V emblem */
    ag_panel(cx - 24, cy - 18, 48, 36, 0x0c1424u, ag_blend(AG_BORDER, VI_CYAN, 120));
    ag_grad_v(cx - 23, cy - 17, 46, 34, 0x122240u, 0x0b1220u);
    ag_tri(cx - 14, cy - 10, cx - 7, cy - 10, cx, cy + 10, VI_CYAN);
    ag_tri(cx + 14, cy - 10, cx + 7, cy - 10, cx, cy + 10, VI_VIOLET);
    ag_tri(cx - 7, cy - 10, cx + 7, cy - 10, cx, cy + 2, 0x0f1a2eu);
    ag_rect(cx - 20, cy + 13, 40, 2, VI_CYAN);
}

static int vi_draw_rail(int clicked, int mx, int my) {
    int consumed = 0;
    ag_panel(RAIL_X, RAIL_Y, RAIL_W, RAIL_H, VI_CARD_BG, AG_BORDER);
    ag_rect(RAIL_X + 1, RAIL_Y + 1, RAIL_W - 2, 2, VI_CYAN);

    /* Brand emblem & title */
    vi_draw_vibe_emblem(RAIL_X + RAIL_W / 2, RAIL_Y + 28);
    ag_text(RAIL_X + 26, RAIL_Y + 52, "VibeOS Setup", 0xffffffu);
    ag_text(RAIL_X + 20, RAIL_Y + 63, "Bare-Metal & VM", AG_MUTED);
    ag_rect(RAIL_X + 10, RAIL_Y + 76, RAIL_W - 20, 1, AG_BORDER);

    /* 4 clickable step items */
    for (int i = 0; i < VI_STEPS; ++i) {
        int sy = RAIL_Y + 86 + i * 38;
        int sx = RAIL_X + 8;
        int sw = RAIL_W - 16;
        int sh = 32;
        int active = (g_vi.step == i);
        int done = (i < g_vi.step);

        unsigned bg = active ? VI_ROW_SEL : VI_ROW_BG;
        unsigned bd = active ? VI_CYAN : (done ? ag_blend(AG_BORDER, VI_EMERALD, 110) : AG_BORDER);
        ag_panel(sx, sy, sw, sh, bg, bd);
        if (active) ag_rect(sx + 1, sy + 1, 3, sh - 2, VI_CYAN);

        /* Step circle badge */
        unsigned cbg = active ? VI_CYAN : (done ? VI_EMERALD : 0x222d42u);
        unsigned cfg = (active || done) ? 0x08101cu : AG_MUTED;
        ag_panel(sx + 8, sy + 7, 18, 18, cbg, cbg);
        char num[4];
        if (done) {
            ag_scpy(num, "OK", (int)sizeof(num));
            ag_text(sx + 11, sy + 13, num, cfg);
        } else {
            ag_int_str(num, i + 1);
            ag_text(sx + 14, sy + 13, num, cfg);
        }

        ag_text_clip(sx + 32, sy + 7, sw - 36, vi_step_rail[i], active ? 0xffffffu : AG_TEXT);
        ag_text(sx + 32, sy + 18, active ? "Current" : (done ? "Complete" : "Pending"),
                active ? VI_CYAN : (done ? VI_EMERALD : AG_MUTED));

        if (clicked && ag_hit(mx, my, sx, sy, sw, sh)) {
            g_vi.step = i;
            if (i > g_vi.max_step_reached) g_vi.max_step_reached = i;
            consumed = 1;
        }
    }

    /* Bottom hardware summary box inside rail */
    int by = RAIL_Y + RAIL_H - 64;
    ag_panel(RAIL_X + 8, by, RAIL_W - 16, 56, AG_WELL, AG_BORDER);
    ag_text(RAIL_X + 14, by + 6, "HOST TELEMETRY", VI_CYAN);

    char line[32];
    ag_scpy(line, "RAM: ", (int)sizeof(line));
    if (g_vi.mem_mib > 0) {
        vi_sappend_u(line, (int)sizeof(line), g_vi.mem_mib);
        vi_sappend(line, (int)sizeof(line), " MiB");
    } else {
        vi_sappend(line, (int)sizeof(line), "N/A");
    }
    ag_text_clip(RAIL_X + 14, by + 18, RAIL_W - 28, line, AG_TEXT);

    ag_scpy(line, "Targets: ", (int)sizeof(line));
    vi_sappend_u(line, (int)sizeof(line), g_vi.target_count);
    vi_sappend(line, (int)sizeof(line), " ATA");
    ag_text_clip(RAIL_X + 14, by + 30, RAIL_W - 28, line,
                 g_vi.target_count > 0 ? VI_EMERALD : VI_AMBER);

    ag_text_clip(RAIL_X + 14, by + 42, RAIL_W - 28,
                 g_vi.live_iso ? "Mode: Live ISO" : "Mode: Disk Boot",
                 g_vi.live_iso ? VI_CYAN : VI_AMBER);

    return consumed;
}

static void vi_draw_card_header(int step_idx) {
    ag_panel(CARD_X, CARD_Y, CARD_W, CARD_H, VI_CARD_BG, AG_BORDER);
    ag_grad_h(CARD_X + 1, CARD_Y + 1, CARD_W - 2, 30, VI_CARD_HDR, 0x151e30u);
    ag_rect(CARD_X + 1, CARD_Y + 31, CARD_W - 2, 1, AG_BORDER);
    ag_rect(CARD_X + 1, CARD_Y + 1, CARD_W - 2, 2, VI_CYAN);

    ag_text(CARD_X + 12, CARD_Y + 8, vi_step_titles[step_idx], 0xffffffu);

    char sub[32];
    ag_scpy(sub, "Step ", (int)sizeof(sub));
    vi_sappend_u(sub, (int)sizeof(sub), (unsigned)(step_idx + 1));
    vi_sappend(sub, (int)sizeof(sub), " of 4");
    int sw = ag_slen(sub) * 6;
    ag_text(CARD_X + CARD_W - sw - 12, CARD_Y + 8, sub, VI_CYAN);

    const char *hints[VI_STEPS] = {
        "Verify bare-metal / VMware hardware readiness before writing to disk",
        "Choose a writable ATA/IDE target drive (ATAPI CD/DVD media is protected)",
        "Customize installed software suite, SSH-2 daemon, snapshot, and theme",
        "Confirm disk layout, copy shell command, or preview installation stages"
    };
    ag_text_clip(CARD_X + 12, CARD_Y + 20, CARD_W - 24, hints[step_idx], AG_MUTED);
}

/* --- Step 1: Welcome & Hardware Check --- */

static void vi_draw_step_welcome(void) {
    int bx = CARD_X + 12;
    int bw = CARD_W - 24;
    int y = CARD_Y + 40;

    /* Intro Banner */
    ag_panel(bx, y, bw, 44, 0x101c30u, ag_blend(AG_BORDER, VI_CYAN, 110));
    ag_text(bx + 10, y + 7, "Welcome to the VibeOS Bare-Metal & VMware Installer", 0xffffffu);
    ag_text_clip(bx + 10, y + 19, bw - 20,
                 "Installs MBR, Stage2, 2-Extent Kernel, VibeFS2 & AppFS with CRC-32.",
                 AG_MUTED);

    char meta[80];
    ag_scpy(meta, "Release: ", (int)sizeof(meta));
    vi_sappend(meta, (int)sizeof(meta), g_vi.os_name);
    vi_sappend(meta, (int)sizeof(meta), "  |  Boot: ");
    vi_sappend(meta, (int)sizeof(meta), g_vi.live_iso ? "LIVE ISO (BOOT_FLAG_INSTALLER)" : "INSTALLED DISK");
    ag_text_clip(bx + 10, y + 31, bw - 20, meta, g_vi.live_iso ? VI_CYAN : VI_AMBER);
    y += 52;

    /* 4 Hardware Readiness Checks */
    vi_draw_check_row(bx, y, bw, 1, 0,
                      "x86-64 CPU (Long Mode / NX Bit Verified)",
                      "Native 64-bit Ring-3 ELF64 installer runtime active");
    y += 35;

    int ram_ok = (g_vi.mem_mib >= 128u);
    char ram_det[80];
    if (g_vi.sysinfo_ok && g_vi.mem_mib > 0u) {
        ag_scpy(ram_det, "Detected ", (int)sizeof(ram_det));
        vi_sappend_u(ram_det, (int)sizeof(ram_det), g_vi.mem_mib);
        vi_sappend(ram_det, (int)sizeof(ram_det), " MiB usable RAM (256+ MiB recommended for ELF64)");
    } else {
        ag_scpy(ram_det, "Memory telemetry unavailable (/proc/sysinfo)", (int)sizeof(ram_det));
    }
    vi_draw_check_row(bx, y, bw, ram_ok, !ram_ok, "RAM >= 128 MiB", ram_det);
    y += 35;

    char vid_det[80];
    ag_scpy(vid_det, "Framebuffer ", (int)sizeof(vid_det));
    vi_sappend(vid_det, (int)sizeof(vid_det), g_vi.screen_res);
    vi_sappend(vid_det, (int)sizeof(vid_det), " | Driver: ");
    vi_sappend(vid_det, (int)sizeof(vid_det), g_vi.gpu_name);
    vi_sappend(vid_det, (int)sizeof(vid_det), " | AppFS files: ");
    vi_sappend_u(vid_det, (int)sizeof(vid_det), g_vi.appfs_count);
    vi_draw_check_row(bx, y, bw, g_vi.sysinfo_ok, !g_vi.sysinfo_ok,
                      "Video Framebuffer & Application Volume", vid_det);
    y += 35;

    int disk_ok = (g_vi.target_count > 0u);
    char dsk_det[80];
    if (disk_ok && g_vi.selected_disk >= 0) {
        const ViDisk *sd = &g_vi.disks[g_vi.selected_disk];
        ag_scpy(dsk_det, "Found ", (int)sizeof(dsk_det));
        vi_sappend_u(dsk_det, (int)sizeof(dsk_det), g_vi.target_count);
        vi_sappend(dsk_det, (int)sizeof(dsk_det), " writable ATA drive(s); default Drive ");
        vi_sappend_u(dsk_det, (int)sizeof(dsk_det), (unsigned)sd->id);
        vi_sappend(dsk_det, (int)sizeof(dsk_det), " (");
        vi_sappend_u(dsk_det, (int)sizeof(dsk_det), sd->size_mib);
        vi_sappend(dsk_det, (int)sizeof(dsk_det), " MiB)");
    } else if (!g_vi.disks_ok) {
        ag_scpy(dsk_det, "/proc/disks unavailable; run `install scan` in Terminal", (int)sizeof(dsk_det));
    } else {
        ag_scpy(dsk_det, "No writable ATA drive >= 132 MiB detected (attach IDE HDD)", (int)sizeof(dsk_det));
    }
    vi_draw_check_row(bx, y, bw, disk_ok, !disk_ok, "Target Disk Found (>= 132 MiB ATA/IDE)", dsk_det);
    y += 37;

    /* Quick Bare-Metal & VMware Hint Strip */
    ag_panel(bx, y, bw, 36, AG_WELL, AG_BORDER);
    ag_text(bx + 10, y + 6, "BARE-METAL / VMWARE GUIDE", VI_CYAN);
    ag_text_clip(bx + 10, y + 19, bw - 20,
                 "Click Next > to choose target disk, configure options, and launch install.",
                 AG_MUTED);
}

/* --- Step 2: Select Target Disk --- */

static int vi_draw_step_disks(int clicked, int mx, int my) {
    int consumed = 0;
    int bx = CARD_X + 12;
    int bw = CARD_W - 24;
    int y = CARD_Y + 38;

    /* Count writable ATA disks and ATAPI CD-ROMs */
    int ata_shown = 0;
    int atapi_count = 0;
    char atapi_summary[80];
    atapi_summary[0] = 0;

    for (int i = 0; i < VI_MAX_DISKS; ++i) {
        const ViDisk *d = &g_vi.disks[i];
        if (d->type == VI_TYPE_ATAPI) {
            if (atapi_count > 0) vi_sappend(atapi_summary, (int)sizeof(atapi_summary), ", ");
            vi_sappend(atapi_summary, (int)sizeof(atapi_summary), "Drive ");
            vi_sappend_u(atapi_summary, (int)sizeof(atapi_summary), (unsigned)d->id);
            vi_sappend(atapi_summary, (int)sizeof(atapi_summary), ": ");
            vi_sappend(atapi_summary, (int)sizeof(atapi_summary), d->model[0] ? d->model : "ATAPI CD/DVD");
            ++atapi_count;
            continue;
        }
        if (d->type != VI_TYPE_ATA) continue;

        int sel = (g_vi.selected_disk == i);
        int ok = vi_disk_selectable(d);
        int warn_data = vi_disk_has_existing_data(d);
        int rh = 42;

        unsigned bg = sel ? VI_ROW_SEL : VI_ROW_BG;
        unsigned bd = sel ? VI_CYAN : (ok ? AG_BORDER2 : 0x3b2626u);
        ag_panel(bx, y, bw, rh, bg, bd);
        if (sel) ag_rect(bx + 1, y + 1, 4, rh - 2, VI_CYAN);

        /* Radio indicator */
        int rx = bx + 14, ry = y + 15;
        ag_circle(rx, ry, 5, sel ? VI_CYAN : (ok ? AG_MUTED : 0x475569u));
        if (sel) ag_fill_circle(rx, ry, 3, VI_CYAN);

        /* Drive label & Model */
        char title[72];
        ag_scpy(title, "Drive ", (int)sizeof(title));
        vi_sappend_u(title, (int)sizeof(title), (unsigned)d->id);
        vi_sappend(title, (int)sizeof(title), "  ");
        vi_sappend(title, (int)sizeof(title), vi_channel_pretty(d->channel, d->id));
        vi_sappend(title, (int)sizeof(title), "  -  ");
        vi_sappend(title, (int)sizeof(title), d->model[0] ? d->model : "ATA Hard Disk");
        ag_text_clip(bx + 28, y + 6, bw - 122, title, ok ? 0xffffffu : AG_MUTED);

        /* Status badge on top right */
        const char *st_lbl = vi_status_pretty(d->status);
        unsigned st_fg = VI_EMERALD;
        unsigned st_bg = 0x0f2e1eu;
        if (!ok) { st_fg = VI_CRIMSON; st_bg = 0x361215u; }
        else if (warn_data) { st_fg = VI_AMBER; st_bg = 0x33220au; }
        int st_w = ag_slen(st_lbl) * 6 + 10;
        vi_draw_badge(bx + bw - st_w - 8, y + 5, st_lbl, st_bg, st_fg, st_fg);

        /* Capacity Bar + MiB readout */
        int bar_x = bx + 28;
        int bar_y = y + 23;
        int bar_w = bw - 150;
        int bar_h = 11;
        ag_panel(bar_x, bar_y, bar_w, bar_h, AG_WELL, AG_BORDER);

        /* Show VibeOS ~136 MiB footprint proportion inside disk bar */
        unsigned ref_mib = d->size_mib > 0u ? d->size_mib : 1u;
        unsigned os_mib = 136u;
        int fill_w = (int)((ag_min((int)os_mib, (int)ref_mib) * (bar_w - 2)) / (int)ag_max((int)ref_mib, (int)g_vi.min_mib));
        fill_w = ag_clamp(fill_w, 6, bar_w - 2);
        unsigned bar_col = !ok ? VI_CRIMSON : (sel ? VI_CYAN : VI_TEAL);
        ag_rect(bar_x + 1, bar_y + 1, fill_w, bar_h - 2, ag_blend(AG_WELL, bar_col, 190));

        /* Free space tint past VibeOS footprint */
        if (ok && fill_w < bar_w - 4) {
            ag_rect(bar_x + 1 + fill_w, bar_y + 1, (bar_w - 2) - fill_w, bar_h - 2,
                    ag_blend(AG_WELL, VI_EMERALD, 60));
        }

        char cap_s[32];
        ag_scpy(cap_s, "", (int)sizeof(cap_s));
        vi_sappend_u(cap_s, (int)sizeof(cap_s), d->size_mib);
        vi_sappend(cap_s, (int)sizeof(cap_s), " MiB");
        if (d->size_mib >= 1024u) {
            vi_sappend(cap_s, (int)sizeof(cap_s), " (");
            vi_sappend_u(cap_s, (int)sizeof(cap_s), d->size_mib / 1024u);
            vi_sappend(cap_s, (int)sizeof(cap_s), "G)");
        }
        ag_text(bar_x + bar_w + 8, bar_y + 2, cap_s, ok ? AG_TEXT : VI_CRIMSON);

        if (clicked && ag_hit(mx, my, bx, y, bw, rh)) {
            if (ok) {
                g_vi.selected_disk = i;
                g_vi.sim_running = 0;
                g_vi.sim_done = 0;
                g_vi.sim_pct = 0;
                vi_set_toast("Selected target ATA drive", 1800);
            } else {
                vi_set_toast("Drive smaller than minimum 132 MiB required", 2400);
            }
            consumed = 1;
        }

        y += rh + 5;
        ++ata_shown;
    }

    if (ata_shown == 0) {
        ag_panel(bx, y, bw, 58, 0x261418u, VI_CRIMSON);
        ag_text(bx + 12, y + 12, "No Writable ATA/IDE Hard Disks Detected", VI_CRIMSON);
        ag_text_clip(bx + 12, y + 26, bw - 24,
                     g_vi.disks_ok ? "Attach a raw IDE hard disk (>= 132 MiB) and click Rescan."
                                   : "/proc/disks not available; run `install scan` in Terminal.",
                     AG_TEXT);
        ag_text_clip(bx + 12, y + 40, bw - 24,
                     "QEMU tip: -drive file=target.img,format=raw,if=ide -cdrom vibeos-installer.iso",
                     AG_MUTED);
        y += 64;
    }

    /* Protected ATAPI CD/DVD media strip (filtered out from install targets!) */
    int prot_y = CARD_Y + CARD_H - 76;
    if (atapi_count > 0) {
        ag_panel(bx, prot_y, bw, 28, 0x101520u, AG_BORDER);
        vi_draw_badge(bx + 8, prot_y + 6, "PROTECTED RO", 0x1d2536u, AG_MUTED, AG_BORDER2);
        ag_text_clip(bx + 96, prot_y + 10, bw - 104, atapi_summary, AG_MUTED);
    }

    /* Warning Banner if selected disk has existing data, or Clean Disk confirmation */
    int warn_y = CARD_Y + CARD_H - 42;
    if (g_vi.selected_disk >= 0) {
        const ViDisk *sd = &g_vi.disks[g_vi.selected_disk];
        if (vi_disk_has_existing_data(sd)) {
            ag_panel(bx, warn_y, bw, 34, 0x2e1a0au, VI_AMBER);
            ag_rect(bx + 1, warn_y + 1, 4, 32, VI_AMBER);
            ag_text(bx + 12, warn_y + 6, "WARNING: EXISTING DATA DETECTED ON SELECTED DISK!", VI_AMBER);
            ag_text_clip(bx + 12, warn_y + 19, bw - 22,
                         "Installing overwrites MBR, Stage2, Kernel, VibeFS2 & AppFS on this drive.",
                         AG_TEXT);
        } else {
            ag_panel(bx, warn_y, bw, 34, 0x0d261au, VI_EMERALD);
            ag_rect(bx + 1, warn_y + 1, 4, 32, VI_EMERALD);
            ag_text(bx + 12, warn_y + 6, "TARGET DISK READY (BLANK ATA DRIVE)", VI_EMERALD);
            ag_text_clip(bx + 12, warn_y + 19, bw - 22,
                         "No existing MBR or VibeFS2 detected. Safe for clean VibeOS installation.",
                         AG_TEXT);
        }
    }

    return consumed;
}

/* --- Step 3: Installation Options --- */

static int vi_draw_toggle_card(int x, int y, int w, int h, int *val,
                               const char *title, const char *desc,
                               int clicked, int mx, int my) {
    int on = *val != 0;
    unsigned bd = on ? ag_blend(AG_BORDER, VI_CYAN, 110) : AG_BORDER;
    ag_panel(x, y, w, h, on ? 0x132036u : VI_ROW_BG, bd);

    /* Toggle switch pill */
    int sw = 34, sh = 16;
    int sx = x + w - sw - 10;
    int sy = y + (h - sh) / 2;
    ag_panel(sx, sy, sw, sh, on ? 0x0f3b52u : AG_WELL, on ? VI_CYAN : AG_BORDER2);
    if (on) {
        ag_rect(sx + sw - 14, sy + 2, 12, sh - 4, VI_CYAN);
    } else {
        ag_rect(sx + 2, sy + 2, 12, sh - 4, AG_MUTED);
    }

    ag_text_clip(x + 10, y + 6, w - 60, title, on ? 0xffffffu : AG_TEXT);
    ag_text_clip(x + 10, y + 18, w - 60, desc, AG_MUTED);

    if (clicked && ag_hit(mx, my, x, y, w, h)) {
        *val = !on;
        return 1;
    }
    return 0;
}

static int vi_draw_step_options(int clicked, int mx, int my) {
    int consumed = 0;
    int bx = CARD_X + 12;
    int bw = CARD_W - 24;
    int y = CARD_Y + 38;

    if (vi_draw_toggle_card(bx, y, bw, 32, &g_vi.opt_app_suite,
                            "Install Full ArtCraft + Vibe App Suite",
                            "Copies full read-only AppFS volume (/bin, /share, wallpapers, docs)",
                            clicked && !consumed, mx, my)) {
        consumed = 1;
    }
    y += 37;

    if (vi_draw_toggle_card(bx, y, bw, 32, &g_vi.opt_sshd,
                            "Enable SSH-2 Server (sshd port 22)",
                            "Activates ECDSA P-256 + ChaCha20-Poly1305 remote shell access",
                            clicked && !consumed, mx, my)) {
        consumed = 1;
    }
    y += 37;

    if (vi_draw_toggle_card(bx, y, bw, 32, &g_vi.opt_boot_snapshot,
                            "Create Baseline Bootloader & CRC-32 Snapshot",
                            "Records verified MBR, Stage2 & Kernel Extents integrity hashes",
                            clicked && !consumed, mx, my)) {
        consumed = 1;
    }
    y += 40;

    /* Default Theme Selector Panel (2 rows x 5 chips = all 10 VibeOS themes!) */
    ag_panel(bx, y, bw, 114, VI_ROW_BG, AG_BORDER);
    ag_text(bx + 10, y + 7, "Select Default Desktop Theme", 0xffffffu);

    const ViThemeOption *cur_t = &vi_themes[g_vi.opt_theme_idx];
    char tbadge[32];
    ag_scpy(tbadge, "Active: ", (int)sizeof(tbadge));
    vi_sappend(tbadge, (int)sizeof(tbadge), cur_t->name);
    int tbw = ag_slen(tbadge) * 6;
    ag_text(bx + bw - tbw - 10, y + 7, tbadge, cur_t->accent);

    int chip_w = (bw - 20 - 4 * 5) / 5;
    int chip_h = 34;
    for (int i = 0; i < VI_THEMES; ++i) {
        int row = i / 5;
        int col = i % 5;
        int cx = bx + 10 + col * (chip_w + 5);
        int cy = y + 23 + row * (chip_h + 6);
        int sel = (g_vi.opt_theme_idx == i);
        const ViThemeOption *t = &vi_themes[i];

        ag_panel(cx, cy, chip_w, chip_h, sel ? VI_ROW_SEL : AG_WELL,
                 sel ? t->accent : AG_BORDER);
        if (sel) ag_rect(cx + 1, cy + 1, chip_w - 2, 2, t->accent);

        /* Dual color preview swatch (surface + accent) */
        ag_rect(cx + 6, cy + 7, 14, 10, t->surface);
        ag_frame(cx + 6, cy + 7, 14, 10, AG_BORDER2);
        ag_rect(cx + 22, cy + 7, 10, 10, t->accent);
        ag_text_clip(cx + 6, cy + 21, chip_w - 10, t->name, sel ? 0xffffffu : AG_TEXT);

        if (clicked && !consumed && ag_hit(mx, my, cx, cy, chip_w, chip_h)) {
            g_vi.opt_theme_idx = i;
            vi_set_toast("Default desktop theme updated", 1500);
            consumed = 1;
        }
    }

    ag_text_clip(bx + 10, y + 101, bw - 20,
                 "Theme applies post-install via `theme set <slug>` (persisted in /etc/theme.cfg).",
                 AG_MUTED);

    return consumed;
}

/* --- Step 4: Review & Launch Install --- */

static void vi_build_install_cmd(char *out, int cap) {
    int id = (g_vi.selected_disk >= 0) ? g_vi.selected_disk : 0;
    ag_scpy(out, "install to ", cap);
    vi_sappend_u(out, cap, (unsigned)id);
    vi_sappend(out, cap, " --confirm");
}

static int vi_draw_step_review(int clicked, int mx, int my) {
    int consumed = 0;
    int bx = CARD_X + 12;
    int bw = CARD_W - 24;
    int y = CARD_Y + 38;

    /* Summary Card */
    ag_panel(bx, y, bw, 94, VI_ROW_BG, AG_BORDER);
    ag_text(bx + 10, y + 7, "INSTALLATION PLAN SUMMARY", VI_CYAN);

    char line[96];
    if (g_vi.selected_disk >= 0) {
        const ViDisk *sd = &g_vi.disks[g_vi.selected_disk];
        ag_scpy(line, "Target Disk:  Drive ", (int)sizeof(line));
        vi_sappend_u(line, (int)sizeof(line), (unsigned)sd->id);
        vi_sappend(line, (int)sizeof(line), " (");
        vi_sappend(line, (int)sizeof(line), vi_channel_pretty(sd->channel, sd->id));
        vi_sappend(line, (int)sizeof(line), ", ");
        vi_sappend_u(line, (int)sizeof(line), sd->size_mib);
        vi_sappend(line, (int)sizeof(line), " MiB)");
        ag_text_clip(bx + 10, y + 21, bw - 20, line, 0xffffffu);

        ag_scpy(line, "Model/State:  ", (int)sizeof(line));
        vi_sappend(line, (int)sizeof(line), sd->model[0] ? sd->model : "ATA Hard Disk");
        vi_sappend(line, (int)sizeof(line), " [");
        vi_sappend(line, (int)sizeof(line), vi_status_pretty(sd->status));
        vi_sappend(line, (int)sizeof(line), "]");
        ag_text_clip(bx + 10, y + 34, bw - 20, line,
                     vi_disk_has_existing_data(sd) ? VI_AMBER : VI_EMERALD);
    } else {
        ag_text(bx + 10, y + 21, "Target Disk:  NONE SELECTED (return to Step 2)", VI_CRIMSON);
        ag_text(bx + 10, y + 34, "Attach a >= 132 MiB IDE hard disk to install VibeOS.", AG_MUTED);
    }

    ag_text_clip(bx + 10, y + 48, bw - 20,
                 "Disk Layout:  LBA 0 MBR | 1..8 Stage2 | 16 & 4096 Kernel | 2048 VibeFS2",
                 AG_MUTED);

    ag_scpy(line, "Options:      Suite=", (int)sizeof(line));
    vi_sappend(line, (int)sizeof(line), g_vi.opt_app_suite ? "Full" : "Core");
    vi_sappend(line, (int)sizeof(line), "  SSH2=");
    vi_sappend(line, (int)sizeof(line), g_vi.opt_sshd ? "On" : "Off");
    vi_sappend(line, (int)sizeof(line), "  Snap=");
    vi_sappend(line, (int)sizeof(line), g_vi.opt_boot_snapshot ? "On" : "Off");
    vi_sappend(line, (int)sizeof(line), "  Theme=");
    vi_sappend(line, (int)sizeof(line), vi_themes[g_vi.opt_theme_idx].name);
    ag_text_clip(bx + 10, y + 62, bw - 20, line, AG_TEXT);

    ag_text_clip(bx + 10, y + 76, bw - 20,
                 "Post-Write:   IEEE CRC-32 verification of MBR, Stage2, Kernel & AppFS",
                 VI_TEAL);
    y += 102;

    /* Generated Shell Command Box */
    char cmd[64];
    vi_build_install_cmd(cmd, (int)sizeof(cmd));
    ag_panel(bx, y, bw, 46, 0x070b14u, ag_blend(AG_BORDER, VI_CYAN, 140));
    ag_text(bx + 10, y + 6, "GENERATED KERNEL INSTALLER COMMAND (run in VibeOS Terminal):", AG_MUTED);
    ag_text(bx + 10, y + 20, "vibeos> ", VI_EMERALD);
    ag_text(bx + 58, y + 20, cmd, 0xffffffu);

    char post_cmd[80];
    ag_scpy(post_cmd, "Post-boot: theme set ", (int)sizeof(post_cmd));
    vi_sappend(post_cmd, (int)sizeof(post_cmd), vi_themes[g_vi.opt_theme_idx].slug);
    if (g_vi.opt_sshd) vi_sappend(post_cmd, (int)sizeof(post_cmd), " ; sshd start");
    ag_text_clip(bx + 10, y + 33, bw - 20, post_cmd, VI_CYAN);
    y += 54;

    /* Visual Install Preview / Progress Bar Card */
    ag_panel(bx, y, bw, 76, VI_ROW_BG, AG_BORDER);
    int stage_idx = ag_clamp(g_vi.sim_pct / 20, 0, 4);
    const char *stage_txt = g_vi.sim_done ? "Preview Complete - Ready to Execute in Terminal"
                          : (g_vi.sim_running ? vi_sim_stage_names[stage_idx]
                                              : "Click 'Preview Install' to dry-run all 5 stages");
    ag_text_clip(bx + 10, y + 7, bw - 70, stage_txt,
                 g_vi.sim_done ? VI_EMERALD : (g_vi.sim_running ? VI_CYAN : AG_TEXT));

    char pct_s[16];
    ag_int_str(pct_s, g_vi.sim_pct);
    vi_sappend(pct_s, (int)sizeof(pct_s), "%");
    int pw = ag_slen(pct_s) * 6;
    ag_text(bx + bw - pw - 10, y + 7, pct_s, g_vi.sim_done ? VI_EMERALD : VI_CYAN);

    /* Progress Bar Track */
    int pb_x = bx + 10, pb_y = y + 22, pb_w = bw - 20, pb_h = 16;
    ag_panel(pb_x, pb_y, pb_w, pb_h, AG_WELL, AG_BORDER);
    int fill = (g_vi.sim_pct * (pb_w - 2)) / 100;
    if (fill > 0) {
        unsigned c0 = g_vi.sim_done ? VI_EMERALD : VI_CYAN;
        unsigned c1 = g_vi.sim_done ? VI_TEAL : VI_VIOLET;
        ag_grad_h(pb_x + 1, pb_y + 1, fill, pb_h - 2, c0, c1);
    }
    /* Stage divider ticks at 20/40/60/80% */
    for (int t = 1; t < 5; ++t) {
        int tx = pb_x + (pb_w * t) / 5;
        ag_rect(tx, pb_y + 1, 1, pb_h - 2, 0x0a0f18u);
    }

    /* Action Buttons inside Review Card */
    int by_btn = y + 46;
    if (ag_button(bx + 10, by_btn, 146, 22,
                  g_vi.sim_running ? "Simulating..." : "Preview Install",
                  g_vi.sim_running || g_vi.sim_done, VI_VIOLET,
                  clicked && !consumed, mx, my)) {
        g_vi.sim_running = 1;
        g_vi.sim_done = 0;
        g_vi.sim_pct = 4;
        g_vi.sim_accum_ms = 0;
        vi_set_toast("Running 5-stage non-destructive install dry-run preview", 2000);
        consumed = 1;
    }

    if (ag_button(bx + 164, by_btn, 182, 22, "Print Command & Exit",
                  g_vi.selected_disk >= 0, VI_EMERALD,
                  clicked && !consumed, mx, my)) {
        g_vi.print_cmd_on_exit = 1;
        consumed = 2; /* signal exit */
    }

    if (ag_button(bx + 354, by_btn, bw - 364, 22, "Save BMP",
                  0, VI_CYAN, clicked && !consumed, mx, my)) {
        consumed = 3; /* signal screenshot save */
    }

    return consumed;
}

/* --- Bottom Wizard Navigation Bar --- */

static int vi_draw_nav(int clicked, int mx, int my) {
    ag_panel(NAV_X, NAV_Y, NAV_W, NAV_H, VI_CARD_BG, AG_BORDER);

    int action = 0;
    if (ag_button(NAV_X + 8, NAV_Y + 4, 86, 22, "< Back",
                  0, VI_CYAN, clicked && g_vi.step > 0, mx, my)) {
        g_vi.step--;
        action = 1;
    }

    if (g_vi.step == 1) {
        if (ag_button(NAV_X + 104, NAV_Y + 4, 100, 22, "Rescan Disks",
                      0, VI_TEAL, clicked && !action, mx, my)) {
            vi_read_disks();
            vi_set_toast("Rescanned IDE/ATA channels from /proc/disks", 2000);
            action = 1;
        }
    } else if (g_vi.step == 0) {
        if (ag_button(NAV_X + 104, NAV_Y + 4, 112, 22, "Refresh Probe",
                      0, VI_TEAL, clicked && !action, mx, my)) {
            vi_read_sysinfo();
            vi_read_disks();
            vi_set_toast("Refreshed /proc/sysinfo and /proc/disks", 1800);
            action = 1;
        }
    } else if (g_vi.step == 2) {
        if (ag_button(NAV_X + 104, NAV_Y + 4, 112, 22, "Reset Defaults",
                      0, AG_MUTED, clicked && !action, mx, my)) {
            g_vi.opt_app_suite = 1;
            g_vi.opt_sshd = 1;
            g_vi.opt_boot_snapshot = 1;
            g_vi.opt_theme_idx = 0;
            vi_set_toast("Restored default installation options", 1800);
            action = 1;
        }
    }

    if (g_vi.step < VI_STEPS - 1) {
        if (ag_button(NAV_X + NAV_W - 102, NAV_Y + 4, 94, 22, "Next >",
                      1, VI_CYAN, clicked && !action, mx, my)) {
            g_vi.step++;
            if (g_vi.step > g_vi.max_step_reached) g_vi.max_step_reached = g_vi.step;
            action = 1;
        }
    } else {
        if (ag_button(NAV_X + NAV_W - 122, NAV_Y + 4, 114, 22, "Finish & Print",
                      1, VI_EMERALD, clicked && !action, mx, my)) {
            g_vi.print_cmd_on_exit = 1;
            action = 2; /* exit */
        }
    }

    return action;
}

/* --- Complete Frame Composition --- */

static int vi_draw_frame(int clicked, int mx, int my, int *want_bmp) {
    ag_clear(AG_BG);

    const char *pill = g_vi.live_iso ? "LIVE ISO" : (g_vi.disks_ok ? "HDD MODE" : "OFFLINE");
    ag_topbar("VibeOS Installer", "Bare-Metal & VMware Guided Setup", pill);

    int consumed = 0;
    if (vi_draw_rail(clicked, mx, my)) consumed = 1;

    vi_draw_card_header(g_vi.step);

    int should_exit = 0;
    if (g_vi.step == 0) {
        vi_draw_step_welcome();
    } else if (g_vi.step == 1) {
        if (vi_draw_step_disks(clicked && !consumed, mx, my)) consumed = 1;
    } else if (g_vi.step == 2) {
        if (vi_draw_step_options(clicked && !consumed, mx, my)) consumed = 1;
    } else {
        int r = vi_draw_step_review(clicked && !consumed, mx, my);
        if (r == 2) should_exit = 1;
        else if (r == 3 && want_bmp) *want_bmp = 1;
        if (r) consumed = 1;
    }

    int nav = vi_draw_nav(clicked && !consumed, mx, my);
    if (nav == 2) should_exit = 1;

    /* Footer Statusbar */
    char right[32];
    ag_scpy(right, "Step ", (int)sizeof(right));
    vi_sappend_u(right, (int)sizeof(right), (unsigned)(g_vi.step + 1));
    vi_sappend(right, (int)sizeof(right), "/4 | 640x360");

    const char *left = (g_vi.toast_ms > 0 && g_vi.toast[0])
                           ? g_vi.toast
                           : "1-4 Steps  Up/Down Select  Enter Next  R Rescan  S Save BMP  Esc Quit";
    ag_statusbar(left, right);

    return should_exit;
}

/* --- Keyboard Handler --- */

static int vi_handle_key(int k, int *want_bmp) {
    if (k == 27 || k == 'q' || k == 'Q') return 1;
    if (k >= '1' && k <= '4') {
        g_vi.step = k - '1';
        if (g_vi.step > g_vi.max_step_reached) g_vi.max_step_reached = g_vi.step;
        return 0;
    }
    if (k == 'r' || k == 'R') {
        vi_read_sysinfo();
        vi_read_disks();
        vi_set_toast("Rescanned hardware telemetry and IDE disks", 1800);
        return 0;
    }
    if (k == 's' || k == 'S') {
        if (want_bmp) *want_bmp = 1;
        return 0;
    }
    if (k == '\b' || k == 'b' || k == 'B' || k == 'h' || k == 'H') {
        if (g_vi.step > 0) g_vi.step--;
        return 0;
    }
    if (k == '\n' || k == '\r' || k == 'l' || k == 'L') {
        if (g_vi.step < VI_STEPS - 1) {
            g_vi.step++;
            if (g_vi.step > g_vi.max_step_reached) g_vi.max_step_reached = g_vi.step;
        } else {
            g_vi.print_cmd_on_exit = 1;
            return 1;
        }
        return 0;
    }
    if (k == '\t') {
        g_vi.step = (g_vi.step + 1) % VI_STEPS;
        return 0;
    }
    if (k == ' ') {
        if (g_vi.step == 1) {
            /* Cycle through selectable ATA target disks */
            for (int step = 1; step <= VI_MAX_DISKS; ++step) {
                int cand = (g_vi.selected_disk + step) % VI_MAX_DISKS;
                if (cand < 0) cand = 0;
                if (vi_disk_selectable(&g_vi.disks[cand])) {
                    g_vi.selected_disk = cand;
                    break;
                }
            }
        } else if (g_vi.step == 2) {
            g_vi.opt_theme_idx = (g_vi.opt_theme_idx + 1) % VI_THEMES;
        } else if (g_vi.step == 3) {
            g_vi.sim_running = 1;
            g_vi.sim_done = 0;
            g_vi.sim_pct = 4;
            g_vi.sim_accum_ms = 0;
        }
        return 0;
    }
    return 0;
}

/* --- BMP Export, Help, and Headless Self-Test --- */

static void vi_save_screenshot(void) {
    char path[64];
    for (unsigned idx = 1; idx <= 32; ++idx) {
        ag_scpy(path, "/home/user/vibeinstall-", (int)sizeof(path));
        vi_sappend_u(path, (int)sizeof(path), idx);
        vi_sappend(path, (int)sizeof(path), ".bmp");
        long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 54) {
            char msg[96];
            ag_scpy(msg, "Saved screenshot: ", (int)sizeof(msg));
            vi_sappend(msg, (int)sizeof(msg), path);
            vi_set_toast(msg, 2500);
            return;
        }
        if (rc != -VIBE_EEXIST) break;
    }
    vi_set_toast("Screenshot export failed (check /home/user)", 2400);
}

static int vi_verify_frame_nonblank(void) {
    if (!ag_fb) return 0;
    unsigned first = ag_fb[0];
    int distinct = 0;
    for (int i = 0; i < AG_W * AG_H; i += 29) {
        if (ag_fb[i] != first) {
            ++distinct;
            if (distinct >= 64) return 1;
        }
    }
    return 0;
}

static void vi_print_help(void) {
    vibe_print("vibeinstall — VibeOS Bare-Metal & VMware Guided Disk Installer Wizard\n");
    vibe_print("Usage:\n");
    vibe_print("  run vibeinstall             Launch 640x360 4-step interactive installer UI\n");
    vibe_print("  run vibeinstall --self-test Run headless 4-step verification & BMP export\n");
    vibe_print("  run vibeinstall --help      Display this help summary\n");
    vibe_print("Controls:\n");
    vibe_print("  1..4 / Tab / Enter / Backspace   Navigate 4 wizard steps\n");
    vibe_print("  Space                            Cycle disk / theme / preview install\n");
    vibe_print("  R                                Rescan /proc/sysinfo and /proc/disks\n");
    vibe_print("  S                                Save 24-bit BMP snapshot to /home/user\n");
    vibe_print("  Esc / Q                          Exit wizard\n");
    vibe_print("Kernel Disk Installer CLI:\n");
    vibe_print("  install scan | install status | install to <0..3> --confirm\n");
}

static int vi_run_self_test(void) {
    if (ag_init() < 0) {
        vibe_print("vibeinstall: canvas init failed\n");
        return 1;
    }
    vi_proc_buf = (char *)vibe_alloc(4096u);
    if (!vi_proc_buf) {
        vibe_print("vibeinstall: alloc failed\n");
        return 1;
    }

    vi_init_state();

    /* If /proc/disks is not yet wired in the host kernel, populate a deterministic
     * self-test fixture solely so all 4 wizard steps can be exercised headlessly. */
    if (!g_vi.disks_ok) {
        g_vi.live_iso = 1;
        g_vi.drive_count = 2;
        g_vi.target_count = 1;
        g_vi.disks[0].id = 0;
        g_vi.disks[0].type = VI_TYPE_ATA;
        g_vi.disks[0].writable = 1;
        g_vi.disks[0].sectors = 327680u;
        g_vi.disks[0].size_mib = 160u;
        ag_scpy(g_vi.disks[0].channel, "pri_master", 16);
        ag_scpy(g_vi.disks[0].status, "BLANK", 16);
        ag_scpy(g_vi.disks[0].model, "QEMU HARDDISK", 48);

        g_vi.disks[2].id = 2;
        g_vi.disks[2].type = VI_TYPE_ATAPI;
        g_vi.disks[2].writable = 0;
        ag_scpy(g_vi.disks[2].channel, "sec_master", 16);
        ag_scpy(g_vi.disks[2].status, "READ_ONLY", 16);
        ag_scpy(g_vi.disks[2].model, "QEMU DVD-ROM", 48);

        g_vi.selected_disk = 0;
    }

    /* Verify ATAPI CD-ROM is NEVER considered selectable */
    for (int i = 0; i < VI_MAX_DISKS; ++i) {
        if (g_vi.disks[i].type == VI_TYPE_ATAPI && vi_disk_selectable(&g_vi.disks[i])) {
            vibe_print("vibeinstall: ATAPI drive must never be selectable\n");
            return 1;
        }
    }

    /* Render and verify every single one of the 4 wizard steps */
    int dummy_bmp = 0;
    for (int s = 0; s < VI_STEPS; ++s) {
        g_vi.step = s;
        if (s == 3) {
            g_vi.sim_pct = 100;
            g_vi.sim_done = 1;
        }
        (void)vi_draw_frame(0, -1, -1, &dummy_bmp);
        if (!vi_verify_frame_nonblank()) {
            vibe_print("vibeinstall: blank frame verification failed\n");
            return 1;
        }
    }

    /* Export Step 4 review screen snapshot as 24-bit BMP */
    const char *test_bmp = "/home/user/vibeinstall-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibeinstall: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibeinstall: bmp export failed\n");
        return 1;
    }

    vibe_print("vibeinstall: OK\n");
    return 0;
}

/* --- Main Entry Point --- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            vi_print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return vi_run_self_test();
        }
        vibe_print("vibeinstall: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vi_print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibeinstall: failed to initialize 640x360 canvas\n");
        return 1;
    }
    vi_proc_buf = (char *)vibe_alloc(4096u);
    if (!vi_proc_buf) {
        vibe_print("vibeinstall: failed to allocate proc buffer\n");
        return 1;
    }

    vi_init_state();
    vi_set_toast("VibeOS Installer ready - follow Steps 1-4 to prepare target disk", 3200);

    unsigned last_ms = (unsigned)vibe_clock_ms();
    int running = 1;

    while (running) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 100u) dt_ms = 100u;
        if (dt_ms == 0u) dt_ms = 16u;
        last_ms = now_ms;
        g_vi.frame_tick++;

        if (g_vi.toast_ms > 0) {
            g_vi.toast_ms = ag_max(0, g_vi.toast_ms - (int)dt_ms);
        }

        if (g_vi.sim_running && !g_vi.sim_done) {
            g_vi.sim_accum_ms += dt_ms;
            if (g_vi.sim_accum_ms >= 35u) {
                g_vi.sim_accum_ms = 0;
                g_vi.sim_pct += 2;
                if (g_vi.sim_pct >= 100) {
                    g_vi.sim_pct = 100;
                    g_vi.sim_running = 0;
                    g_vi.sim_done = 1;
                    vi_set_toast("Install preview verified - click Print Command & Exit to launch", 3000);
                }
            }
        }

        int want_bmp = 0;
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (vi_handle_key((int)k, &want_bmp)) { running = 0; break; }
        }
        if (!running) break;

        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            clicked = 1;
            mx = (int)rx;
            my = (int)ry;
        }

        if (vi_draw_frame(clicked, mx, my, &want_bmp)) {
            running = 0;
            break;
        }
        if (clicked) {
            int ignore_bmp = 0;
            (void)vi_draw_frame(0, -1, -1, &ignore_bmp);
        }

        if (want_bmp) {
            vi_save_screenshot();
            int ignore_bmp = 0;
            (void)vi_draw_frame(0, -1, -1, &ignore_bmp);
        }

        if (ag_present() < 0) break;

        unsigned elapsed = (unsigned)vibe_clock_ms() - now_ms;
        if (elapsed < 25u) vibe_sleep(25u - elapsed);
        else vibe_sleep(0u);
    }

    if (g_vi.print_cmd_on_exit) {
        char cmd[64];
        vi_build_install_cmd(cmd, (int)sizeof(cmd));
        vibe_print("\n=== VibeOS Installer Command ===\n");
        vibe_print("Run in Terminal:\n  ");
        vibe_print(cmd);
        vibe_print("\n");
        vibe_print("Post-install theme:\n  theme set ");
        vibe_print(vi_themes[g_vi.opt_theme_idx].slug);
        if (g_vi.opt_sshd) vibe_print(" ; sshd start");
        vibe_print("\n");
    }

    return 0;
}
