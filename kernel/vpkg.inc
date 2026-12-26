/* VibeOS Dedicated Package Management System (vpkg)
 *
 * Persistent 10 MiB writable on-disk Package Store & AppFS /bin/ overlay.
 * Disk layout (unoccupied zone between Snapshot end LBA 166,100 and DOOM saves LBA 196,608):
 *   - VPKG_DB_LBA   = 168000 (4 sectors = 2 KiB: VPKGDB01 header + 16 package records, CRC-32 verified)
 *   - VPKG_DATA_LBA = 168008..188415 (20,408 sectors = ~9.96 MiB contiguous binary pool)
 *
 * Binary package format (.vpkg):
 *   - 256-byte VPKG0001 header (IEEE CRC-32 verified over first 252 bytes)
 *   - 64..524288 byte ELF64 x86-64 payload (IEEE CRC-32 verified)
 *
 * Design invariants:
 *   - Freestanding -m32 -std=gnu99 -Wall -Wextra -Werror, zero libc, zero 64-bit divmod.
 *   - Static BSS strictly <= 8 KiB (~2.2 KiB actual).
 *   - Unformatted (all-zero) disk initializes clean empty in-memory DB without touching disk.
 *   - Copy-on-write extent allocation during upgrades; full rollback on disk I/O errors.
 */
#include "appfs.h"

static void term_print(const char *s);
static void term_println(const char *s);
static void term_putc(char c);

#define VPKG_DB_LBA          168000u
#define VPKG_DB_SECTORS      4u
#define VPKG_DATA_LBA        168008u
#define VPKG_DATA_SECTORS    20408u
#define VPKG_DATA_END_LBA    (VPKG_DATA_LBA + VPKG_DATA_SECTORS) /* 188416u (inclusive end 188415) */

#define VPKG_MAX_PKGS        16
#define VPKG_MAX_PAYLOAD     524288u /* 512 KiB maximum ELF64 package payload */
#define VPKG_MIN_PAYLOAD     64u     /* Minimum ELF64 header size */

#define VPKG_NAME_MAX        24
#define VPKG_VER_MAX         16
#define VPKG_CAT_MAX         16
#define VPKG_DEP_MAX         32
#define VPKG_SUM_MAX         96

#define VPKG_REC_CAT_MAX     12
#define VPKG_REC_DEP_MAX     18
#define VPKG_REC_SUM_MAX     40

#define VPKG_FLAG_FROM_REPO  (1u << 0)
#define VPKG_FLAG_OVERRIDE   (1u << 1)

enum VpkgError {
    VPKG_OK              =  0,
    VPKG_ERR_INVALID     = -1,
    VPKG_ERR_HDR_CRC     = -2,
    VPKG_ERR_ELF         = -3,
    VPKG_ERR_PAYLOAD_CRC = -4,
    VPKG_ERR_TOO_LARGE   = -5,
    VPKG_ERR_EXISTS      = -6,
    VPKG_ERR_FULL        = -7,
    VPKG_ERR_NO_SPACE    = -8,
    VPKG_ERR_DEPENDS     = -9,
    VPKG_ERR_IO          = -10,
    VPKG_ERR_NOT_FOUND   = -11,
    VPKG_ERR_BASE_PKG    = -12,
    VPKG_ERR_DB_CORRUPT  = -13,
    VPKG_ERR_IN_USE      = -14
};

/* On-disk / wire .vpkg 256-byte package header ("VPKG0001"). */
struct VpkgHeader {
    char magic[8];               /* "VPKG0001" */
    char name[VPKG_NAME_MAX];    /* lowercase [a-z0-9_-], NUL-terminated */
    char version[VPKG_VER_MAX];  /* e.g. "1.0.0", NUL-terminated */
    char category[VPKG_CAT_MAX]; /* e.g. "utility", NUL-terminated */
    char depends[VPKG_DEP_MAX];  /* comma-separated deps or "", NUL-terminated */
    char summary[VPKG_SUM_MAX];  /* human summary, NUL-terminated */
    u32  payload_bytes;          /* 64..524288 bytes, must start with \x7fELF (ELF64 LE) */
    u32  payload_crc32;          /* IEEE CRC-32 of payload */
    u8   reserved[52];           /* must be 0 in VPKG0001 */
    u32  header_crc32;           /* IEEE CRC-32 of bytes [0..251] */
};

/* On-disk installed package metadata record (124 bytes, 4-byte aligned). */
struct VpkgRecord {
    u32  payload_lba;            /* absolute LBA in [VPKG_DATA_LBA, VPKG_DATA_END_LBA) */
    u32  payload_bytes;          /* 64..524288 */
    u32  payload_crc32;          /* IEEE CRC-32 of payload */
    u8   used;                   /* 0 = free, 1 = active */
    u8   flags;                  /* VPKG_FLAG_* */
    char name[VPKG_NAME_MAX];
    char version[VPKG_VER_MAX];
    char category[VPKG_REC_CAT_MAX];
    char depends[VPKG_REC_DEP_MAX];
    char summary[VPKG_REC_SUM_MAX];
};

/* On-disk 64-byte package database header ("VPKGDB01"). */
struct VpkgDbHeader {
    char magic[8];               /* "VPKGDB01" */
    u32  version;                /* 1 */
    u32  count;                  /* active records 0..16 */
    u32  generation;             /* monotonic commit counter */
    u32  data_lba;               /* VPKG_DATA_LBA (168008) */
    u32  data_sectors;           /* VPKG_DATA_SECTORS (20408) */
    u8   reserved[32];           /* 0 */
    u32  db_crc32;               /* IEEE CRC-32 over hdr[0..59] + records[0..15] */
};

/* Complete 4-sector (2048-byte) on-disk package database. */
struct VpkgDb {
    struct VpkgDbHeader hdr;
    struct VpkgRecord   records[VPKG_MAX_PKGS];
};

_Static_assert(sizeof(struct VpkgHeader) == 256u, "VpkgHeader must be 256 bytes");
_Static_assert(sizeof(struct VpkgDbHeader) == 64u, "VpkgDbHeader must be 64 bytes");
_Static_assert(sizeof(struct VpkgRecord) == 124u, "VpkgRecord must be 124 bytes");
_Static_assert(sizeof(struct VpkgDb) == VPKG_DB_SECTORS * 512u, "VpkgDb must be 2048 bytes (4 sectors)");

/* Static kernel state (strictly <= 8 KiB BSS budget; actual ~2.2 KiB). */
static struct VpkgDb vpkg_db;
static int vpkg_initialized;
static int vpkg_disk_formatted;
static int vpkg_db_corrupt;
static int vpkg_last_err;
static char vpkg_last_msg[128];

_Static_assert(sizeof(vpkg_db) + sizeof(vpkg_last_msg) + 64u <= 8192u,
               "vpkg static BSS must stay within 8 KiB budget");

/* ------------------------------------------------------------------------- */
/* Low-level helpers (CRC-32, strings, validation, versioning)               */
/* ------------------------------------------------------------------------- */

#ifdef FSCK_BAD_TYPE
static u32 vpkg_crc32(u32 prev, const void *data, u32 len)
{
    return vibe_crc32(prev, data, len);
}
#else
static u32 vpkg_crc32(u32 prev, const void *data, u32 len)
{
    static const u32 table[16] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu
    };
    const u8 *p = (const u8 *)data;
    u32 crc = ~prev;
    while (len--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ table[crc & 15u];
        crc = (crc >> 4) ^ table[crc & 15u];
    }
    return ~crc;
}
#endif

static void vpkg_set_err(int err, const char *msg)
{
    vpkg_last_err = err;
    str_copy(vpkg_last_msg, msg ? msg : "", (int)sizeof(vpkg_last_msg));
}

static void vpkg_set_err2(int err, const char *prefix, const char *detail)
{
    vpkg_last_err = err;
    str_copy(vpkg_last_msg, prefix ? prefix : "", (int)sizeof(vpkg_last_msg));
    if (detail && detail[0]) append_str(vpkg_last_msg, (int)sizeof(vpkg_last_msg), detail);
}

static __attribute__((unused)) const char *vpkg_strerror(int err)
{
    switch (err) {
    case VPKG_OK:              return "ok";
    case VPKG_ERR_INVALID:     return "invalid package or argument";
    case VPKG_ERR_HDR_CRC:     return "header CRC-32 mismatch";
    case VPKG_ERR_ELF:         return "payload is not a valid ELF64 binary";
    case VPKG_ERR_PAYLOAD_CRC: return "payload CRC-32 mismatch";
    case VPKG_ERR_TOO_LARGE:   return "payload size out of range (64 B..512 KiB)";
    case VPKG_ERR_EXISTS:      return "package already installed";
    case VPKG_ERR_FULL:        return "package store full (max 16 packages)";
    case VPKG_ERR_NO_SPACE:    return "insufficient space in package data pool";
    case VPKG_ERR_DEPENDS:     return "missing dependency";
    case VPKG_ERR_IO:          return "disk I/O error";
    case VPKG_ERR_NOT_FOUND:   return "package or file not found";
    case VPKG_ERR_BASE_PKG:    return "cannot remove read-only base AppFS package";
    case VPKG_ERR_DB_CORRUPT:  return "package database corrupt";
    case VPKG_ERR_IN_USE:      return "required by another installed package";
    default:                   return "unknown error";
    }
}

static void vpkg_append_hex32(char *dst, int cap, u32 val)
{
    static const char hex[] = "0123456789abcdef";
    char tmp[9];
    if (cap <= 0) return;
    for (int i = 7; i >= 0; i--) {
        tmp[i] = hex[val & 15u];
        val >>= 4;
    }
    tmp[8] = 0;
    append_str(dst, cap, tmp);
}

static u32 vpkg_sectors_for(u32 bytes)
{
    return (bytes + 511u) / 512u;
}

static int vpkg_mem_eq(const void *a, const void *b, u32 n)
{
    const u8 *pa = (const u8 *)a;
    const u8 *pb = (const u8 *)b;
    for (u32 i = 0; i < n; i++) {
        if (pa[i] != pb[i]) return 0;
    }
    return 1;
}

static int vpkg_mem_zero(const void *buf, u32 n)
{
    const u8 *p = (const u8 *)buf;
    for (u32 i = 0; i < n; i++) {
        if (p[i] != 0) return 0;
    }
    return 1;
}

static char vpkg_lower_char(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
}

static int vpkg_str_eq_exact(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int vpkg_contains_ci(const char *hay, const char *needle)
{
    if (!needle || !needle[0]) return 1;
    if (!hay) return 0;
    int hlen = k_strlen(hay);
    int nlen = k_strlen(needle);
    if (nlen > hlen) return 0;
    for (int i = 0; i <= hlen - nlen; i++) {
        int match = 1;
        for (int j = 0; j < nlen; j++) {
            if (upper_char(hay[i + j]) != upper_char(needle[j])) {
                match = 0;
                break;
            }
        }
        if (match) return 1;
    }
    return 0;
}

static int vpkg_has_suffix_ci(const char *s, const char *suffix)
{
    if (!s || !suffix) return 0;
    int slen = k_strlen(s);
    int tlen = k_strlen(suffix);
    if (slen < tlen) return 0;
    return str_eq_ci(s + slen - tlen, suffix);
}

static int vpkg_valid_name(const char *s)
{
    if (!s || !s[0]) return 0;
    int len = 0;
    for (int i = 0; i < VPKG_NAME_MAX; i++) {
        char c = s[i];
        if (!c) {
            len = i;
            break;
        }
        int is_alnum = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9');
        int is_punct = (c == '-' || c == '_');
        if (i == 0 && !is_alnum) return 0;
        if (!is_alnum && !is_punct) return 0;
    }
    return len >= 1 && len < VPKG_NAME_MAX;
}

/* Normalizes "name", "/bin/name", "NAME", or "/BIN/NAME" into lowercase package name.
 * Any other leading-slash path (e.g. "/home/user/foo") is rejected. */
static int vpkg_normalize_name(const char *input, char *out, int cap)
{
    if (!input || !input[0] || !out || cap < VPKG_NAME_MAX) return 0;
    const char *p = input;
    if (p[0] == '/') {
        if (vpkg_lower_char(p[1]) != 'b' || vpkg_lower_char(p[2]) != 'i' ||
            vpkg_lower_char(p[3]) != 'n' || p[4] != '/') {
            return 0;
        }
        p += 5;
    }
    int n = 0;
    while (*p) {
        if (n >= VPKG_NAME_MAX - 1) return 0;
        out[n++] = vpkg_lower_char(*p++);
    }
    out[n] = 0;
    return vpkg_valid_name(out);
}

static int vpkg_valid_ascii_field(const char *buf, int cap, int allow_empty)
{
    int len = -1;
    for (int i = 0; i < cap; i++) {
        u8 c = (u8)buf[i];
        if (c == 0) {
            len = i;
            break;
        }
        if (c < 32u || c > 126u) return 0;
    }
    if (len < 0) return 0;
    if (!allow_empty && len == 0) return 0;
    return 1;
}

static int vpkg_valid_elf64_prefix(const u8 *buf, u32 len)
{
    return buf != NULL && len >= VPKG_MIN_PAYLOAD &&
           buf[0] == 0x7fu && buf[1] == 'E' && buf[2] == 'L' && buf[3] == 'F' &&
           buf[4] == 2u && buf[5] == 1u;
}

/* Numeric semver-aware comparison: returns <0 if a<b, 0 if a==b, >0 if a>b. */
static int vpkg_cmp_version(const char *a, const char *b)
{
    if (!a) a = "";
    if (!b) b = "";
    while (*a || *b) {
        if ((*a >= '0' && *a <= '9') && (*b >= '0' && *b <= '9')) {
            u32 va = 0, vb = 0;
            while (*a >= '0' && *a <= '9') {
                if (va < 400000000u) va = va * 10u + (u32)(*a - '0');
                a++;
            }
            while (*b >= '0' && *b <= '9') {
                if (vb < 400000000u) vb = vb * 10u + (u32)(*b - '0');
                b++;
            }
            if (va != vb) return (va < vb) ? -1 : 1;
        } else {
            u8 ca = (u8)*a;
            u8 cb = (u8)*b;
            if (ca != cb) return (ca < cb) ? -1 : 1;
            if (ca == 0) break;
            a++;
            b++;
        }
    }
    return 0;
}

static int vpkg_parse_u32(const char *s, u32 *out)
{
    if (!s || !s[0] || !out) return 0;
    u32 val = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        u32 digit = (u32)(s[i] - '0');
        if (val > (0xffffffffu - digit) / 10u) return 0;
        val = val * 10u + digit;
    }
    *out = val;
    return 1;
}

static int vpkg_base_bin_open(const char *name, AppFile *out)
{
    char path[VPKG_NAME_MAX + 8];
    str_copy(path, "/bin/", (int)sizeof(path));
    append_str(path, (int)sizeof(path), name);
    return appfs_open(path, out);
}

static u32 vpkg_count_base_bins(void)
{
    u32 total = appfs_count();
    u32 bins = 0;
    for (u32 i = 0; i < total; i++) {
        AppFile app;
        if (!appfs_entry(i, &app)) break;
        if (app.path[0] == '/' && app.path[1] == 'b' && app.path[2] == 'i' &&
            app.path[3] == 'n' && app.path[4] == '/' && app.path[5] != 0) {
            bins++;
        }
    }
    return bins;
}

/* ------------------------------------------------------------------------- */
/* On-disk DB validation, loading, saving & extent allocation                */
/* ------------------------------------------------------------------------- */

static u32 vpkg_db_compute_crc(const struct VpkgDb *db)
{
    u32 crc = vpkg_crc32(0u, &db->hdr, (u32)(sizeof(struct VpkgDbHeader) - 4u));
    return vpkg_crc32(crc, db->records, (u32)sizeof(db->records));
}

static void vpkg_db_reset_empty(void)
{
    k_memset(&vpkg_db, 0, sizeof(vpkg_db));
    k_memcpy(vpkg_db.hdr.magic, "VPKGDB01", 8u);
    vpkg_db.hdr.version = 1u;
    vpkg_db.hdr.count = 0u;
    vpkg_db.hdr.generation = 0u;
    vpkg_db.hdr.data_lba = VPKG_DATA_LBA;
    vpkg_db.hdr.data_sectors = VPKG_DATA_SECTORS;
    vpkg_db.hdr.db_crc32 = vpkg_db_compute_crc(&vpkg_db);
}

static int vpkg_db_validate(const struct VpkgDb *db)
{
    if (!vpkg_mem_eq(db->hdr.magic, "VPKGDB01", 8u)) return 0;
    if (db->hdr.version != 1u) return 0;
    if (db->hdr.data_lba != VPKG_DATA_LBA || db->hdr.data_sectors != VPKG_DATA_SECTORS) return 0;
    if (!vpkg_mem_zero(db->hdr.reserved, (u32)sizeof(db->hdr.reserved))) return 0;
    if (db->hdr.count > (u32)VPKG_MAX_PKGS) return 0;
    if (db->hdr.db_crc32 != vpkg_db_compute_crc(db)) return 0;

    u32 active = 0;
    u32 starts[VPKG_MAX_PKGS];
    u32 ends[VPKG_MAX_PKGS];

    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        const struct VpkgRecord *r = &db->records[i];
        if (!r->used) {
            if (!vpkg_mem_zero(r, (u32)sizeof(*r))) return 0;
            continue;
        }
        if (r->used != 1u) return 0;
        if (!vpkg_valid_name(r->name)) return 0;
        if (!vpkg_valid_ascii_field(r->version, VPKG_VER_MAX, 0)) return 0;
        if (!vpkg_valid_ascii_field(r->category, VPKG_REC_CAT_MAX, 0)) return 0;
        if (!vpkg_valid_ascii_field(r->depends, VPKG_REC_DEP_MAX, 1)) return 0;
        if (!vpkg_valid_ascii_field(r->summary, VPKG_REC_SUM_MAX, 1)) return 0;
        if (r->payload_bytes < VPKG_MIN_PAYLOAD || r->payload_bytes > VPKG_MAX_PAYLOAD) return 0;
        u32 secs = vpkg_sectors_for(r->payload_bytes);
        if (r->payload_lba < VPKG_DATA_LBA || r->payload_lba >= VPKG_DATA_END_LBA) return 0;
        if (secs == 0u || secs > VPKG_DATA_END_LBA - r->payload_lba) return 0;

        /* Reject duplicate names and overlapping data extents. */
        u32 r_start = r->payload_lba;
        u32 r_end = r->payload_lba + secs;
        for (int j = 0; j < i; j++) {
            if (db->records[j].used && vpkg_str_eq_exact(db->records[j].name, r->name))
                return 0;
        }
        for (u32 k = 0; k < active; k++) {
            if (r_start < ends[k] && starts[k] < r_end) return 0;
        }
        starts[active] = r_start;
        ends[active] = r_end;
        active++;
    }
    return active == db->hdr.count;
}

static int vpkg_db_commit(void)
{
    vpkg_db.hdr.db_crc32 = vpkg_db_compute_crc(&vpkg_db);
    const u8 *raw = (const u8 *)&vpkg_db;
    /* Write trailing record sectors 1..3 first, flush, then write header sector 0. */
    for (u32 s = 1u; s < VPKG_DB_SECTORS; s++) {
        if (!ata_write_data_sector(VPKG_DB_LBA + s, raw + s * 512u)) return 0;
    }
    if (!ata_flush()) return 0;
    if (!ata_write_sector(VPKG_DB_LBA, raw)) return 0;
    vpkg_disk_formatted = 1;
    vpkg_db_corrupt = 0;
    return 1;
}

/* Loads & validates VPKG_DB_LBA. If unformatted (all zeros), initializes a clean
 * empty in-memory DB without touching disk until the first package install. */
static __attribute__((unused)) int vpkg_init(void)
{
    u8 *raw = (u8 *)&vpkg_db;
    vpkg_disk_formatted = 0;
    vpkg_db_corrupt = 0;
    vpkg_set_err(VPKG_OK, "");

    for (u32 s = 0; s < VPKG_DB_SECTORS; s++) {
        if (!ata_read_sector(VPKG_DB_LBA + s, raw + s * 512u)) {
            vpkg_db_reset_empty();
            vpkg_db_corrupt = 1;
            vpkg_initialized = 1;
            vpkg_set_err(VPKG_ERR_IO, "failed to read package database sectors");
            serial_puts("vpkg: DB read error\n");
            return 0;
        }
    }

    if (vpkg_mem_zero(raw, (u32)sizeof(vpkg_db))) {
        vpkg_db_reset_empty();
        vpkg_disk_formatted = 0;
        vpkg_db_corrupt = 0;
        vpkg_initialized = 1;
        return 1;
    }

    if (!vpkg_db_validate(&vpkg_db)) {
        vpkg_db_reset_empty();
        vpkg_disk_formatted = 0;
        vpkg_db_corrupt = 1;
        vpkg_initialized = 1;
        vpkg_set_err(VPKG_ERR_DB_CORRUPT, "on-disk package database failed CRC/validation");
        serial_puts("vpkg: DB corrupt, running empty\n");
        return 0;
    }

    vpkg_disk_formatted = 1;
    vpkg_db_corrupt = 0;
    vpkg_initialized = 1;
    return 1;
}

static void vpkg_ensure_init(void)
{
    if (!vpkg_initialized) (void)vpkg_init();
}

static int vpkg_find_slot(const char *norm_name)
{
    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        if (vpkg_db.records[i].used && vpkg_str_eq_exact(vpkg_db.records[i].name, norm_name)) {
            return i;
        }
    }
    return -1;
}

static int vpkg_free_slot(void)
{
    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        if (!vpkg_db.records[i].used) return i;
    }
    return -1;
}

static u32 vpkg_used_sectors(void)
{
    u32 total = 0;
    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        if (vpkg_db.records[i].used) {
            total += vpkg_sectors_for(vpkg_db.records[i].payload_bytes);
        }
    }
    return total;
}

/* First-fit contiguous extent allocator over [VPKG_DATA_LBA, VPKG_DATA_END_LBA). */
static u32 vpkg_alloc_extent(u32 needed_sectors, int ignore_slot)
{
    if (needed_sectors == 0u || needed_sectors > VPKG_DATA_SECTORS) return 0u;

    u32 starts[VPKG_MAX_PKGS];
    u32 ends[VPKG_MAX_PKGS];
    int n = 0;

    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        if (i == ignore_slot || !vpkg_db.records[i].used) continue;
        u32 s = vpkg_db.records[i].payload_lba;
        u32 e = s + vpkg_sectors_for(vpkg_db.records[i].payload_bytes);
        int pos = n++;
        while (pos > 0 && starts[pos - 1] > s) {
            starts[pos] = starts[pos - 1];
            ends[pos] = ends[pos - 1];
            pos--;
        }
        starts[pos] = s;
        ends[pos] = e;
    }

    u32 cursor = VPKG_DATA_LBA;
    for (int i = 0; i < n; i++) {
        if (starts[i] > cursor && (starts[i] - cursor) >= needed_sectors) {
            return cursor;
        }
        if (ends[i] > cursor) cursor = ends[i];
    }
    if (VPKG_DATA_END_LBA > cursor && (VPKG_DATA_END_LBA - cursor) >= needed_sectors) {
        return cursor;
    }
    return 0u;
}

/* ------------------------------------------------------------------------- */
/* Overlay execution hooks                                                   */
/* ------------------------------------------------------------------------- */

static __attribute__((unused)) int vpkg_count(void)
{
    vpkg_ensure_init();
    return (int)vpkg_db.hdr.count;
}

static __attribute__((unused)) const struct VpkgRecord *vpkg_record_at(int slot)
{
    vpkg_ensure_init();
    if (slot < 0 || slot >= VPKG_MAX_PKGS || !vpkg_db.records[slot].used) return NULL;
    return &vpkg_db.records[slot];
}

/* Looks up <name> (stripping optional "/bin/" prefix) in the writable Package Store. */
static __attribute__((unused)) int vpkg_find_binary(const char *name, u32 *out_lba, u32 *out_bytes)
{
    char norm[VPKG_NAME_MAX];
    vpkg_ensure_init();
    if (!vpkg_normalize_name(name, norm, (int)sizeof(norm))) return 0;
    int slot = vpkg_find_slot(norm);
    if (slot < 0) return 0;
    if (out_lba) *out_lba = vpkg_db.records[slot].payload_lba;
    if (out_bytes) *out_bytes = vpkg_db.records[slot].payload_bytes;
    return 1;
}

static __attribute__((unused)) int vpkg_exists(const char *name)
{
    return vpkg_find_binary(name, NULL, NULL);
}

/* Reads & IEEE CRC-32-verifies an installed ELF64 binary directly from VPKG_DATA_LBA. */
static __attribute__((unused)) int vpkg_read_binary(const char *name, u8 *dst, u32 cap, u32 *out_bytes)
{
    char norm[VPKG_NAME_MAX];
    vpkg_ensure_init();
    if (!dst || !vpkg_normalize_name(name, norm, (int)sizeof(norm))) return 0;
    int slot = vpkg_find_slot(norm);
    if (slot < 0) return 0;

    const struct VpkgRecord *rec = &vpkg_db.records[slot];
    u32 size = rec->payload_bytes;
    if (size < VPKG_MIN_PAYLOAD || size > VPKG_MAX_PAYLOAD || size > cap) return 0;
    u32 sectors = vpkg_sectors_for(size);
    if (rec->payload_lba < VPKG_DATA_LBA || sectors > VPKG_DATA_END_LBA - rec->payload_lba) return 0;

    u8 sec[512];
    u32 crc = 0;
    for (u32 off = 0; off < size; off += 512u) {
        u32 chunk = (size - off < 512u) ? (size - off) : 512u;
        if (!ata_read_sector(rec->payload_lba + off / 512u, sec)) {
            k_memset(dst, 0, off);
            return 0;
        }
        k_memcpy(dst + off, sec, chunk);
        crc = vpkg_crc32(crc, sec, chunk);
    }

    if (crc != rec->payload_crc32 || !vpkg_valid_elf64_prefix(dst, size)) {
        k_memset(dst, 0, size);
        return 0;
    }
    if (out_bytes) *out_bytes = size;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Dependencies, header validation & streaming install                       */
/* ------------------------------------------------------------------------- */

static int vpkg_dep_satisfied(const char *dep)
{
    if (vpkg_find_slot(dep) >= 0) return 1;
    AppFile app;
    return vpkg_base_bin_open(dep, &app);
}

static int vpkg_dep_list_contains(const char *deps, const char *target)
{
    if (!deps || !deps[0] || !target || !target[0]) return 0;
    const char *p = deps;
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        if (!*p) break;
        char tok[VPKG_NAME_MAX];
        int n = 0;
        while (*p && *p != ',' && *p != ' ' && *p != '\t') {
            if (n < VPKG_NAME_MAX - 1) tok[n++] = vpkg_lower_char(*p);
            p++;
        }
        tok[n] = 0;
        if (vpkg_str_eq_exact(tok, target)) return 1;
        while (*p && *p != ',') p++;
    }
    return 0;
}

static int vpkg_check_depends(const char *depends, const char *self_name,
                              char *missing_out, int missing_cap)
{
    if (missing_out && missing_cap > 0) missing_out[0] = 0;
    if (!depends || !depends[0]) return 1;

    const char *p = depends;
    while (*p) {
        while (*p == ' ' || *p == ',' || *p == '\t') p++;
        if (!*p) break;
        char tok[VPKG_NAME_MAX];
        int n = 0;
        while (*p && *p != ',') {
            if (*p != ' ' && *p != '\t') {
                if (n >= VPKG_NAME_MAX - 1) {
                    if (missing_out) str_copy(missing_out, "invalid dependency name", missing_cap);
                    return 0;
                }
                tok[n++] = vpkg_lower_char(*p);
            } else {
                /* Reject embedded spaces inside a single dependency name. */
                const char *q = p;
                while (*q == ' ' || *q == '\t') q++;
                if (*q && *q != ',') {
                    if (missing_out) str_copy(missing_out, "invalid dependency syntax", missing_cap);
                    return 0;
                }
            }
            p++;
        }
        tok[n] = 0;
        if (!vpkg_valid_name(tok)) {
            if (missing_out) str_copy(missing_out, tok[0] ? tok : "invalid", missing_cap);
            return 0;
        }
        if (self_name && vpkg_str_eq_exact(tok, self_name)) {
            if (missing_out) str_copy(missing_out, tok, missing_cap);
            return 0;
        }
        if (!vpkg_dep_satisfied(tok)) {
            if (missing_out) str_copy(missing_out, tok, missing_cap);
            return 0;
        }
    }
    return 1;
}

static int vpkg_validate_header(const struct VpkgHeader *hdr, u32 total_len)
{
    if (!hdr || total_len < (u32)sizeof(struct VpkgHeader)) {
        vpkg_set_err(VPKG_ERR_INVALID, "package shorter than 256-byte header");
        return VPKG_ERR_INVALID;
    }
    if (!vpkg_mem_eq(hdr->magic, "VPKG0001", 8u)) {
        vpkg_set_err(VPKG_ERR_INVALID, "invalid package magic (expected VPKG0001)");
        return VPKG_ERR_INVALID;
    }
    u32 exp_crc = vpkg_crc32(0u, hdr, (u32)(sizeof(struct VpkgHeader) - 4u));
    if (hdr->header_crc32 != exp_crc) {
        vpkg_set_err(VPKG_ERR_HDR_CRC, "package header CRC-32 mismatch");
        return VPKG_ERR_HDR_CRC;
    }
    if (!vpkg_mem_zero(hdr->reserved, (u32)sizeof(hdr->reserved))) {
        vpkg_set_err(VPKG_ERR_INVALID, "non-zero reserved header bytes");
        return VPKG_ERR_INVALID;
    }
    if (!vpkg_valid_name(hdr->name)) {
        vpkg_set_err(VPKG_ERR_INVALID, "invalid package name in header");
        return VPKG_ERR_INVALID;
    }
    if (!vpkg_valid_ascii_field(hdr->version, VPKG_VER_MAX, 0)) {
        vpkg_set_err(VPKG_ERR_INVALID, "invalid package version in header");
        return VPKG_ERR_INVALID;
    }
    if (!vpkg_valid_ascii_field(hdr->category, VPKG_CAT_MAX, 0)) {
        vpkg_set_err(VPKG_ERR_INVALID, "invalid package category in header");
        return VPKG_ERR_INVALID;
    }
    if (!vpkg_valid_ascii_field(hdr->depends, VPKG_DEP_MAX, 1) ||
        k_strlen(hdr->depends) >= VPKG_REC_DEP_MAX) {
        vpkg_set_err(VPKG_ERR_INVALID, "invalid or overly long package depends field");
        return VPKG_ERR_INVALID;
    }
    if (!vpkg_valid_ascii_field(hdr->summary, VPKG_SUM_MAX, 1)) {
        vpkg_set_err(VPKG_ERR_INVALID, "invalid package summary in header");
        return VPKG_ERR_INVALID;
    }
    if (hdr->payload_bytes < VPKG_MIN_PAYLOAD || hdr->payload_bytes > VPKG_MAX_PAYLOAD) {
        vpkg_set_err(VPKG_ERR_TOO_LARGE, "payload size outside 64 B..512 KiB");
        return VPKG_ERR_TOO_LARGE;
    }
    if (total_len != (u32)sizeof(struct VpkgHeader) + hdr->payload_bytes) {
        vpkg_set_err(VPKG_ERR_INVALID, "package length does not match header payload_bytes");
        return VPKG_ERR_INVALID;
    }
    return VPKG_OK;
}

typedef int (*vpkg_stream_read_fn)(void *ctx, u32 offset, void *dst, u32 len);

struct VpkgMemReader {
    const u8 *buf;
    u32 len;
};

static int vpkg_mem_read(void *ctx, u32 offset, void *dst, u32 len)
{
    struct VpkgMemReader *r = (struct VpkgMemReader *)ctx;
    if (!r || !r->buf || offset > r->len || len > r->len - offset) return 0;
    if (len) k_memcpy(dst, r->buf + offset, len);
    return 1;
}

static int vpkg_appfs_read_cb(void *ctx, u32 offset, void *dst, u32 len)
{
    const AppFile *app = (const AppFile *)ctx;
    return appfs_read(app, offset, dst, len);
}

/* Streaming installer: supports full 512 KiB packages with only a 512-byte stack buffer. */
static int vpkg_install_stream(vpkg_stream_read_fn read_cb, void *ctx, u32 total_len,
                               int allow_upgrade, u8 source_flags,
                               int check_file_crc, u32 expected_file_crc,
                               char *installed_name_out, int installed_name_cap)
{
    vpkg_ensure_init();
    if (vpkg_db_corrupt) {
        vpkg_set_err(VPKG_ERR_DB_CORRUPT, "refusing write: on-disk package database is corrupt");
        return VPKG_ERR_DB_CORRUPT;
    }
    if (!read_cb || total_len < (u32)sizeof(struct VpkgHeader)) {
        vpkg_set_err(VPKG_ERR_INVALID, "empty or truncated package");
        return VPKG_ERR_INVALID;
    }

    struct VpkgHeader hdr;
    if (!read_cb(ctx, 0u, &hdr, (u32)sizeof(hdr))) {
        vpkg_set_err(VPKG_ERR_IO, "failed reading package header");
        return VPKG_ERR_IO;
    }

    int herr = vpkg_validate_header(&hdr, total_len);
    if (herr != VPKG_OK) return herr;

    /* Pass 1: Verify ELF64 prefix and exact IEEE CRC-32 of entire payload before touching disk. */
    u8 sec[512];
    u32 pay_crc = 0u;
    u32 file_crc = vpkg_crc32(0u, &hdr, (u32)sizeof(hdr));
    u32 payload_off = (u32)sizeof(hdr);

    for (u32 off = 0; off < hdr.payload_bytes; off += 512u) {
        u32 chunk = (hdr.payload_bytes - off < 512u) ? (hdr.payload_bytes - off) : 512u;
        if (!read_cb(ctx, payload_off + off, sec, chunk)) {
            vpkg_set_err(VPKG_ERR_IO, "failed reading package payload");
            return VPKG_ERR_IO;
        }
        if (off == 0u && !vpkg_valid_elf64_prefix(sec, chunk)) {
            vpkg_set_err(VPKG_ERR_ELF, "payload does not start with valid ELF64 magic");
            return VPKG_ERR_ELF;
        }
        pay_crc = vpkg_crc32(pay_crc, sec, chunk);
        file_crc = vpkg_crc32(file_crc, sec, chunk);
    }

    if (pay_crc != hdr.payload_crc32) {
        vpkg_set_err(VPKG_ERR_PAYLOAD_CRC, "payload CRC-32 verification failed");
        return VPKG_ERR_PAYLOAD_CRC;
    }
    if (check_file_crc && file_crc != expected_file_crc) {
        vpkg_set_err(VPKG_ERR_PAYLOAD_CRC, "AppFS container CRC-32 verification failed");
        return VPKG_ERR_PAYLOAD_CRC;
    }

    /* Check slot availability & upgrade permission. */
    int existing = vpkg_find_slot(hdr.name);
    if (existing >= 0 && !allow_upgrade) {
        vpkg_set_err2(VPKG_ERR_EXISTS, "already installed: ", hdr.name);
        return VPKG_ERR_EXISTS;
    }
    int slot = (existing >= 0) ? existing : vpkg_free_slot();
    if (slot < 0) {
        vpkg_set_err(VPKG_ERR_FULL, "maximum 16 packages installed");
        return VPKG_ERR_FULL;
    }

    /* Verify dependencies exist in vpkg DB or base AppFS /bin/. */
    char missing[VPKG_NAME_MAX + 8];
    if (!vpkg_check_depends(hdr.depends, hdr.name, missing, (int)sizeof(missing))) {
        vpkg_set_err2(VPKG_ERR_DEPENDS, "missing dependency: ", missing);
        return VPKG_ERR_DEPENDS;
    }

    /* Allocate data extent: prefer copy-on-write non-overlapping extent first. */
    u32 needed_sectors = vpkg_sectors_for(hdr.payload_bytes);
    u32 target_lba = vpkg_alloc_extent(needed_sectors, -1);
    if (target_lba == 0u && existing >= 0) {
        target_lba = vpkg_alloc_extent(needed_sectors, existing);
    }
    if (target_lba == 0u) {
        vpkg_set_err(VPKG_ERR_NO_SPACE, "no contiguous space in 10 MiB package pool");
        return VPKG_ERR_NO_SPACE;
    }

    /* Pass 2: Write payload sectors via ATA PIO, zero-padding the final partial sector. */
    u32 write_crc = 0u;
    for (u32 off = 0; off < hdr.payload_bytes; off += 512u) {
        u32 chunk = (hdr.payload_bytes - off < 512u) ? (hdr.payload_bytes - off) : 512u;
        if (chunk < 512u) k_memset(sec, 0, sizeof(sec));
        if (!read_cb(ctx, payload_off + off, sec, chunk)) {
            vpkg_set_err(VPKG_ERR_IO, "source read failed during install");
            return VPKG_ERR_IO;
        }
        write_crc = vpkg_crc32(write_crc, sec, chunk);
        if (!ata_write_data_sector(target_lba + off / 512u, sec)) {
            vpkg_set_err(VPKG_ERR_IO, "ATA write failed for package payload");
            return VPKG_ERR_IO;
        }
    }
    if (write_crc != hdr.payload_crc32) {
        vpkg_set_err(VPKG_ERR_PAYLOAD_CRC, "source payload changed during install");
        return VPKG_ERR_PAYLOAD_CRC;
    }
    if (!ata_flush()) {
        vpkg_set_err(VPKG_ERR_IO, "ATA flush failed after writing payload");
        return VPKG_ERR_IO;
    }

    /* Atomically update DB record with full rollback on commit failure. */
    struct VpkgDbHeader prev_hdr = vpkg_db.hdr;
    struct VpkgRecord prev_rec = vpkg_db.records[slot];
    AppFile base_app;
    u8 flags = source_flags;
    if (vpkg_base_bin_open(hdr.name, &base_app)) flags |= (u8)VPKG_FLAG_OVERRIDE;

    struct VpkgRecord *rec = &vpkg_db.records[slot];
    k_memset(rec, 0, sizeof(*rec));
    rec->used = 1u;
    rec->flags = flags;
    rec->payload_lba = target_lba;
    rec->payload_bytes = hdr.payload_bytes;
    rec->payload_crc32 = hdr.payload_crc32;
    str_copy(rec->name, hdr.name, (int)sizeof(rec->name));
    str_copy(rec->version, hdr.version, (int)sizeof(rec->version));
    str_copy(rec->category, hdr.category, (int)sizeof(rec->category));
    str_copy(rec->depends, hdr.depends, (int)sizeof(rec->depends));
    str_copy(rec->summary, hdr.summary, (int)sizeof(rec->summary));

    if (existing < 0) vpkg_db.hdr.count++;
    vpkg_db.hdr.generation++;

    if (!vpkg_db_commit()) {
        vpkg_db.hdr = prev_hdr;
        vpkg_db.records[slot] = prev_rec;
        vpkg_set_err(VPKG_ERR_IO, "failed committing package database to disk");
        return VPKG_ERR_IO;
    }

    if (installed_name_out && installed_name_cap > 0) {
        str_copy(installed_name_out, hdr.name, installed_name_cap);
    }
    vpkg_set_err(VPKG_OK, "");
    return VPKG_OK;
}

static __attribute__((unused)) int vpkg_install_buffer(const u8 *buf, u32 len, int allow_upgrade)
{
    struct VpkgMemReader mr;
    mr.buf = buf;
    mr.len = len;
    return vpkg_install_stream(vpkg_mem_read, &mr, len, allow_upgrade, 0u, 0, 0u, NULL, 0);
}

static int vpkg_install_path_ex(const char *path, int allow_upgrade,
                                char *installed_name_out, int installed_name_cap)
{
    if (!path || !path[0]) {
        vpkg_set_err(VPKG_ERR_INVALID, "empty package path");
        return VPKG_ERR_INVALID;
    }

    /* 1. Try VibeFS (e.g. /home/user/<name>.vpkg). */
    int node = fs_resolve(path);
    if (node >= 0) {
        if (!fs_is_file(node)) {
            vpkg_set_err2(VPKG_ERR_INVALID, "not a file: ", path);
            return VPKG_ERR_INVALID;
        }
        u32 size = 0;
        if (!fs_read_node(node, file_buf, FS_FILE_MAX, &size)) {
            vpkg_set_err2(VPKG_ERR_IO, "failed reading VibeFS file: ", path);
            return VPKG_ERR_IO;
        }
        struct VpkgMemReader mr;
        mr.buf = file_buf;
        mr.len = size;
        return vpkg_install_stream(vpkg_mem_read, &mr, size, allow_upgrade, 0u, 0, 0u,
                                   installed_name_out, installed_name_cap);
    }

    /* 2. Try AppFS (e.g. /share/repo/<name>.vpkg), streaming up to 512 KiB cleanly. */
    AppFile app;
    if (appfs_open(path, &app)) {
        return vpkg_install_stream(vpkg_appfs_read_cb, &app, app.size, allow_upgrade,
                                   (u8)VPKG_FLAG_FROM_REPO, 1, app.crc,
                                   installed_name_out, installed_name_cap);
    }

    vpkg_set_err2(VPKG_ERR_NOT_FOUND, "package file not found: ", path);
    return VPKG_ERR_NOT_FOUND;
}

static __attribute__((unused)) int vpkg_install_path(const char *path, int allow_upgrade)
{
    return vpkg_install_path_ex(path, allow_upgrade, NULL, 0);
}

/* ------------------------------------------------------------------------- */
/* Package removal & on-disk CRC-32 verification                             */
/* ------------------------------------------------------------------------- */

static __attribute__((unused)) int vpkg_remove(const char *name)
{
    char norm[VPKG_NAME_MAX];
    vpkg_ensure_init();
    if (vpkg_db_corrupt) {
        vpkg_set_err(VPKG_ERR_DB_CORRUPT, "refusing remove: on-disk package database is corrupt");
        return VPKG_ERR_DB_CORRUPT;
    }
    if (!vpkg_normalize_name(name, norm, (int)sizeof(norm))) {
        vpkg_set_err(VPKG_ERR_INVALID, "invalid package name");
        return VPKG_ERR_INVALID;
    }

    int slot = vpkg_find_slot(norm);
    AppFile base_app;
    int has_base = vpkg_base_bin_open(norm, &base_app);

    if (slot < 0) {
        if (has_base) {
            vpkg_set_err2(VPKG_ERR_BASE_PKG, "cannot remove read-only base AppFS package: ", norm);
            return VPKG_ERR_BASE_PKG;
        }
        vpkg_set_err2(VPKG_ERR_NOT_FOUND, "package not installed: ", norm);
        return VPKG_ERR_NOT_FOUND;
    }

    /* Refuse removing a non-base package if another installed package depends on it. */
    if (!has_base) {
        for (int i = 0; i < VPKG_MAX_PKGS; i++) {
            if (i == slot || !vpkg_db.records[i].used) continue;
            if (vpkg_dep_list_contains(vpkg_db.records[i].depends, norm)) {
                vpkg_set_err2(VPKG_ERR_IN_USE, "required by installed package: ",
                              vpkg_db.records[i].name);
                return VPKG_ERR_IN_USE;
            }
        }
    }

    struct VpkgDbHeader prev_hdr = vpkg_db.hdr;
    struct VpkgRecord prev_rec = vpkg_db.records[slot];

    k_memset(&vpkg_db.records[slot], 0, sizeof(vpkg_db.records[slot]));
    if (vpkg_db.hdr.count > 0u) vpkg_db.hdr.count--;
    vpkg_db.hdr.generation++;

    if (!vpkg_db_commit()) {
        vpkg_db.hdr = prev_hdr;
        vpkg_db.records[slot] = prev_rec;
        vpkg_set_err(VPKG_ERR_IO, "failed committing package database after remove");
        return VPKG_ERR_IO;
    }

    vpkg_set_err(VPKG_OK, "");
    return VPKG_OK;
}

static int vpkg_verify_slot(int slot, u32 *actual_crc_out)
{
    const struct VpkgRecord *rec = &vpkg_db.records[slot];
    u32 size = rec->payload_bytes;
    if (size < VPKG_MIN_PAYLOAD || size > VPKG_MAX_PAYLOAD) {
        vpkg_set_err2(VPKG_ERR_DB_CORRUPT, "invalid record size: ", rec->name);
        return VPKG_ERR_DB_CORRUPT;
    }
    u32 secs = vpkg_sectors_for(size);
    if (rec->payload_lba < VPKG_DATA_LBA || secs > VPKG_DATA_END_LBA - rec->payload_lba) {
        vpkg_set_err2(VPKG_ERR_DB_CORRUPT, "invalid record LBA: ", rec->name);
        return VPKG_ERR_DB_CORRUPT;
    }

    u8 sec[512];
    u32 crc = 0u;
    for (u32 off = 0; off < size; off += 512u) {
        u32 chunk = (size - off < 512u) ? (size - off) : 512u;
        if (!ata_read_sector(rec->payload_lba + off / 512u, sec)) {
            vpkg_set_err2(VPKG_ERR_IO, "disk read error verifying ", rec->name);
            return VPKG_ERR_IO;
        }
        if (off == 0u && !vpkg_valid_elf64_prefix(sec, chunk)) {
            vpkg_set_err2(VPKG_ERR_ELF, "corrupt ELF64 header in ", rec->name);
            return VPKG_ERR_ELF;
        }
        crc = vpkg_crc32(crc, sec, chunk);
    }
    if (actual_crc_out) *actual_crc_out = crc;
    if (crc != rec->payload_crc32) {
        vpkg_set_err2(VPKG_ERR_PAYLOAD_CRC, "CRC-32 mismatch in ", rec->name);
        return VPKG_ERR_PAYLOAD_CRC;
    }
    return VPKG_OK;
}

static __attribute__((unused)) int vpkg_verify(const char *name)
{
    char norm[VPKG_NAME_MAX];
    vpkg_ensure_init();
    if (!vpkg_normalize_name(name, norm, (int)sizeof(norm))) {
        vpkg_set_err(VPKG_ERR_INVALID, "invalid package name");
        return VPKG_ERR_INVALID;
    }
    int slot = vpkg_find_slot(norm);
    if (slot < 0) {
        vpkg_set_err2(VPKG_ERR_NOT_FOUND, "package not installed: ", norm);
        return VPKG_ERR_NOT_FOUND;
    }
    int rc = vpkg_verify_slot(slot, NULL);
    if (rc == VPKG_OK) vpkg_set_err(VPKG_OK, "");
    return rc;
}

/* Re-reads DB sectors and every installed package payload sector from disk, verifying CRC-32. */
static int vpkg_verify_all_ex(int verbose)
{
    vpkg_ensure_init();
    if (vpkg_db_corrupt) {
        vpkg_set_err(VPKG_ERR_DB_CORRUPT, "on-disk package database is corrupt");
        if (verbose) term_println("FAIL DB: on-disk package database is corrupt");
        return VPKG_ERR_DB_CORRUPT;
    }

    if (vpkg_disk_formatted) {
        const u8 *mem_raw = (const u8 *)&vpkg_db;
        u8 sec[512];
        u32 disk_crc = 0u;
        u32 stored_crc = 0u;
        for (u32 s = 0; s < VPKG_DB_SECTORS; s++) {
            if (!ata_read_sector(VPKG_DB_LBA + s, sec)) {
                vpkg_set_err(VPKG_ERR_IO, "failed reading DB sector during verify");
                if (verbose) term_println("FAIL DB: disk read error");
                return VPKG_ERR_IO;
            }
            if (!vpkg_mem_eq(sec, mem_raw + s * 512u, 512u)) {
                vpkg_set_err(VPKG_ERR_DB_CORRUPT, "on-disk DB differs from memory (corrupted)");
                if (verbose) term_println("FAIL DB: on-disk DB sector mismatch/corruption");
                return VPKG_ERR_DB_CORRUPT;
            }
            if (s == 0u) {
                k_memcpy(&stored_crc, sec + 60u, 4u);
                disk_crc = vpkg_crc32(0u, sec, 60u);
                disk_crc = vpkg_crc32(disk_crc, sec + 64u, 512u - 64u);
            } else {
                disk_crc = vpkg_crc32(disk_crc, sec, 512u);
            }
        }
        if (disk_crc != stored_crc) {
            vpkg_set_err(VPKG_ERR_DB_CORRUPT, "on-disk DB CRC-32 mismatch");
            if (verbose) term_println("FAIL DB: CRC-32 mismatch");
            return VPKG_ERR_DB_CORRUPT;
        }
        if (verbose) {
            char line[96];
            str_copy(line, "OK   DB (VPKGDB01, gen=", (int)sizeof(line));
            append_u32(line, (int)sizeof(line), vpkg_db.hdr.generation);
            append_str(line, (int)sizeof(line), ", crc=");
            vpkg_append_hex32(line, (int)sizeof(line), stored_crc);
            append_str(line, (int)sizeof(line), ")");
            term_println(line);
        }
    } else if (verbose) {
        term_println("OK   DB (clean unformatted, 0 overlay packages)");
    }

    u32 checked = 0u, ok = 0u, failed = 0u;
    int first_err = VPKG_OK;

    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        if (!vpkg_db.records[i].used) continue;
        checked++;
        u32 actual = 0u;
        int rc = vpkg_verify_slot(i, &actual);
        if (rc == VPKG_OK) {
            ok++;
            if (verbose) {
                char line[128];
                str_copy(line, "OK   ", (int)sizeof(line));
                append_str(line, (int)sizeof(line), vpkg_db.records[i].name);
                append_str(line, (int)sizeof(line), " v");
                append_str(line, (int)sizeof(line), vpkg_db.records[i].version);
                append_str(line, (int)sizeof(line), " (");
                append_u32(line, (int)sizeof(line), vpkg_db.records[i].payload_bytes);
                append_str(line, (int)sizeof(line), " B, crc=");
                vpkg_append_hex32(line, (int)sizeof(line), actual);
                append_str(line, (int)sizeof(line), ")");
                term_println(line);
            }
        } else {
            failed++;
            if (first_err == VPKG_OK) first_err = rc;
            if (verbose) {
                char line[128];
                str_copy(line, "FAIL ", (int)sizeof(line));
                append_str(line, (int)sizeof(line), vpkg_db.records[i].name);
                append_str(line, (int)sizeof(line), ": expected ");
                vpkg_append_hex32(line, (int)sizeof(line), vpkg_db.records[i].payload_crc32);
                append_str(line, (int)sizeof(line), ", got ");
                vpkg_append_hex32(line, (int)sizeof(line), actual);
                term_println(line);
            }
        }
    }

    if (verbose) {
        char sum[96];
        str_copy(sum, "Verified ", (int)sizeof(sum));
        append_u32(sum, (int)sizeof(sum), checked);
        append_str(sum, (int)sizeof(sum), " package(s): ");
        append_u32(sum, (int)sizeof(sum), ok);
        append_str(sum, (int)sizeof(sum), " ok, ");
        append_u32(sum, (int)sizeof(sum), failed);
        append_str(sum, (int)sizeof(sum), " failed");
        term_println(sum);
    }

    if (first_err == VPKG_OK) vpkg_set_err(VPKG_OK, "");
    return first_err;
}

static __attribute__((unused)) int vpkg_verify_all(void)
{
    return vpkg_verify_all_ex(0);
}

/* ------------------------------------------------------------------------- */
/* /share/repo/index.txt streaming parser                                    */
/* ------------------------------------------------------------------------- */

struct VpkgRepoEntry {
    char name[VPKG_NAME_MAX];
    char version[VPKG_VER_MAX];
    char category[VPKG_CAT_MAX];
    u32  payload_bytes;
    char depends[VPKG_DEP_MAX];
    char file[48];
    char summary[VPKG_SUM_MAX];
};

typedef void (*vpkg_repo_cb)(const struct VpkgRepoEntry *entry, void *ctx);

static int vpkg_parse_index_line(const char *line, struct VpkgRepoEntry *out)
{
    if (!line || !line[0] || line[0] == '#') return 0;

    char fields[7][VPKG_SUM_MAX];
    int fi = 0, ci = 0;
    k_memset(fields, 0, sizeof(fields));

    for (const char *p = line; *p; p++) {
        if (*p == '|') {
            if (fi >= 6) return 0;
            fields[fi][ci] = 0;
            fi++;
            ci = 0;
        } else {
            if (ci < VPKG_SUM_MAX - 1) fields[fi][ci++] = *p;
        }
    }
    fields[fi][ci] = 0;
    if (fi != 6) return 0;

    k_memset(out, 0, sizeof(*out));
    if (!vpkg_normalize_name(fields[0], out->name, (int)sizeof(out->name))) return 0;
    if (!fields[1][0] || !fields[2][0] || !fields[5][0]) return 0;
    if (!vpkg_parse_u32(fields[3], &out->payload_bytes)) return 0;

    str_copy(out->version, fields[1], (int)sizeof(out->version));
    str_copy(out->category, fields[2], (int)sizeof(out->category));
    str_copy(out->depends, fields[4], (int)sizeof(out->depends));
    str_copy(out->file, fields[5], (int)sizeof(out->file));
    str_copy(out->summary, fields[6], (int)sizeof(out->summary));
    return 1;
}

static int vpkg_repo_scan_stream(vpkg_stream_read_fn read_cb, void *rctx, u32 total_size,
                                 vpkg_repo_cb cb, void *cb_ctx)
{
    u8 chunk_buf[256];
    char line[256];
    int line_len = 0;
    int entries = 0;

    for (u32 off = 0; off < total_size; ) {
        u32 n = total_size - off;
        if (n > (u32)sizeof(chunk_buf)) n = (u32)sizeof(chunk_buf);
        if (!read_cb(rctx, off, chunk_buf, n)) return -1;
        off += n;
        for (u32 i = 0; i < n; i++) {
            char c = (char)chunk_buf[i];
            if (c == '\r') continue;
            if (c == '\n') {
                line[line_len] = 0;
                struct VpkgRepoEntry e;
                if (vpkg_parse_index_line(line, &e)) {
                    entries++;
                    if (cb) cb(&e, cb_ctx);
                }
                line_len = 0;
            } else if (line_len < (int)sizeof(line) - 1) {
                line[line_len++] = c;
            }
        }
    }
    if (line_len > 0) {
        line[line_len] = 0;
        struct VpkgRepoEntry e;
        if (vpkg_parse_index_line(line, &e)) {
            entries++;
            if (cb) cb(&e, cb_ctx);
        }
    }
    return entries;
}

static int vpkg_repo_foreach(vpkg_repo_cb cb, void *cb_ctx)
{
    static const char idx_path[] = "/share/repo/index.txt";

    /* Prefer AppFS /share/repo/index.txt, with VibeFS fallback for custom local repos. */
    AppFile app;
    if (appfs_open(idx_path, &app)) {
        return vpkg_repo_scan_stream(vpkg_appfs_read_cb, &app, app.size, cb, cb_ctx);
    }

    int node = fs_resolve(idx_path);
    if (fs_is_file(node)) {
        u32 size = 0;
        if (fs_read_node(node, file_buf, FS_FILE_MAX, &size)) {
            struct VpkgMemReader mr;
            mr.buf = file_buf;
            mr.len = size;
            return vpkg_repo_scan_stream(vpkg_mem_read, &mr, size, cb, cb_ctx);
        }
    }
    return -1;
}

struct VpkgBestCtx {
    char target[VPKG_NAME_MAX];
    int found;
    struct VpkgRepoEntry best;
};

static void vpkg_find_best_cb(const struct VpkgRepoEntry *e, void *ctx)
{
    struct VpkgBestCtx *b = (struct VpkgBestCtx *)ctx;
    if (!vpkg_str_eq_exact(e->name, b->target)) return;
    if (!b->found || vpkg_cmp_version(e->version, b->best.version) > 0) {
        b->best = *e;
        b->found = 1;
    }
}

static int vpkg_repo_find_best(const char *norm_name, struct VpkgRepoEntry *out)
{
    struct VpkgBestCtx ctx;
    k_memset(&ctx, 0, sizeof(ctx));
    str_copy(ctx.target, norm_name, (int)sizeof(ctx.target));
    if (vpkg_repo_foreach(vpkg_find_best_cb, &ctx) < 0) return 0;
    if (!ctx.found) return 0;
    if (out) *out = ctx.best;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Shell command implementation (vpkg)                                       */
/* ------------------------------------------------------------------------- */

struct VpkgSearchCtx {
    const char *query;
    u32 matches;
};

static void vpkg_search_cb(const struct VpkgRepoEntry *e, void *ctx)
{
    struct VpkgSearchCtx *sc = (struct VpkgSearchCtx *)ctx;
    if (sc->query && sc->query[0]) {
        if (!vpkg_contains_ci(e->name, sc->query) &&
            !vpkg_contains_ci(e->category, sc->query) &&
            !vpkg_contains_ci(e->summary, sc->query)) {
            return;
        }
    }
    sc->matches++;

    char line[256];
    str_copy(line, "  ", (int)sizeof(line));
    append_str(line, (int)sizeof(line), e->name);
    append_str(line, (int)sizeof(line), " v");
    append_str(line, (int)sizeof(line), e->version);
    append_str(line, (int)sizeof(line), " [");
    append_str(line, (int)sizeof(line), e->category);
    append_str(line, (int)sizeof(line), "] ");
    append_u32(line, (int)sizeof(line), e->payload_bytes);
    append_str(line, (int)sizeof(line), " B ");

    int slot = vpkg_find_slot(e->name);
    AppFile base_app;
    if (slot >= 0) {
        int cmp = vpkg_cmp_version(e->version, vpkg_db.records[slot].version);
        if (cmp > 0) {
            append_str(line, (int)sizeof(line), "[upgrade from ");
            append_str(line, (int)sizeof(line), vpkg_db.records[slot].version);
            append_str(line, (int)sizeof(line), "]");
        } else if (cmp == 0) {
            append_str(line, (int)sizeof(line), "[installed]");
        } else {
            append_str(line, (int)sizeof(line), "[older]");
        }
    } else if (vpkg_base_bin_open(e->name, &base_app)) {
        append_str(line, (int)sizeof(line), "[base /bin]");
    } else {
        append_str(line, (int)sizeof(line), "[available]");
    }

    if (e->summary[0]) {
        append_str(line, (int)sizeof(line), " - ");
        append_str(line, (int)sizeof(line), e->summary);
    }
    term_println(line);
}

static void vpkg_cmd_usage(void)
{
    term_println("Usage: vpkg <command> [args]");
    term_println("  list                  List installed overlay packages and base /bin/ count");
    term_println("  repo                  List available packages in /share/repo");
    term_println("  search [query]        Search repository packages");
    term_println("  info <name>           Show package metadata, CRC-32, and source");
    term_println("  install <name|path>   Install package from /share/repo or .vpkg file");
    term_println("  upgrade [name|all]    Upgrade installed or base package(s) from /share/repo");
    term_println("  remove <name>         Remove an installed package from package store");
    term_println("  verify [name]         Verify on-disk IEEE CRC-32 integrity");
}

static void vpkg_cmd_list(void)
{
    u32 base_bins = vpkg_count_base_bins();
    u32 used_sec = vpkg_used_sectors();
    char hdr[128];

    str_copy(hdr, "Installed packages: ", (int)sizeof(hdr));
    append_u32(hdr, (int)sizeof(hdr), vpkg_db.hdr.count);
    append_str(hdr, (int)sizeof(hdr), "/");
    append_u32(hdr, (int)sizeof(hdr), (u32)VPKG_MAX_PKGS);
    append_str(hdr, (int)sizeof(hdr), " overlay, ");
    append_u32(hdr, (int)sizeof(hdr), base_bins);
    append_str(hdr, (int)sizeof(hdr), " base /bin/ (pool ");
    append_u32(hdr, (int)sizeof(hdr), used_sec);
    append_str(hdr, (int)sizeof(hdr), "/");
    append_u32(hdr, (int)sizeof(hdr), VPKG_DATA_SECTORS);
    append_str(hdr, (int)sizeof(hdr), " sec)");
    term_println(hdr);

    if (vpkg_db.hdr.count == 0u) {
        term_println("  (no overlay packages installed; try 'vpkg repo' or 'vpkg install vhello')");
        return;
    }

    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        const struct VpkgRecord *r = &vpkg_db.records[i];
        if (!r->used) continue;
        char line[160];
        str_copy(line, "  ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), r->name);
        append_str(line, (int)sizeof(line), " v");
        append_str(line, (int)sizeof(line), r->version);
        append_str(line, (int)sizeof(line), " [");
        append_str(line, (int)sizeof(line), r->category);
        append_str(line, (int)sizeof(line), "] ");
        append_u32(line, (int)sizeof(line), r->payload_bytes);
        append_str(line, (int)sizeof(line), " B crc=");
        vpkg_append_hex32(line, (int)sizeof(line), r->payload_crc32);
        if (r->flags & VPKG_FLAG_OVERRIDE) {
            append_str(line, (int)sizeof(line), " [overrides /bin]");
        }
        term_println(line);
    }
}

static void vpkg_cmd_repo(const char *query)
{
    struct VpkgSearchCtx sc;
    sc.query = query;
    sc.matches = 0u;
    int total = vpkg_repo_foreach(vpkg_search_cb, &sc);
    if (total < 0) {
        term_println("vpkg: repository index /share/repo/index.txt not found");
        return;
    }
    if (sc.matches == 0u) {
        term_println("No matching packages in /share/repo.");
    } else {
        char foot[64];
        str_copy(foot, "Repository packages: ", (int)sizeof(foot));
        append_u32(foot, (int)sizeof(foot), sc.matches);
        term_println(foot);
    }
}

static void vpkg_cmd_info(const char *raw_name)
{
    char norm[VPKG_NAME_MAX];
    if (!vpkg_normalize_name(raw_name, norm, (int)sizeof(norm))) {
        term_println("vpkg info: invalid package name");
        return;
    }

    char line[160];
    int slot = vpkg_find_slot(norm);
    if (slot >= 0) {
        const struct VpkgRecord *r = &vpkg_db.records[slot];
        AppFile base_app;
        int has_base = vpkg_base_bin_open(norm, &base_app);

        str_copy(line, "Name:     ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), r->name);
        term_println(line);

        str_copy(line, "Version:  ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), r->version);
        term_println(line);

        str_copy(line, "Category: ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), r->category);
        term_println(line);

        str_copy(line, "Size:     ", (int)sizeof(line));
        append_u32(line, (int)sizeof(line), r->payload_bytes);
        append_str(line, (int)sizeof(line), " bytes (");
        append_u32(line, (int)sizeof(line), vpkg_sectors_for(r->payload_bytes));
        append_str(line, (int)sizeof(line), " sectors @ LBA ");
        append_u32(line, (int)sizeof(line), r->payload_lba);
        append_str(line, (int)sizeof(line), ")");
        term_println(line);

        str_copy(line, "CRC-32:   0x", (int)sizeof(line));
        vpkg_append_hex32(line, (int)sizeof(line), r->payload_crc32);
        term_println(line);

        str_copy(line, "Source:   ", (int)sizeof(line));
        append_str(line, (int)sizeof(line),
                   has_base ? "vpkg store (overrides base /bin)" : "vpkg store (installed)");
        term_println(line);

        str_copy(line, "Depends:  ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), r->depends[0] ? r->depends : "none");
        term_println(line);

        str_copy(line, "Summary:  ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), r->summary[0] ? r->summary : "(none)");
        term_println(line);
        return;
    }

    struct VpkgRepoEntry re;
    if (vpkg_repo_find_best(norm, &re)) {
        char path[80];
        str_copy(path, "/share/repo/", (int)sizeof(path));
        append_str(path, (int)sizeof(path), re.file);
        u32 crc = 0u;
        int has_crc = 0;
        AppFile pkg_app;
        if (appfs_open(path, &pkg_app) && pkg_app.size >= (u32)sizeof(struct VpkgHeader)) {
            struct VpkgHeader hdr;
            if (appfs_read(&pkg_app, 0u, &hdr, (u32)sizeof(hdr)) &&
                vpkg_validate_header(&hdr, pkg_app.size) == VPKG_OK) {
                crc = hdr.payload_crc32;
                has_crc = 1;
            }
        }

        str_copy(line, "Name:     ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), re.name);
        term_println(line);

        str_copy(line, "Version:  ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), re.version);
        term_println(line);

        str_copy(line, "Category: ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), re.category);
        term_println(line);

        str_copy(line, "Size:     ", (int)sizeof(line));
        append_u32(line, (int)sizeof(line), re.payload_bytes);
        append_str(line, (int)sizeof(line), " bytes");
        term_println(line);

        str_copy(line, "CRC-32:   ", (int)sizeof(line));
        if (has_crc) {
            append_str(line, (int)sizeof(line), "0x");
            vpkg_append_hex32(line, (int)sizeof(line), crc);
        } else {
            append_str(line, (int)sizeof(line), "unavailable");
        }
        term_println(line);

        str_copy(line, "Source:   repository (", (int)sizeof(line));
        append_str(line, (int)sizeof(line), path);
        append_str(line, (int)sizeof(line), ")");
        term_println(line);

        str_copy(line, "Depends:  ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), re.depends[0] ? re.depends : "none");
        term_println(line);

        str_copy(line, "Summary:  ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), re.summary[0] ? re.summary : "(none)");
        term_println(line);
        return;
    }

    AppFile base_app;
    if (vpkg_base_bin_open(norm, &base_app)) {
        str_copy(line, "Name:     ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), norm);
        term_println(line);
        term_println("Version:  base");
        term_println("Category: base");

        str_copy(line, "Size:     ", (int)sizeof(line));
        append_u32(line, (int)sizeof(line), base_app.size);
        append_str(line, (int)sizeof(line), " bytes");
        term_println(line);

        str_copy(line, "CRC-32:   0x", (int)sizeof(line));
        vpkg_append_hex32(line, (int)sizeof(line), base_app.crc);
        term_println(line);

        term_println("Source:   base AppFS (/bin, read-only)");
        term_println("Depends:  none");
        term_println("Summary:  Built-in VibeOS native ELF64 program");
        return;
    }

    term_print("vpkg info: package not found: ");
    term_println(raw_name);
}

static int vpkg_is_path_arg(const char *arg)
{
    if (!arg) return 0;
    for (int i = 0; arg[i]; i++) {
        if (arg[i] == '/') return 1;
    }
    return vpkg_has_suffix_ci(arg, ".vpkg");
}

static void vpkg_print_installed_result(const char *verb, const char *name, const char *old_ver)
{
    int slot = vpkg_find_slot(name);
    if (slot < 0) return;
    const struct VpkgRecord *r = &vpkg_db.records[slot];
    char line[160];
    str_copy(line, verb, (int)sizeof(line));
    append_str(line, (int)sizeof(line), " ");
    append_str(line, (int)sizeof(line), r->name);
    if (old_ver && old_ver[0]) {
        append_str(line, (int)sizeof(line), " v");
        append_str(line, (int)sizeof(line), old_ver);
        append_str(line, (int)sizeof(line), " -> v");
    } else {
        append_str(line, (int)sizeof(line), " v");
    }
    append_str(line, (int)sizeof(line), r->version);
    append_str(line, (int)sizeof(line), " (");
    append_u32(line, (int)sizeof(line), r->payload_bytes);
    append_str(line, (int)sizeof(line), " B, crc=");
    vpkg_append_hex32(line, (int)sizeof(line), r->payload_crc32);
    append_str(line, (int)sizeof(line), ")");
    if (r->flags & VPKG_FLAG_OVERRIDE) {
        append_str(line, (int)sizeof(line), " [overrides /bin]");
    }
    term_println(line);
}

static void vpkg_cmd_install(const char *arg)
{
    char resolved[96];
    char pkg_name[VPKG_NAME_MAX];
    pkg_name[0] = 0;

    if (vpkg_is_path_arg(arg)) {
        if (fs_resolve(arg) >= 0) {
            str_copy(resolved, arg, (int)sizeof(resolved));
        } else {
            AppFile app;
            if (appfs_open(arg, &app)) {
                str_copy(resolved, arg, (int)sizeof(resolved));
            } else if (arg[0] != '/') {
                str_copy(resolved, "/share/repo/", (int)sizeof(resolved));
                append_str(resolved, (int)sizeof(resolved), arg);
            } else {
                str_copy(resolved, arg, (int)sizeof(resolved));
            }
        }
    } else {
        char norm[VPKG_NAME_MAX];
        if (!vpkg_normalize_name(arg, norm, (int)sizeof(norm))) {
            term_println("vpkg install: invalid package name");
            return;
        }
        str_copy(resolved, "/share/repo/", (int)sizeof(resolved));
        append_str(resolved, (int)sizeof(resolved), norm);
        append_str(resolved, (int)sizeof(resolved), ".vpkg");

        AppFile app;
        if (fs_resolve(resolved) < 0 && !appfs_open(resolved, &app)) {
            struct VpkgRepoEntry re;
            if (vpkg_repo_find_best(norm, &re)) {
                str_copy(resolved, "/share/repo/", (int)sizeof(resolved));
                append_str(resolved, (int)sizeof(resolved), re.file);
            }
        }
    }

    int rc = vpkg_install_path_ex(resolved, 0, pkg_name, (int)sizeof(pkg_name));
    if (rc == VPKG_OK) {
        vpkg_print_installed_result("Installed", pkg_name, NULL);
    } else {
        term_print("vpkg install failed: ");
        term_print(vpkg_last_msg[0] ? vpkg_last_msg : vpkg_strerror(rc));
        if (rc == VPKG_ERR_EXISTS) term_print(" (use 'vpkg upgrade' to replace)");
        term_putc('\n');
    }
}

static int vpkg_upgrade_one_name(const char *arg, int quiet_uptodate)
{
    char pkg_name[VPKG_NAME_MAX];
    char old_ver[VPKG_VER_MAX];
    pkg_name[0] = 0;
    old_ver[0] = 0;

    if (vpkg_is_path_arg(arg)) {
        char resolved[96];
        if (fs_resolve(arg) >= 0) {
            str_copy(resolved, arg, (int)sizeof(resolved));
        } else {
            AppFile app;
            if (appfs_open(arg, &app) || arg[0] == '/') {
                str_copy(resolved, arg, (int)sizeof(resolved));
            } else {
                str_copy(resolved, "/share/repo/", (int)sizeof(resolved));
                append_str(resolved, (int)sizeof(resolved), arg);
            }
        }
        int rc = vpkg_install_path_ex(resolved, 1, pkg_name, (int)sizeof(pkg_name));
        if (rc == VPKG_OK) {
            vpkg_print_installed_result("Upgraded", pkg_name, NULL);
            return 1;
        }
        term_print("vpkg upgrade failed: ");
        term_println(vpkg_last_msg[0] ? vpkg_last_msg : vpkg_strerror(rc));
        return 0;
    }

    char norm[VPKG_NAME_MAX];
    if (!vpkg_normalize_name(arg, norm, (int)sizeof(norm))) {
        term_println("vpkg upgrade: invalid package name");
        return 0;
    }

    char resolved[96];
    resolved[0] = 0;
    struct VpkgRepoEntry re;
    int have_re = vpkg_repo_find_best(norm, &re);
    int slot = vpkg_find_slot(norm);

    if (slot >= 0) {
        str_copy(old_ver, vpkg_db.records[slot].version, (int)sizeof(old_ver));
    }

    if (have_re) {
        if (slot >= 0 && vpkg_cmp_version(re.version, old_ver) <= 0) {
            if (!quiet_uptodate) {
                char msg[96];
                str_copy(msg, norm, (int)sizeof(msg));
                append_str(msg, (int)sizeof(msg), " is already up to date (v");
                append_str(msg, (int)sizeof(msg), old_ver);
                append_str(msg, (int)sizeof(msg), ")");
                term_println(msg);
            }
            return 0;
        }
        str_copy(resolved, "/share/repo/", (int)sizeof(resolved));
        append_str(resolved, (int)sizeof(resolved), re.file);
    } else {
        str_copy(resolved, "/share/repo/", (int)sizeof(resolved));
        append_str(resolved, (int)sizeof(resolved), norm);
        append_str(resolved, (int)sizeof(resolved), ".vpkg");
    }

    int rc = vpkg_install_path_ex(resolved, 1, pkg_name, (int)sizeof(pkg_name));
    if (rc == VPKG_OK) {
        vpkg_print_installed_result("Upgraded", pkg_name, old_ver[0] ? old_ver : NULL);
        return 1;
    }
    if (!quiet_uptodate) {
        term_print("vpkg upgrade failed: ");
        term_println(vpkg_last_msg[0] ? vpkg_last_msg : vpkg_strerror(rc));
    }
    return 0;
}

static void vpkg_cmd_upgrade(int argc, char **argv)
{
    if (argc >= 3 && !str_eq_ci(argv[2], "all")) {
        (void)vpkg_upgrade_one_name(argv[2], 0);
        return;
    }

    /* Upgrade all installed packages that have a newer version in /share/repo/index.txt. */
    char names[VPKG_MAX_PKGS][VPKG_NAME_MAX];
    int count = 0;
    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        if (vpkg_db.records[i].used) {
            str_copy(names[count++], vpkg_db.records[i].name, VPKG_NAME_MAX);
        }
    }
    if (count == 0) {
        term_println("No overlay packages installed. Specify a package name (e.g. 'vpkg upgrade wc').");
        return;
    }

    int upgraded = 0;
    for (int i = 0; i < count; i++) {
        upgraded += vpkg_upgrade_one_name(names[i], 1);
    }
    if (upgraded == 0) {
        term_println("All installed packages are up to date.");
    } else {
        char msg[64];
        str_copy(msg, "Upgraded ", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), (u32)upgraded);
        append_str(msg, (int)sizeof(msg), " package(s).");
        term_println(msg);
    }
}

static void vpkg_cmd_remove(const char *arg)
{
    char norm[VPKG_NAME_MAX];
    int valid = vpkg_normalize_name(arg, norm, (int)sizeof(norm));
    AppFile base_app;
    int has_base = valid && vpkg_base_bin_open(norm, &base_app);

    int rc = vpkg_remove(arg);
    if (rc == VPKG_OK) {
        char line[96];
        str_copy(line, "Removed ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), norm);
        if (has_base) append_str(line, (int)sizeof(line), " (reverted to base /bin)");
        term_println(line);
    } else {
        term_print("vpkg remove failed: ");
        term_println(vpkg_last_msg[0] ? vpkg_last_msg : vpkg_strerror(rc));
    }
}

static void vpkg_cmd_verify_one(const char *arg)
{
    char norm[VPKG_NAME_MAX];
    if (!vpkg_normalize_name(arg, norm, (int)sizeof(norm))) {
        term_println("vpkg verify: invalid package name");
        return;
    }

    int slot = vpkg_find_slot(norm);
    if (slot >= 0) {
        u32 actual = 0u;
        int rc = vpkg_verify_slot(slot, &actual);
        const struct VpkgRecord *r = &vpkg_db.records[slot];
        char line[144];
        if (rc == VPKG_OK) {
            str_copy(line, "OK   ", (int)sizeof(line));
            append_str(line, (int)sizeof(line), r->name);
            append_str(line, (int)sizeof(line), " v");
            append_str(line, (int)sizeof(line), r->version);
            append_str(line, (int)sizeof(line), " (");
            append_u32(line, (int)sizeof(line), r->payload_bytes);
            append_str(line, (int)sizeof(line), " B, crc=");
            vpkg_append_hex32(line, (int)sizeof(line), actual);
            append_str(line, (int)sizeof(line), ")");
        } else {
            str_copy(line, "FAIL ", (int)sizeof(line));
            append_str(line, (int)sizeof(line), r->name);
            append_str(line, (int)sizeof(line), ": ");
            append_str(line, (int)sizeof(line),
                       vpkg_last_msg[0] ? vpkg_last_msg : vpkg_strerror(rc));
        }
        term_println(line);
        return;
    }

    /* Fall back to verifying read-only base AppFS /bin/<name> if present. */
    AppFile app;
    if (vpkg_base_bin_open(norm, &app)) {
        u8 sec[512];
        u32 crc = 0u;
        for (u32 off = 0; off < app.size; ) {
            u32 chunk = app.size - off;
            if (chunk > (u32)sizeof(sec)) chunk = (u32)sizeof(sec);
            if (!appfs_read(&app, off, sec, chunk)) {
                term_print("FAIL /bin/");
                term_print(norm);
                term_println(": AppFS read error");
                return;
            }
            crc = vpkg_crc32(crc, sec, chunk);
            off += chunk;
        }
        char line[128];
        if (crc == app.crc) {
            str_copy(line, "OK   /bin/", (int)sizeof(line));
            append_str(line, (int)sizeof(line), norm);
            append_str(line, (int)sizeof(line), " (base AppFS, ");
            append_u32(line, (int)sizeof(line), app.size);
            append_str(line, (int)sizeof(line), " B, crc=");
            vpkg_append_hex32(line, (int)sizeof(line), crc);
            append_str(line, (int)sizeof(line), ")");
        } else {
            str_copy(line, "FAIL /bin/", (int)sizeof(line));
            append_str(line, (int)sizeof(line), norm);
            append_str(line, (int)sizeof(line), ": AppFS CRC-32 mismatch");
        }
        term_println(line);
        return;
    }

    term_print("vpkg verify: package not found: ");
    term_println(arg);
}

static __attribute__((unused)) void vpkg_shell_cmd(int argc, char **argv)
{
    vpkg_ensure_init();
    if (argc < 2 || str_eq_ci(argv[1], "help")) {
        vpkg_cmd_usage();
        return;
    }
    if (str_eq_ci(argv[1], "list")) {
        vpkg_cmd_list();
        return;
    }
    if (str_eq_ci(argv[1], "repo")) {
        vpkg_cmd_repo(argc >= 3 ? argv[2] : NULL);
        return;
    }
    if (str_eq_ci(argv[1], "search")) {
        vpkg_cmd_repo(argc >= 3 ? argv[2] : NULL);
        return;
    }
    if (str_eq_ci(argv[1], "info")) {
        if (argc < 3) {
            term_println("Usage: vpkg info <name>");
            return;
        }
        vpkg_cmd_info(argv[2]);
        return;
    }
    if (str_eq_ci(argv[1], "install")) {
#if !__STDC_HOSTED__ && !defined(VPKG_HOST_TEST)
        if (account_total > 0 && account_current() != 0) {
            term_println("vpkg install: administrator account required");
            return;
        }
#endif
        if (argc < 3) {
            term_println("Usage: vpkg install <name|path.vpkg>");
            return;
        }
        vpkg_cmd_install(argv[2]);
        return;
    }
    if (str_eq_ci(argv[1], "upgrade")) {
#if !__STDC_HOSTED__ && !defined(VPKG_HOST_TEST)
        if (account_total > 0 && account_current() != 0) {
            term_println("vpkg upgrade: administrator account required");
            return;
        }
#endif
        vpkg_cmd_upgrade(argc, argv);
        return;
    }
    if (str_eq_ci(argv[1], "remove")) {
#if !__STDC_HOSTED__ && !defined(VPKG_HOST_TEST)
        if (account_total > 0 && account_current() != 0) {
            term_println("vpkg remove: administrator account required");
            return;
        }
#endif
        if (argc < 3) {
            term_println("Usage: vpkg remove <name>");
            return;
        }
        vpkg_cmd_remove(argv[2]);
        return;
    }
    if (str_eq_ci(argv[1], "verify")) {
        if (argc >= 3) {
            vpkg_cmd_verify_one(argv[2]);
        } else {
            (void)vpkg_verify_all_ex(1);
        }
        return;
    }
    term_print("vpkg: unknown subcommand: ");
    term_println(argv[1]);
    vpkg_cmd_usage();
}

/* ------------------------------------------------------------------------- */
/* /proc/vpkg formatter                                                      */
/* ------------------------------------------------------------------------- */

static __attribute__((unused)) int vpkg_proc_format(char *buf, int cap)
{
    if (!buf || cap <= 0) return 0;
    vpkg_ensure_init();
    buf[0] = 0;

    append_str(buf, cap, "version=VPKGDB01\n");
    append_str(buf, cap, "status=");
    append_str(buf, cap, vpkg_db_corrupt ? "corrupt\n" : (vpkg_disk_formatted ? "mounted\n" : "empty\n"));
    append_str(buf, cap, "db_lba=");
    append_u32(buf, cap, VPKG_DB_LBA);
    append_str(buf, cap, "\n");
    append_str(buf, cap, "data_lba=");
    append_u32(buf, cap, VPKG_DATA_LBA);
    append_str(buf, cap, "\n");
    append_str(buf, cap, "data_sectors=");
    append_u32(buf, cap, VPKG_DATA_SECTORS);
    append_str(buf, cap, "\n");
    append_str(buf, cap, "used_sectors=");
    append_u32(buf, cap, vpkg_used_sectors());
    append_str(buf, cap, "\n");
    append_str(buf, cap, "installed=");
    append_u32(buf, cap, vpkg_db.hdr.count);
    append_str(buf, cap, "\n");
    append_str(buf, cap, "capacity=");
    append_u32(buf, cap, (u32)VPKG_MAX_PKGS);
    append_str(buf, cap, "\n");
    append_str(buf, cap, "base_bin=");
    append_u32(buf, cap, vpkg_count_base_bins());
    append_str(buf, cap, "\n");
    append_str(buf, cap, "generation=");
    append_u32(buf, cap, vpkg_db.hdr.generation);
    append_str(buf, cap, "\n");

    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        const struct VpkgRecord *r = &vpkg_db.records[i];
        if (!r->used) continue;
        append_str(buf, cap, "pkg=");
        append_str(buf, cap, r->name);
        append_str(buf, cap, " version=");
        append_str(buf, cap, r->version);
        append_str(buf, cap, " category=");
        append_str(buf, cap, r->category);
        append_str(buf, cap, " bytes=");
        append_u32(buf, cap, r->payload_bytes);
        append_str(buf, cap, " lba=");
        append_u32(buf, cap, r->payload_lba);
        append_str(buf, cap, " crc=");
        vpkg_append_hex32(buf, cap, r->payload_crc32);
        append_str(buf, cap, " source=");
        append_str(buf, cap, (r->flags & VPKG_FLAG_OVERRIDE) ? "overlay\n" : "vpkg\n");
    }

    return k_strlen(buf);
}
