/* VibeOS Storage Reliability: IEEE CRC-32, read-after-write sector verification,
 * VibeFS2 fsck & repair, integrity manifests, disk geometry, and AppFS audit.
 * Included inside kernel/kernel.c right after fs_mount(). */
#include "appfs.h"

static void term_print(const char *s);
static void term_println(const char *s);
static void term_putc(char c);

/* Tentative zero-initialized BSS counters and write-verify toggle (20 bytes). */
static int fs_verify_writes;
static u32 fs_write_ops, fs_read_ops, fs_verify_ok, fs_verify_fail;

#ifdef FS_USER_BANK
#define SC_BANK_BASE FS_USER_BANK
#define SC_IS_PRIMARY_VOL (fs_account == 0)
#else
#define SC_BANK_BASE FS_BANK_LBA
#define SC_IS_PRIMARY_VOL 1
#endif

#define FSCK_BAD_TYPE (1u << 0)
#define FSCK_BAD_NAME (1u << 1)
#define FSCK_ORPHAN   (1u << 2)
#define FSCK_CYCLE    (1u << 3)
#define FSCK_BAD_LBA  (1u << 4)
#define FSCK_DUP_NAME (1u << 5)

struct FsckReport {
    int super_ok, dir_ok, nodes_used, files_used, dirs_used, errors, repaired,
        unreadable_sectors, orphan_nodes, cycle_nodes, bad_lba_nodes, dup_names;
};

/* Standard IEEE 802.3 CRC-32 (0xEDB88320 reflected polynomial), 16-entry nibble
 * table matching kernel/appfs.c and Python zlib.crc32. */
static u32 vibe_crc32(u32 prev, const void *data, u32 len)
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

static void append_hex32(char *dst, int cap, u32 val)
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

static int fs_verify_sector_written(u32 lba, const void *expected)
{
    u8 check[512];
    if (!expected || !ata_read_sector(lba, check)) {
        fs_verify_fail++;
        return 0;
    }
    const u8 *exp = (const u8 *)expected;
    for (u32 i = 0; i < 512u; i++) {
        if (check[i] != exp[i]) {
            fs_verify_fail++;
            return 0;
        }
    }
    fs_verify_ok++;
    return 1;
}

/* Streams VibeFS file sectors through a local 512B stack buffer without touching
 * file_buf or sector_buf, computing exact IEEE CRC-32. */
static int fs_file_crc32(int node, u32 *crc_out, u32 *size_out)
{
    if (!fs_is_file(node)) return 0;
    u32 size = fs_dir[node].size;
    if (size > FS_FILE_MAX) return 0;
    u32 lba = fs_dir[node].start_lba;
    u32 crc = 0;
    u8 buf[512];
    for (u32 offset = 0; offset < size; offset += 512u) {
        u32 chunk = (size - offset < 512u) ? (size - offset) : 512u;
        if (!ata_read_sector(lba + offset / 512u, buf)) return 0;
        crc = vibe_crc32(crc, buf, chunk);
    }
    if (crc_out) *crc_out = crc;
    if (size_out) *size_out = size;
    return 1;
}

static int fsck_str_cmp(const char *a, const char *b)
{
    while (*a && *a == *b) {
        a++;
        b++;
    }
    return (int)(u8)*a - (int)(u8)*b;
}

static int fsck_hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

static int fsck_sibling_exists(int parent, const char *name, int skip_node)
{
    for (int k = 1; k < FS_MAX_NODES; k++) {
        if (k == skip_node || !fs_dir[k].used) continue;
        if ((int)fs_dir[k].parent != parent) continue;
        if (fs_dir[k].name[FS_NAME_MAX] != 0) continue;
        if (name_eq(fs_dir[k].name, name)) return 1;
    }
    return 0;
}

static void fsck_make_unique_name(int parent, const char *base, int slot, char *out, int cap)
{
    if (base && base[0] && fs_valid_name(base) && !fsck_sibling_exists(parent, base, slot)) {
        str_copy(out, base, cap);
        return;
    }
    const char *stem = (base && base[0]) ? base : "node";
    int stem_len = k_strlen(stem);
    if (stem_len > FS_NAME_MAX) stem_len = FS_NAME_MAX;
    for (u32 n = 1; n <= 99u; n++) {
        char suffix[16];
        suffix[0] = '_';
        suffix[1] = 0;
        append_u32(suffix, (int)sizeof(suffix), n);
        int slen = k_strlen(suffix);
        int keep = FS_NAME_MAX - slen;
        if (keep > stem_len) keep = stem_len;
        char cand[FS_NAME_MAX + 1];
        for (int k = 0; k < keep; k++) cand[k] = stem[k];
        cand[keep] = 0;
        append_str(cand, (int)sizeof(cand), suffix);
        if (fs_valid_name(cand) && !fsck_sibling_exists(parent, cand, slot)) {
            str_copy(out, cand, cap);
            return;
        }
    }
    for (u32 n = 0; n <= 99u; n++) {
        char cand[FS_NAME_MAX + 1];
        str_copy(cand, "node_", (int)sizeof(cand));
        append_u32(cand, (int)sizeof(cand), (u32)slot);
        if (n > 0) {
            append_str(cand, (int)sizeof(cand), "_");
            append_u32(cand, (int)sizeof(cand), n);
        }
        if (fs_valid_name(cand) && !fsck_sibling_exists(parent, cand, slot)) {
            str_copy(out, cand, cap);
            return;
        }
    }
    str_copy(out, "recovered", cap);
}

static int fsck_ensure_lost_found(void)
{
    for (int k = 1; k < FS_MAX_NODES; k++) {
        if (fs_dir[k].used && fs_dir[k].parent == FS_ROOT &&
            fs_dir[k].name[FS_NAME_MAX] == 0 && name_eq(fs_dir[k].name, "lost+found")) {
            return fs_dir[k].type == FS_TYPE_DIR ? k : -1;
        }
    }
    int slot = fs_free_slot();
    if (slot < 0) return -1;
    struct FsEntry prev = fs_dir[slot];
    k_memset(&fs_dir[slot], 0, sizeof(struct FsEntry));
    fs_dir[slot].used = 1;
    fs_dir[slot].type = FS_TYPE_DIR;
    fs_dir[slot].parent = FS_ROOT;
    str_copy(fs_dir[slot].name, "lost+found", (int)sizeof(fs_dir[slot].name));
    fs_dir[slot].start_lba = FS_DATA_LBA + ((u32)slot * FS_LEGACY_SECTORS);
    fs_dir[slot].size = 0;
    if (!fs_commit_entry(slot, prev)) return -1;
    return slot;
}

static void sc_print_kv_u32(const char *label, u32 val, const char *suffix)
{
    char line[128];
    str_copy(line, label, (int)sizeof(line));
    append_u32(line, (int)sizeof(line), val);
    if (suffix) append_str(line, (int)sizeof(line), suffix);
    term_println(line);
}

static void fs_run_fsck(int repair, struct FsckReport *out, int verbose)
{
    struct FsckReport rep;
    u8 node_flags[FS_MAX_NODES];
    u8 sec[512];
    int dir_errors = 0;

    k_memset(&rep, 0, sizeof(rep));
    k_memset(node_flags, 0, sizeof(node_flags));

    /* 1. Check superblock at FS_SUPER_LBA ("VIBEFS2"). */
    if (ata_read_sector(FS_SUPER_LBA, sec) &&
        sec[0] == 'V' && sec[1] == 'I' && sec[2] == 'B' &&
        sec[3] == 'E' && sec[4] == 'F' && sec[5] == 'S' && sec[6] == '2') {
        rep.super_ok = 1;
    } else {
        rep.super_ok = 0;
        rep.errors++;
        if (verbose) term_println("FSCK: superblock missing or corrupt");
        if (repair) {
            k_memset(sec, 0, sizeof(sec));
            sec[0] = 'V';
            sec[1] = 'I';
            sec[2] = 'B';
            sec[3] = 'E';
            sec[4] = 'F';
            sec[5] = 'S';
            sec[6] = '2';
            sec[7] = 0;
            sec[8] = 2;
            if (ata_write_sector(FS_SUPER_LBA, sec)) {
                rep.repaired++;
                if (verbose) term_println("FSCK: repaired superblock signature");
            }
        }
    }

    /* Confirm directory table sectors are physically readable. */
    for (u32 s = 0; s < FS_DIR_SECTORS; s++) {
        if (!ata_read_sector(FS_DIR_LBA + s, sec)) {
            rep.unreadable_sectors++;
            rep.errors++;
            dir_errors++;
            if (verbose) sc_print_kv_u32("FSCK: unreadable dir sector LBA ", FS_DIR_LBA + s, "");
        }
    }

    /* 2. Check root node (FS_ROOT: used, dir, parent == FS_ROOT). */
    int root_ok = fs_is_dir(FS_ROOT) && fs_dir[FS_ROOT].parent == FS_ROOT;
    if (!root_ok) {
        rep.errors++;
        dir_errors++;
        if (verbose) term_println("FSCK: invalid root directory node");
        if (repair) {
            struct FsEntry prev = fs_dir[FS_ROOT];
            k_memset(&fs_dir[FS_ROOT], 0, sizeof(struct FsEntry));
            fs_dir[FS_ROOT].used = 1;
            fs_dir[FS_ROOT].type = FS_TYPE_DIR;
            fs_dir[FS_ROOT].parent = FS_ROOT;
            fs_dir[FS_ROOT].start_lba = FS_DATA_LBA;
            if (fs_commit_entry(FS_ROOT, prev)) {
                rep.repaired++;
                if (verbose) term_println("FSCK: repaired root directory node");
            }
        }
    }

    /* 3. Validate every used node 1..FS_MAX_NODES-1. */
    for (int i = 1; i < FS_MAX_NODES; i++) {
        struct FsEntry *e = &fs_dir[i];
        if (!e->used) continue;
        rep.nodes_used++;

        if (e->type == FS_TYPE_FILE) {
            rep.files_used++;
        } else if (e->type == FS_TYPE_DIR) {
            rep.dirs_used++;
        } else {
            node_flags[i] |= FSCK_BAD_TYPE;
            rep.errors++;
            dir_errors++;
            if (verbose) sc_print_kv_u32("FSCK: invalid type on node ", (u32)i, "");
        }

        if (e->name[FS_NAME_MAX] != 0 || !fs_valid_name(e->name)) {
            node_flags[i] |= FSCK_BAD_NAME;
            rep.errors++;
            dir_errors++;
            if (verbose) sc_print_kv_u32("FSCK: invalid name on node ", (u32)i, "");
        }

        int parent = (int)e->parent;
        if (parent >= FS_MAX_NODES || (parent != FS_ROOT && !fs_is_dir(parent))) {
            node_flags[i] |= FSCK_ORPHAN;
            rep.orphan_nodes++;
            rep.errors++;
            dir_errors++;
            if (verbose) sc_print_kv_u32("FSCK: orphan node ", (u32)i, "");
        } else if (parent == i) {
            node_flags[i] |= FSCK_CYCLE;
            rep.cycle_nodes++;
            rep.errors++;
            dir_errors++;
            if (verbose) sc_print_kv_u32("FSCK: self-parent cycle on node ", (u32)i, "");
        } else {
            u8 seen[FS_MAX_NODES];
            k_memset(seen, 0, sizeof(seen));
            seen[i] = 1;
            int p = parent;
            while (p != FS_ROOT) {
                if (p < 0 || p >= FS_MAX_NODES || !fs_is_dir(p)) break;
                if (seen[p]) {
                    node_flags[i] |= FSCK_CYCLE;
                    rep.cycle_nodes++;
                    rep.errors++;
                    dir_errors++;
                    if (verbose) sc_print_kv_u32("FSCK: parent cycle on node ", (u32)i, "");
                    break;
                }
                seen[p] = 1;
                p = (int)fs_dir[p].parent;
            }
        }

        if (e->type == FS_TYPE_FILE) {
            u32 bank_base = SC_BANK_BASE;
            u32 legacy = FS_DATA_LBA + (u32)i * FS_LEGACY_SECTORS;
            u32 bank_a = bank_base + (u32)i * FS_SLOT_SECTORS;
            u32 bank_b = bank_a + FS_BANK_SECTORS;
            int lba_ok = 0;
            if (e->start_lba == legacy) {
                if ((SC_IS_PRIMARY_VOL || e->size == 0) && e->size <= FS_LEGACY_SECTORS * 512u)
                    lba_ok = 1;
            } else if (e->start_lba == bank_a || e->start_lba == bank_b) {
                if (e->size <= FS_FILE_MAX)
                    lba_ok = 1;
            }
            if (!lba_ok) {
                node_flags[i] |= FSCK_BAD_LBA;
                rep.bad_lba_nodes++;
                rep.errors++;
                dir_errors++;
                if (verbose) sc_print_kv_u32("FSCK: invalid LBA/size on node ", (u32)i, "");
            }
        }
    }

    /* Duplicate sibling name check among valid-named nodes sharing a valid parent. */
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used) continue;
        if (node_flags[i] & (FSCK_BAD_NAME | FSCK_ORPHAN | FSCK_BAD_TYPE)) continue;
        for (int j = 1; j < i; j++) {
            if (!fs_dir[j].used) continue;
            if (node_flags[j] & (FSCK_BAD_NAME | FSCK_ORPHAN | FSCK_BAD_TYPE)) continue;
            if (fs_dir[i].parent == fs_dir[j].parent && name_eq(fs_dir[i].name, fs_dir[j].name)) {
                node_flags[i] |= FSCK_DUP_NAME;
                rep.dup_names++;
                rep.errors++;
                dir_errors++;
                if (verbose) sc_print_kv_u32("FSCK: duplicate sibling name on node ", (u32)i, "");
                break;
            }
        }
    }

    rep.dir_ok = (dir_errors == 0) ? 1 : 0;

    /* 4. Read every physical data sector of every valid file node. */
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used || fs_dir[i].type != FS_TYPE_FILE) continue;
        if (node_flags[i] & FSCK_BAD_LBA) continue;
        u32 size = fs_dir[i].size;
        u32 sectors = (size + 511u) / 512u;
        for (u32 s = 0; s < sectors; s++) {
            if (!ata_read_sector(fs_dir[i].start_lba + s, sec)) {
                rep.unreadable_sectors++;
                rep.errors++;
                if (verbose) sc_print_kv_u32("FSCK: unreadable data sector LBA ",
                                             fs_dir[i].start_lba + s, "");
            }
        }
    }

    /* 5. Atomic repairs when requested. */
    if (repair) {
        /* 5a. Clear entries with invalid type, corrupt LBA, or parent cycle. */
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (!fs_dir[i].used) continue;
            if (!(node_flags[i] & (FSCK_BAD_TYPE | FSCK_BAD_LBA | FSCK_CYCLE))) continue;
            struct FsEntry prev = fs_dir[i];
            fs_dir[i] = (struct FsEntry){0};
            if (fs_commit_entry(i, prev)) {
                rep.repaired++;
                if (cwd_node == i) cwd_node = FS_ROOT;
                if (files_dir == i) files_dir = FS_ROOT;
                if (editor_node == i) editor_node = -1;
                if (verbose) sc_print_kv_u32("FSCK: cleared corrupt node ", (u32)i, "");
            }
        }

        /* 5b. Rescue orphaned valid nodes into /lost+found without collisions. */
        int lf = -1;
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (!fs_dir[i].used) continue;
            int parent = (int)fs_dir[i].parent;
            if (!((node_flags[i] & FSCK_ORPHAN) || parent >= FS_MAX_NODES || !fs_is_dir(parent)))
                continue;
            if (lf < 0) {
                lf = fsck_ensure_lost_found();
                if (lf < 0) lf = FS_ROOT;
            }
            if (i == lf) continue;
            char new_name[FS_NAME_MAX + 1];
            const char *base = (node_flags[i] & FSCK_BAD_NAME) ? "orphan" : fs_dir[i].name;
            fsck_make_unique_name(lf, base, i, new_name, (int)sizeof(new_name));
            struct FsEntry prev = fs_dir[i];
            fs_dir[i].parent = (u16)lf;
            k_memset(fs_dir[i].name, 0, sizeof(fs_dir[i].name));
            str_copy(fs_dir[i].name, new_name, (int)sizeof(fs_dir[i].name));
            if (fs_commit_entry(i, prev)) {
                rep.repaired++;
                node_flags[i] &= (u8)~(FSCK_ORPHAN | FSCK_BAD_NAME | FSCK_DUP_NAME);
                if (verbose) {
                    char msg[96];
                    str_copy(msg, "FSCK: rescued node ", (int)sizeof(msg));
                    append_u32(msg, (int)sizeof(msg), (u32)i);
                    append_str(msg, (int)sizeof(msg), lf == FS_ROOT ? " -> /" : " -> /lost+found/");
                    append_str(msg, (int)sizeof(msg), new_name);
                    term_println(msg);
                }
            }
        }

        /* 5c. Fix remaining invalid or duplicate sibling names atomically. */
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (!fs_dir[i].used) continue;
            if (!(node_flags[i] & (FSCK_BAD_NAME | FSCK_DUP_NAME))) continue;
            int parent = (int)fs_dir[i].parent;
            if (parent < 0 || parent >= FS_MAX_NODES || !fs_is_dir(parent)) continue;
            char new_name[FS_NAME_MAX + 1];
            const char *base = (node_flags[i] & FSCK_BAD_NAME) ? "node" : fs_dir[i].name;
            fsck_make_unique_name(parent, base, i, new_name, (int)sizeof(new_name));
            struct FsEntry prev = fs_dir[i];
            k_memset(fs_dir[i].name, 0, sizeof(fs_dir[i].name));
            str_copy(fs_dir[i].name, new_name, (int)sizeof(fs_dir[i].name));
            if (fs_commit_entry(i, prev)) {
                rep.repaired++;
                if (verbose) {
                    char msg[96];
                    str_copy(msg, "FSCK: renamed node ", (int)sizeof(msg));
                    append_u32(msg, (int)sizeof(msg), (u32)i);
                    append_str(msg, (int)sizeof(msg), " -> ");
                    append_str(msg, (int)sizeof(msg), new_name);
                    term_println(msg);
                }
            }
        }
    }

    /* 6. Print concise summary when verbose. */
    if (verbose) {
        char line[128];
        str_copy(line, "FSCK: superblock ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), rep.super_ok ? "OK" : "ERROR");
        append_str(line, (int)sizeof(line), ", directory ");
        append_str(line, (int)sizeof(line), rep.dir_ok ? "OK" : "ERROR");
        term_println(line);

        str_copy(line, "Nodes: ", (int)sizeof(line));
        append_u32(line, (int)sizeof(line), (u32)rep.nodes_used);
        append_str(line, (int)sizeof(line), "/");
        append_u32(line, (int)sizeof(line), (u32)(FS_MAX_NODES - 1));
        append_str(line, (int)sizeof(line), " (files: ");
        append_u32(line, (int)sizeof(line), (u32)rep.files_used);
        append_str(line, (int)sizeof(line), ", dirs: ");
        append_u32(line, (int)sizeof(line), (u32)rep.dirs_used);
        append_str(line, (int)sizeof(line), ")");
        term_println(line);

        if (rep.errors == 0) {
            term_println("FSCK: CLEAN (0 errors)");
        } else {
            str_copy(line, "Issues: orphans=", (int)sizeof(line));
            append_u32(line, (int)sizeof(line), (u32)rep.orphan_nodes);
            append_str(line, (int)sizeof(line), " cycles=");
            append_u32(line, (int)sizeof(line), (u32)rep.cycle_nodes);
            append_str(line, (int)sizeof(line), " bad_lba=");
            append_u32(line, (int)sizeof(line), (u32)rep.bad_lba_nodes);
            append_str(line, (int)sizeof(line), " dup=");
            append_u32(line, (int)sizeof(line), (u32)rep.dup_names);
            append_str(line, (int)sizeof(line), " unreadable=");
            append_u32(line, (int)sizeof(line), (u32)rep.unreadable_sectors);
            term_println(line);

            str_copy(line, "FSCK: ", (int)sizeof(line));
            append_u32(line, (int)sizeof(line), (u32)rep.errors);
            append_str(line, (int)sizeof(line), " error(s), ");
            append_u32(line, (int)sizeof(line), (u32)rep.repaired);
            append_str(line, (int)sizeof(line), " repaired");
            term_println(line);
        }
    }

    if (out) *out = rep;
}

static void cmd_fsck(int argc, char **argv)
{
    if (argc == 1) {
        struct FsckReport rep;
        fs_run_fsck(0, &rep, 1);
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "repair")) {
        struct FsckReport rep;
        fs_run_fsck(1, &rep, 1);
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "verify")) {
        term_println(fs_verify_writes ? "Write verification: ON" : "Write verification: OFF");
        return;
    }
    if (argc == 3 && str_eq_ci(argv[1], "verify")) {
        if (str_eq_ci(argv[2], "on")) {
            fs_verify_writes = 1;
            term_println("Write verification: ON");
            return;
        }
        if (str_eq_ci(argv[2], "off")) {
            fs_verify_writes = 0;
            term_println("Write verification: OFF");
            return;
        }
    }
    term_println("Usage: fsck [repair | verify on|off]");
}

static void cmd_crc32(int argc, char **argv)
{
    if (argc < 2) {
        term_println("Usage: crc32 FILE [FILE ...]");
        return;
    }
    for (int i = 1; i < argc; i++) {
        int node = fs_resolve(argv[i]);
        if (node >= 0) {
            if (fs_is_dir(node)) {
                term_print("crc32: ");
                term_print(argv[i]);
                term_println(": is a directory");
                continue;
            }
            u32 crc = 0, size = 0;
            if (!fs_file_crc32(node, &crc, &size)) {
                term_print("crc32: ");
                term_print(argv[i]);
                term_println(": read error");
                continue;
            }
            char prefix[40];
            prefix[0] = 0;
            append_hex32(prefix, (int)sizeof(prefix), crc);
            append_str(prefix, (int)sizeof(prefix), "  ");
            append_u32(prefix, (int)sizeof(prefix), size);
            append_str(prefix, (int)sizeof(prefix), "  ");
            term_print(prefix);
            term_println(argv[i]);
            continue;
        }
        AppFile app;
        if (appfs_open(argv[i], &app)) {
            u8 buf[512];
            u32 crc = 0;
            int ok = 1;
            for (u32 off = 0; off < app.size; ) {
                u32 chunk = app.size - off;
                if (chunk > (u32)sizeof(buf)) chunk = (u32)sizeof(buf);
                if (!appfs_read(&app, off, buf, chunk)) {
                    ok = 0;
                    break;
                }
                crc = vibe_crc32(crc, buf, chunk);
                off += chunk;
            }
            if (!ok) {
                term_print("crc32: ");
                term_print(argv[i]);
                term_println(": read error");
            } else {
                char prefix[40];
                prefix[0] = 0;
                append_hex32(prefix, (int)sizeof(prefix), crc);
                append_str(prefix, (int)sizeof(prefix), "  ");
                append_u32(prefix, (int)sizeof(prefix), app.size);
                append_str(prefix, (int)sizeof(prefix), "  ");
                term_print(prefix);
                term_println(argv[i]);
            }
            continue;
        }
        term_print("crc32: ");
        term_print(argv[i]);
        term_println(": not found");
    }
}

static void cmd_diskinfo(void)
{
    u32 bank_base = SC_BANK_BASE;
    u32 used = 0, files = 0, dirs = 0, total_bytes = 0;
    u32 in_bank_a = 0, in_bank_b = 0, in_legacy = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used) continue;
        used++;
        if (fs_is_dir(i)) {
            dirs++;
        } else if (fs_is_file(i)) {
            files++;
            total_bytes += fs_dir[i].size;
            u32 legacy = FS_DATA_LBA + (u32)i * FS_LEGACY_SECTORS;
            u32 bank_a = bank_base + (u32)i * FS_SLOT_SECTORS;
            u32 bank_b = bank_a + FS_BANK_SECTORS;
            if (fs_dir[i].start_lba == bank_a) in_bank_a++;
            else if (fs_dir[i].start_lba == bank_b) in_bank_b++;
            else if (fs_dir[i].start_lba == legacy) in_legacy++;
        }
    }
    u32 free_nodes = (used < (u32)(FS_MAX_NODES - 1)) ? ((u32)(FS_MAX_NODES - 1) - used) : 0u;
    char line[128];

    term_println("VibeFS2 Storage Geometry:");
    sc_print_kv_u32("  Superblock LBA: ", FS_SUPER_LBA, "");
    str_copy(line, "  Node table LBA: ", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), FS_DIR_LBA);
    append_str(line, (int)sizeof(line), " (");
    append_u32(line, (int)sizeof(line), FS_DIR_SECTORS);
    append_str(line, (int)sizeof(line), " sectors, ");
    append_u32(line, (int)sizeof(line), (u32)FS_MAX_NODES);
    append_str(line, (int)sizeof(line), " slots)");
    term_println(line);

    sc_print_kv_u32("  Legacy data LBA: ", FS_DATA_LBA, " (8 sec/slot)");
    sc_print_kv_u32("  Bank A LBA: ", bank_base, " (128 sec/slot)");
    sc_print_kv_u32("  Bank B LBA: ", bank_base + FS_BANK_SECTORS, " (128 sec/slot)");

    str_copy(line, "  Nodes: ", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), used);
    append_str(line, (int)sizeof(line), " used, ");
    append_u32(line, (int)sizeof(line), free_nodes);
    append_str(line, (int)sizeof(line), " free (");
    append_u32(line, (int)sizeof(line), files);
    append_str(line, (int)sizeof(line), " files, ");
    append_u32(line, (int)sizeof(line), dirs);
    append_str(line, (int)sizeof(line), " dirs)");
    term_println(line);

    str_copy(line, "  File data: ", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), total_bytes);
    append_str(line, (int)sizeof(line), " B (Bank A: ");
    append_u32(line, (int)sizeof(line), in_bank_a);
    append_str(line, (int)sizeof(line), ", Bank B: ");
    append_u32(line, (int)sizeof(line), in_bank_b);
    append_str(line, (int)sizeof(line), ", Legacy: ");
    append_u32(line, (int)sizeof(line), in_legacy);
    append_str(line, (int)sizeof(line), ")");
    term_println(line);

    str_copy(line, "  Write verify: ", (int)sizeof(line));
    append_str(line, (int)sizeof(line), fs_verify_writes ? "ON" : "OFF");
    append_str(line, (int)sizeof(line), " (ok: ");
    append_u32(line, (int)sizeof(line), fs_verify_ok);
    append_str(line, (int)sizeof(line), ", fail: ");
    append_u32(line, (int)sizeof(line), fs_verify_fail);
    append_str(line, (int)sizeof(line), ")");
    term_println(line);

    str_copy(line, "  I/O ops: writes=", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), fs_write_ops);
    append_str(line, (int)sizeof(line), " reads=");
    append_u32(line, (int)sizeof(line), fs_read_ops);
    term_println(line);

    u32 acount = appfs_count();
    str_copy(line, "AppFS Volume (LBA ", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), APPFS_LBA);
    append_str(line, (int)sizeof(line), "): ");
    if (acount > 0) {
        append_str(line, (int)sizeof(line), "mounted, ");
        append_u32(line, (int)sizeof(line), acount);
        append_str(line, (int)sizeof(line), " file(s)");
    } else {
        append_str(line, (int)sizeof(line), "not mounted (0 files)");
    }
    term_println(line);
}

static void cmd_fsmanifest(int argc, char **argv)
{
    static const char manifest_path[] = "/etc/fs-manifest.txt";

    if (argc == 2 && str_eq_ci(argv[1], "save")) {
        int nodes[FS_MAX_NODES];
        int count = 0;
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (!fs_is_file(i)) continue;
            char path[512];
            fs_path_for_node(i, path, (int)sizeof(path));
            if (str_eq_ci(path, manifest_path)) continue;
            nodes[count++] = i;
        }
        /* Insertion-sort file nodes lexicographically by full path. */
        for (int i = 1; i < count; i++) {
            int key = nodes[i];
            char key_path[512];
            fs_path_for_node(key, key_path, (int)sizeof(key_path));
            int j = i - 1;
            while (j >= 0) {
                char cur_path[512];
                fs_path_for_node(nodes[j], cur_path, (int)sizeof(cur_path));
                if (fsck_str_cmp(cur_path, key_path) <= 0) break;
                nodes[j + 1] = nodes[j];
                j--;
            }
            nodes[j + 1] = key;
        }

        u32 pos = 0;
        for (int i = 0; i < count; i++) {
            u32 crc = 0, size = 0;
            char path[512];
            char row[560];
            fs_path_for_node(nodes[i], path, (int)sizeof(path));
            if (!fs_file_crc32(nodes[i], &crc, &size)) {
                term_print("fsmanifest: read error on ");
                term_println(path);
                return;
            }
            row[0] = 0;
            append_hex32(row, (int)sizeof(row), crc);
            append_str(row, (int)sizeof(row), " ");
            append_u32(row, (int)sizeof(row), size);
            append_str(row, (int)sizeof(row), " ");
            append_str(row, (int)sizeof(row), path);
            append_str(row, (int)sizeof(row), "\n");
            u32 rlen = (u32)k_strlen(row);
            if (pos + rlen > FS_FILE_MAX) {
                term_println("fsmanifest: manifest exceeds maximum file size");
                return;
            }
            k_memcpy(file_buf + pos, row, rlen);
            pos += rlen;
        }
        if (fs_resolve("/etc") < 0) {
            (void)fs_mkdir_path("/etc");
        }
        if (!fs_write_file(manifest_path, file_buf, pos)) {
            term_println("fsmanifest: failed to save /etc/fs-manifest.txt");
            return;
        }
        char msg[128];
        str_copy(msg, "Manifest saved: /etc/fs-manifest.txt (", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), (u32)count);
        append_str(msg, (int)sizeof(msg), " files, ");
        append_u32(msg, (int)sizeof(msg), pos);
        append_str(msg, (int)sizeof(msg), " bytes)");
        term_println(msg);
        return;
    }

    if (argc == 2 && str_eq_ci(argv[1], "verify")) {
        u32 msize = 0;
        if (!fs_read_file(manifest_path, file_buf, FS_FILE_MAX, &msize)) {
            term_println("fsmanifest: /etc/fs-manifest.txt not found");
            return;
        }
        file_buf[msize] = 0;

        u32 total = 0, ok_count = 0, changed = 0, missing = 0;
        u32 off = 0;
        while (off < msize) {
            u32 start = off;
            while (off < msize && file_buf[off] != '\n') off++;
            u32 len = off - start;
            if (off < msize && file_buf[off] == '\n') off++;
            if (len > 0 && file_buf[start + len - 1] == '\r') len--;
            if (len == 0) continue;

            total++;
            const char *line = (const char *)(file_buf + start);
            int malformed = 0;
            u32 exp_crc = 0, exp_size = 0;
            u32 p = 0;
            if (len < 12u) {
                malformed = 1;
            } else {
                for (u32 k = 0; k < 8u; k++) {
                    int d = fsck_hex_digit(line[k]);
                    if (d < 0) { malformed = 1; break; }
                    exp_crc = (exp_crc << 4) | (u32)d;
                }
                if (!malformed && line[8] != ' ') malformed = 1;
                p = 9u;
                u32 digits = 0;
                while (!malformed && p < len && line[p] >= '0' && line[p] <= '9') {
                    u32 digit = (u32)(line[p] - '0');
                    if (exp_size > (0xFFFFFFFFu - digit) / 10u) {
                        malformed = 1;
                        break;
                    }
                    exp_size = exp_size * 10u + digit;
                    digits++;
                    p++;
                }
                if (!malformed && (digits == 0 || p >= len || line[p] != ' '))
                    malformed = 1;
                p++;
                if (!malformed && (p >= len || (len - p) >= 512u))
                    malformed = 1;
            }

            if (malformed) {
                changed++;
                term_println("CHANGED  <malformed manifest entry>");
                continue;
            }

            char path[512];
            u32 plen = len - p;
            k_memcpy(path, line + p, plen);
            path[plen] = 0;

            int node = fs_resolve(path);
            if (node < 0 || !fs_is_file(node)) {
                missing++;
                term_print("MISSING  ");
                term_println(path);
                continue;
            }

            u32 cur_crc = 0, cur_size = 0;
            if (!fs_file_crc32(node, &cur_crc, &cur_size)) {
                changed++;
                term_print("CHANGED  ");
                term_print(path);
                term_println(" (read error)");
                continue;
            }

            if (cur_size != exp_size || cur_crc != exp_crc) {
                changed++;
                char detail[80];
                str_copy(detail, " (expected ", (int)sizeof(detail));
                append_hex32(detail, (int)sizeof(detail), exp_crc);
                append_str(detail, (int)sizeof(detail), "/");
                append_u32(detail, (int)sizeof(detail), exp_size);
                append_str(detail, (int)sizeof(detail), ", got ");
                append_hex32(detail, (int)sizeof(detail), cur_crc);
                append_str(detail, (int)sizeof(detail), "/");
                append_u32(detail, (int)sizeof(detail), cur_size);
                append_str(detail, (int)sizeof(detail), ")");
                term_print("CHANGED  ");
                term_print(path);
                term_println(detail);
            } else {
                ok_count++;
                term_print("OK       ");
                term_println(path);
            }
        }

        char summary[128];
        str_copy(summary, "Manifest verify: ", (int)sizeof(summary));
        append_u32(summary, (int)sizeof(summary), total);
        append_str(summary, (int)sizeof(summary), " checked, ");
        append_u32(summary, (int)sizeof(summary), ok_count);
        append_str(summary, (int)sizeof(summary), " OK, ");
        append_u32(summary, (int)sizeof(summary), changed);
        append_str(summary, (int)sizeof(summary), " CHANGED, ");
        append_u32(summary, (int)sizeof(summary), missing);
        append_str(summary, (int)sizeof(summary), " MISSING");
        term_println(summary);
        return;
    }

    term_println("Usage: fsmanifest save|verify");
}

static void cmd_appfsck(void)
{
    u32 count = appfs_count();
    if (count == 0) {
        term_println("appfsck: AppFS not mounted (0 files)");
        return;
    }
    u32 passed = 0, failed = 0, total_bytes = 0;
    for (u32 i = 0; i < count; i++) {
        AppFile entry;
        if (!appfs_entry(i, &entry)) {
            failed++;
            sc_print_kv_u32("FAIL  AppFS entry #", i, " (index/CRC error)");
            continue;
        }
        u32 crc = 0;
        int read_ok = 1;
        for (u32 off = 0; off < entry.size; ) {
            u32 chunk = entry.size - off;
            if (chunk > 4096u) chunk = 4096u;
            if (!appfs_read(&entry, off, file_buf, chunk)) {
                read_ok = 0;
                break;
            }
            crc = vibe_crc32(crc, file_buf, chunk);
            off += chunk;
        }
        if (!read_ok) {
            failed++;
            term_print("FAIL  ");
            term_print(entry.path);
            term_println(" (read error)");
        } else if (crc != entry.crc) {
            failed++;
            char detail[64];
            str_copy(detail, " (crc ", (int)sizeof(detail));
            append_hex32(detail, (int)sizeof(detail), crc);
            append_str(detail, (int)sizeof(detail), " != ");
            append_hex32(detail, (int)sizeof(detail), entry.crc);
            append_str(detail, (int)sizeof(detail), ")");
            term_print("FAIL  ");
            term_print(entry.path);
            term_println(detail);
        } else {
            passed++;
            total_bytes += entry.size;
        }
    }

    char summary[128];
    str_copy(summary, "AppFS check: ", (int)sizeof(summary));
    append_u32(summary, (int)sizeof(summary), passed);
    append_str(summary, (int)sizeof(summary), "/");
    append_u32(summary, (int)sizeof(summary), count);
    append_str(summary, (int)sizeof(summary), " files, ");
    append_u32(summary, (int)sizeof(summary), total_bytes);
    append_str(summary, (int)sizeof(summary), " bytes, ");
    append_u32(summary, (int)sizeof(summary), failed);
    append_str(summary, (int)sizeof(summary), failed == 0 ? " failed - PASS" : " failed - FAIL");
    term_println(summary);
}
