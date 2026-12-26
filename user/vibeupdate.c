/* VibeUpdate (vibeupdate) - VibeOS Software Center, Package Manager &
 * System Snapshot Dashboard.
 *
 * Interactive 640x360 native x86-64 ELF64 graphical application built atop
 * user/art_gfx.h and user/vibe_util.h reading live OS state from:
 *   - /proc/vpkg            (installed vpkg packages, versions, CRC-32)
 *   - /proc/apps            (base /bin AppFS executables)
 *   - /share/repo/index.txt (available & upgradable .vpkg/.vku packages)
 *   - /proc/snapshots       (3 bootloader snapshot slots & rollback menu)
 *   - /proc/sysinfo         (kernel, uptime, memory, GPU, VibeFS metrics)
 *
 * Three tabs (1..3 / Tab / click):
 *   1. Installed Packages
 *   2. Package Repository & Updates
 *   3. System Snapshots & Bootloader Rollback
 *
 * CLI modes:
 *   --help, -h     Print usage and controls
 *   --self-test    Verify parsers, render all 3 tabs offscreen, export
 *                  /home/user/vibeupdate-test.bmp, print "vibeupdate: OK"
 *   --tab <1|2|3>  Launch directly on tab 1, 2, or 3
 *
 * Freestanding C11 - zero host libc dependencies, zero implicit memcpy/memset.
 */

#include "vibe_util.h"
#include "art_gfx.h"

#define READ_BUF_CAP       65536u
#define MAX_INSTALLED      128
#define MAX_REPO           64
#define SNAP_SLOT_COUNT    3
#define LIST_VISIBLE_ROWS  13

enum TabId {
    TAB_INSTALLED = 0,
    TAB_REPO      = 1,
    TAB_SNAPSHOTS = 2,
    TAB_COUNT     = 3
};

enum InstFilter {
    IFILT_ALL  = 0,
    IFILT_VPKG = 1,
    IFILT_BASE = 2,
    IFILT_COUNT = 3
};

enum RepoFilter {
    RFILT_ALL     = 0,
    RFILT_UPDATES = 1,
    RFILT_AVAIL   = 2,
    RFILT_COUNT   = 3
};

enum RepoState {
    RSTATE_AVAIL     = 0,
    RSTATE_UPGRADE   = 1,
    RSTATE_INSTALLED = 2,
    RSTATE_KERNEL    = 3
};

enum CrcStatus {
    CRC_UNKNOWN = 0,
    CRC_OK      = 1,
    CRC_BASE    = 2,
    CRC_FAIL    = 3
};

struct InstalledPkg {
    char name[32];
    char version[20];
    char category[16];
    char path[64];
    char crc_hex[12];
    char status_text[16];
    char desc[72];
    vu_u32 size;
    vu_u32 lba;
    int is_vpkg;
    int is_overlay;
    int crc_state;
};

struct RepoPkg {
    char name[32];
    char version[20];
    char installed_ver[20];
    char category[16];
    char depends[32];
    char file_path[64];
    char crc_hex[12];
    char desc[72];
    vu_u32 size;
    int state;
};

struct SnapSlot {
    int slot_id;       /* 1..3 */
    int valid;
    int active;
    int booted;
    char label[28];
    char version[24];
    char crc_hex[12];
    char status_text[16];
    char created[24];
    vu_u32 size_bytes;
    vu_u32 sectors;
    vu_u32 lba;
    vu_u32 gen;
    int crc_state;
};

struct SnapState {
    int loaded;
    int active_slot;   /* 0 = primary, 1..3 = snapshot */
    int booted_slot;   /* 0 = primary, 1..3 = snapshot */
    int default_slot;  /* 0 = primary, 1..3 = snapshot */
    int menu_enabled;  /* 0 = off, 1 = on */
    int menu_timeout;  /* seconds */
    char kernel_ver[28];
    char kernel_crc[12];
    vu_u32 kernel_sectors;
    int valid_count;
    int vku_present;
    vu_u32 vku_size;
    char vku_path[64];
    struct SnapSlot slots[SNAP_SLOT_COUNT];
};

struct SysInfo {
    int loaded;
    char os_name[32];
    char gpu[16];
    char screen[20];
    char rtc_date[16];
    char rtc_time[16];
    vu_u32 uptime_ms;
    vu_u32 memory_mib;
    vu_u32 fs_used_nodes;
    vu_u32 fs_max_nodes;
    vu_u32 fs_files;
    vu_u32 fs_bytes;
    vu_u32 appfs_count;
};

/* Global application state */
static char *g_read_buf = (char *)0;

static struct SysInfo g_sys;
static struct InstalledPkg g_installed[MAX_INSTALLED];
static int g_installed_count = 0;
static int g_vpkg_count = 0;
static int g_base_count = 0;
static int g_vpkg_proc_loaded = 0;
static int g_crc_fail_count = 0;
static vu_u32 g_total_inst_bytes = 0;

static struct RepoPkg g_repo[MAX_REPO];
static int g_repo_count = 0;
static int g_repo_loaded = 0;
static int g_repo_updates = 0;
static int g_repo_avail = 0;

static struct SnapState g_snap;

/* UI state */
static int g_tab = TAB_INSTALLED;
static int g_inst_filter = IFILT_ALL;
static int g_repo_filter = RFILT_ALL;

static int g_inst_filtered[MAX_INSTALLED];
static int g_inst_fcount = 0;
static int g_inst_sel = 0;
static int g_inst_scroll = 0;

static int g_repo_filtered[MAX_REPO];
static int g_repo_fcount = 0;
static int g_repo_sel = 0;
static int g_repo_scroll = 0;

static int g_snap_sel = 0; /* 0..2 => Slot 1..3 */

static char g_cmd_preview[96];
static char g_toast[96];
static long g_toast_until_ms = 0;
static unsigned g_anim_tick = 0;

/* Fallback base /bin list if /proc/apps is unavailable */
static const char *const FALLBACK_BASE_BINS[] = {
    "wc", "file", "calc", "cal", "grep", "sort", "diff", "hash",
    "hex", "csv", "json", "base64", "compress", "vpak", "units",
    "bench64", "sysdiag", "search64", "fmt", "vibehub", "artsuite",
    "vibeupdate"
};

/* =========================================================================
 * Freestanding String, Formatting & Version Helpers
 * ========================================================================= */

static void scpy(char *dst, const char *src, int cap) {
    if (!dst || cap <= 0) return;
    int i = 0;
    if (src) {
        while (src[i] && i < cap - 1) {
            dst[i] = src[i];
            ++i;
        }
    }
    dst[i] = 0;
}

static void scat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int len = 0;
    while (dst[len] && len < cap - 1) ++len;
    int i = 0;
    while (src[i] && len < cap - 1) {
        dst[len++] = src[i++];
    }
    dst[len] = 0;
}

static void scat_u32(char *dst, int cap, vu_u32 v) {
    char num[16];
    int n = 0;
    do {
        num[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && n < 15);
    char rev[16];
    int k = 0;
    while (n > 0) rev[k++] = num[--n];
    rev[k] = 0;
    scat(dst, cap, rev);
}

static void fmt_hex32(char *dst, int cap, vu_u32 v) {
    static const char hex[] = "0123456789abcdef";
    char tmp[9];
    for (int i = 7; i >= 0; --i) {
        tmp[i] = hex[v & 15u];
        v >>= 4;
    }
    tmp[8] = 0;
    scpy(dst, tmp, cap);
}

static void fmt_bytes_short(char *dst, int cap, vu_u32 bytes) {
    dst[0] = 0;
    if (bytes >= 1048576u) {
        vu_u32 whole = bytes / 1048576u;
        vu_u32 tenths = ((bytes % 1048576u) * 10u) / 1048576u;
        scat_u32(dst, cap, whole);
        scat(dst, cap, ".");
        scat_u32(dst, cap, tenths);
        scat(dst, cap, "M");
    } else if (bytes >= 1024u) {
        vu_u32 whole = bytes / 1024u;
        vu_u32 tenths = ((bytes % 1024u) * 10u) / 1024u;
        scat_u32(dst, cap, whole);
        if (whole < 100u) {
            scat(dst, cap, ".");
            scat_u32(dst, cap, tenths);
        }
        scat(dst, cap, "K");
    } else {
        scat_u32(dst, cap, bytes);
        scat(dst, cap, "B");
    }
}

static void fmt_uptime_short(char *dst, int cap, vu_u32 ms) {
    vu_u32 secs = ms / 1000u;
    vu_u32 mins = secs / 60u;
    vu_u32 hrs = mins / 60u;
    dst[0] = 0;
    if (hrs > 0u) {
        scat_u32(dst, cap, hrs);
        scat(dst, cap, "h");
        scat_u32(dst, cap, mins % 60u);
        scat(dst, cap, "m");
    } else if (mins > 0u) {
        scat_u32(dst, cap, mins);
        scat(dst, cap, "m");
        scat_u32(dst, cap, secs % 60u);
        scat(dst, cap, "s");
    } else {
        scat_u32(dst, cap, secs);
        scat(dst, cap, "s");
    }
}

static int is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int is_digit(char c) {
    return c >= '0' && c <= '9';
}

static int is_hex_digit(char c) {
    return (c >= '0' && c <= '9') ||
           (c >= 'a' && c <= 'f') ||
           (c >= 'A' && c <= 'F');
}

static char *trim_inplace(char *s) {
    while (*s && is_space(*s)) ++s;
    int len = (int)vu_strlen(s);
    while (len > 0 && is_space(s[len - 1])) s[--len] = 0;
    return s;
}

static int str_starts_ci(const char *s, const char *prefix) {
    while (*prefix) {
        if (vu_tolower(*s) != vu_tolower(*prefix)) return 0;
        ++s;
        ++prefix;
    }
    return 1;
}

static int str_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle || !needle[0]) return 0;
    unsigned long nlen = vu_strlen(needle);
    for (unsigned long i = 0; hay[i]; ++i) {
        unsigned long j = 0;
        while (j < nlen && hay[i + j] &&
               vu_tolower(hay[i + j]) == vu_tolower(needle[j])) {
            ++j;
        }
        if (j == nlen) return 1;
    }
    return 0;
}

static int str_ends_ci(const char *s, const char *suffix) {
    unsigned long slen = vu_strlen(s);
    unsigned long xlen = vu_strlen(suffix);
    if (xlen > slen) return 0;
    return vu_stricmp(s + (slen - xlen), suffix) == 0;
}

static int parse_u32_strict(const char *s, vu_u32 *out) {
    if (!s || !*s) return 0;
    vu_u32 val = 0;
    int digits = 0;
    while (*s) {
        if (!is_digit(*s)) return 0;
        val = val * 10u + (vu_u32)(*s - '0');
        ++digits;
        ++s;
    }
    if (!digits) return 0;
    *out = val;
    return 1;
}

static int looks_like_hex_crc(const char *s, char *norm_out, int cap) {
    if (!s || !*s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    int len = (int)vu_strlen(s);
    if (len != 8) return 0;
    int has_alpha = 0;
    for (int i = 0; i < 8; ++i) {
        if (!is_hex_digit(s[i])) return 0;
        if ((s[i] >= 'a' && s[i] <= 'f') || (s[i] >= 'A' && s[i] <= 'F'))
            has_alpha = 1;
    }
    /* Accept pure 8-digit hex too (caller checks context), normalize lower */
    (void)has_alpha;
    if (norm_out && cap >= 9) {
        for (int i = 0; i < 8; ++i) norm_out[i] = vu_tolower(s[i]);
        norm_out[8] = 0;
    }
    return 1;
}

static int looks_like_version(const char *s) {
    if (!s || !*s) return 0;
    if (*s == 'v' || *s == 'V') ++s;
    if (!is_digit(*s)) return 0;
    int dots = 0;
    while (*s) {
        if (*s == '.') ++dots;
        else if (!is_digit(*s) && *s != '-' && *s != '_' &&
                 !(*s >= 'a' && *s <= 'z') && !(*s >= 'A' && *s <= 'Z'))
            return 0;
        ++s;
    }
    return dots >= 1;
}

static int looks_like_category(const char *s) {
    static const char *const CATS[] = {
        "util", "utils", "utility", "tool", "tools", "dev", "game", "games", "sys",
        "system", "kernel", "media", "audio", "net", "network", "sci",
        "science", "math", "art", "creative", "app", "apps", "update",
        "core", "demo", "cli", "gui", "office", "3d", "security", "crypto"
    };
    for (unsigned i = 0; i < sizeof(CATS) / sizeof(CATS[0]); ++i) {
        if (vu_stricmp(s, CATS[i]) == 0) return 1;
    }
    return 0;
}

static int classify_crc_status(const char *s) {
    if (!s || !*s) return CRC_UNKNOWN;
    if (vu_stricmp(s, "ok") == 0 || vu_stricmp(s, "pass") == 0 ||
        vu_stricmp(s, "valid") == 0 || vu_stricmp(s, "verified") == 0 ||
        vu_stricmp(s, "clean") == 0 || vu_stricmp(s, "good") == 0 ||
        vu_stricmp(s, "active") == 0 || vu_stricmp(s, "booted") == 0 ||
        vu_stricmp(s, "installed") == 0) {
        return CRC_OK;
    }
    if (vu_stricmp(s, "base") == 0 || vu_stricmp(s, "appfs") == 0 ||
        vu_stricmp(s, "builtin") == 0) {
        return CRC_BASE;
    }
    if (vu_stricmp(s, "fail") == 0 || vu_stricmp(s, "failed") == 0 ||
        vu_stricmp(s, "corrupt") == 0 || vu_stricmp(s, "bad") == 0 ||
        vu_stricmp(s, "mismatch") == 0 || vu_stricmp(s, "missing") == 0 ||
        vu_stricmp(s, "error") == 0) {
        return CRC_FAIL;
    }
    return CRC_UNKNOWN;
}

/* Semantic version comparison: returns >0 if a > b, <0 if a < b, 0 if equal. */
static int compare_versions(const char *a, const char *b) {
    if (!a) a = "";
    if (!b) b = "";
    if (*a == 'v' || *a == 'V') ++a;
    if (*b == 'v' || *b == 'V') ++b;
    while (*a || *b) {
        if (is_digit(*a) || is_digit(*b)) {
            vu_u32 na = 0, nb = 0;
            while (is_digit(*a)) { na = na * 10u + (vu_u32)(*a - '0'); ++a; }
            while (is_digit(*b)) { nb = nb * 10u + (vu_u32)(*b - '0'); ++b; }
            if (na != nb) return na > nb ? 1 : -1;
        }
        if (*a == '.') ++a;
        if (*b == '.') ++b;
        if (*a && *b && !is_digit(*a) && !is_digit(*b)) {
            char ca = vu_tolower(*a), cb = vu_tolower(*b);
            if (ca != cb) return ca > cb ? 1 : -1;
            ++a;
            ++b;
        } else if ((*a && !is_digit(*a) && *a != '.') ||
                   (*b && !is_digit(*b) && *b != '.')) {
            char ca = vu_tolower(*a), cb = vu_tolower(*b);
            if (ca != cb) return ca > cb ? 1 : -1;
            if (*a) ++a;
            if (*b) ++b;
        }
    }
    return 0;
}

static void upper_copy(char *dst, const char *src, int cap) {
    if (!dst || cap <= 0) return;
    int i = 0;
    while (src && src[i] && i < cap - 1) {
        dst[i] = vu_toupper(src[i]);
        ++i;
    }
    dst[i] = 0;
}

static unsigned category_color(const char *cat) {
    if (!cat || !cat[0]) return AG_ACCENT;
    if (str_starts_ci(cat, "kern") || str_starts_ci(cat, "sys") ||
        str_starts_ci(cat, "upd")) return 0xa855f7u;
    if (str_starts_ci(cat, "dev") || str_starts_ci(cat, "cli") ||
        str_starts_ci(cat, "tool")) return 0x38bdf8u;
    if (str_starts_ci(cat, "game")) return 0xfb923cu;
    if (str_starts_ci(cat, "art") || str_starts_ci(cat, "creat") ||
        str_starts_ci(cat, "media") || str_starts_ci(cat, "aud")) return 0xf472b6u;
    if (str_starts_ci(cat, "sci") || str_starts_ci(cat, "math")) return 0x34d399u;
    if (str_starts_ci(cat, "sec") || str_starts_ci(cat, "cryp")) return 0xf59e0bu;
    if (str_starts_ci(cat, "net")) return 0x22d3eeu;
    return 0x60a5fau;
}

static const char *guess_base_category(const char *name) {
    if (str_contains_ci(name, "craft") || str_starts_ci(name, "art") ||
        str_starts_ci(name, "photo") || str_starts_ci(name, "vector") ||
        str_starts_ci(name, "ani") || str_starts_ci(name, "film"))
        return "CREATIVE";
    if (str_contains_ci(name, "chess") || str_contains_ci(name, "mines") ||
        str_contains_ci(name, "sudoku") || str_contains_ci(name, "racer") ||
        str_contains_ci(name, "cards") || str_contains_ci(name, "maze") ||
        str_contains_ci(name, "city") || str_starts_ci(name, "chip8"))
        return "GAME";
    if (str_contains_ci(name, "audio") || str_contains_ci(name, "sound") ||
        str_contains_ci(name, "piano") || str_contains_ci(name, "sfx") ||
        str_contains_ci(name, "track") || str_contains_ci(name, "mixer"))
        return "AUDIO";
    if (str_contains_ci(name, "math") || str_contains_ci(name, "plot") ||
        str_contains_ci(name, "chem") || str_contains_ci(name, "phys") ||
        str_contains_ci(name, "planet") || str_contains_ci(name, "circuit") ||
        str_contains_ci(name, "fractal") || str_starts_ci(name, "calc"))
        return "SCI";
    if (str_starts_ci(name, "sys") || str_starts_ci(name, "vibeupdate") ||
        str_starts_ci(name, "vibehub") || str_starts_ci(name, "probe") ||
        str_starts_ci(name, "bench"))
        return "SYS";
    return "UTIL";
}

/* =========================================================================
 * Reusable Non-Leaking File Reader & Real CRC-32 Helper
 * ========================================================================= */

static int ensure_read_buf(void) {
    if (!g_read_buf) {
        g_read_buf = (char *)vibe_alloc(READ_BUF_CAP);
        if (!g_read_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

/* Reads up to cap - 1 bytes into dst and NUL-terminates. Returns bytes read or <0. */
static long read_text_file(const char *path, char *dst, unsigned cap) {
    if (!path || !dst || cap < 2u) return -VIBE_EINVAL;
    long sz = vibe_file_size(path);
    if (sz < 0) {
        dst[0] = 0;
        return sz;
    }
    unsigned want_total = (unsigned)sz;
    if (want_total > cap - 1u) want_total = cap - 1u;
    unsigned off = 0;
    while (off < want_total) {
        unsigned chunk = want_total - off;
        if (chunk > VIBE_IO_MAX) chunk = VIBE_IO_MAX;
        long got = vibe_pread_file(path, dst + off, chunk, off);
        if (got <= 0) break;
        off += (unsigned)got;
    }
    dst[off] = 0;
    return (long)off;
}

/* Compute real CRC-32 for a file using ag_io_scratch if available (zero leak). */
static int compute_file_crc32(const char *path, vu_u32 *crc_out, vu_u32 *size_out) {
    if (!path || !ag_io_scratch) return 0;
    long sz = vibe_file_size(path);
    if (sz <= 0 || sz > 4 * 1024 * 1024) return 0;
    vu_u32 crc = 0u;
    unsigned off = 0u;
    unsigned total = (unsigned)sz;
    while (off < total) {
        unsigned chunk = total - off;
        if (chunk > 32768u) chunk = 32768u;
        long got = vibe_pread_file(path, ag_io_scratch, chunk, off);
        if (got <= 0) return 0;
        crc = vu_crc32_update(crc, ag_io_scratch, (unsigned long)got);
        off += (unsigned)got;
    }
    if (crc_out) *crc_out = crc;
    if (size_out) *size_out = total;
    return 1;
}

/* =========================================================================
 * Line Splitting & Key=Value Helpers
 * ========================================================================= */

static int split_pipe_fields(char *line, char *fields[], int max_fields) {
    int n = 0;
    char *p = line;
    while (p && n < max_fields) {
        char *bar = p;
        while (*bar && *bar != '|') ++bar;
        if (*bar == '|') {
            *bar = 0;
            fields[n++] = trim_inplace(p);
            p = bar + 1;
        } else {
            fields[n++] = trim_inplace(p);
            break;
        }
    }
    return n;
}

static int split_ws_tokens(char *line, char *toks[], int max_toks) {
    int n = 0;
    char *p = line;
    while (*p && n < max_toks) {
        while (*p && is_space(*p)) ++p;
        if (!*p) break;
        if (*p == '"') {
            ++p;
            toks[n++] = p;
            while (*p && *p != '"') ++p;
            if (*p == '"') *p++ = 0;
        } else {
            toks[n++] = p;
            while (*p && !is_space(*p)) ++p;
            if (*p) *p++ = 0;
        }
    }
    return n;
}

static int count_char(const char *s, char c) {
    int n = 0;
    while (s && *s) {
        if (*s == c) ++n;
        ++s;
    }
    return n;
}

/* Extract key=value pair from token; returns 1 if '=' found. */
static int split_kv(char *tok, char **key_out, char **val_out) {
    char *eq = tok;
    while (*eq && *eq != '=') ++eq;
    if (*eq != '=') return 0;
    *eq = 0;
    *key_out = trim_inplace(tok);
    char *v = trim_inplace(eq + 1);
    int vl = (int)vu_strlen(v);
    if (vl >= 2 && v[0] == '"' && v[vl - 1] == '"') {
        v[vl - 1] = 0;
        ++v;
    }
    *val_out = v;
    return 1;
}

/* =========================================================================
 * Parser 1: /proc/sysinfo
 * ========================================================================= */

static void parse_sysinfo_text(char *text, struct SysInfo *out) {
    vu_memset(out, 0, sizeof(*out));
    scpy(out->os_name, "VibeOS 0.3", (int)sizeof(out->os_name));
    scpy(out->gpu, "vga", (int)sizeof(out->gpu));
    scpy(out->screen, "1280x800", (int)sizeof(out->screen));
    scpy(out->rtc_date, "2026-12-25", (int)sizeof(out->rtc_date));
    scpy(out->rtc_time, "00:00:00", (int)sizeof(out->rtc_time));

    char *p = text;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n') ++p;
        if (*p == '\n') *p++ = 0;
        line = trim_inplace(line);
        if (!line[0] || line[0] == '#') continue;

        char *k = (char *)0, *v = (char *)0;
        if (!split_kv(line, &k, &v)) continue;
        vu_u32 num = 0;

        if (vu_stricmp(k, "os") == 0 || vu_stricmp(k, "os_name") == 0) {
            scpy(out->os_name, v, (int)sizeof(out->os_name));
        } else if (vu_stricmp(k, "gpu") == 0) {
            scpy(out->gpu, v, (int)sizeof(out->gpu));
        } else if (vu_stricmp(k, "screen") == 0) {
            scpy(out->screen, v, (int)sizeof(out->screen));
        } else if (vu_stricmp(k, "rtc_date") == 0) {
            scpy(out->rtc_date, v, (int)sizeof(out->rtc_date));
        } else if (vu_stricmp(k, "rtc_time") == 0) {
            scpy(out->rtc_time, v, (int)sizeof(out->rtc_time));
        } else if (vu_stricmp(k, "uptime_ms") == 0 && parse_u32_strict(v, &num)) {
            out->uptime_ms = num;
        } else if (vu_stricmp(k, "memory_mib") == 0 && parse_u32_strict(v, &num)) {
            out->memory_mib = num;
        } else if (vu_stricmp(k, "fs_used_nodes") == 0 && parse_u32_strict(v, &num)) {
            out->fs_used_nodes = num;
        } else if (vu_stricmp(k, "fs_max_nodes") == 0 && parse_u32_strict(v, &num)) {
            out->fs_max_nodes = num;
        } else if (vu_stricmp(k, "fs_files") == 0 && parse_u32_strict(v, &num)) {
            out->fs_files = num;
        } else if (vu_stricmp(k, "fs_bytes") == 0 && parse_u32_strict(v, &num)) {
            out->fs_bytes = num;
        } else if (vu_stricmp(k, "appfs_count") == 0 && parse_u32_strict(v, &num)) {
            out->appfs_count = num;
        }
    }
    out->loaded = 1;
}

/* =========================================================================
 * Parser 2: /proc/vpkg + /proc/apps (Installed Packages)
 * ========================================================================= */

static int parse_vpkg_line(char *line, struct InstalledPkg *pkg) {
    vu_memset(pkg, 0, sizeof(*pkg));
    pkg->is_vpkg = 1;
    pkg->crc_state = CRC_OK;
    scpy(pkg->version, "1.0", (int)sizeof(pkg->version));
    scpy(pkg->category, "PKG", (int)sizeof(pkg->category));
    scpy(pkg->status_text, "OK", (int)sizeof(pkg->status_text));

    char *s = trim_inplace(line);
    if (!s[0] || s[0] == '#' || s[0] == '-' || s[0] == '=') return 0;
    if (str_starts_ci(s, "NAME ") || str_starts_ci(s, "NAME\t") ||
        str_starts_ci(s, "NAME|") || str_starts_ci(s, "PACKAGE ")) return 0;

    int pipes = count_char(s, '|');
    int eqs = count_char(s, '=');

    /* Skip single summary key=value lines like count=3 or installed=2 */
    if (pipes == 0 && eqs == 1 && count_char(s, ' ') == 0 && count_char(s, '\t') == 0) {
        return 0;
    }

    if (pipes >= 2) {
        char *f[10];
        int nf = split_pipe_fields(s, f, 10);
        int idx = 0;
        if (nf > 2 && (vu_stricmp(f[0], "pkg") == 0 || vu_stricmp(f[0], "vpkg") == 0))
            idx = 1;
        if (idx >= nf || !f[idx][0]) return 0;
        scpy(pkg->name, f[idx++], (int)sizeof(pkg->name));
        if (idx < nf && f[idx][0]) {
            if (looks_like_version(f[idx]) || is_digit(f[idx][0]))
                scpy(pkg->version, f[idx++], (int)sizeof(pkg->version));
        }
        for (int i = idx; i < nf; ++i) {
            if (!f[i][0]) continue;
            vu_u32 num = 0;
            char hex[12];
            int st = classify_crc_status(f[i]);
            if (f[i][0] == '/') {
                scpy(pkg->path, f[i], (int)sizeof(pkg->path));
            } else if (st != CRC_UNKNOWN) {
                pkg->crc_state = st;
                upper_copy(pkg->status_text, f[i], (int)sizeof(pkg->status_text));
            } else if (looks_like_hex_crc(f[i], hex, (int)sizeof(hex)) &&
                       (!parse_u32_strict(f[i], &num) || pkg->size > 0u)) {
                scpy(pkg->crc_hex, hex, (int)sizeof(pkg->crc_hex));
            } else if (parse_u32_strict(f[i], &num) && pkg->size == 0u) {
                pkg->size = num;
            } else if (looks_like_category(f[i]) && vu_strcmp(pkg->category, "PKG") == 0) {
                upper_copy(pkg->category, f[i], (int)sizeof(pkg->category));
            } else if (!pkg->desc[0]) {
                scpy(pkg->desc, f[i], (int)sizeof(pkg->desc));
            }
        }
        return pkg->name[0] != 0;
    }

    if (eqs >= 2) {
        char *toks[16];
        int nt = split_ws_tokens(s, toks, 16);
        int desc_mode = 0;
        for (int i = 0; i < nt; ++i) {
            if (desc_mode) {
                if (pkg->desc[0]) scat(pkg->desc, (int)sizeof(pkg->desc), " ");
                scat(pkg->desc, (int)sizeof(pkg->desc), toks[i]);
                continue;
            }
            char *k = (char *)0, *v = (char *)0;
            if (!split_kv(toks[i], &k, &v)) {
                if (!pkg->name[0] && vu_stricmp(toks[i], "pkg") != 0 &&
                    vu_stricmp(toks[i], "vpkg") != 0) {
                    scpy(pkg->name, toks[i], (int)sizeof(pkg->name));
                }
                continue;
            }
            vu_u32 num = 0;
            char hex[12];
            if (vu_stricmp(k, "name") == 0 || vu_stricmp(k, "pkg") == 0) {
                scpy(pkg->name, v, (int)sizeof(pkg->name));
            } else if (vu_stricmp(k, "ver") == 0 || vu_stricmp(k, "version") == 0) {
                scpy(pkg->version, v, (int)sizeof(pkg->version));
            } else if ((vu_stricmp(k, "size") == 0 || vu_stricmp(k, "bytes") == 0) &&
                       parse_u32_strict(v, &num)) {
                pkg->size = num;
            } else if (vu_stricmp(k, "crc") == 0 || vu_stricmp(k, "crc32") == 0) {
                if (looks_like_hex_crc(v, hex, (int)sizeof(hex)))
                    scpy(pkg->crc_hex, hex, (int)sizeof(pkg->crc_hex));
                else
                    scpy(pkg->crc_hex, v, (int)sizeof(pkg->crc_hex));
            } else if (vu_stricmp(k, "status") == 0 || vu_stricmp(k, "verify") == 0 ||
                       vu_stricmp(k, "state") == 0) {
                int st = classify_crc_status(v);
                if (st != CRC_UNKNOWN) pkg->crc_state = st;
                upper_copy(pkg->status_text, v, (int)sizeof(pkg->status_text));
            } else if (vu_stricmp(k, "path") == 0 || vu_stricmp(k, "bin") == 0 ||
                       vu_stricmp(k, "file") == 0) {
                scpy(pkg->path, v, (int)sizeof(pkg->path));
            } else if (vu_stricmp(k, "cat") == 0 || vu_stricmp(k, "category") == 0) {
                upper_copy(pkg->category, v, (int)sizeof(pkg->category));
            } else if (vu_stricmp(k, "lba") == 0 && parse_u32_strict(v, &num)) {
                pkg->lba = num;
            } else if (vu_stricmp(k, "source") == 0) {
                if (vu_stricmp(v, "overlay") == 0) pkg->is_overlay = 1;
            } else if (vu_stricmp(k, "desc") == 0 || vu_stricmp(k, "summary") == 0) {
                scpy(pkg->desc, v, (int)sizeof(pkg->desc));
                desc_mode = 1;
            }
        }
        return pkg->name[0] != 0;
    }

    /* Whitespace-separated columns */
    char *toks[16];
    int nt = split_ws_tokens(s, toks, 16);
    if (nt < 2) return 0;
    int idx = 0;
    if (vu_stricmp(toks[0], "pkg") == 0 || vu_stricmp(toks[0], "vpkg") == 0 ||
        vu_stricmp(toks[0], "installed") == 0)
        idx = 1;
    if (idx >= nt) return 0;
    scpy(pkg->name, toks[idx++], (int)sizeof(pkg->name));
    if (idx < nt && (looks_like_version(toks[idx]) || is_digit(toks[idx][0]))) {
        scpy(pkg->version, toks[idx++], (int)sizeof(pkg->version));
    }
    for (int i = idx; i < nt; ++i) {
        vu_u32 num = 0;
        char hex[12];
        int st = classify_crc_status(toks[i]);
        if (toks[i][0] == '/') {
            scpy(pkg->path, toks[i], (int)sizeof(pkg->path));
        } else if (st != CRC_UNKNOWN) {
            pkg->crc_state = st;
            upper_copy(pkg->status_text, toks[i], (int)sizeof(pkg->status_text));
        } else if (looks_like_hex_crc(toks[i], hex, (int)sizeof(hex)) &&
                   (!parse_u32_strict(toks[i], &num) || pkg->size > 0u)) {
            scpy(pkg->crc_hex, hex, (int)sizeof(pkg->crc_hex));
        } else if (parse_u32_strict(toks[i], &num) && pkg->size == 0u) {
            pkg->size = num;
        } else if (looks_like_category(toks[i]) && vu_strcmp(pkg->category, "PKG") == 0) {
            upper_copy(pkg->category, toks[i], (int)sizeof(pkg->category));
        } else {
            if (pkg->desc[0]) scat(pkg->desc, (int)sizeof(pkg->desc), " ");
            scat(pkg->desc, (int)sizeof(pkg->desc), toks[i]);
        }
    }
    return pkg->name[0] != 0;
}

static int find_installed_by_name(const char *name) {
    for (int i = 0; i < g_installed_count; ++i) {
        if (vu_stricmp(g_installed[i].name, name) == 0) return i;
    }
    return -1;
}

static void add_base_bin_entry(const char *name, const char *path, vu_u32 size) {
    if (!name || !name[0] || g_installed_count >= MAX_INSTALLED) return;
    if (find_installed_by_name(name) >= 0) return;

    struct InstalledPkg *p = &g_installed[g_installed_count++];
    vu_memset(p, 0, sizeof(*p));
    scpy(p->name, name, (int)sizeof(p->name));
    scpy(p->version, "0.3", (int)sizeof(p->version));
    scpy(p->category, guess_base_category(name), (int)sizeof(p->category));
    scpy(p->path, path, (int)sizeof(p->path));
    scpy(p->status_text, "BASE", (int)sizeof(p->status_text));
    scpy(p->desc, "Base AppFS native ELF64 executable", (int)sizeof(p->desc));
    p->size = size;
    p->is_vpkg = 0;
    p->crc_state = CRC_BASE;
    g_base_count++;
    g_total_inst_bytes += size;
}

static void sort_installed_packages(void) {
    /* Insertion sort: vpkg packages first (alpha), then base /bin (alpha). */
    for (int i = 1; i < g_installed_count; ++i) {
        struct InstalledPkg cur;
        vu_memcpy(&cur, &g_installed[i], sizeof(cur));
        int j = i - 1;
        while (j >= 0) {
            int swap = 0;
            if (cur.is_vpkg != g_installed[j].is_vpkg) {
                swap = cur.is_vpkg > g_installed[j].is_vpkg;
            } else {
                swap = vu_stricmp(cur.name, g_installed[j].name) < 0;
            }
            if (!swap) break;
            vu_memcpy(&g_installed[j + 1], &g_installed[j], sizeof(cur));
            --j;
        }
        vu_memcpy(&g_installed[j + 1], &cur, sizeof(cur));
    }
}

static void load_installed_packages(void) {
    g_installed_count = 0;
    g_vpkg_count = 0;
    g_base_count = 0;
    g_vpkg_proc_loaded = 0;
    g_crc_fail_count = 0;
    g_total_inst_bytes = 0;

    /* 1. Read live /proc/vpkg */
    if (read_text_file("/proc/vpkg", g_read_buf, READ_BUF_CAP) >= 0) {
        g_vpkg_proc_loaded = 1;
        char *p = g_read_buf;
        while (*p && g_installed_count < MAX_INSTALLED) {
            char *line = p;
            while (*p && *p != '\n') ++p;
            if (*p == '\n') *p++ = 0;
            struct InstalledPkg tmp;
            if (parse_vpkg_line(line, &tmp)) {
                /* Resolve default path & missing size/CRC from filesystem */
                if (!tmp.path[0]) {
                    if (tmp.is_overlay) {
                        scpy(tmp.path, "/bin/", (int)sizeof(tmp.path));
                        scat(tmp.path, (int)sizeof(tmp.path), tmp.name);
                        scat(tmp.path, (int)sizeof(tmp.path), " [overlay]");
                    } else if (tmp.lba > 0u) {
                        scpy(tmp.path, "/bin/", (int)sizeof(tmp.path));
                        scat(tmp.path, (int)sizeof(tmp.path), tmp.name);
                        scat(tmp.path, (int)sizeof(tmp.path), " (vpkg)");
                    } else {
                        char try_p[64];
                        scpy(try_p, "/usr/bin/", (int)sizeof(try_p));
                        scat(try_p, (int)sizeof(try_p), tmp.name);
                        if (vibe_file_size(try_p) >= 0) {
                            scpy(tmp.path, try_p, (int)sizeof(tmp.path));
                        } else {
                            scpy(try_p, "/bin/", (int)sizeof(try_p));
                            scat(try_p, (int)sizeof(try_p), tmp.name);
                            scpy(tmp.path, try_p, (int)sizeof(tmp.path));
                        }
                    }
                }
                if (tmp.size == 0u && tmp.path[0] == '/') {
                    long sz = vibe_file_size(tmp.path);
                    if (sz > 0) tmp.size = (vu_u32)sz;
                }
                if (!tmp.crc_hex[0] && tmp.path[0] == '/' && tmp.lba == 0u) {
                    vu_u32 crc = 0, fsz = 0;
                    if (compute_file_crc32(tmp.path, &crc, &fsz)) {
                        fmt_hex32(tmp.crc_hex, (int)sizeof(tmp.crc_hex), crc);
                        if (tmp.size == 0u) tmp.size = fsz;
                    }
                }
                if (!tmp.desc[0]) {
                    if (tmp.lba > 0u) {
                        scpy(tmp.desc, tmp.is_overlay ? "VPKG overlay @ LBA " : "VPKG store @ LBA ",
                             (int)sizeof(tmp.desc));
                        scat_u32(tmp.desc, (int)sizeof(tmp.desc), tmp.lba);
                    } else {
                        scpy(tmp.desc, "Installed vpkg package", (int)sizeof(tmp.desc));
                    }
                }
                if (tmp.crc_state == CRC_FAIL) g_crc_fail_count++;
                vu_memcpy(&g_installed[g_installed_count++], &tmp, sizeof(tmp));
                g_vpkg_count++;
                g_total_inst_bytes += tmp.size;
            }
        }
    }

    /* 2. Read live /proc/apps for base /bin packages */
    int apps_loaded = 0;
    if (read_text_file("/proc/apps", g_read_buf, READ_BUF_CAP) > 0) {
        apps_loaded = 1;
        char *p = g_read_buf;
        while (*p && g_installed_count < MAX_INSTALLED) {
            char *line = p;
            while (*p && *p != '\n') ++p;
            if (*p == '\n') *p++ = 0;
            line = trim_inplace(line);
            if (!line[0]) continue;
            char *toks[4];
            int nt = split_ws_tokens(line, toks, 4);
            if (nt < 2) continue;
            vu_u32 sz = 0;
            if (!parse_u32_strict(toks[0], &sz)) continue;
            const char *path = toks[1];
            if (!str_starts_ci(path, "/bin/")) continue;
            const char *base = path + 5;
            if (!base[0] || count_char(base, '/') > 0) continue;
            add_base_bin_entry(base, path, sz);
        }
    }

    /* Fallback if /proc/apps wasn't present */
    if (!apps_loaded) {
        for (unsigned i = 0; i < sizeof(FALLBACK_BASE_BINS) / sizeof(FALLBACK_BASE_BINS[0]); ++i) {
            char path[64];
            scpy(path, "/bin/", (int)sizeof(path));
            scat(path, (int)sizeof(path), FALLBACK_BASE_BINS[i]);
            long sz = vibe_file_size(path);
            if (sz > 0) {
                add_base_bin_entry(FALLBACK_BASE_BINS[i], path, (vu_u32)sz);
            }
        }
    }

    sort_installed_packages();
}

/* =========================================================================
 * Parser 3: /share/repo/index.txt (Package Repository & Updates)
 * ========================================================================= */

static int parse_repo_line(char *line, struct RepoPkg *rp) {
    vu_memset(rp, 0, sizeof(*rp));
    scpy(rp->version, "1.0.0", (int)sizeof(rp->version));
    scpy(rp->category, "UTIL", (int)sizeof(rp->category));
    rp->state = RSTATE_AVAIL;

    char *s = trim_inplace(line);
    if (!s[0] || s[0] == '#' || s[0] == '-' || s[0] == '=') return 0;
    if (str_starts_ci(s, "NAME ") || str_starts_ci(s, "NAME\t") ||
        str_starts_ci(s, "NAME|") || str_starts_ci(s, "REPO ") ||
        str_starts_ci(s, "INDEX ")) return 0;

    int pipes = count_char(s, '|');
    int eqs = count_char(s, '=');

    if (pipes == 0 && eqs == 1 && count_char(s, ' ') == 0 && count_char(s, '\t') == 0) {
        return 0;
    }

    if (pipes >= 2) {
        char *f[10];
        int nf = split_pipe_fields(s, f, 10);

        /* Canonical VibeOS VPKG0001 index.txt format:
         * name|version|category|payload_bytes|depends|file|summary */
        vu_u32 canon_sz = 0;
        if (nf == 7 && f[0][0] && f[1][0] && parse_u32_strict(f[3], &canon_sz) &&
            (str_ends_ci(f[5], ".vpkg") || str_ends_ci(f[5], ".vku") || f[5][0] == '/')) {
            scpy(rp->name, f[0], (int)sizeof(rp->name));
            scpy(rp->version, f[1], (int)sizeof(rp->version));
            if (f[2][0]) upper_copy(rp->category, f[2], (int)sizeof(rp->category));
            rp->size = canon_sz;
            if (f[4][0]) scpy(rp->depends, f[4], (int)sizeof(rp->depends));
            if (f[5][0] == '/') {
                scpy(rp->file_path, f[5], (int)sizeof(rp->file_path));
            } else {
                scpy(rp->file_path, "/share/repo/", (int)sizeof(rp->file_path));
                scat(rp->file_path, (int)sizeof(rp->file_path), f[5]);
            }
            if (f[6][0]) scpy(rp->desc, f[6], (int)sizeof(rp->desc));
            return 1;
        }

        int idx = 0;
        if (nf > 2 && (vu_stricmp(f[0], "pkg") == 0 || vu_stricmp(f[0], "vpkg") == 0))
            idx = 1;
        if (idx >= nf || !f[idx][0]) return 0;
        scpy(rp->name, f[idx++], (int)sizeof(rp->name));
        if (idx < nf && f[idx][0] && (looks_like_version(f[idx]) || is_digit(f[idx][0]))) {
            scpy(rp->version, f[idx++], (int)sizeof(rp->version));
        }
        for (int i = idx; i < nf; ++i) {
            if (!f[i][0]) continue;
            vu_u32 num = 0;
            char hex[12];
            if (f[i][0] == '/' || str_ends_ci(f[i], ".vpkg") || str_ends_ci(f[i], ".vku")) {
                if (f[i][0] == '/') {
                    scpy(rp->file_path, f[i], (int)sizeof(rp->file_path));
                } else {
                    scpy(rp->file_path, "/share/repo/", (int)sizeof(rp->file_path));
                    scat(rp->file_path, (int)sizeof(rp->file_path), f[i]);
                }
            } else if (looks_like_hex_crc(f[i], hex, (int)sizeof(hex)) &&
                       (!parse_u32_strict(f[i], &num) || rp->size > 0u)) {
                scpy(rp->crc_hex, hex, (int)sizeof(rp->crc_hex));
            } else if (parse_u32_strict(f[i], &num) && rp->size == 0u) {
                rp->size = num;
            } else if (looks_like_category(f[i]) && vu_strcmp(rp->category, "UTIL") == 0) {
                upper_copy(rp->category, f[i], (int)sizeof(rp->category));
            } else if (!rp->desc[0]) {
                scpy(rp->desc, f[i], (int)sizeof(rp->desc));
            }
        }
        return rp->name[0] != 0;
    }

    if (eqs >= 2) {
        char *toks[16];
        int nt = split_ws_tokens(s, toks, 16);
        int desc_mode = 0;
        for (int i = 0; i < nt; ++i) {
            if (desc_mode) {
                if (rp->desc[0]) scat(rp->desc, (int)sizeof(rp->desc), " ");
                scat(rp->desc, (int)sizeof(rp->desc), toks[i]);
                continue;
            }
            char *k = (char *)0, *v = (char *)0;
            if (!split_kv(toks[i], &k, &v)) {
                if (!rp->name[0]) scpy(rp->name, toks[i], (int)sizeof(rp->name));
                continue;
            }
            vu_u32 num = 0;
            char hex[12];
            if (vu_stricmp(k, "name") == 0 || vu_stricmp(k, "pkg") == 0) {
                scpy(rp->name, v, (int)sizeof(rp->name));
            } else if (vu_stricmp(k, "ver") == 0 || vu_stricmp(k, "version") == 0) {
                scpy(rp->version, v, (int)sizeof(rp->version));
            } else if (vu_stricmp(k, "cat") == 0 || vu_stricmp(k, "category") == 0) {
                upper_copy(rp->category, v, (int)sizeof(rp->category));
            } else if ((vu_stricmp(k, "size") == 0 || vu_stricmp(k, "bytes") == 0) &&
                       parse_u32_strict(v, &num)) {
                rp->size = num;
            } else if (vu_stricmp(k, "crc") == 0 || vu_stricmp(k, "crc32") == 0) {
                if (looks_like_hex_crc(v, hex, (int)sizeof(hex)))
                    scpy(rp->crc_hex, hex, (int)sizeof(rp->crc_hex));
                else
                    scpy(rp->crc_hex, v, (int)sizeof(rp->crc_hex));
            } else if (vu_stricmp(k, "file") == 0 || vu_stricmp(k, "path") == 0 ||
                       vu_stricmp(k, "archive") == 0) {
                if (v[0] == '/') {
                    scpy(rp->file_path, v, (int)sizeof(rp->file_path));
                } else {
                    scpy(rp->file_path, "/share/repo/", (int)sizeof(rp->file_path));
                    scat(rp->file_path, (int)sizeof(rp->file_path), v);
                }
            } else if (vu_stricmp(k, "desc") == 0 || vu_stricmp(k, "summary") == 0) {
                scpy(rp->desc, v, (int)sizeof(rp->desc));
                desc_mode = 1;
            }
        }
        return rp->name[0] != 0;
    }

    char *toks[16];
    int nt = split_ws_tokens(s, toks, 16);
    if (nt < 2) return 0;
    int idx = 0;
    if (vu_stricmp(toks[0], "pkg") == 0 || vu_stricmp(toks[0], "vpkg") == 0) idx = 1;
    if (idx >= nt) return 0;
    scpy(rp->name, toks[idx++], (int)sizeof(rp->name));
    if (idx < nt && (looks_like_version(toks[idx]) || is_digit(toks[idx][0]))) {
        scpy(rp->version, toks[idx++], (int)sizeof(rp->version));
    }
    for (int i = idx; i < nt; ++i) {
        vu_u32 num = 0;
        char hex[12];
        if (toks[i][0] == '/' || str_ends_ci(toks[i], ".vpkg") || str_ends_ci(toks[i], ".vku")) {
            if (toks[i][0] == '/') {
                scpy(rp->file_path, toks[i], (int)sizeof(rp->file_path));
            } else {
                scpy(rp->file_path, "/share/repo/", (int)sizeof(rp->file_path));
                scat(rp->file_path, (int)sizeof(rp->file_path), toks[i]);
            }
        } else if (looks_like_hex_crc(toks[i], hex, (int)sizeof(hex)) &&
                   (!parse_u32_strict(toks[i], &num) || rp->size > 0u)) {
            scpy(rp->crc_hex, hex, (int)sizeof(rp->crc_hex));
        } else if (parse_u32_strict(toks[i], &num) && rp->size == 0u) {
            rp->size = num;
        } else if (looks_like_category(toks[i]) && vu_strcmp(rp->category, "UTIL") == 0) {
            upper_copy(rp->category, toks[i], (int)sizeof(rp->category));
        } else {
            if (rp->desc[0]) scat(rp->desc, (int)sizeof(rp->desc), " ");
            scat(rp->desc, (int)sizeof(rp->desc), toks[i]);
        }
    }
    return rp->name[0] != 0;
}

static void load_repo_index(void) {
    g_repo_count = 0;
    g_repo_loaded = 0;
    g_repo_updates = 0;
    g_repo_avail = 0;

    if (read_text_file("/share/repo/index.txt", g_read_buf, READ_BUF_CAP) >= 0) {
        g_repo_loaded = 1;
        char *p = g_read_buf;
        while (*p && g_repo_count < MAX_REPO) {
            char *line = p;
            while (*p && *p != '\n') ++p;
            if (*p == '\n') *p++ = 0;

            struct RepoPkg tmp;
            if (!parse_repo_line(line, &tmp)) continue;

            if (!tmp.file_path[0]) {
                scpy(tmp.file_path, "/share/repo/", (int)sizeof(tmp.file_path));
                scat(tmp.file_path, (int)sizeof(tmp.file_path), tmp.name);
                scat(tmp.file_path, (int)sizeof(tmp.file_path), ".vpkg");
            }
            if (tmp.size == 0u) {
                long fsz = vibe_file_size(tmp.file_path);
                if (fsz > 0) tmp.size = (vu_u32)fsz;
            }
            if (!tmp.desc[0]) {
                scpy(tmp.desc, "VibeOS installable repository package", (int)sizeof(tmp.desc));
            }

            /* Classify against installed vpkg database or kernel update */
            if (str_ends_ci(tmp.file_path, ".vku") ||
                vu_stricmp(tmp.category, "KERNEL") == 0) {
                tmp.state = RSTATE_KERNEL;
                scpy(tmp.category, "KERNEL", (int)sizeof(tmp.category));
            } else {
                int idx = find_installed_by_name(tmp.name);
                if (idx >= 0 && g_installed[idx].is_vpkg) {
                    scpy(tmp.installed_ver, g_installed[idx].version,
                         (int)sizeof(tmp.installed_ver));
                    if (compare_versions(tmp.version, g_installed[idx].version) > 0) {
                        tmp.state = RSTATE_UPGRADE;
                        g_repo_updates++;
                    } else {
                        tmp.state = RSTATE_INSTALLED;
                    }
                } else {
                    tmp.state = RSTATE_AVAIL;
                    g_repo_avail++;
                }
            }

            /* Deduplicate by name: keep highest version if repo lists v1 & v2 */
            int existing = -1;
            for (int i = 0; i < g_repo_count; ++i) {
                if (vu_stricmp(g_repo[i].name, tmp.name) == 0) {
                    existing = i;
                    break;
                }
            }
            if (existing >= 0) {
                if (compare_versions(tmp.version, g_repo[existing].version) > 0) {
                    if (g_repo[existing].state == RSTATE_UPGRADE && g_repo_updates > 0)
                        g_repo_updates--;
                    if (g_repo[existing].state == RSTATE_AVAIL && g_repo_avail > 0)
                        g_repo_avail--;
                    vu_memcpy(&g_repo[existing], &tmp, sizeof(tmp));
                } else {
                    if (tmp.state == RSTATE_UPGRADE && g_repo_updates > 0) g_repo_updates--;
                    if (tmp.state == RSTATE_AVAIL && g_repo_avail > 0) g_repo_avail--;
                }
            } else {
                vu_memcpy(&g_repo[g_repo_count++], &tmp, sizeof(tmp));
            }
        }
    }

    /* Probe kernel update bundle directly if present on disk */
    long vku_sz = vibe_file_size("/share/repo/kernel-update.vku");
    if (vku_sz > 0) {
        g_snap.vku_present = 1;
        g_snap.vku_size = (vu_u32)vku_sz;
        scpy(g_snap.vku_path, "/share/repo/kernel-update.vku", (int)sizeof(g_snap.vku_path));
    }
}

/* =========================================================================
 * Parser 4: /proc/snapshots (3 Bootloader Snapshot Slots & Rollback Menu)
 * ========================================================================= */

static void init_snap_defaults(struct SnapState *st) {
    vu_memset(st, 0, sizeof(*st));
    st->menu_timeout = 5;
    scpy(st->kernel_ver, g_sys.os_name[0] ? g_sys.os_name : "VibeOS 0.3",
         (int)sizeof(st->kernel_ver));
    for (int i = 0; i < SNAP_SLOT_COUNT; ++i) {
        st->slots[i].slot_id = i + 1;
        scpy(st->slots[i].label, "(empty)", (int)sizeof(st->slots[i].label));
        scpy(st->slots[i].version, "--", (int)sizeof(st->slots[i].version));
        scpy(st->slots[i].crc_hex, "--------", (int)sizeof(st->slots[i].crc_hex));
        scpy(st->slots[i].status_text, "EMPTY", (int)sizeof(st->slots[i].status_text));
        st->slots[i].crc_state = CRC_UNKNOWN;
    }
}

static int parse_bool_str(const char *v) {
    if (!v || !*v) return 0;
    return vu_stricmp(v, "1") == 0 || vu_stricmp(v, "on") == 0 ||
           vu_stricmp(v, "yes") == 0 || vu_stricmp(v, "true") == 0 ||
           vu_stricmp(v, "enabled") == 0 || vu_stricmp(v, "valid") == 0;
}

static void apply_slot_kv(struct SnapSlot *sl, const char *k, const char *v) {
    vu_u32 num = 0;
    char hex[12];
    if (vu_stricmp(k, "valid") == 0 || vu_stricmp(k, "used") == 0 ||
        vu_stricmp(k, "occupied") == 0) {
        sl->valid = parse_bool_str(v);
        if (sl->valid && sl->crc_state == CRC_UNKNOWN) {
            sl->crc_state = CRC_OK;
            scpy(sl->status_text, "VALID", (int)sizeof(sl->status_text));
        }
    } else if (vu_stricmp(k, "state") == 0 || vu_stricmp(k, "status") == 0) {
        if (vu_stricmp(v, "empty") == 0 || vu_stricmp(v, "free") == 0 ||
            vu_stricmp(v, "unused") == 0) {
            sl->valid = 0;
            sl->crc_state = CRC_UNKNOWN;
            scpy(sl->status_text, "EMPTY", (int)sizeof(sl->status_text));
        } else {
            sl->valid = 1;
            int cst = classify_crc_status(v);
            sl->crc_state = (cst != CRC_UNKNOWN) ? cst : CRC_OK;
            upper_copy(sl->status_text, v, (int)sizeof(sl->status_text));
            if (vu_stricmp(v, "active") == 0) sl->active = 1;
            if (vu_stricmp(v, "booted") == 0) sl->booted = 1;
        }
    } else if (vu_stricmp(k, "label") == 0 || vu_stricmp(k, "name") == 0) {
        scpy(sl->label, v, (int)sizeof(sl->label));
        if (v[0] && vu_stricmp(v, "empty") != 0 && vu_stricmp(v, "-") != 0 &&
            vu_stricmp(v, "(empty)") != 0) {
            sl->valid = 1;
        }
    } else if (vu_stricmp(k, "version") == 0 || vu_stricmp(k, "ver") == 0 ||
               vu_stricmp(k, "kernel") == 0) {
        scpy(sl->version, v, (int)sizeof(sl->version));
    } else if (vu_stricmp(k, "crc") == 0 || vu_stricmp(k, "crc32") == 0) {
        if (looks_like_hex_crc(v, hex, (int)sizeof(hex)))
            scpy(sl->crc_hex, hex, (int)sizeof(sl->crc_hex));
        else
            scpy(sl->crc_hex, v, (int)sizeof(sl->crc_hex));
    } else if ((vu_stricmp(k, "size") == 0 || vu_stricmp(k, "bytes") == 0) &&
               parse_u32_strict(v, &num)) {
        sl->size_bytes = num;
    } else if (vu_stricmp(k, "sectors") == 0 && parse_u32_strict(v, &num)) {
        sl->sectors = num;
        if (sl->size_bytes == 0u) sl->size_bytes = num * 512u;
    } else if (vu_stricmp(k, "lba") == 0 && parse_u32_strict(v, &num)) {
        sl->lba = num;
    } else if ((vu_stricmp(k, "gen") == 0 || vu_stricmp(k, "seq") == 0) &&
               parse_u32_strict(v, &num)) {
        sl->gen = num;
    } else if (vu_stricmp(k, "created") == 0 || vu_stricmp(k, "date") == 0 ||
               vu_stricmp(k, "time") == 0 || vu_stricmp(k, "timestamp") == 0) {
        scpy(sl->created, v, (int)sizeof(sl->created));
    } else if (vu_stricmp(k, "active") == 0) {
        sl->active = parse_bool_str(v);
    } else if (vu_stricmp(k, "booted") == 0) {
        sl->booted = parse_bool_str(v);
    }
}

static void parse_slot_tokens(struct SnapSlot *sl, char *items[], int count) {
    for (int i = 0; i < count; ++i) {
        char *it = items[i];
        if (!it || !it[0]) continue;
        char *k = (char *)0, *v = (char *)0;
        if (split_kv(it, &k, &v)) {
            apply_slot_kv(sl, k, v);
            continue;
        }
        vu_u32 num = 0;
        char hex[12];
        if (vu_stricmp(it, "empty") == 0 || vu_stricmp(it, "free") == 0 ||
            vu_stricmp(it, "unused") == 0) {
            sl->valid = 0;
            sl->crc_state = CRC_UNKNOWN;
            scpy(sl->status_text, "EMPTY", (int)sizeof(sl->status_text));
        } else if (classify_crc_status(it) != CRC_UNKNOWN) {
            sl->valid = 1;
            sl->crc_state = classify_crc_status(it);
            upper_copy(sl->status_text, it, (int)sizeof(sl->status_text));
            if (vu_stricmp(it, "active") == 0) sl->active = 1;
            if (vu_stricmp(it, "booted") == 0) sl->booted = 1;
        } else if (looks_like_hex_crc(it, hex, (int)sizeof(hex)) &&
                   (!parse_u32_strict(it, &num) || sl->size_bytes > 0u || sl->sectors > 0u)) {
            scpy(sl->crc_hex, hex, (int)sizeof(sl->crc_hex));
            sl->valid = 1;
        } else if (looks_like_version(it)) {
            scpy(sl->version, it, (int)sizeof(sl->version));
            sl->valid = 1;
        } else if (parse_u32_strict(it, &num)) {
            if (sl->sectors == 0u && num > 0u && num <= 8192u) {
                sl->sectors = num;
                if (sl->size_bytes == 0u) sl->size_bytes = num * 512u;
            } else if (sl->size_bytes == 0u && num > 8192u) {
                sl->size_bytes = num;
                if (sl->sectors == 0u) sl->sectors = (num + 511u) / 512u;
            } else if (sl->lba == 0u && num >= 2048u) {
                sl->lba = num;
            }
        } else if (vu_strcmp(sl->label, "(empty)") == 0 && vu_strcmp(it, "-") != 0) {
            scpy(sl->label, it, (int)sizeof(sl->label));
            sl->valid = 1;
        } else if (!sl->created[0]) {
            scpy(sl->created, it, (int)sizeof(sl->created));
        }
    }
    if (sl->valid && sl->crc_state == CRC_UNKNOWN) {
        sl->crc_state = CRC_OK;
        scpy(sl->status_text, "VALID", (int)sizeof(sl->status_text));
    }
}

static void parse_snapshots_text(char *text, struct SnapState *st) {
    init_snap_defaults(st);
    st->loaded = 1;

    char *p = text;
    while (*p) {
        char *line = p;
        while (*p && *p != '\n') ++p;
        if (*p == '\n') *p++ = 0;
        line = trim_inplace(line);
        if (!line[0] || line[0] == '#' || line[0] == '-' || line[0] == '=') continue;
        if (str_starts_ci(line, "SLOT ") && str_contains_ci(line, "LABEL")) continue;

        /* Case A: slot1_label=baseline / slot2_crc=deadbeef */
        if (str_starts_ci(line, "slot") && line[4] >= '1' && line[4] <= '3' &&
            line[5] == '_') {
            int sidx = (int)(line[4] - '1');
            char *k = (char *)0, *v = (char *)0;
            if (split_kv(line + 6, &k, &v)) {
                apply_slot_kv(&st->slots[sidx], k, v);
                continue;
            }
        }

        /* Case B: slot1=valid|baseline|... */
        if (str_starts_ci(line, "slot") && line[4] >= '1' && line[4] <= '3' &&
            line[5] == '=') {
            int sidx = (int)(line[4] - '1');
            char *rest = line + 6;
            char *items[12];
            int ni = count_char(rest, '|') > 0
                         ? split_pipe_fields(rest, items, 12)
                         : split_ws_tokens(rest, items, 12);
            parse_slot_tokens(&st->slots[sidx], items, ni);
            continue;
        }

        /* Case C: Pipe-delimited starting with slot 1..3 or slot1..3 */
        if (count_char(line, '|') >= 2) {
            char *f[12];
            int nf = split_pipe_fields(line, f, 12);
            int sidx = -1;
            int start = 1;
            if (f[0][0] >= '1' && f[0][0] <= '3' && f[0][1] == 0) {
                sidx = f[0][0] - '1';
            } else if (str_starts_ci(f[0], "slot") && f[0][4] >= '1' && f[0][4] <= '3') {
                sidx = f[0][4] - '1';
            } else if (f[0][0] == '[' && f[0][1] >= '1' && f[0][1] <= '3' && f[0][2] == ']') {
                sidx = f[0][1] - '1';
            }
            if (sidx >= 0 && sidx < SNAP_SLOT_COUNT) {
                parse_slot_tokens(&st->slots[sidx], f + start, nf - start);
                continue;
            }
        }

        /* Case D: Whitespace line starting with "slot 1 ...", "slot=1 ...", "[1] ...", "1 ..." */
        if (str_starts_ci(line, "slot ") || str_starts_ci(line, "slot=") ||
            (line[0] == '[' && line[1] >= '1' && line[1] <= '3' && line[2] == ']') ||
            (line[0] >= '1' && line[0] <= '3' && is_space(line[1]))) {
            char *toks[16];
            int nt = split_ws_tokens(line, toks, 16);
            int sidx = -1;
            int start = 1;
            if (nt >= 2 && vu_stricmp(toks[0], "slot") == 0 &&
                toks[1][0] >= '1' && toks[1][0] <= '3' && toks[1][1] == 0) {
                sidx = toks[1][0] - '1';
                start = 2;
            } else if (str_starts_ci(toks[0], "slot=") &&
                       toks[0][5] >= '1' && toks[0][5] <= '3') {
                sidx = toks[0][5] - '1';
                start = 1;
            } else if (toks[0][0] == '[' && toks[0][1] >= '1' && toks[0][1] <= '3' &&
                       toks[0][2] == ']') {
                sidx = toks[0][1] - '1';
                start = 1;
            } else if (toks[0][0] >= '1' && toks[0][0] <= '3' && toks[0][1] == 0) {
                sidx = toks[0][0] - '1';
                start = 1;
            }
            if (sidx >= 0 && sidx < SNAP_SLOT_COUNT) {
                parse_slot_tokens(&st->slots[sidx], toks + start, nt - start);
                continue;
            }
        }

        /* Case E: Global key=value line */
        char *k = (char *)0, *v = (char *)0;
        if (split_kv(line, &k, &v)) {
            vu_u32 num = 0;
            char hex[12];
            if (vu_stricmp(k, "active_slot") == 0 || vu_stricmp(k, "active") == 0) {
                if (parse_u32_strict(v, &num) && num <= 3u) st->active_slot = (int)num;
            } else if (vu_stricmp(k, "booted_slot") == 0 || vu_stricmp(k, "boot_slot") == 0 ||
                       vu_stricmp(k, "booted") == 0) {
                if (parse_u32_strict(v, &num) && num <= 3u) st->booted_slot = (int)num;
            } else if (vu_stricmp(k, "default_slot") == 0 || vu_stricmp(k, "next_slot") == 0) {
                if (parse_u32_strict(v, &num) && num <= 3u) st->default_slot = (int)num;
            } else if (vu_stricmp(k, "menu") == 0 || vu_stricmp(k, "boot_menu") == 0 ||
                       vu_stricmp(k, "rollback_menu") == 0 || vu_stricmp(k, "menu_enabled") == 0) {
                st->menu_enabled = parse_bool_str(v);
            } else if ((vu_stricmp(k, "menu_timeout") == 0 || vu_stricmp(k, "timeout") == 0) &&
                       parse_u32_strict(v, &num)) {
                st->menu_timeout = (int)num;
            } else if (vu_stricmp(k, "kernel_version") == 0 || vu_stricmp(k, "version") == 0) {
                scpy(st->kernel_ver, v, (int)sizeof(st->kernel_ver));
            } else if (vu_stricmp(k, "kernel_crc") == 0 || vu_stricmp(k, "crc32") == 0) {
                if (looks_like_hex_crc(v, hex, (int)sizeof(hex)))
                    scpy(st->kernel_crc, hex, (int)sizeof(st->kernel_crc));
                else
                    scpy(st->kernel_crc, v, (int)sizeof(st->kernel_crc));
            } else if (vu_stricmp(k, "kernel_sectors") == 0 && parse_u32_strict(v, &num)) {
                st->kernel_sectors = num;
            }
        }
    }

    /* Post-process slot flags and counts */
    st->valid_count = 0;
    for (int i = 0; i < SNAP_SLOT_COUNT; ++i) {
        struct SnapSlot *sl = &st->slots[i];
        if (sl->slot_id == st->active_slot) sl->active = 1;
        if (sl->slot_id == st->booted_slot) sl->booted = 1;
        if (sl->valid) st->valid_count++;
    }
}

static void load_snapshots(void) {
    int prev_vku = g_snap.vku_present;
    vu_u32 prev_vku_sz = g_snap.vku_size;
    char prev_vku_path[64];
    scpy(prev_vku_path, g_snap.vku_path, (int)sizeof(prev_vku_path));

    if (read_text_file("/proc/snapshots", g_read_buf, READ_BUF_CAP) >= 0) {
        parse_snapshots_text(g_read_buf, &g_snap);
    } else {
        init_snap_defaults(&g_snap);
        g_snap.loaded = 0;
    }

    g_snap.vku_present = prev_vku;
    g_snap.vku_size = prev_vku_sz;
    scpy(g_snap.vku_path, prev_vku_path, (int)sizeof(g_snap.vku_path));
}

/* =========================================================================
 * Filtering & Refresh Orchestration
 * ========================================================================= */

static void rebuild_inst_filter(void) {
    g_inst_fcount = 0;
    for (int i = 0; i < g_installed_count; ++i) {
        if (g_inst_filter == IFILT_VPKG && !g_installed[i].is_vpkg) continue;
        if (g_inst_filter == IFILT_BASE && g_installed[i].is_vpkg) continue;
        g_inst_filtered[g_inst_fcount++] = i;
    }
    if (g_inst_fcount == 0) {
        g_inst_sel = 0;
        g_inst_scroll = 0;
    } else {
        g_inst_sel = ag_clamp(g_inst_sel, 0, g_inst_fcount - 1);
        int max_scroll = ag_max(0, g_inst_fcount - LIST_VISIBLE_ROWS);
        g_inst_scroll = ag_clamp(g_inst_scroll, 0, max_scroll);
        if (g_inst_sel < g_inst_scroll) g_inst_scroll = g_inst_sel;
        if (g_inst_sel >= g_inst_scroll + LIST_VISIBLE_ROWS)
            g_inst_scroll = g_inst_sel - LIST_VISIBLE_ROWS + 1;
    }
}

static void rebuild_repo_filter(void) {
    g_repo_fcount = 0;
    for (int i = 0; i < g_repo_count; ++i) {
        if (g_repo_filter == RFILT_UPDATES && g_repo[i].state != RSTATE_UPGRADE &&
            g_repo[i].state != RSTATE_KERNEL)
            continue;
        if (g_repo_filter == RFILT_AVAIL && g_repo[i].state != RSTATE_AVAIL)
            continue;
        g_repo_filtered[g_repo_fcount++] = i;
    }
    if (g_repo_fcount == 0) {
        g_repo_sel = 0;
        g_repo_scroll = 0;
    } else {
        g_repo_sel = ag_clamp(g_repo_sel, 0, g_repo_fcount - 1);
        int max_scroll = ag_max(0, g_repo_fcount - LIST_VISIBLE_ROWS);
        g_repo_scroll = ag_clamp(g_repo_scroll, 0, max_scroll);
        if (g_repo_sel < g_repo_scroll) g_repo_scroll = g_repo_sel;
        if (g_repo_sel >= g_repo_scroll + LIST_VISIBLE_ROWS)
            g_repo_scroll = g_repo_sel - LIST_VISIBLE_ROWS + 1;
    }
}

static void update_default_cmd(void) {
    if (g_tab == TAB_INSTALLED) {
        if (g_inst_fcount > 0) {
            const struct InstalledPkg *p = &g_installed[g_inst_filtered[g_inst_sel]];
            if (p->is_vpkg) {
                scpy(g_cmd_preview, "vpkg verify ", (int)sizeof(g_cmd_preview));
                scat(g_cmd_preview, (int)sizeof(g_cmd_preview), p->name);
            } else {
                scpy(g_cmd_preview, "run ", (int)sizeof(g_cmd_preview));
                scat(g_cmd_preview, (int)sizeof(g_cmd_preview), p->name);
                scat(g_cmd_preview, (int)sizeof(g_cmd_preview), " --help");
            }
        } else {
            scpy(g_cmd_preview, "vpkg verify", (int)sizeof(g_cmd_preview));
        }
    } else if (g_tab == TAB_REPO) {
        if (g_repo_fcount > 0) {
            const struct RepoPkg *r = &g_repo[g_repo_filtered[g_repo_sel]];
            if (r->state == RSTATE_KERNEL) {
                scpy(g_cmd_preview, "sysupdate apply ", (int)sizeof(g_cmd_preview));
                scat(g_cmd_preview, (int)sizeof(g_cmd_preview), r->file_path);
            } else if (r->state == RSTATE_UPGRADE) {
                scpy(g_cmd_preview, "vpkg upgrade ", (int)sizeof(g_cmd_preview));
                scat(g_cmd_preview, (int)sizeof(g_cmd_preview), r->name);
            } else {
                scpy(g_cmd_preview, "vpkg install ", (int)sizeof(g_cmd_preview));
                scat(g_cmd_preview, (int)sizeof(g_cmd_preview), r->name);
            }
        } else {
            scpy(g_cmd_preview, "vpkg repo", (int)sizeof(g_cmd_preview));
        }
    } else {
        int slot_num = g_snap_sel + 1;
        if (g_snap.slots[g_snap_sel].valid) {
            scpy(g_cmd_preview, "snapshot verify ", (int)sizeof(g_cmd_preview));
            scat_u32(g_cmd_preview, (int)sizeof(g_cmd_preview), (vu_u32)slot_num);
        } else {
            scpy(g_cmd_preview, "snapshot create baseline", (int)sizeof(g_cmd_preview));
        }
    }
}

static void refresh_all_data(void) {
    if (ensure_read_buf() < 0) return;

    if (read_text_file("/proc/sysinfo", g_read_buf, READ_BUF_CAP) >= 0) {
        parse_sysinfo_text(g_read_buf, &g_sys);
    } else {
        vu_memset(&g_sys, 0, sizeof(g_sys));
        scpy(g_sys.os_name, "VibeOS 0.3", (int)sizeof(g_sys.os_name));
        scpy(g_sys.gpu, "vga", (int)sizeof(g_sys.gpu));
    }

    load_installed_packages();
    load_repo_index();
    load_snapshots();

    rebuild_inst_filter();
    rebuild_repo_filter();
    update_default_cmd();
}

static void set_toast(const char *msg, long now_ms) {
    scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_until_ms = now_ms + 3200;
}

static void emit_command_snippet(const char *cmd, long now_ms) {
    if (!cmd || !cmd[0]) return;
    scpy(g_cmd_preview, cmd, (int)sizeof(g_cmd_preview));
    vibe_print("[vibeupdate] $ ");
    vibe_print(cmd);
    vibe_print("\n");
    char msg[96];
    scpy(msg, "Printed to Terminal: ", (int)sizeof(msg));
    scat(msg, (int)sizeof(msg), cmd);
    set_toast(msg, now_ms);
}

/* =========================================================================
 * UI Drawing Primitives (Badges, Wrapped Text, Scrollbar, Command Buttons)
 * ========================================================================= */

static void draw_badge(int x, int y, const char *text, unsigned accent) {
    int tw = ag_slen(text) * 6;
    int bw = tw + 8;
    unsigned bg = ag_blend(AG_WELL, accent, 55);
    ag_panel(x, y, bw, 13, bg, accent);
    ag_text(x + 4, y + 3, text, accent);
}

static void draw_wrapped_text(int x, int y, int max_chars, int max_lines,
                              int line_h, const char *s, unsigned rgb) {
    if (!s || !*s || max_chars < 4 || max_lines <= 0) return;
    int line = 0;
    while (*s && line < max_lines) {
        while (*s == ' ') ++s;
        if (!*s) break;
        int len = 0;
        int last_sp = -1;
        while (s[len] && len < max_chars) {
            if (s[len] == ' ') last_sp = len;
            ++len;
        }
        int take = len;
        if (s[len] && last_sp > 0) take = last_sp;
        char buf[64];
        if (take > 63) take = 63;
        for (int i = 0; i < take; ++i) buf[i] = s[i];
        buf[take] = 0;
        ag_text(x, y + line * line_h, buf, rgb);
        s += take;
        ++line;
    }
}

static void draw_scrollbar(int x, int y, int h, int scroll, int visible, int total) {
    ag_rect(x, y, 4, h, AG_WELL);
    if (total <= visible || total <= 0) return;
    int thumb_h = (visible * h) / total;
    if (thumb_h < 14) thumb_h = 14;
    if (thumb_h > h) thumb_h = h;
    int max_scroll = total - visible;
    int thumb_y = y + (scroll * (h - thumb_h)) / ag_max(max_scroll, 1);
    ag_rect(x, thumb_y, 4, thumb_h, AG_BORDER2);
    ag_rect(x + 1, thumb_y + 1, 2, thumb_h - 2, AG_ACCENT);
}

static int draw_cmd_btn(int x, int y, int w, int h, const char *label,
                        unsigned accent, int clicked, int mx, int my) {
    int hover = ag_hit(mx, my, x, y, w, h);
    unsigned bg = hover ? ag_blend(AG_PANEL2, accent, 80) : ag_blend(AG_WELL, accent, 32);
    unsigned bd = hover ? accent : ag_blend(AG_BORDER, accent, 110);
    ag_panel(x, y, w, h, bg, bd);
    ag_rect(x + 1, y + 1, 3, h - 2, accent);
    ag_text_clip(x + 8, y + (h - 7) / 2, w - 12, label, AG_TEXT);
    return clicked && hover;
}

/* =========================================================================
 * Tab 1: Installed Packages Renderer
 * ========================================================================= */

static void render_tab_installed(int clicked, int mx, int my, long now_ms) {
    /* Summary & Filter Ribbon */
    ag_panel(6, 52, 628, 22, AG_PANEL, AG_BORDER);

    char b_all[24], b_vpkg[24], b_base[24];
    scpy(b_all, "All (", (int)sizeof(b_all));
    scat_u32(b_all, (int)sizeof(b_all), (vu_u32)g_installed_count);
    scat(b_all, (int)sizeof(b_all), ")");

    scpy(b_vpkg, "vpkg (", (int)sizeof(b_vpkg));
    scat_u32(b_vpkg, (int)sizeof(b_vpkg), (vu_u32)g_vpkg_count);
    scat(b_vpkg, (int)sizeof(b_vpkg), ")");

    scpy(b_base, "Base (", (int)sizeof(b_base));
    scat_u32(b_base, (int)sizeof(b_base), (vu_u32)g_base_count);
    scat(b_base, (int)sizeof(b_base), ")");

    if (ag_button(10, 55, 76, 16, b_all, g_inst_filter == IFILT_ALL,
                  AG_ACCENT, clicked, mx, my)) {
        g_inst_filter = IFILT_ALL;
        rebuild_inst_filter();
        update_default_cmd();
    }
    if (ag_button(90, 55, 78, 16, b_vpkg, g_inst_filter == IFILT_VPKG,
                  AG_ACCENT2, clicked, mx, my)) {
        g_inst_filter = IFILT_VPKG;
        rebuild_inst_filter();
        update_default_cmd();
    }
    if (ag_button(172, 55, 84, 16, b_base, g_inst_filter == IFILT_BASE,
                  0x60a5fau, clicked, mx, my)) {
        g_inst_filter = IFILT_BASE;
        rebuild_inst_filter();
        update_default_cmd();
    }

    /* Right summary metrics */
    char sz_str[20], total_str[40];
    fmt_bytes_short(sz_str, (int)sizeof(sz_str), g_total_inst_bytes);
    scpy(total_str, "Disk: ", (int)sizeof(total_str));
    scat(total_str, (int)sizeof(total_str), sz_str);
    ag_text(388, 60, total_str, AG_MUTED);

    if (g_crc_fail_count > 0) {
        char fmsg[24];
        scpy(fmsg, "CRC FAIL: ", (int)sizeof(fmsg));
        scat_u32(fmsg, (int)sizeof(fmsg), (vu_u32)g_crc_fail_count);
        draw_badge(536, 56, fmsg, AG_DANGER);
    } else if (g_vpkg_proc_loaded) {
        draw_badge(540, 56, "CRC VERIFIED", AG_OK);
    } else {
        draw_badge(546, 56, "BASE APPFS", AG_ACCENT);
    }

    /* Left Package Table */
    ag_panel(6, 78, 392, 260, AG_PANEL, AG_BORDER);
    ag_rect(7, 79, 390, 16, AG_PANEL2);
    ag_rect(7, 95, 390, 1, AG_BORDER);
    ag_text(12, 84, "PACKAGE", AG_MUTED);
    ag_text(120, 84, "VER", AG_MUTED);
    ag_text(176, 84, "SIZE", AG_MUTED);
    ag_text(228, 84, "CRC-32 / STATUS", AG_MUTED);
    ag_text(350, 84, "SRC", AG_MUTED);

    if (g_inst_fcount == 0) {
        ag_text(22, 124, "No packages match the active filter.", AG_MUTED);
        ag_text(22, 140, "Press [F] for All, or install via:", AG_MUTED);
        ag_text(22, 156, "  vpkg install <package>", AG_ACCENT);
    } else {
        int end = ag_min(g_inst_scroll + LIST_VISIBLE_ROWS, g_inst_fcount);
        for (int row = g_inst_scroll; row < end; ++row) {
            int vis = row - g_inst_scroll;
            int ry = 97 + vis * 17;
            int sel = (row == g_inst_sel);
            const struct InstalledPkg *p = &g_installed[g_inst_filtered[row]];

            if (clicked && ag_hit(mx, my, 8, ry, 382, 16)) {
                g_inst_sel = row;
                update_default_cmd();
                sel = 1;
            }

            unsigned row_bg = sel ? ag_blend(AG_PANEL2, AG_ACCENT, 64)
                                  : ((vis & 1) ? 0x151c29u : AG_PANEL);
            ag_rect(7, ry, 384, 16, row_bg);
            if (sel) ag_rect(7, ry, 3, 16, AG_ACCENT);

            ag_text_clip(12, ry + 5, 104, p->name, sel ? 0xffffffu : AG_TEXT);
            ag_text_clip(120, ry + 5, 52, p->version, AG_ACCENT);

            char sbuf[16];
            fmt_bytes_short(sbuf, (int)sizeof(sbuf), p->size);
            ag_text_clip(176, ry + 5, 48, sbuf, AG_MUTED);

            unsigned st_col = AG_OK;
            if (p->crc_state == CRC_FAIL) st_col = AG_DANGER;
            else if (p->crc_state == CRC_BASE) st_col = 0x60a5fau;
            else if (p->crc_state == CRC_UNKNOWN) st_col = AG_WARN;

            char crc_col[24];
            if (p->crc_hex[0]) {
                scpy(crc_col, p->crc_hex, (int)sizeof(crc_col));
                scat(crc_col, (int)sizeof(crc_col), " ");
                scat(crc_col, (int)sizeof(crc_col), p->status_text);
            } else {
                scpy(crc_col, p->status_text, (int)sizeof(crc_col));
            }
            ag_text_clip(228, ry + 5, 118, crc_col, st_col);

            ag_text(350, ry + 5, p->is_vpkg ? "vpkg" : "base",
                    p->is_vpkg ? AG_ACCENT2 : AG_MUTED);
        }

        draw_scrollbar(392, 97, LIST_VISIBLE_ROWS * 17,
                       g_inst_scroll, LIST_VISIBLE_ROWS, g_inst_fcount);

        /* Table footer */
        ag_rect(7, 319, 390, 1, AG_BORDER);
        char foot[64];
        scpy(foot, "Showing ", (int)sizeof(foot));
        scat_u32(foot, (int)sizeof(foot), (vu_u32)(g_inst_scroll + 1));
        scat(foot, (int)sizeof(foot), "-");
        scat_u32(foot, (int)sizeof(foot), (vu_u32)end);
        scat(foot, (int)sizeof(foot), " of ");
        scat_u32(foot, (int)sizeof(foot), (vu_u32)g_inst_fcount);
        scat(foot, (int)sizeof(foot), "  [W/S Nav  [/] Page]");
        ag_text(12, 325, foot, AG_MUTED);
    }

    /* Right Package Inspector & Quick Commands */
    ag_panel(404, 78, 230, 260, AG_PANEL, AG_BORDER);
    if (g_inst_fcount > 0) {
        const struct InstalledPkg *p = &g_installed[g_inst_filtered[g_inst_sel]];
        unsigned ac = p->is_vpkg ? AG_ACCENT2 : category_color(p->category);
        ag_rect(405, 79, 228, 3, ac);
        ag_text_clip(412, 87, 146, p->name, 0xffffffu);
        draw_badge(562, 84, p->is_vpkg ? "VPKG" : "BASE", ac);

        char ver_line[40];
        scpy(ver_line, "v", (int)sizeof(ver_line));
        scat(ver_line, (int)sizeof(ver_line), p->version);
        draw_badge(412, 102, ver_line, AG_ACCENT);
        draw_badge(412 + (ag_slen(ver_line) * 6) + 14, 102, p->category,
                   category_color(p->category));

        ag_rect(410, 120, 218, 1, AG_BORDER);

        /* Metadata lines */
        ag_text(412, 126, "Path:", AG_MUTED);
        ag_text_clip(448, 126, 180, p->path, AG_TEXT);

        char sz_full[40];
        scpy(sz_full, "", (int)sizeof(sz_full));
        scat_u32(sz_full, (int)sizeof(sz_full), p->size);
        scat(sz_full, (int)sizeof(sz_full), " bytes");
        ag_text(412, 139, "Size:", AG_MUTED);
        ag_text_clip(448, 139, 180, sz_full, AG_TEXT);

        ag_text(412, 152, "CRC :", AG_MUTED);
        char crc_line[36];
        if (p->crc_hex[0]) {
            scpy(crc_line, "0x", (int)sizeof(crc_line));
            scat(crc_line, (int)sizeof(crc_line), p->crc_hex);
            scat(crc_line, (int)sizeof(crc_line), " [");
            scat(crc_line, (int)sizeof(crc_line), p->status_text);
            scat(crc_line, (int)sizeof(crc_line), "]");
        } else {
            scpy(crc_line, p->status_text, (int)sizeof(crc_line));
            scat(crc_line, (int)sizeof(crc_line), " (AppFS verified)");
        }
        unsigned st_col = (p->crc_state == CRC_FAIL) ? AG_DANGER :
                          (p->crc_state == CRC_OK ? AG_OK : AG_ACCENT);
        ag_text_clip(448, 152, 180, crc_line, st_col);

        draw_wrapped_text(412, 168, 35, 2, 11, p->desc, AG_MUTED);

        /* Quick Terminal Command Snippets */
        ag_rect(410, 195, 218, 1, AG_BORDER);
        ag_text(412, 201, "QUICK TERMINAL COMMANDS", AG_ACCENT);

        char cmd1[64], cmd2[64], cmd3[64];
        scpy(cmd1, "vpkg verify", (int)sizeof(cmd1));
        if (p->is_vpkg) {
            scpy(cmd2, "vpkg remove ", (int)sizeof(cmd2));
            scat(cmd2, (int)sizeof(cmd2), p->name);
            scpy(cmd3, "vpkg verify ", (int)sizeof(cmd3));
            scat(cmd3, (int)sizeof(cmd3), p->name);
        } else {
            scpy(cmd2, "run ", (int)sizeof(cmd2));
            scat(cmd2, (int)sizeof(cmd2), p->name);
            scpy(cmd3, "vpkg list", (int)sizeof(cmd3));
        }

        if (draw_cmd_btn(412, 215, 214, 21, cmd1, AG_OK, clicked, mx, my))
            emit_command_snippet(cmd1, now_ms);
        if (draw_cmd_btn(412, 240, 214, 21, cmd2,
                         p->is_vpkg ? AG_DANGER : AG_ACCENT, clicked, mx, my))
            emit_command_snippet(cmd2, now_ms);
        if (draw_cmd_btn(412, 265, 214, 21, cmd3, AG_ACCENT2, clicked, mx, my))
            emit_command_snippet(cmd3, now_ms);
    } else {
        ag_text(416, 94, "No package selected", AG_MUTED);
        if (draw_cmd_btn(412, 215, 214, 21, "vpkg verify", AG_OK, clicked, mx, my))
            emit_command_snippet("vpkg verify", now_ms);
        if (draw_cmd_btn(412, 240, 214, 21, "vpkg list", AG_ACCENT, clicked, mx, my))
            emit_command_snippet("vpkg list", now_ms);
    }

    /* Command preview well */
    ag_panel(412, 294, 214, 36, AG_WELL, AG_BORDER);
    ag_text(417, 299, "Active snippet [Enter/C]:", AG_MUTED);
    char dollar[96];
    scpy(dollar, "$ ", (int)sizeof(dollar));
    scat(dollar, (int)sizeof(dollar), g_cmd_preview);
    ag_text_clip(417, 313, 204, dollar, AG_OK);
}

/* =========================================================================
 * Tab 2: Package Repository & Updates Renderer
 * ========================================================================= */

static void render_tab_repo(int clicked, int mx, int my, long now_ms) {
    /* Repo Metrics & Filter Ribbon */
    ag_panel(6, 52, 628, 22, AG_PANEL, AG_BORDER);

    char b_all[24], b_upd[24], b_avl[24];
    scpy(b_all, "All (", (int)sizeof(b_all));
    scat_u32(b_all, (int)sizeof(b_all), (vu_u32)g_repo_count);
    scat(b_all, (int)sizeof(b_all), ")");

    scpy(b_upd, "Updates (", (int)sizeof(b_upd));
    scat_u32(b_upd, (int)sizeof(b_upd), (vu_u32)g_repo_updates);
    scat(b_upd, (int)sizeof(b_upd), ")");

    scpy(b_avl, "Avail (", (int)sizeof(b_avl));
    scat_u32(b_avl, (int)sizeof(b_avl), (vu_u32)g_repo_avail);
    scat(b_avl, (int)sizeof(b_avl), ")");

    if (ag_button(10, 55, 74, 16, b_all, g_repo_filter == RFILT_ALL,
                  AG_ACCENT, clicked, mx, my)) {
        g_repo_filter = RFILT_ALL;
        rebuild_repo_filter();
        update_default_cmd();
    }
    if (ag_button(88, 55, 92, 16, b_upd, g_repo_filter == RFILT_UPDATES,
                  AG_WARN, clicked, mx, my)) {
        g_repo_filter = RFILT_UPDATES;
        rebuild_repo_filter();
        update_default_cmd();
    }
    if (ag_button(184, 55, 84, 16, b_avl, g_repo_filter == RFILT_AVAIL,
                  AG_OK, clicked, mx, my)) {
        g_repo_filter = RFILT_AVAIL;
        rebuild_repo_filter();
        update_default_cmd();
    }

    ag_text(278, 60, "/share/repo/index.txt", AG_MUTED);
    draw_badge(414, 56, g_repo_loaded ? "INDEX OK" : "NO INDEX",
               g_repo_loaded ? AG_OK : AG_WARN);

    if (ag_button(496, 55, 134, 16, "U: vpkg upgrade all", 0,
                  AG_WARN, clicked, mx, my)) {
        emit_command_snippet("vpkg upgrade all", now_ms);
    }

    /* Left Repo Table */
    ag_panel(6, 78, 392, 260, AG_PANEL, AG_BORDER);
    ag_rect(7, 79, 390, 16, AG_PANEL2);
    ag_rect(7, 95, 390, 1, AG_BORDER);
    ag_text(12, 84, "PACKAGE", AG_MUTED);
    ag_text(112, 84, "CAT", AG_MUTED);
    ag_text(168, 84, "VERSION", AG_MUTED);
    ag_text(262, 84, "SIZE", AG_MUTED);
    ag_text(318, 84, "STATUS", AG_MUTED);

    if (g_repo_fcount == 0) {
        if (!g_repo_loaded) {
            ag_text(20, 118, "Repository index not found:", AG_WARN);
            ag_text(20, 134, "  /share/repo/index.txt", AG_TEXT);
            ag_text(20, 154, "Run 'vpkg repo' in Terminal or rebuild", AG_MUTED);
            ag_text(20, 168, "the VibeOS image with bundled .vpkg repo.", AG_MUTED);
        } else {
            ag_text(20, 124, "No repository entries match this filter.", AG_MUTED);
            ag_text(20, 140, "Press [F] to view all repository packages.", AG_ACCENT);
        }
    } else {
        int end = ag_min(g_repo_scroll + LIST_VISIBLE_ROWS, g_repo_fcount);
        for (int row = g_repo_scroll; row < end; ++row) {
            int vis = row - g_repo_scroll;
            int ry = 97 + vis * 17;
            int sel = (row == g_repo_sel);
            const struct RepoPkg *r = &g_repo[g_repo_filtered[row]];

            if (clicked && ag_hit(mx, my, 8, ry, 382, 16)) {
                g_repo_sel = row;
                update_default_cmd();
                sel = 1;
            }

            unsigned row_bg = sel ? ag_blend(AG_PANEL2, AG_OK, 56)
                                  : ((vis & 1) ? 0x151c29u : AG_PANEL);
            ag_rect(7, ry, 384, 16, row_bg);
            if (sel) ag_rect(7, ry, 3, 16, AG_OK);

            ag_text_clip(12, ry + 5, 96, r->name, sel ? 0xffffffu : AG_TEXT);

            /* Compact category pill */
            unsigned cc = category_color(r->category);
            ag_rect(112, ry + 2, 50, 12, ag_blend(AG_WELL, cc, 45));
            ag_frame(112, ry + 2, 50, 12, cc);
            ag_text_clip(115, ry + 5, 44, r->category, cc);

            /* Version or upgrade delta */
            char vdisp[28];
            if (r->state == RSTATE_UPGRADE && r->installed_ver[0]) {
                scpy(vdisp, r->installed_ver, (int)sizeof(vdisp));
                scat(vdisp, (int)sizeof(vdisp), "->");
                scat(vdisp, (int)sizeof(vdisp), r->version);
            } else {
                scpy(vdisp, r->version, (int)sizeof(vdisp));
            }
            ag_text_clip(168, ry + 5, 90, vdisp,
                         r->state == RSTATE_UPGRADE ? AG_WARN : AG_TEXT);

            char sbuf[16];
            fmt_bytes_short(sbuf, (int)sizeof(sbuf), r->size);
            ag_text_clip(262, ry + 5, 50, sbuf, AG_MUTED);

            const char *st_lbl = "AVAIL";
            unsigned st_col = AG_OK;
            if (r->state == RSTATE_UPGRADE) {
                st_lbl = "UPGRADE";
                st_col = AG_WARN;
            } else if (r->state == RSTATE_INSTALLED) {
                st_lbl = "INST";
                st_col = AG_ACCENT;
            } else if (r->state == RSTATE_KERNEL) {
                st_lbl = "KERNEL";
                st_col = AG_ACCENT2;
            }
            ag_text(318, ry + 5, st_lbl, st_col);
        }

        draw_scrollbar(392, 97, LIST_VISIBLE_ROWS * 17,
                       g_repo_scroll, LIST_VISIBLE_ROWS, g_repo_fcount);

        ag_rect(7, 319, 390, 1, AG_BORDER);
        char foot[64];
        scpy(foot, "Repo ", (int)sizeof(foot));
        scat_u32(foot, (int)sizeof(foot), (vu_u32)(g_repo_scroll + 1));
        scat(foot, (int)sizeof(foot), "-");
        scat_u32(foot, (int)sizeof(foot), (vu_u32)end);
        scat(foot, (int)sizeof(foot), " of ");
        scat_u32(foot, (int)sizeof(foot), (vu_u32)g_repo_fcount);
        scat(foot, (int)sizeof(foot), "  [U: Upgrade All]");
        ag_text(12, 325, foot, AG_MUTED);
    }

    /* Right Repo Detail & 1-Click Command Helper */
    ag_panel(404, 78, 230, 260, AG_PANEL, AG_BORDER);
    if (g_repo_fcount > 0) {
        const struct RepoPkg *r = &g_repo[g_repo_filtered[g_repo_sel]];
        unsigned cc = category_color(r->category);
        ag_rect(405, 79, 228, 3, cc);
        ag_text_clip(412, 87, 138, r->name, 0xffffffu);

        const char *badge = "INSTALL";
        unsigned bcol = AG_OK;
        if (r->state == RSTATE_UPGRADE) { badge = "UPGRADE"; bcol = AG_WARN; }
        else if (r->state == RSTATE_INSTALLED) { badge = "CURRENT"; bcol = AG_ACCENT; }
        else if (r->state == RSTATE_KERNEL) { badge = "VKU"; bcol = AG_ACCENT2; }
        draw_badge(556, 84, badge, bcol);

        draw_badge(412, 102, r->category, cc);
        char vtag[24];
        scpy(vtag, "v", (int)sizeof(vtag));
        scat(vtag, (int)sizeof(vtag), r->version);
        draw_badge(412 + (ag_slen(r->category) * 6) + 14, 102, vtag, AG_ACCENT);

        ag_rect(410, 120, 218, 1, AG_BORDER);

        ag_text(412, 126, "File:", AG_MUTED);
        ag_text_clip(448, 126, 180, r->file_path, AG_TEXT);

        ag_text(412, 139, "Inst:", AG_MUTED);
        ag_text_clip(448, 139, 180,
                     r->installed_ver[0] ? r->installed_ver : "(not installed)",
                     r->state == RSTATE_UPGRADE ? AG_WARN : AG_MUTED);

        char smeta[56];
        fmt_bytes_short(smeta, (int)sizeof(smeta), r->size);
        if (r->crc_hex[0]) {
            scat(smeta, (int)sizeof(smeta), "  CRC ");
            scat(smeta, (int)sizeof(smeta), r->crc_hex);
        } else if (r->depends[0]) {
            scat(smeta, (int)sizeof(smeta), "  Dep: ");
            scat(smeta, (int)sizeof(smeta), r->depends);
        }
        ag_text(412, 152, "Info:", AG_MUTED);
        ag_text_clip(448, 152, 180, smeta, AG_TEXT);

        draw_wrapped_text(412, 168, 35, 2, 11, r->desc, AG_MUTED);

        ag_rect(410, 195, 218, 1, AG_BORDER);
        ag_text(412, 201, "1-CLICK COMMAND HELPER", AG_OK);

        char primary_cmd[80];
        unsigned pcol = AG_OK;
        if (r->state == RSTATE_KERNEL) {
            scpy(primary_cmd, "sysupdate apply ", (int)sizeof(primary_cmd));
            scat(primary_cmd, (int)sizeof(primary_cmd), r->file_path);
            pcol = AG_ACCENT2;
        } else if (r->state == RSTATE_UPGRADE) {
            scpy(primary_cmd, "vpkg upgrade ", (int)sizeof(primary_cmd));
            scat(primary_cmd, (int)sizeof(primary_cmd), r->name);
            pcol = AG_WARN;
        } else {
            scpy(primary_cmd, "vpkg install ", (int)sizeof(primary_cmd));
            scat(primary_cmd, (int)sizeof(primary_cmd), r->name);
            pcol = AG_OK;
        }

        char cmd3[64];
        scpy(cmd3, "vpkg search ", (int)sizeof(cmd3));
        scat(cmd3, (int)sizeof(cmd3), r->name);

        if (draw_cmd_btn(412, 215, 214, 21, primary_cmd, pcol, clicked, mx, my))
            emit_command_snippet(primary_cmd, now_ms);
        if (draw_cmd_btn(412, 240, 214, 21, "vpkg upgrade all", AG_WARN, clicked, mx, my))
            emit_command_snippet("vpkg upgrade all", now_ms);
        if (draw_cmd_btn(412, 265, 214, 21, cmd3, AG_ACCENT, clicked, mx, my))
            emit_command_snippet(cmd3, now_ms);
    } else {
        ag_text(416, 94, "Repository Helpers", AG_TEXT);
        if (draw_cmd_btn(412, 215, 214, 21, "vpkg repo", AG_ACCENT, clicked, mx, my))
            emit_command_snippet("vpkg repo", now_ms);
        if (draw_cmd_btn(412, 240, 214, 21, "vpkg upgrade all", AG_WARN, clicked, mx, my))
            emit_command_snippet("vpkg upgrade all", now_ms);
        if (draw_cmd_btn(412, 265, 214, 21, "vpkg list", AG_OK, clicked, mx, my))
            emit_command_snippet("vpkg list", now_ms);
    }

    ag_panel(412, 294, 214, 36, AG_WELL, AG_BORDER);
    ag_text(417, 299, "Command helper [Enter/C]:", AG_MUTED);
    char dollar[96];
    scpy(dollar, "$ ", (int)sizeof(dollar));
    scat(dollar, (int)sizeof(dollar), g_cmd_preview);
    ag_text_clip(417, 313, 204, dollar, AG_OK);
}

/* =========================================================================
 * Tab 3: System Snapshots & Bootloader Rollback Renderer
 * ========================================================================= */

static void render_tab_snapshots(int clicked, int mx, int my, long now_ms) {
    /* Top Kernel & Bootloader Rollback Summary Banner */
    ag_panel(6, 52, 628, 42, AG_PANEL, AG_BORDER);
    ag_rect(7, 53, 4, 40, AG_ACCENT2);

    char hdr[96];
    scpy(hdr, g_snap.kernel_ver[0] ? g_snap.kernel_ver : g_sys.os_name, (int)sizeof(hdr));
    scat(hdr, (int)sizeof(hdr), "  |  Active: ");
    if (g_snap.active_slot > 0) {
        scat(hdr, (int)sizeof(hdr), "Slot ");
        scat_u32(hdr, (int)sizeof(hdr), (vu_u32)g_snap.active_slot);
    } else {
        scat(hdr, (int)sizeof(hdr), "Primary (0)");
    }
    scat(hdr, (int)sizeof(hdr), "  |  Booted: ");
    if (g_snap.booted_slot > 0) {
        scat(hdr, (int)sizeof(hdr), "Slot ");
        scat_u32(hdr, (int)sizeof(hdr), (vu_u32)g_snap.booted_slot);
    } else {
        scat(hdr, (int)sizeof(hdr), "Primary (0)");
    }
    ag_text_clip(18, 58, 436, hdr, 0xffffffu);

    /* Live /proc/sysinfo telemetry line */
    char tele[96], up[20];
    fmt_uptime_short(up, (int)sizeof(up), g_sys.uptime_ms);
    scpy(tele, "RAM ", (int)sizeof(tele));
    scat_u32(tele, (int)sizeof(tele), g_sys.memory_mib);
    scat(tele, (int)sizeof(tele), "M  |  GPU ");
    scat(tele, (int)sizeof(tele), g_sys.gpu);
    scat(tele, (int)sizeof(tele), "  |  FS ");
    scat_u32(tele, (int)sizeof(tele), g_sys.fs_used_nodes);
    scat(tele, (int)sizeof(tele), "/");
    scat_u32(tele, (int)sizeof(tele), g_sys.fs_max_nodes ? g_sys.fs_max_nodes : 255u);
    scat(tele, (int)sizeof(tele), "  |  Up ");
    scat(tele, (int)sizeof(tele), up);
    if (g_snap.kernel_crc[0]) {
        scat(tele, (int)sizeof(tele), "  |  KCRC ");
        scat(tele, (int)sizeof(tele), g_snap.kernel_crc);
    }
    ag_text_clip(18, 76, 436, tele, AG_MUTED);

    /* Bootloader Rollback Menu Status Badge */
    char mtxt[28];
    if (g_snap.menu_enabled) {
        scpy(mtxt, "BOOT MENU: ON (", (int)sizeof(mtxt));
        scat_u32(mtxt, (int)sizeof(mtxt), (vu_u32)g_snap.menu_timeout);
        scat(mtxt, (int)sizeof(mtxt), "s)");
        draw_badge(508, 57, mtxt, AG_OK);
    } else {
        draw_badge(526, 57, "BOOT MENU: OFF", AG_WARN);
    }

    if (g_snap.vku_present) {
        draw_badge(536, 75, "VKU READY", AG_ACCENT2);
    } else {
        draw_badge(514, 75, g_snap.loaded ? "/proc/snapshots" : "SNAP STANDBY",
                   g_snap.loaded ? AG_ACCENT : AG_MUTED);
    }

    /* 3 Bootloader Snapshot Slot Cards */
    for (int i = 0; i < SNAP_SLOT_COUNT; ++i) {
        int cx = 6 + i * 212;
        int cy = 100;
        int cw = 204;
        int ch = 138;
        const struct SnapSlot *sl = &g_snap.slots[i];

        if (clicked && ag_hit(mx, my, cx, cy, cw, ch)) {
            g_snap_sel = i;
            update_default_cmd();
        }
        int sel = (g_snap_sel == i);

        unsigned accent = AG_BORDER2;
        const char *badge = "EMPTY";
        if (sl->booted) { accent = AG_OK; badge = "BOOTED"; }
        else if (sl->active) { accent = AG_ACCENT; badge = "ACTIVE"; }
        else if (sl->crc_state == CRC_FAIL) { accent = AG_DANGER; badge = "CORRUPT"; }
        else if (sl->valid) { accent = AG_ACCENT2; badge = "READY"; }

        unsigned card_bg = sel ? ag_blend(AG_PANEL, accent, 28) : AG_PANEL;
        unsigned card_bd = sel ? accent : AG_BORDER;
        ag_panel(cx, cy, cw, ch, card_bg, card_bd);
        ag_rect(cx + 1, cy + 1, cw - 2, sel ? 4 : 2, accent);

        char slot_hdr[16];
        scpy(slot_hdr, "SLOT ", (int)sizeof(slot_hdr));
        scat_u32(slot_hdr, (int)sizeof(slot_hdr), (vu_u32)sl->slot_id);
        ag_text(cx + 10, cy + 12, slot_hdr, 0xffffffu);
        draw_badge(cx + cw - (ag_slen(badge) * 6 + 16), cy + 9, badge, accent);

        ag_rect(cx + 8, cy + 28, cw - 16, 1, AG_BORDER);

        /* Label */
        ag_text(cx + 10, cy + 35, "Label :", AG_MUTED);
        ag_text_clip(cx + 56, cy + 35, cw - 64, sl->label,
                     sl->valid ? 0xffffffu : AG_MUTED);

        /* Version */
        ag_text(cx + 10, cy + 50, "Kernel:", AG_MUTED);
        ag_text_clip(cx + 56, cy + 50, cw - 64, sl->version,
                     sl->valid ? AG_ACCENT : AG_MUTED);

        /* Size & Sectors */
        char sz_str[28];
        if (sl->valid && (sl->size_bytes > 0u || sl->sectors > 0u)) {
            fmt_bytes_short(sz_str, (int)sizeof(sz_str),
                            sl->size_bytes ? sl->size_bytes : sl->sectors * 512u);
            if (sl->sectors > 0u) {
                scat(sz_str, (int)sizeof(sz_str), " (");
                scat_u32(sz_str, (int)sizeof(sz_str), sl->sectors);
                scat(sz_str, (int)sizeof(sz_str), "s)");
            }
        } else {
            scpy(sz_str, "--", (int)sizeof(sz_str));
        }
        ag_text(cx + 10, cy + 65, "Size  :", AG_MUTED);
        ag_text_clip(cx + 56, cy + 65, cw - 64, sz_str, AG_TEXT);

        /* CRC-32 & Status */
        ag_text(cx + 10, cy + 80, "CRC-32:", AG_MUTED);
        unsigned crc_col = AG_MUTED;
        if (sl->valid) {
            crc_col = (sl->crc_state == CRC_FAIL) ? AG_DANGER : AG_OK;
        }
        ag_text_clip(cx + 56, cy + 80, cw - 108, sl->crc_hex, crc_col);
        ag_text(cx + cw - 44, cy + 80, sl->status_text, crc_col);

        /* LBA / Created */
        char meta[32];
        meta[0] = 0;
        if (sl->lba > 0u) {
            scpy(meta, "LBA ", (int)sizeof(meta));
            scat_u32(meta, (int)sizeof(meta), sl->lba);
            if (sl->gen > 0u) {
                scat(meta, (int)sizeof(meta), " #");
                scat_u32(meta, (int)sizeof(meta), sl->gen);
            }
        } else if (sl->created[0]) {
            scpy(meta, sl->created, (int)sizeof(meta));
        } else {
            scpy(meta, sl->valid ? "Bootable slot" : "Run snapshot create", (int)sizeof(meta));
        }
        ag_text(cx + 10, cy + 95, "Meta  :", AG_MUTED);
        ag_text_clip(cx + 56, cy + 95, cw - 64, meta, AG_MUTED);

        /* Mini per-slot action buttons */
        char vcmd[32], rcmd[32];
        scpy(vcmd, "snapshot verify ", (int)sizeof(vcmd));
        scat_u32(vcmd, (int)sizeof(vcmd), (vu_u32)sl->slot_id);
        scpy(rcmd, "snapshot rollback ", (int)sizeof(rcmd));
        scat_u32(rcmd, (int)sizeof(rcmd), (vu_u32)sl->slot_id);

        if (ag_button(cx + 10, cy + 112, 86, 18, "Verify", 0, AG_OK, clicked, mx, my)) {
            g_snap_sel = i;
            emit_command_snippet(vcmd, now_ms);
        }
        if (ag_button(cx + 104, cy + 112, 90, 18, "Rollback", 0, AG_WARN, clicked, mx, my)) {
            g_snap_sel = i;
            emit_command_snippet(rcmd, now_ms);
        }
    }

    /* Bottom Left: Bootloader Rollback Chain Info */
    ag_panel(6, 244, 278, 94, AG_PANEL, AG_BORDER);
    ag_text(14, 251, "STAGE2 BOOTLOADER ROLLBACK", AG_ACCENT);
    ag_rect(12, 263, 266, 1, AG_BORDER);

    /* Visual boot flow boxes */
    ag_panel(14, 269, 64, 18, AG_WELL, AG_ACCENT2);
    ag_text(20, 275, "stage2", AG_TEXT);
    ag_text(82, 275, "->", AG_MUTED);

    ag_panel(98, 269, 78, 18, AG_WELL, g_snap.menu_enabled ? AG_OK : AG_BORDER);
    ag_text(104, 275, g_snap.menu_enabled ? "Menu ON" : "Menu OFF",
            g_snap.menu_enabled ? AG_OK : AG_MUTED);
    ag_text(180, 275, "->", AG_MUTED);

    char sbox[16];
    if (g_snap.active_slot > 0) {
        scpy(sbox, "Slot ", (int)sizeof(sbox));
        scat_u32(sbox, (int)sizeof(sbox), (vu_u32)g_snap.active_slot);
    } else {
        scpy(sbox, "Primary", (int)sizeof(sbox));
    }
    ag_panel(196, 269, 80, 18, AG_WELL, AG_ACCENT);
    ag_text(204, 275, sbox, AG_ACCENT);

    ag_text_clip(14, 294, 264, "Boot menu keys: [0] Primary  [1]-[3] Slot", AG_TEXT);
    if (g_snap.vku_present) {
        char vk[56], vsz[16];
        fmt_bytes_short(vsz, (int)sizeof(vsz), g_snap.vku_size);
        scpy(vk, "Bundle: kernel-update.vku (", (int)sizeof(vk));
        scat(vk, (int)sizeof(vk), vsz);
        scat(vk, (int)sizeof(vk), ")");
        ag_text_clip(14, 308, 264, vk, AG_ACCENT2);
    } else {
        ag_text_clip(14, 308, 264, "sysupdate creates pre-update backup slot", AG_MUTED);
    }
    ag_text_clip(14, 322, 264, "Keys: A/D select slot  Enter print cmd", AG_MUTED);

    /* Bottom Right: Quick Snapshot & SysUpdate Command Reference */
    ag_panel(290, 244, 344, 94, AG_PANEL, AG_BORDER);
    ag_text(298, 251, "QUICK COMMAND REFERENCE (CLICK TO PRINT)", AG_ACCENT2);
    ag_rect(296, 263, 332, 1, AG_BORDER);

    int slot_num = g_snap_sel + 1;
    char cmd_ver[32], cmd_rb[32];
    scpy(cmd_ver, "snapshot verify ", (int)sizeof(cmd_ver));
    scat_u32(cmd_ver, (int)sizeof(cmd_ver), (vu_u32)slot_num);
    scpy(cmd_rb, "snapshot rollback ", (int)sizeof(cmd_rb));
    scat_u32(cmd_rb, (int)sizeof(cmd_rb), (vu_u32)slot_num);

    const char *menu_cmd = g_snap.menu_enabled ? "snapshot menu off" : "snapshot menu on";
    const char *upd_cmd = "sysupdate apply /share/repo/kernel-update.vku";

    if (draw_cmd_btn(298, 268, 162, 19, "snapshot create baseline", AG_OK, clicked, mx, my))
        emit_command_snippet("snapshot create baseline", now_ms);
    if (draw_cmd_btn(466, 268, 160, 19, cmd_rb, AG_WARN, clicked, mx, my))
        emit_command_snippet(cmd_rb, now_ms);

    if (draw_cmd_btn(298, 291, 162, 19, cmd_ver, AG_ACCENT, clicked, mx, my))
        emit_command_snippet(cmd_ver, now_ms);
    if (draw_cmd_btn(466, 291, 160, 19, menu_cmd, AG_ACCENT2, clicked, mx, my))
        emit_command_snippet(menu_cmd, now_ms);

    if (draw_cmd_btn(298, 314, 224, 19, "sysupdate apply .../kernel-update.vku",
                     0xf472b6u, clicked, mx, my))
        emit_command_snippet(upd_cmd, now_ms);
    if (draw_cmd_btn(528, 314, 98, 19, "snapshot list", AG_ACCENT, clicked, mx, my))
        emit_command_snippet("snapshot list", now_ms);
}

/* =========================================================================
 * Full Frame Renderer (Chrome + Active Tab + Statusbar)
 * ========================================================================= */

static void render_frame(int clicked, int mx, int my, long now_ms, int *quit_out) {
    ag_clear(AG_BG);

    /* Top Status Pill */
    char top_pill[40];
    if (g_repo_updates > 0) {
        scat_u32((top_pill[0] = 0, top_pill), (int)sizeof(top_pill), (vu_u32)g_repo_updates);
        scat(top_pill, (int)sizeof(top_pill), " Update");
        if (g_repo_updates > 1) scat(top_pill, (int)sizeof(top_pill), "s");
        scat(top_pill, (int)sizeof(top_pill), " | Slot ");
        scat_u32(top_pill, (int)sizeof(top_pill), (vu_u32)g_snap.active_slot);
    } else {
        scpy(top_pill, "Slot ", (int)sizeof(top_pill));
        scat_u32(top_pill, (int)sizeof(top_pill), (vu_u32)g_snap.active_slot);
        scat(top_pill, (int)sizeof(top_pill), " | ");
        scat_u32(top_pill, (int)sizeof(top_pill), (vu_u32)g_snap.valid_count);
        scat(top_pill, (int)sizeof(top_pill), "/3 Snaps");
    }

    ag_topbar("VibeUpdate", "Software Center & Rollback", top_pill);

    /* Tab Strip & Actions */
    ag_rect(0, 24, AG_W, 24, AG_PANEL);
    ag_rect(0, 47, AG_W, 1, AG_BORDER);

    char t1[32], t2[32], t3[32];
    scpy(t1, "1 Installed (", (int)sizeof(t1));
    scat_u32(t1, (int)sizeof(t1), (vu_u32)g_installed_count);
    scat(t1, (int)sizeof(t1), ")");

    scpy(t2, "2 Repo & Updates (", (int)sizeof(t2));
    scat_u32(t2, (int)sizeof(t2), (vu_u32)g_repo_count);
    scat(t2, (int)sizeof(t2), ")");

    scpy(t3, "3 Snapshots & Boot (", (int)sizeof(t3));
    scat_u32(t3, (int)sizeof(t3), (vu_u32)g_snap.valid_count);
    scat(t3, (int)sizeof(t3), "/3)");

    if (ag_button(6, 27, 152, 18, t1, g_tab == TAB_INSTALLED,
                  AG_ACCENT, clicked, mx, my)) {
        g_tab = TAB_INSTALLED;
        update_default_cmd();
    }
    if (ag_button(162, 27, 174, 18, t2, g_tab == TAB_REPO,
                  g_repo_updates > 0 ? AG_WARN : AG_OK, clicked, mx, my)) {
        g_tab = TAB_REPO;
        update_default_cmd();
    }
    if (ag_button(340, 27, 180, 18, t3, g_tab == TAB_SNAPSHOTS,
                  AG_ACCENT2, clicked, mx, my)) {
        g_tab = TAB_SNAPSHOTS;
        update_default_cmd();
    }
    if (ag_button(524, 27, 62, 18, "R Refresh", 0, AG_ACCENT, clicked, mx, my)) {
        refresh_all_data();
        set_toast("Refreshed /proc/vpkg, /proc/snapshots & repo", now_ms);
    }
    if (ag_button(590, 27, 44, 18, "Q Exit", 0, AG_DANGER, clicked, mx, my)) {
        if (quit_out) *quit_out = 1;
    }

    /* Active Tab Body */
    if (g_tab == TAB_INSTALLED) {
        render_tab_installed(clicked, mx, my, now_ms);
    } else if (g_tab == TAB_REPO) {
        render_tab_repo(clicked, mx, my, now_ms);
    } else {
        render_tab_snapshots(clicked, mx, my, now_ms);
    }

    /* Bottom Status Bar */
    const char *left = "1-3/Tab: Views  W/S: Nav  F: Filter  R: Refresh  Enter: Cmd  Q/Esc: Exit";
    if (g_toast[0] && now_ms <= g_toast_until_ms) {
        left = g_toast;
    }
    char right[40];
    scpy(right, g_sys.os_name, (int)sizeof(right));
    if (g_sys.rtc_date[0]) {
        scat(right, (int)sizeof(right), " ");
        scat(right, (int)sizeof(right), g_sys.rtc_date);
    }
    ag_statusbar(left, right);
    if (g_toast[0] && now_ms <= g_toast_until_ms) {
        ag_rect(0, AG_H - 18, 4, 18, AG_OK);
    }
}

/* =========================================================================
 * Navigation Helpers
 * ========================================================================= */

static void nav_move(int delta) {
    if (g_tab == TAB_INSTALLED && g_inst_fcount > 0) {
        g_inst_sel = ag_clamp(g_inst_sel + delta, 0, g_inst_fcount - 1);
        if (g_inst_sel < g_inst_scroll) g_inst_scroll = g_inst_sel;
        if (g_inst_sel >= g_inst_scroll + LIST_VISIBLE_ROWS)
            g_inst_scroll = g_inst_sel - LIST_VISIBLE_ROWS + 1;
    } else if (g_tab == TAB_REPO && g_repo_fcount > 0) {
        g_repo_sel = ag_clamp(g_repo_sel + delta, 0, g_repo_fcount - 1);
        if (g_repo_sel < g_repo_scroll) g_repo_scroll = g_repo_sel;
        if (g_repo_sel >= g_repo_scroll + LIST_VISIBLE_ROWS)
            g_repo_scroll = g_repo_sel - LIST_VISIBLE_ROWS + 1;
    } else if (g_tab == TAB_SNAPSHOTS) {
        g_snap_sel = (g_snap_sel + delta + SNAP_SLOT_COUNT * 4) % SNAP_SLOT_COUNT;
    }
    update_default_cmd();
}

/* =========================================================================
 * CLI --help & --self-test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("VibeUpdate - VibeOS Software Center, Package Manager & Snapshot Dashboard\n\n");
    vibe_print("Usage:\n");
    vibe_print("  vibeupdate [options]\n\n");
    vibe_print("Options:\n");
    vibe_print("  --help, -h         Show this help message\n");
    vibe_print("  --self-test        Verify parsers, render 3 tabs, write /home/user/vibeupdate-test.bmp\n");
    vibe_print("  --tab <1|2|3>      Open tab 1 (Installed), 2 (Repo & Updates), or 3 (Snapshots)\n\n");
    vibe_print("Live Data Sources:\n");
    vibe_print("  /proc/vpkg               Installed vpkg packages & CRC-32 integrity\n");
    vibe_print("  /proc/apps               Base AppFS /bin executables\n");
    vibe_print("  /share/repo/index.txt    Available & upgradable .vpkg/.vku catalog\n");
    vibe_print("  /proc/snapshots          Bootloader snapshot slots & rollback menu status\n");
    vibe_print("  /proc/sysinfo            Live kernel, memory, GPU, and filesystem metrics\n\n");
    vibe_print("Controls:\n");
    vibe_print("  1 / 2 / 3 / Tab    Switch tabs\n");
    vibe_print("  W/S or K/J         Move selection up/down (Tabs 1 & 2)\n");
    vibe_print("  A/D or H/L         Select snapshot slot 1-3 (Tab 3)\n");
    vibe_print("  [ / ] or P / N     Previous / next page\n");
    vibe_print("  F / R / U          Cycle filter / Refresh live data / Upgrade all helper\n");
    vibe_print("  Enter / C          Print selected terminal command helper\n");
    vibe_print("  Q / Esc            Quit cleanly\n");
}

static int init_offscreen(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return ensure_read_buf();
}

static int verify_parsers_selftest(void) {
    /* 1. Verify semantic version comparator */
    if (compare_versions("1.2.0", "1.1.9") <= 0 ||
        compare_versions("1.10.0", "1.2.0") <= 0 ||
        compare_versions("2.0", "2.0") != 0 ||
        compare_versions("0.3.0", "0.3.1") >= 0) {
        return 0;
    }

    /* 2. Verify /proc/vpkg line parsing (exact VPKGDB01 key=value & pipe formats) */
    char vline[160];
    struct InstalledPkg ip;
    scpy(vline,
         "pkg=vhello version=1.0.0 category=utility bytes=12345 lba=147000 crc=a1b2c3d4 source=vpkg",
         (int)sizeof(vline));
    if (!parse_vpkg_line(vline, &ip) || vu_strcmp(ip.name, "vhello") != 0 ||
        vu_strcmp(ip.version, "1.0.0") != 0 || ip.size != 12345u ||
        ip.lba != 147000u || vu_strcmp(ip.crc_hex, "a1b2c3d4") != 0 ||
        ip.crc_state != CRC_OK) {
        return 0;
    }

    /* 3. Verify /share/repo/index.txt canonical 7-column VPKG0001 line parsing */
    char rline[160];
    struct RepoPkg rp;
    scpy(rline,
         "vhash|1.0.0|utility|8192|vhello|vhash.vpkg|SHA-256 and CRC-32 toolkit",
         (int)sizeof(rline));
    if (!parse_repo_line(rline, &rp) || vu_strcmp(rp.name, "vhash") != 0 ||
        vu_strcmp(rp.version, "1.0.0") != 0 || rp.size != 8192u ||
        vu_strcmp(rp.depends, "vhello") != 0 ||
        vu_strcmp(rp.file_path, "/share/repo/vhash.vpkg") != 0 ||
        vu_strcmp(rp.desc, "SHA-256 and CRC-32 toolkit") != 0) {
        return 0;
    }

    /* 4. Verify /proc/snapshots parser */
    char sbuf[256];
    struct SnapState ss;
    scpy(sbuf,
         "active_slot=1\nbooted_slot=1\nmenu=on\nmenu_timeout=5\n"
         "slot 1 valid baseline 0.3.0 512 cafebabe\n"
         "slot 2 empty\n",
         (int)sizeof(sbuf));
    parse_snapshots_text(sbuf, &ss);
    if (ss.active_slot != 1 || ss.booted_slot != 1 || !ss.menu_enabled ||
        !ss.slots[0].valid || vu_strcmp(ss.slots[0].label, "baseline") != 0 ||
        ss.slots[1].valid) {
        return 0;
    }
    return 1;
}

static unsigned count_non_bg_pixels(void) {
    unsigned non_bg = 0u;
    for (int i = 0; i < AG_W * AG_H; i += 7) {
        if (ag_fb[i] != AG_BG) ++non_bg;
    }
    return non_bg;
}

static int run_self_test(void) {
    if (!verify_parsers_selftest()) {
        vibe_print("vibeupdate: FAIL parser unit checks\n");
        return 1;
    }

    if (init_offscreen() < 0) {
        vibe_print("vibeupdate: FAIL offscreen alloc\n");
        return 1;
    }

    refresh_all_data();

    /* Render all 3 tabs offscreen (3 -> 2 -> 1) and verify each is non-blank */
    int quit_dummy = 0;
    for (int t = TAB_SNAPSHOTS; t >= TAB_INSTALLED; --t) {
        g_tab = t;
        update_default_cmd();
        render_frame(0, -1, -1, 0, &quit_dummy);
        if (count_non_bg_pixels() < 4000u) {
            vibe_print("vibeupdate: FAIL blank rendered tab\n");
            return 1;
        }
    }

    const char *out_path = "/home/user/vibeupdate-test.bmp";
    long rc = ag_save_bmp_region(out_path, 0, 0, AG_W, AG_H);
    if (rc < 0) {
        if (rc == -VIBE_EEXIST) {
            if (vibe_file_size(out_path) < 54) {
                vibe_print("vibeupdate: FAIL existing BMP invalid\n");
                return 1;
            }
        } else {
            vibe_print("vibeupdate: FAIL save BMP\n");
            return 1;
        }
    }

    vibe_print("vibeupdate: OK\n");
    return 0;
}

/* =========================================================================
 * Interactive 640x360 Graphical Event Loop
 * ========================================================================= */

static int run_gui(int start_tab) {
    if (ag_init() < 0 || ensure_read_buf() < 0) {
        vibe_print("vibeupdate: cannot open 640x360 canvas.\n");
        return 1;
    }

    g_tab = ag_clamp(start_tab, TAB_INSTALLED, TAB_SNAPSHOTS);
    refresh_all_data();

    int running = 1;
    int dirty = 1;
    long last_present_ms = 0;

    while (running) {
        long now = vibe_clock_ms();

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            dirty = 1;
            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k == '1') {
                g_tab = TAB_INSTALLED;
                update_default_cmd();
            } else if (k == '2') {
                g_tab = TAB_REPO;
                update_default_cmd();
            } else if (k == '3') {
                g_tab = TAB_SNAPSHOTS;
                update_default_cmd();
            } else if (k == '\t') {
                g_tab = (g_tab + 1) % TAB_COUNT;
                update_default_cmd();
            } else if (k == 'w' || k == 'W' || k == 'k' || k == 'K') {
                nav_move(-1);
            } else if (k == 's' || k == 'S' || k == 'j' || k == 'J') {
                nav_move(1);
            } else if (k == 'a' || k == 'A' || k == 'h' || k == 'H') {
                if (g_tab == TAB_SNAPSHOTS) nav_move(-1);
                else nav_move(-LIST_VISIBLE_ROWS);
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                if (g_tab == TAB_SNAPSHOTS) nav_move(1);
                else nav_move(LIST_VISIBLE_ROWS);
            } else if (k == '[' || k == 'p' || k == 'P') {
                nav_move(-LIST_VISIBLE_ROWS);
            } else if (k == ']' || k == 'n' || k == 'N') {
                nav_move(LIST_VISIBLE_ROWS);
            } else if (k == 'f' || k == 'F') {
                if (g_tab == TAB_INSTALLED) {
                    g_inst_filter = (g_inst_filter + 1) % IFILT_COUNT;
                    rebuild_inst_filter();
                    update_default_cmd();
                } else if (g_tab == TAB_REPO) {
                    g_repo_filter = (g_repo_filter + 1) % RFILT_COUNT;
                    rebuild_repo_filter();
                    update_default_cmd();
                }
            } else if (k == 'r' || k == 'R') {
                refresh_all_data();
                set_toast("Refreshed /proc/vpkg, /proc/snapshots & repo", now);
            } else if (k == 'u' || k == 'U') {
                emit_command_snippet("vpkg upgrade all", now);
            } else if (k == '\n' || k == '\r' || k == 'c' || k == 'C') {
                emit_command_snippet(g_cmd_preview, now);
            }
        }
        if (!running) break;

        /* Drain mouse click queue */
        for (;;) {
            long ev = vibe_click();
            if (ev < 0) { running = 0; break; }
            if (ev == 0) break;

            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            int quit_req = 0;
            render_frame(1, mx, my, now, &quit_req);
            if (quit_req) {
                running = 0;
                break;
            }
            dirty = 1;
        }
        if (!running) break;

        if (dirty || (now - last_present_ms) >= 250) {
            ++g_anim_tick;
            int quit_req = 0;
            render_frame(0, -1, -1, now, &quit_req);
            if (quit_req || ag_present() < 0) {
                running = 0;
                break;
            }
            dirty = 0;
            last_present_ms = now;
        }

        vibe_sleep(20);
    }

    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    int start_tab = TAB_INSTALLED;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (vu_strcmp(arg, "--help") == 0 || vu_strcmp(arg, "-h") == 0) {
            print_help();
            return 0;
        }
        if (vu_strcmp(arg, "--self-test") == 0) {
            return run_self_test();
        }
        if (vu_strcmp(arg, "--tab") == 0 && i + 1 < argc) {
            const char *tv = argv[++i];
            if (vu_strcmp(tv, "1") == 0 || vu_stricmp(tv, "installed") == 0)
                start_tab = TAB_INSTALLED;
            else if (vu_strcmp(tv, "2") == 0 || vu_stricmp(tv, "repo") == 0 ||
                     vu_stricmp(tv, "updates") == 0)
                start_tab = TAB_REPO;
            else if (vu_strcmp(tv, "3") == 0 || vu_stricmp(tv, "snapshots") == 0 ||
                     vu_stricmp(tv, "boot") == 0)
                start_tab = TAB_SNAPSHOTS;
            else {
                vibe_print("vibeupdate: invalid --tab value (use 1, 2, or 3)\n");
                return 1;
            }
            continue;
        }
        vibe_print("vibeupdate: unknown option: ");
        vibe_print(arg);
        vibe_print("\n\n");
        print_help();
        return 1;
    }

    return run_gui(start_tab);
}
