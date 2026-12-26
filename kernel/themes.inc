/* VibeOS Dynamic 10-Theme System & /etc/theme.cfg persistence.
 * Included in kernel/kernel.c after fonts.inc and before wallpaper.inc.
 * BSS usage: 104 bytes (theme_current_id + theme_wall_mode + theme_custom_wall). */

#include "appfs.h"

#define SYSTEM_THEME_COUNT 10

#define WALL_MODE_IMAGE    0
#define WALL_MODE_GRADIENT 1
#define WALL_MODE_SOLID    2
#define WALL_MODE_GRID     3
#define WALL_MODE_FOLDS    4
#define WALL_MODE_COUNT    5

#define THEME_CFG_PATH "/etc/theme.cfg"

struct SystemTheme {
    const char *slug;
    const char *name;
    const char *wallpaper_path;
    int is_dark;
    int default_font;
    u32 accent;
    u32 bar_bg;
    u32 bar_fg;
    u32 title_active;
    u32 title_inactive;
    u32 title_fg;
    u32 border_active;
    u32 border_inactive;
    u32 surface;
    u32 surface_alt;
    u32 text;
    u32 muted;
    u32 term_bg;
    u32 term_fg;
    u32 term_prompt;
    u32 editor_bg;
    u32 editor_fg;
    u32 wall_top;
    u32 wall_bottom;
    u32 wall_grid;
};

/* Defined in kernel/wallpaper.inc immediately following this file. */
static void wallpaper_invalidate(void);

/* 104 bytes total BSS (budget <= 256 bytes). */
static int theme_current_id;
static int theme_wall_mode;
static char theme_custom_wall[96];

static const char *const wall_mode_names[WALL_MODE_COUNT] = {
    "Image", "Gradient", "Solid", "Grid", "Folds"
};

static const char *const wall_mode_slugs[WALL_MODE_COUNT] = {
    "image", "gradient", "solid", "grid", "folds"
};

static const struct SystemTheme system_themes[SYSTEM_THEME_COUNT] = {
    /* 0: Glacier (Light, default VibeOS ice-blue) */
    {
        "glacier", "Glacier", "/share/wallpapers/glacier.vwp",
        0, 0,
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
        1, 1,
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
        1, 4,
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
        0, 2,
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
        1, 5,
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
        0, 2,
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
        1, 3,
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
        0, 0,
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
        1, 2,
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
        0, 1,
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

/* Accessibility high-contrast override (always supersedes active theme colors
 * when a11y_high_contrast is enabled). */
static const struct SystemTheme system_theme_hc = {
    "high-contrast", "High Contrast", "",
    1, 0,
    0xffff00u,
    0x000000u, 0xffffffu,
    0x000000u, 0x141414u, 0xffffffu,
    0xffff00u, 0xffffffu,
    0x000000u, 0x141414u,
    0xffffffu, 0xe5e5e5u,
    0x000000u, 0xffffffu, 0xffff00u,
    0x000000u, 0xffffffu,
    0x000000u, 0x0a0a0au, 0x262626u
};

static void theme_append_hex24(char *dst, int max, u32 rgb)
{
    static const char hex[] = "0123456789abcdef";
    char tmp[8];
    tmp[0] = '#';
    for (int i = 0; i < 6; i++) {
        tmp[1 + i] = hex[(rgb >> (20 - i * 4)) & 15u];
    }
    tmp[7] = 0;
    append_str(dst, max, tmp);
}

static __attribute__((unused)) int theme_current(void)
{
    return theme_current_id;
}

static __attribute__((unused)) int theme_count(void)
{
    return SYSTEM_THEME_COUNT;
}

static __attribute__((unused)) const struct SystemTheme *theme_get(int id)
{
    if (id < 0 || id >= SYSTEM_THEME_COUNT) id = 0;
    return &system_themes[id];
}

static __attribute__((unused)) const struct SystemTheme *theme_active(void)
{
    if (a11y_high_contrast) {
        return &system_theme_hc;
    }
    return &system_themes[theme_current_id];
}

static __attribute__((unused)) int theme_find(const char *name)
{
    if (!name || !name[0]) return -1;
    if (name[0] >= '0' && name[0] <= '9' && !name[1]) {
        int idx = name[0] - '0';
        return (idx >= 0 && idx < SYSTEM_THEME_COUNT) ? idx : -1;
    }
    for (int i = 0; i < SYSTEM_THEME_COUNT; i++) {
        if (str_eq_ci(name, system_themes[i].slug) ||
            str_eq_ci(name, system_themes[i].name)) {
            return i;
        }
    }
    return -1;
}

static __attribute__((unused)) int theme_bg_mode(void)
{
    return theme_wall_mode;
}

static __attribute__((unused)) const char *theme_bg_mode_name(int mode)
{
    if (mode < 0 || mode >= WALL_MODE_COUNT) mode = WALL_MODE_IMAGE;
    return wall_mode_names[mode];
}

static int theme_bg_mode_find(const char *name)
{
    if (!name || !name[0]) return -1;
    if (name[0] >= '0' && name[0] <= '9' && !name[1]) {
        int idx = name[0] - '0';
        return (idx >= 0 && idx < WALL_MODE_COUNT) ? idx : -1;
    }
    for (int i = 0; i < WALL_MODE_COUNT; i++) {
        if (str_eq_ci(name, wall_mode_slugs[i]) ||
            str_eq_ci(name, wall_mode_names[i])) {
            return i;
        }
    }
    return -1;
}

static __attribute__((unused)) const char *theme_wallpaper_path(void)
{
    if (theme_custom_wall[0]) return theme_custom_wall;
    return system_themes[theme_current_id].wallpaper_path;
}

static __attribute__((unused)) int theme_save_cfg(void)
{
    char cfg[192];
    cfg[0] = 0;
    append_str(cfg, sizeof(cfg), "theme=");
    append_str(cfg, sizeof(cfg), system_themes[theme_current_id].slug);
    append_str(cfg, sizeof(cfg), "\nfont=");
    append_str(cfg, sizeof(cfg), system_font_slug(system_font_current()));
    append_str(cfg, sizeof(cfg), "\nbg=");
    append_str(cfg, sizeof(cfg), wall_mode_slugs[theme_wall_mode]);
    append_str(cfg, sizeof(cfg), "\n");
    if (theme_custom_wall[0]) {
        append_str(cfg, sizeof(cfg), "wall=");
        append_str(cfg, sizeof(cfg), theme_custom_wall);
        append_str(cfg, sizeof(cfg), "\n");
    }
    return fs_write_file(THEME_CFG_PATH, (const u8 *)cfg, (u32)k_strlen(cfg));
}

static void theme_parse_line(char *line)
{
    while (*line == ' ' || *line == '\t') line++;
    if (!*line || *line == '#') return;
    char *eq = line;
    while (*eq && *eq != '=') eq++;
    if (*eq != '=') return;
    *eq = 0;
    char *key = line;
    char *val = eq + 1;
    /* Trim trailing whitespace on key */
    int klen = k_strlen(key);
    while (klen > 0 && (key[klen - 1] == ' ' || key[klen - 1] == '\t')) {
        key[--klen] = 0;
    }
    /* Trim leading and trailing whitespace on value */
    while (*val == ' ' || *val == '\t') val++;
    int vlen = k_strlen(val);
    while (vlen > 0 && (val[vlen - 1] == ' ' || val[vlen - 1] == '\t' ||
                        val[vlen - 1] == '\r' || val[vlen - 1] == '\n')) {
        val[--vlen] = 0;
    }
    if (!*val) return;

    if (str_eq_ci(key, "theme")) {
        int id = theme_find(val);
        if (id >= 0) theme_current_id = id;
    } else if (str_eq_ci(key, "font")) {
        int fid = system_font_find(val);
        if (fid >= 0) system_font_id = fid;
    } else if (str_eq_ci(key, "bg") || str_eq_ci(key, "mode")) {
        int mode = theme_bg_mode_find(val);
        if (mode >= 0) theme_wall_mode = mode;
    } else if (str_eq_ci(key, "wall") || str_eq_ci(key, "wallpaper")) {
        if (val[0] == '/') {
            str_copy(theme_custom_wall, val, sizeof(theme_custom_wall));
        }
    }
}

static __attribute__((unused)) void theme_load_cfg(void)
{
    u8 raw[256];
    u32 size = 0;
    if (!fs_read_file(THEME_CFG_PATH, raw, sizeof(raw) - 1, &size) || size == 0) {
        return;
    }
    raw[size] = 0;
    theme_custom_wall[0] = 0;

    u32 pos = 0;
    while (pos < size) {
        char line[128];
        int n = 0;
        while (pos < size && raw[pos] != '\n') {
            if (raw[pos] != '\r' && n < (int)sizeof(line) - 1) {
                line[n++] = (char)raw[pos];
            }
            pos++;
        }
        if (pos < size && raw[pos] == '\n') pos++;
        line[n] = 0;
        theme_parse_line(line);
    }
    wallpaper_invalidate();
#if !__STDC_HOSTED__
    damage_all();
#endif
}

static __attribute__((unused)) int theme_set_bg_mode(int mode)
{
    if (mode < 0 || mode >= WALL_MODE_COUNT) return 0;
    theme_wall_mode = mode;
    wallpaper_invalidate();
    theme_save_cfg();
#if !__STDC_HOSTED__
    damage_all();
#endif
    return 1;
}

static __attribute__((unused)) int theme_apply(int id, int switch_font)
{
    if (id < 0 || id >= SYSTEM_THEME_COUNT) return 0;
    theme_current_id = id;
    theme_custom_wall[0] = 0;
    if (switch_font) {
        system_font_set(system_themes[id].default_font);
    }
    wallpaper_invalidate();
    theme_save_cfg();
#if !__STDC_HOSTED__
    damage_all();
#endif
    return 1;
}

static __attribute__((unused)) int theme_next(void)
{
    int next = (theme_current_id + 1) % SYSTEM_THEME_COUNT;
    theme_apply(next, 1);
    return next;
}

static void theme_print_status(void)
{
    const struct SystemTheme *t = theme_get(theme_current_id);
    char line[112];
    term_println("System Theme:");
    line[0] = 0;
    append_str(line, sizeof(line), "  theme     : ");
    append_str(line, sizeof(line), t->name);
    append_str(line, sizeof(line), " (");
    append_str(line, sizeof(line), t->slug);
    append_str(line, sizeof(line), ", ");
    append_str(line, sizeof(line), t->is_dark ? "dark" : "light");
    append_str(line, sizeof(line), ")");
    if (a11y_high_contrast) append_str(line, sizeof(line), " [high-contrast active]");
    term_println(line);

    line[0] = 0;
    append_str(line, sizeof(line), "  accent    : ");
    theme_append_hex24(line, sizeof(line), t->accent);
    term_println(line);

    line[0] = 0;
    append_str(line, sizeof(line), "  font      : ");
    append_str(line, sizeof(line), system_font_name(system_font_current()));
    append_str(line, sizeof(line), " (");
    append_str(line, sizeof(line), system_font_slug(system_font_current()));
    append_str(line, sizeof(line), ")");
    term_println(line);

    line[0] = 0;
    append_str(line, sizeof(line), "  bg mode   : ");
    append_str(line, sizeof(line), theme_bg_mode_name(theme_wall_mode));
    term_println(line);

    line[0] = 0;
    append_str(line, sizeof(line), "  wallpaper : ");
    append_str(line, sizeof(line), theme_wallpaper_path());
    term_println(line);
}

static __attribute__((unused)) void theme_shell_cmd(int argc, char **argv)
{
    if (argc <= 1 || (argc == 2 && str_eq_ci(argv[1], "status"))) {
        theme_print_status();
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "list")) {
        term_println("Available themes:");
        for (int i = 0; i < SYSTEM_THEME_COUNT; i++) {
            const struct SystemTheme *t = &system_themes[i];
            char row[96];
            row[0] = 0;
            append_str(row, sizeof(row), i == theme_current_id ? " * " : "   ");
            append_u32(row, sizeof(row), (u32)i);
            append_str(row, sizeof(row), "  ");
            append_str(row, sizeof(row), t->slug);
            int pad = 12 - k_strlen(t->slug);
            while (pad-- > 0) append_str(row, sizeof(row), " ");
            append_str(row, sizeof(row), t->name);
            pad = 14 - k_strlen(t->name);
            while (pad-- > 0) append_str(row, sizeof(row), " ");
            append_str(row, sizeof(row), t->is_dark ? "dark   " : "light  ");
            append_str(row, sizeof(row), system_font_name(t->default_font));
            term_println(row);
        }
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "next")) {
        int id = theme_next();
        const struct SystemTheme *t = theme_get(id);
        term_print("Theme set to ");
        term_print(t->name);
        term_print(" (font: ");
        term_print(system_font_name(system_font_current()));
        term_println(")");
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "prev")) {
        int prev = (theme_current_id + SYSTEM_THEME_COUNT - 1) % SYSTEM_THEME_COUNT;
        theme_apply(prev, 1);
        const struct SystemTheme *t = theme_get(prev);
        term_print("Theme set to ");
        term_print(t->name);
        term_print(" (font: ");
        term_print(system_font_name(system_font_current()));
        term_println(")");
        return;
    }

    const char *target = argv[1];
    int switch_font = 1;
    if (argc >= 3 && (str_eq_ci(argv[1], "set") || str_eq_ci(argv[1], "apply"))) {
        target = argv[2];
        if (argc >= 4 && (str_eq_ci(argv[3], "--keep-font") || str_eq_ci(argv[3], "nofont"))) {
            switch_font = 0;
        }
    } else if (argc >= 3 && (str_eq_ci(argv[2], "--keep-font") || str_eq_ci(argv[2], "nofont"))) {
        switch_font = 0;
    }

    int id = theme_find(target);
    if (id >= 0) {
        theme_apply(id, switch_font);
        const struct SystemTheme *t = theme_get(id);
        term_print("Theme applied: ");
        term_print(t->name);
        term_print(" (font: ");
        term_print(system_font_name(system_font_current()));
        term_println(")");
        return;
    }

    term_println("Usage: theme [status | list | next | prev | <slug|id> [--keep-font]]");
}

static __attribute__((unused)) void font_shell_cmd(int argc, char **argv)
{
    if (argc <= 1 || (argc == 2 && str_eq_ci(argv[1], "status"))) {
        int cur = system_font_current();
        char line[80];
        line[0] = 0;
        append_str(line, sizeof(line), "Active font: ");
        append_u32(line, sizeof(line), (u32)cur);
        append_str(line, sizeof(line), "  ");
        append_str(line, sizeof(line), system_font_name(cur));
        append_str(line, sizeof(line), " (");
        append_str(line, sizeof(line), system_font_slug(cur));
        append_str(line, sizeof(line), ")");
        term_println(line);
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "list")) {
        int cur = system_font_current();
        term_println("Available system fonts:");
        for (int i = 0; i < SYSTEM_FONT_COUNT; i++) {
            char row[64];
            row[0] = 0;
            append_str(row, sizeof(row), i == cur ? " * " : "   ");
            append_u32(row, sizeof(row), (u32)i);
            append_str(row, sizeof(row), "  ");
            append_str(row, sizeof(row), system_font_slug(i));
            int pad = 10 - k_strlen(system_font_slug(i));
            while (pad-- > 0) append_str(row, sizeof(row), " ");
            append_str(row, sizeof(row), system_font_name(i));
            term_println(row);
        }
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "next")) {
        int next = (system_font_current() + 1) % SYSTEM_FONT_COUNT;
        system_font_set(next);
        theme_save_cfg();
        term_print("System font set to ");
        term_println(system_font_name(next));
        return;
    }

    const char *target = (argc >= 3 && str_eq_ci(argv[1], "set")) ? argv[2] : argv[1];
    int fid = system_font_find(target);
    if (fid >= 0) {
        system_font_set(fid);
        theme_save_cfg();
        term_print("System font set to ");
        term_println(system_font_name(fid));
        return;
    }

    term_println("Usage: font [status | list | next | <sans|mono|serif|retro|tech|rounded|0..5>]");
}

static __attribute__((unused)) void wallpaper_shell_cmd(int argc, char **argv)
{
    if (argc <= 1 || (argc == 2 && str_eq_ci(argv[1], "status"))) {
        const char *path = theme_wallpaper_path();
        AppFile af;
        int present = (path && path[0] == '/' && appfs_open(path, &af));
        term_print("Wallpaper mode : ");
        term_println(theme_bg_mode_name(theme_wall_mode));
        term_print("Wallpaper path : ");
        term_print(path);
        term_println(present ? " (AppFS ready)" : " (missing; folds fallback)");
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "list")) {
        term_println("Background modes: image, gradient, solid, grid, folds");
        unsigned total = appfs_count();
        unsigned found = 0;
        for (unsigned i = 0; i < total; i++) {
            AppFile af;
            if (!appfs_entry(i, &af)) break;
            /* Check "/share/wallpapers/" prefix */
            const char *pfx = "/share/wallpapers/";
            int match = 1;
            for (int k = 0; pfx[k]; k++) {
                if (af.path[k] != pfx[k]) { match = 0; break; }
            }
            if (match) {
                if (!found) term_println("AppFS wallpapers:");
                term_print("  ");
                term_println(af.path);
                found++;
            }
        }
        if (!found) term_println("AppFS wallpapers: (none installed)");
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "next")) {
        int next = (theme_wall_mode + 1) % WALL_MODE_COUNT;
        theme_set_bg_mode(next);
        term_print("Wallpaper mode set to ");
        term_println(theme_bg_mode_name(next));
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "reset")) {
        theme_custom_wall[0] = 0;
        theme_set_bg_mode(WALL_MODE_IMAGE);
        term_println("Wallpaper reset to active theme image.");
        return;
    }
    if (argc >= 3 && str_eq_ci(argv[1], "mode")) {
        int mode = theme_bg_mode_find(argv[2]);
        if (mode >= 0) {
            theme_set_bg_mode(mode);
            term_print("Wallpaper mode set to ");
            term_println(theme_bg_mode_name(mode));
            return;
        }
    }
    if (argc == 2) {
        int mode = theme_bg_mode_find(argv[1]);
        if (mode >= 0) {
            theme_set_bg_mode(mode);
            term_print("Wallpaper mode set to ");
            term_println(theme_bg_mode_name(mode));
            return;
        }
        int tid = theme_find(argv[1]);
        if (tid >= 0) {
            str_copy(theme_custom_wall, system_themes[tid].wallpaper_path,
                     sizeof(theme_custom_wall));
            theme_set_bg_mode(WALL_MODE_IMAGE);
            term_print("Wallpaper image set to ");
            term_println(theme_custom_wall);
            return;
        }
        if (argv[1][0] == '/') {
            AppFile af;
            if (!appfs_open(argv[1], &af)) {
                term_print("wallpaper: not found in AppFS: ");
                term_println(argv[1]);
                return;
            }
            str_copy(theme_custom_wall, argv[1], sizeof(theme_custom_wall));
            theme_set_bg_mode(WALL_MODE_IMAGE);
            term_print("Wallpaper image set to ");
            term_println(theme_custom_wall);
            return;
        }
        /* Try /share/wallpapers/<slug>.vwp for bonus AppFS wallpapers (e.g. aurora, ocean). */
        {
            char cand[96];
            cand[0] = 0;
            append_str(cand, sizeof(cand), "/share/wallpapers/");
            append_str(cand, sizeof(cand), argv[1]);
            append_str(cand, sizeof(cand), ".vwp");
            AppFile af;
            if (appfs_open(cand, &af)) {
                str_copy(theme_custom_wall, cand, sizeof(theme_custom_wall));
                theme_set_bg_mode(WALL_MODE_IMAGE);
                term_print("Wallpaper image set to ");
                term_println(theme_custom_wall);
                return;
            }
        }
    }
    if (argc >= 3 && str_eq_ci(argv[1], "set")) {
        int tid = theme_find(argv[2]);
        char cand[96];
        const char *path = NULL;
        if (tid >= 0) {
            path = system_themes[tid].wallpaper_path;
        } else if (argv[2][0] == '/') {
            path = argv[2];
        } else {
            cand[0] = 0;
            append_str(cand, sizeof(cand), "/share/wallpapers/");
            append_str(cand, sizeof(cand), argv[2]);
            append_str(cand, sizeof(cand), ".vwp");
            path = cand;
        }
        if (path && path[0] == '/') {
            AppFile af;
            if (tid < 0 && !appfs_open(path, &af)) {
                term_print("wallpaper: not found in AppFS: ");
                term_println(path);
                return;
            }
            str_copy(theme_custom_wall, path, sizeof(theme_custom_wall));
            theme_set_bg_mode(WALL_MODE_IMAGE);
            term_print("Wallpaper image set to ");
            term_println(theme_custom_wall);
            return;
        }
    }

    term_println("Usage: wallpaper [status | list | next | reset]");
    term_println("       wallpaper [mode] <image|gradient|solid|grid|folds>");
    term_println("       wallpaper <theme-slug | /share/wallpapers/file.vwp>");
}
