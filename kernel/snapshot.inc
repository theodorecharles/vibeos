/* VibeOS Bootloader Snapshot Rollback System & Self-Updating Kernel Installer.
 *
 * Disk layout (128 MiB base image, strictly between max IWAD LBA 139,263 and
 * vpkg LBA 168,000; never modified by scripts/build-image.py):
 *   LBA 147456 : SNAP_META_LBA (512-byte metadata, magic "VBSNAP01", IEEE CRC-32)
 *   Slot 1 (0) : kernel LBA 147460 (max 6144 sec = 3 MiB), cfg LBA 153604 (64 sec)
 *   Slot 2 (1) : kernel LBA 153672 (max 6144 sec = 3 MiB), cfg LBA 159816 (64 sec)
 *   Slot 3 (2) : kernel LBA 159884 (max 6144 sec = 3 MiB), cfg LBA 166028 (64 sec)
 *
 * Invariants:
 *   - Static BSS strictly <= 8 KiB (verified by _Static_assert).
 *   - Freestanding C99, zero libc, zero 64-bit integer div/mod.
 *   - Exact binary contract with boot/stage2.asm (VibeBoot 2.0) and scripts/build-vku.py.
 */

#define SNAP_META_LBA         147456u
#define SNAP_META_VERSION     1u
#define SNAP_SLOTS            3
#define SNAP_SLOT_MAX_SECTORS 6144u
#define SNAP_CFG_SECTORS      64u
#define SNAP_CFG_MAX_BYTES    (SNAP_CFG_SECTORS * 512u)
#define SNAP_CFG_FILE_MAX     4096u

#define SNAP_ACTIVE_HEAD_LBA  16u
#define SNAP_ACTIVE_HEAD_SEC  2032u /* 2048 - 16 */
#define SNAP_ACTIVE_TAIL_LBA  4096u
#define SNAP_ACTIVE_TAIL_END  8191u
#define SNAP_ACTIVE_MAX_SEC   (SNAP_ACTIVE_HEAD_SEC + (SNAP_ACTIVE_TAIL_END - SNAP_ACTIVE_TAIL_LBA)) /* 6127 */
#define SNAP_STAGE2_TAIL_LBA  8u

#define SNAP_IO_SECTORS       8u
#define SNAP_IO_BYTES         (SNAP_IO_SECTORS * 512u) /* 4096 bytes */

/* Boot flag bits written by VibeBoot 2.0 (boot/stage2.asm) at BOOTINFO + 32. */
#define SNAP_BOOT_FLAG_VERBOSE       1u
#define SNAP_BOOT_FLAG_SAFE          2u
#define SNAP_BOOT_FLAG_HICONTRAST    4u
#define SNAP_BOOT_FLAG_AUTO_ROLLBACK 8u
#define SNAP_ISO_BOOT_MAGIC          0x4F534956u /* 'VISO' from iso_boot.asm */

#define VKU_FORMAT_VERSION    1u
#define VKU_HEADER_SIZE       64u

struct SnapSlotMeta {
    u32 valid;            /* +0:   0 = empty, 1 = valid */
    u32 kernel_lba;       /* +4:   contiguous kernel snapshot start LBA */
    u32 kernel_sectors;   /* +8:   sector count (1..SNAP_ACTIVE_MAX_SEC) */
    u32 kernel_bytes;     /* +12:  exact byte length (or sectors * 512) */
    u32 kernel_crc32;     /* +16:  IEEE CRC-32 across all kernel_sectors * 512 bytes */
    u32 cfg_lba;          /* +20:  config archive start LBA */
    u32 cfg_bytes;        /* +24:  config archive byte count (0..32768) */
    u32 cfg_crc32;        /* +28:  IEEE CRC-32 across cfg_bytes */
    u32 created_seq;      /* +32:  monotonic sequence number */
    u32 timestamp_s;      /* +36:  creation uptime/timestamp hint */
    char label[32];       /* +40:  NUL-terminated snapshot label */
    char version[24];     /* +72:  NUL-terminated kernel version string */
    u8 reserved[16];      /* +96:  zero-padded */
} __attribute__((packed));

struct SnapMeta {
    char magic[8];                /* +0:   "VBSNAP01" */
    u32 version;                  /* +8:   1 */
    u32 active_kernel_sectors;    /* +12:  active kernel sector count (1..6127) */
    u32 active_kernel_crc32;      /* +16:  IEEE CRC-32 across active kernel sectors */
    u32 boot_menu_flag;           /* +20:  1 = always show VibeBoot 2.0 countdown menu */
    u32 boot_once_slot;           /* +24:  0 = none; 1..3 = boot slot once on next reboot */
    u32 pending_update;           /* +28:  1 = unconfirmed sysupdate active */
    u32 boot_attempts;            /* +32:  incremented by stage2 while pending_update==1 */
    u32 rollback_slot;            /* +36:  1..3 = auto-rollback target when attempts>=2 */
    u32 next_seq;                 /* +40:  next monotonic sequence id */
    u32 default_boot_flags;       /* +44:  persisted default boot flags (bits 0..2) */
    char active_version[24];      /* +48:  active kernel version label */
    u32 active_head_crc32;        /* +72:  IEEE CRC-32 of LBA 16 (512B) for stage2 match */
    u32 reserved_hdr;             /* +76:  0 */
    struct SnapSlotMeta slots[SNAP_SLOTS]; /* +80..415 (3 * 112 = 336 bytes) */
    u8 reserved_tail[92];         /* +416..507 */
    u32 meta_crc32;               /* +508..511: IEEE CRC-32 of bytes 0..507 */
} __attribute__((packed));

struct VkuHeader {
    char magic[8];        /* +0:  "VBEKU001" */
    u32 format_version;   /* +8:  1 */
    u32 flags;            /* +12: 0 */
    u32 payload_bytes;    /* +16: raw kernel.bin size (1..SNAP_ACTIVE_MAX_SEC*512) */
    u32 payload_crc32;    /* +20: IEEE CRC-32 across payload_bytes */
    char version[24];     /* +24: NUL-terminated ASCII version string */
    u32 min_boot_ver;     /* +48: 1 */
    u32 build_timestamp;  /* +52: Unix timestamp (low 32 bits) */
    u32 reserved;         /* +56: 0 */
    u32 header_crc32;     /* +60: IEEE CRC-32 across bytes 0..59 */
} __attribute__((packed));

struct SnapCfgHeader {
    char magic[8];        /* "VBCFG001" */
    u32 file_count;
    u32 total_bytes;
} __attribute__((packed));

struct SnapCfgEntryHeader {
    char name[32];
    u32 data_len;
} __attribute__((packed));

_Static_assert(sizeof(struct SnapSlotMeta) == 112u, "SnapSlotMeta must be 112 bytes");
_Static_assert(sizeof(struct SnapMeta) == 512u, "SnapMeta must be exactly 1 sector");
_Static_assert(sizeof(struct VkuHeader) == 64u, "VkuHeader must be 64 bytes");
_Static_assert(sizeof(struct SnapCfgHeader) == 16u, "SnapCfgHeader must be 16 bytes");
_Static_assert(sizeof(struct SnapCfgEntryHeader) == 36u, "SnapCfgEntryHeader must be 36 bytes");

/* Fixed on-disk LBA map for the 3 snapshot slots (strictly < LBA 168,000). */
static const u32 snap_slot_kernel_lba[SNAP_SLOTS] = { 147460u, 153672u, 159884u };
static const u32 snap_slot_cfg_lba[SNAP_SLOTS]    = { 153604u, 159816u, 166028u };

/* Bounded static BSS state (~5.2 KiB total, strictly <= 8 KiB budget). */
static struct SnapMeta snap_meta;
static u8 snap_io_buf[SNAP_IO_BYTES];
static u8 snap_sec_buf[512];
static char snap_last_event[96];
static int snap_meta_loaded;
static int snap_boot_checked;
static u32 snap_booted_slot;
static u32 snap_boot_flags;
static u32 snap_booted_sectors;

_Static_assert(sizeof(snap_meta) + sizeof(snap_io_buf) + sizeof(snap_sec_buf) +
               sizeof(snap_last_event) + 32u <= 8192u,
               "snapshot.inc static BSS must stay within 8 KiB budget");

/* ------------------------------------------------------------------------- */
/* Bootloader handoff readers (BOOTINFO + 28 / + 32 / + 36)                  */
/* ------------------------------------------------------------------------- */

static u32 snap_read_bootinfo_u32(u32 byte_offset)
{
#ifdef SNAPSHOT_HOST_TEST
    return snap_host_read_bootinfo(byte_offset);
#else
    return *(const volatile u32 *)(BOOTINFO_ADDR + byte_offset);
#endif
}

static int snap_is_iso_boot(void)
{
    return snap_read_bootinfo_u32(36u) == SNAP_ISO_BOOT_MAGIC;
}

static u32 boot_snapshot_slot(void)
{
    if (snap_boot_checked) return snap_booted_slot;
    if (snap_is_iso_boot()) return 0u;
    u32 slot = snap_read_bootinfo_u32(28u);
    return slot <= (u32)SNAP_SLOTS ? slot : 0u;
}

static u32 boot_flags(void)
{
    if (snap_boot_checked) return snap_boot_flags;
    if (snap_is_iso_boot()) return 0u;
    return snap_read_bootinfo_u32(32u);
}

static u32 boot_kernel_sectors(void)
{
    if (snap_boot_checked) return snap_booted_sectors;
    if (snap_is_iso_boot()) return 0u;
    return snap_read_bootinfo_u32(36u);
}

/* ------------------------------------------------------------------------- */
/* Internal formatting, sanitization & validation helpers                    */
/* ------------------------------------------------------------------------- */

static int snap_mem_eq(const void *a, const void *b, u32 n)
{
    const u8 *pa = (const u8 *)a;
    const u8 *pb = (const u8 *)b;
    for (u32 i = 0; i < n; i++) {
        if (pa[i] != pb[i]) return 0;
    }
    return 1;
}

static u32 snap_read_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static void snap_sanitize_ascii(char *dst, int cap, const char *src, const char *fallback)
{
    if (!dst || cap <= 0) return;
    k_memset(dst, 0, (u32)cap);
    const char *in = (src && src[0]) ? src : fallback;
    if (!in) return;
    int pos = 0;
    for (int i = 0; in[i] && pos < cap - 1; i++) {
        u8 c = (u8)in[i];
        if (c >= 32u && c <= 126u) dst[pos++] = (char)c;
        else dst[pos++] = '_';
    }
    while (pos > 0 && dst[pos - 1] == ' ') pos--;
    dst[pos] = 0;
    if (!pos && fallback && in != fallback) {
        str_copy(dst, fallback, cap);
    }
}

static int snap_parse_u32(const char *s, u32 *out)
{
    if (!s || !s[0] || !out) return 0;
    u32 val = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') return 0;
        u32 d = (u32)(s[i] - '0');
        if (val > (0xffffffffu - d) / 10u) return 0;
        val = val * 10u + d;
    }
    *out = val;
    return 1;
}

static int snap_ends_with_ci(const char *name, const char *suffix)
{
    int nlen = k_strlen(name);
    int slen = k_strlen(suffix);
    if (slen <= 0 || nlen < slen) return 0;
    return str_eq_ci(name + (nlen - slen), suffix);
}

static int snap_is_etc_config_name(const char *name)
{
    if (!name || !name[0]) return 0;
    return snap_ends_with_ci(name, ".cfg") ||
           snap_ends_with_ci(name, ".conf") ||
           snap_ends_with_ci(name, ".prefs");
}

static void snap_note_event(const char *msg)
{
    if (!msg || !msg[0]) return;
    str_copy(snap_last_event, msg, (int)sizeof(snap_last_event));
    serial_puts(msg);
    serial_puts("\n");
    dmesg_log(msg);
#ifdef KLOG_BOOT
    klog_emit(KLOG_INFO, KLOG_BOOT, msg);
#endif
}

/* ------------------------------------------------------------------------- */
/* Active kernel extent mapping (LBA 16..2047 + LBA 4096..8190)              */
/* ------------------------------------------------------------------------- */

static u32 snap_active_lba_for_index(u32 sector_idx)
{
    if (sector_idx < SNAP_ACTIVE_HEAD_SEC) {
        return SNAP_ACTIVE_HEAD_LBA + sector_idx;
    }
    return SNAP_ACTIVE_TAIL_LBA + (sector_idx - SNAP_ACTIVE_HEAD_SEC);
}

/* Read `count` sectors from active kernel starting at logical index `idx`,
 * never crossing the VibeFS gap in a single ATA batch. */
static int snap_read_active_chunk(u32 idx, u32 count, void *dst)
{
    u8 *out = (u8 *)dst;
    while (count > 0u) {
        u32 batch = count;
        if (idx < SNAP_ACTIVE_HEAD_SEC && idx + batch > SNAP_ACTIVE_HEAD_SEC) {
            batch = SNAP_ACTIVE_HEAD_SEC - idx;
        }
        if (batch > SNAP_IO_SECTORS) batch = SNAP_IO_SECTORS;
        if (!ata_read_sectors(snap_active_lba_for_index(idx), batch, out)) {
            return 0;
        }
        idx += batch;
        count -= batch;
        out += batch * 512u;
    }
    return 1;
}

static int snap_write_active_chunk(u32 idx, u32 count, const void *src)
{
    const u8 *in = (const u8 *)src;
    for (u32 i = 0; i < count; i++) {
        if (!ata_write_data_sector(snap_active_lba_for_index(idx + i), in + i * 512u)) {
            return 0;
        }
    }
    return 1;
}

static int snap_zero_active_range(u32 start_idx, u32 end_idx)
{
    if (start_idx >= end_idx) return 1;
    if (end_idx > SNAP_ACTIVE_MAX_SEC) end_idx = SNAP_ACTIVE_MAX_SEC;
    k_memset(snap_sec_buf, 0, sizeof(snap_sec_buf));
    for (u32 idx = start_idx; idx < end_idx; idx++) {
        if (!ata_write_data_sector(snap_active_lba_for_index(idx), snap_sec_buf)) {
            return 0;
        }
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Metadata load, validation, initialization & atomic commit                 */
/* ------------------------------------------------------------------------- */

static int snap_meta_validate(const struct SnapMeta *m)
{
    if (!m) return 0;
    if (!snap_mem_eq(m->magic, "VBSNAP01", 8u)) return 0;
    if (m->version != SNAP_META_VERSION) return 0;
    u32 calc = vibe_crc32(0u, m, 508u);
    if (calc != m->meta_crc32) return 0;
    if (m->active_kernel_sectors > SNAP_ACTIVE_MAX_SEC) return 0;
    if (m->boot_once_slot > (u32)SNAP_SLOTS) return 0;
    if (m->rollback_slot > (u32)SNAP_SLOTS) return 0;
    for (int i = 0; i < SNAP_SLOTS; i++) {
        const struct SnapSlotMeta *s = &m->slots[i];
        if (!s->valid) continue;
        if (s->valid != 1u) return 0;
        if (s->kernel_lba != snap_slot_kernel_lba[i]) return 0;
        if (s->cfg_lba != snap_slot_cfg_lba[i]) return 0;
        if (s->kernel_sectors == 0u || s->kernel_sectors > SNAP_ACTIVE_MAX_SEC) return 0;
        if (s->cfg_bytes > SNAP_CFG_MAX_BYTES) return 0;
        if (s->label[31] != 0 || s->version[23] != 0) return 0;
    }
    if (m->active_version[23] != 0) return 0;
    return 1;
}

static int snap_meta_load(void)
{
    struct SnapMeta tmp;
    if (!ata_read_sector(SNAP_META_LBA, &tmp)) {
        snap_meta_loaded = 0;
        return 0;
    }
    if (!snap_meta_validate(&tmp)) {
        snap_meta_loaded = 0;
        return 0;
    }
    snap_meta = tmp;
    snap_meta_loaded = 1;
    return 1;
}

static void snap_meta_init_empty(void)
{
    k_memset(&snap_meta, 0, sizeof(snap_meta));
    k_memcpy(snap_meta.magic, "VBSNAP01", 8u);
    snap_meta.version = SNAP_META_VERSION;
    snap_meta.next_seq = 1u;
    for (int i = 0; i < SNAP_SLOTS; i++) {
        snap_meta.slots[i].kernel_lba = snap_slot_kernel_lba[i];
        snap_meta.slots[i].cfg_lba = snap_slot_cfg_lba[i];
    }
}

static int snap_meta_commit(void)
{
    k_memcpy(snap_meta.magic, "VBSNAP01", 8u);
    snap_meta.version = SNAP_META_VERSION;
    snap_meta.active_version[23] = 0;
    for (int i = 0; i < SNAP_SLOTS; i++) {
        snap_meta.slots[i].kernel_lba = snap_slot_kernel_lba[i];
        snap_meta.slots[i].cfg_lba = snap_slot_cfg_lba[i];
        snap_meta.slots[i].label[31] = 0;
        snap_meta.slots[i].version[23] = 0;
    }
    snap_meta.meta_crc32 = vibe_crc32(0u, &snap_meta, 508u);
    if (!ata_write_sector(SNAP_META_LBA, &snap_meta)) {
        return 0;
    }
    /* Read-back verify the metadata sector atomically. */
    if (!ata_read_sector(SNAP_META_LBA, snap_sec_buf) ||
        !snap_mem_eq(snap_sec_buf, &snap_meta, 512u)) {
        return 0;
    }
    snap_meta_loaded = 1;
    return 1;
}

static void snap_meta_ensure(void)
{
    if (!snap_meta_loaded && !snap_meta_load()) {
        snap_meta_init_empty();
    }
}

/* Determine current active kernel sector count reliably:
 * 1) If snap_meta has active_kernel_sectors AND LBA 16 CRC matches active_head_crc32,
 *    use snap_meta.active_kernel_sectors (set by in-guest sysupdate/rollback).
 * 2) Otherwise parse VBKSPAN1 record at the end of stage2.bin (LBA 8).
 * 3) Fallback to BOOTINFO+36 if booted from slot 0, else SNAP_ACTIVE_HEAD_SEC. */
static u32 snap_detect_active_sectors(void)
{
    if (snap_meta_loaded && snap_meta.active_kernel_sectors >= 1u &&
        snap_meta.active_kernel_sectors <= SNAP_ACTIVE_MAX_SEC &&
        ata_read_sector(SNAP_ACTIVE_HEAD_LBA, snap_sec_buf)) {
        u32 head_crc = vibe_crc32(0u, snap_sec_buf, 512u);
        if (head_crc == snap_meta.active_head_crc32) {
            return snap_meta.active_kernel_sectors;
        }
    }
    if (ata_read_sector(SNAP_STAGE2_TAIL_LBA, snap_sec_buf)) {
        /* VBKSPAN1 sits at byte offset 488 (= 512 - 24) of LBA 8. */
        if (snap_mem_eq(snap_sec_buf + 488u, "VBKSPAN1", 8u)) {
            u32 cnt = snap_read_le32(snap_sec_buf + 496u);
            if (cnt >= 1u && cnt <= SNAP_ACTIVE_MAX_SEC) {
                return cnt;
            }
        }
    }
    u32 booted = boot_kernel_sectors();
    if (boot_snapshot_slot() == 0u && booted >= 1u && booted <= SNAP_ACTIVE_MAX_SEC) {
        return booted;
    }
    return SNAP_ACTIVE_HEAD_SEC;
}

/* ------------------------------------------------------------------------- */
/* /etc config archive backup & restore ("VBCFG001", up to 32 KiB)           */
/* ------------------------------------------------------------------------- */

struct SnapCfgWriter {
    u32 base_lba;
    u32 sec_idx;
    u32 buf_pos;
    u32 total_written;
    u32 crc;
    int error;
};

static void snap_cfg_writer_init(struct SnapCfgWriter *w, u32 base_lba)
{
    k_memset(w, 0, sizeof(*w));
    w->base_lba = base_lba;
}

static int snap_cfg_writer_append(struct SnapCfgWriter *w, const void *data, u32 len)
{
    const u8 *p = (const u8 *)data;
    if (w->error) return 0;
    if (w->total_written + len > SNAP_CFG_MAX_BYTES) {
        w->error = 1;
        return 0;
    }
    w->crc = vibe_crc32(w->crc, p, len);
    w->total_written += len;
    while (len > 0u) {
        u32 space = 512u - w->buf_pos;
        u32 take = len < space ? len : space;
        k_memcpy(snap_sec_buf + w->buf_pos, p, take);
        w->buf_pos += take;
        p += take;
        len -= take;
        if (w->buf_pos == 512u) {
            if (!ata_write_data_sector(w->base_lba + w->sec_idx, snap_sec_buf)) {
                w->error = 1;
                return 0;
            }
            w->sec_idx++;
            w->buf_pos = 0u;
        }
    }
    return 1;
}

static int snap_cfg_writer_finish(struct SnapCfgWriter *w)
{
    if (w->error) return 0;
    if (w->buf_pos > 0u) {
        k_memset(snap_sec_buf + w->buf_pos, 0, 512u - w->buf_pos);
        if (!ata_write_data_sector(w->base_lba + w->sec_idx, snap_sec_buf)) {
            w->error = 1;
            return 0;
        }
        w->sec_idx++;
        w->buf_pos = 0u;
    }
    if (w->sec_idx > 0u && !ata_flush()) {
        w->error = 1;
        return 0;
    }
    return 1;
}

/* Read VibeFS file `node` directly into `dst` (max `cap`) without touching file_buf. */
static int snap_read_fs_node_raw(int node, u8 *dst, u32 cap, u32 *size_out)
{
    if (!fs_is_file(node)) return 0;
    u32 sz = fs_dir[node].size;
    if (sz > cap || sz > FS_FILE_MAX) return 0;
    u32 lba = fs_dir[node].start_lba;
    for (u32 off = 0u; off < sz; off += 512u) {
        u8 tmp[512];
        u32 chunk = (sz - off < 512u) ? (sz - off) : 512u;
        if (!ata_read_sector(lba + off / 512u, tmp)) return 0;
        k_memcpy(dst + off, tmp, chunk);
    }
    if (size_out) *size_out = sz;
    return 1;
}

/* Snapshot all /etc .cfg, .conf, and .prefs files into `cfg_lba`. */
static int snap_backup_configs(u32 cfg_lba, u32 *bytes_out, u32 *crc_out)
{
    *bytes_out = 0u;
    *crc_out = 0u;
    int etc_node = fs_resolve("/etc");
    if (etc_node < 0 || !fs_is_dir(etc_node)) {
        return 1; /* No /etc directory yet: empty config snapshot is valid. */
    }

    /* Pass 1: select fitting /etc config nodes and compute exact total_bytes. */
    int nodes[FS_MAX_NODES];
    u32 count = 0u;
    u32 total = (u32)sizeof(struct SnapCfgHeader);
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_is_file(i) || (int)fs_dir[i].parent != etc_node) continue;
        if (!snap_is_etc_config_name(fs_dir[i].name)) continue;
        u32 sz = fs_dir[i].size;
        if (sz > SNAP_CFG_FILE_MAX) continue;
        u32 entry_bytes = (u32)sizeof(struct SnapCfgEntryHeader) + sz;
        if (total + entry_bytes > SNAP_CFG_MAX_BYTES) break;
        nodes[count++] = i;
        total += entry_bytes;
    }
    if (count == 0u) return 1;

    /* Pass 2: stream-write header + entries into cfg_lba. */
    struct SnapCfgWriter w;
    snap_cfg_writer_init(&w, cfg_lba);
    struct SnapCfgHeader hdr;
    k_memset(&hdr, 0, sizeof(hdr));
    k_memcpy(hdr.magic, "VBCFG001", 8u);
    hdr.file_count = count;
    hdr.total_bytes = total;
    if (!snap_cfg_writer_append(&w, &hdr, (u32)sizeof(hdr))) return 0;

    for (u32 k = 0u; k < count; k++) {
        int node = nodes[k];
        u32 sz = 0u;
        if (!snap_read_fs_node_raw(node, snap_io_buf, SNAP_CFG_FILE_MAX, &sz)) {
            return 0;
        }
        struct SnapCfgEntryHeader eh;
        k_memset(&eh, 0, sizeof(eh));
        str_copy(eh.name, fs_dir[node].name, (int)sizeof(eh.name));
        eh.data_len = sz;
        if (!snap_cfg_writer_append(&w, &eh, (u32)sizeof(eh))) return 0;
        if (sz > 0u && !snap_cfg_writer_append(&w, snap_io_buf, sz)) return 0;
    }
    if (!snap_cfg_writer_finish(&w)) return 0;

    *bytes_out = w.total_written;
    *crc_out = w.crc;
    return 1;
}

struct SnapCfgReader {
    u32 base_lba;
    u32 total_bytes;
    u32 pos;
    u32 cached_sec;
    int has_cached;
};

static int snap_cfg_reader_read(struct SnapCfgReader *r, void *dst, u32 len)
{
    if (len > r->total_bytes - r->pos) return 0;
    u8 *out = (u8 *)dst;
    while (len > 0u) {
        u32 sec = r->pos / 512u;
        u32 off = r->pos % 512u;
        if (!r->has_cached || r->cached_sec != sec) {
            if (!ata_read_sector(r->base_lba + sec, snap_sec_buf)) return 0;
            r->cached_sec = sec;
            r->has_cached = 1;
        }
        u32 take = 512u - off;
        if (take > len) take = len;
        k_memcpy(out, snap_sec_buf + off, take);
        out += take;
        r->pos += take;
        len -= take;
    }
    return 1;
}

static int snap_verify_cfg_crc(u32 cfg_lba, u32 cfg_bytes, u32 expected_crc)
{
    if (cfg_bytes == 0u) return 1;
    if (cfg_bytes < (u32)sizeof(struct SnapCfgHeader) || cfg_bytes > SNAP_CFG_MAX_BYTES) {
        return 0;
    }
    u32 crc = 0u;
    u32 rem = cfg_bytes;
    u32 sec = 0u;
    while (rem > 0u) {
        u32 chunk = rem < 512u ? rem : 512u;
        if (!ata_read_sector(cfg_lba + sec, snap_sec_buf)) return 0;
        crc = vibe_crc32(crc, snap_sec_buf, chunk);
        rem -= chunk;
        sec++;
    }
    return crc == expected_crc;
}

static int snap_restore_configs(u32 cfg_lba, u32 cfg_bytes, u32 cfg_crc, u32 *restored_out)
{
    if (restored_out) *restored_out = 0u;
    if (cfg_bytes == 0u) return 1;
    if (!snap_verify_cfg_crc(cfg_lba, cfg_bytes, cfg_crc)) return 0;

    struct SnapCfgReader r;
    k_memset(&r, 0, sizeof(r));
    r.base_lba = cfg_lba;
    r.total_bytes = cfg_bytes;

    struct SnapCfgHeader hdr;
    if (!snap_cfg_reader_read(&r, &hdr, (u32)sizeof(hdr))) return 0;
    if (!snap_mem_eq(hdr.magic, "VBCFG001", 8u) || hdr.total_bytes != cfg_bytes) {
        return 0;
    }
    if (fs_resolve("/etc") < 0) {
        (void)fs_mkdir_path("/etc");
    }

    u32 restored = 0u;
    for (u32 i = 0u; i < hdr.file_count; i++) {
        struct SnapCfgEntryHeader eh;
        if (!snap_cfg_reader_read(&r, &eh, (u32)sizeof(eh))) return 0;
        eh.name[31] = 0;
        if (!eh.name[0] || eh.data_len > SNAP_CFG_FILE_MAX) return 0;
        /* Reject path traversal characters inside filename. */
        for (int c = 0; eh.name[c]; c++) {
            if (eh.name[c] == '/' || eh.name[c] == '\\') return 0;
        }
        if (eh.data_len > 0u && !snap_cfg_reader_read(&r, snap_io_buf, eh.data_len)) {
            return 0;
        }
        char path[48];
        str_copy(path, "/etc/", (int)sizeof(path));
        append_str(path, (int)sizeof(path), eh.name);
        if (fs_write_file(path, snap_io_buf, eh.data_len)) {
            restored++;
        }
    }
    if (restored_out) *restored_out = restored;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Core Snapshot Lifecycle API                                               */
/* ------------------------------------------------------------------------- */

/* Called once during kmain() right after storage/dmesg are available. */
static void snapshot_boot_check(void)
{
    if (snap_is_iso_boot()) {
        snap_booted_slot = 0u;
        snap_boot_flags = 0u;
        snap_booted_sectors = 0u;
    } else {
        snap_booted_slot = snap_read_bootinfo_u32(28u);
        if (snap_booted_slot > (u32)SNAP_SLOTS) snap_booted_slot = 0u;
        snap_boot_flags = snap_read_bootinfo_u32(32u);
        snap_booted_sectors = snap_read_bootinfo_u32(36u);
    }
    snap_boot_checked = 1;

    (void)snap_meta_load();

    char msg[96];
    str_copy(msg, "Snapshot: booted slot ", (int)sizeof(msg));
    append_u32(msg, (int)sizeof(msg), snap_booted_slot);
    if (snap_boot_flags) {
        append_str(msg, (int)sizeof(msg), " flags=");
        if (snap_boot_flags & SNAP_BOOT_FLAG_VERBOSE) append_str(msg, (int)sizeof(msg), "V");
        if (snap_boot_flags & SNAP_BOOT_FLAG_SAFE) append_str(msg, (int)sizeof(msg), "S");
        if (snap_boot_flags & SNAP_BOOT_FLAG_HICONTRAST) append_str(msg, (int)sizeof(msg), "H");
        if (snap_boot_flags & SNAP_BOOT_FLAG_AUTO_ROLLBACK) append_str(msg, (int)sizeof(msg), " AUTO-ROLLBACK");
    }
    snap_note_event(msg);

    if (snap_boot_flags & SNAP_BOOT_FLAG_AUTO_ROLLBACK) {
        snap_note_event("Snapshot: auto-rollback recovered system after failed update boots");
    } else if (snap_meta_loaded && snap_meta.pending_update && snap_booted_slot == 0u) {
        str_copy(msg, "Sysupdate: pending update boot (attempt ", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), snap_meta.boot_attempts);
        append_str(msg, (int)sizeof(msg), "/2); run 'sysupdate confirm'");
        snap_note_event(msg);
    }
}

/* Pick next free slot (0..2), else oldest by created_seq (protecting active rollback_slot). */
static int snap_choose_slot_index(void)
{
    for (int i = 0; i < SNAP_SLOTS; i++) {
        if (!snap_meta.slots[i].valid) return i;
    }
    int best = -1;
    u32 best_seq = 0xffffffffu;
    int protected_idx = (snap_meta.pending_update && snap_meta.rollback_slot >= 1u &&
                         snap_meta.rollback_slot <= (u32)SNAP_SLOTS)
                            ? (int)(snap_meta.rollback_slot - 1u)
                            : -1;
    for (int i = 0; i < SNAP_SLOTS; i++) {
        if (i == protected_idx) continue;
        if (best < 0 || snap_meta.slots[i].created_seq < best_seq) {
            best = i;
            best_seq = snap_meta.slots[i].created_seq;
        }
    }
    return best >= 0 ? best : 0;
}

/* Re-reads every sector of slot (1..3) and verifies exact kernel & config CRC-32. */
static int snapshot_verify(int slot)
{
    if (slot < 1 || slot > SNAP_SLOTS) return 0;
    if (!snap_meta_loaded && !snap_meta_load()) return 0;
    const struct SnapSlotMeta *s = &snap_meta.slots[slot - 1];
    if (!s->valid || s->kernel_lba != snap_slot_kernel_lba[slot - 1]) return 0;
    if (s->kernel_sectors == 0u || s->kernel_sectors > SNAP_ACTIVE_MAX_SEC) return 0;

    u32 crc = 0u;
    u32 idx = 0u;
    while (idx < s->kernel_sectors) {
        u32 batch = s->kernel_sectors - idx;
        if (batch > SNAP_IO_SECTORS) batch = SNAP_IO_SECTORS;
        if (!ata_read_sectors(s->kernel_lba + idx, batch, snap_io_buf)) return 0;
        crc = vibe_crc32(crc, snap_io_buf, batch * 512u);
        idx += batch;
    }
    if (crc != s->kernel_crc32) return 0;
    if (!snap_verify_cfg_crc(s->cfg_lba, s->cfg_bytes, s->cfg_crc32)) return 0;
    return 1;
}

/* Snapshot active kernel (LBA 16.. + LBA 4096..) + /etc configs into next free/oldest slot.
 * Returns 1-based slot index (1..3) on success, 0 on failure. */
static int snapshot_create(const char *label, const char *version)
{
    snap_meta_ensure();
    u32 sectors = snap_detect_active_sectors();
    if (sectors == 0u || sectors > SNAP_ACTIVE_MAX_SEC) return 0;

    int idx = snap_choose_slot_index();
    u32 dst_lba = snap_slot_kernel_lba[idx];
    u32 cfg_lba = snap_slot_cfg_lba[idx];

    /* Copy active kernel sectors to snapshot slot and compute exact IEEE CRC-32. */
    u32 kcrc = 0u;
    u32 head_crc = 0u;
    u32 done = 0u;
    while (done < sectors) {
        u32 batch = sectors - done;
        if (batch > SNAP_IO_SECTORS) batch = SNAP_IO_SECTORS;
        if (!snap_read_active_chunk(done, batch, snap_io_buf)) return 0;
        if (done == 0u) {
            head_crc = vibe_crc32(0u, snap_io_buf, 512u);
        }
        kcrc = vibe_crc32(kcrc, snap_io_buf, batch * 512u);
        for (u32 s = 0u; s < batch; s++) {
            if (!ata_write_data_sector(dst_lba + done + s, snap_io_buf + s * 512u)) {
                return 0;
            }
        }
        done += batch;
    }
    if (!ata_flush()) return 0;

    /* Read-back verify written snapshot kernel CRC-32 before committing metadata. */
    u32 verify_crc = 0u;
    done = 0u;
    while (done < sectors) {
        u32 batch = sectors - done;
        if (batch > SNAP_IO_SECTORS) batch = SNAP_IO_SECTORS;
        if (!ata_read_sectors(dst_lba + done, batch, snap_io_buf)) return 0;
        verify_crc = vibe_crc32(verify_crc, snap_io_buf, batch * 512u);
        done += batch;
    }
    if (verify_crc != kcrc) return 0;

    /* Backup /etc .cfg, .conf, and .prefs files into slot config archive. */
    u32 cfg_bytes = 0u, cfg_crc = 0u;
    if (!snap_backup_configs(cfg_lba, &cfg_bytes, &cfg_crc)) {
        return 0;
    }

    struct SnapMeta prev = snap_meta;
    struct SnapSlotMeta *s = &snap_meta.slots[idx];
    k_memset(s, 0, sizeof(*s));
    s->valid = 1u;
    s->kernel_lba = dst_lba;
    s->kernel_sectors = sectors;
    s->kernel_bytes = sectors * 512u;
    s->kernel_crc32 = kcrc;
    s->cfg_lba = cfg_lba;
    s->cfg_bytes = cfg_bytes;
    s->cfg_crc32 = cfg_crc;
    if (snap_meta.next_seq == 0u) snap_meta.next_seq = 1u;
    s->created_seq = snap_meta.next_seq++;
    s->timestamp_s = platform_ticks_ms() / 1000u;
    snap_sanitize_ascii(s->label, (int)sizeof(s->label), label, "snapshot");
    snap_sanitize_ascii(s->version, (int)sizeof(s->version),
                        (version && version[0]) ? version :
                        (snap_meta.active_version[0] ? snap_meta.active_version : "vibeos"),
                        "vibeos");

    if (snap_meta.active_kernel_sectors == 0u) {
        snap_meta.active_kernel_sectors = sectors;
        snap_meta.active_kernel_crc32 = kcrc;
        snap_meta.active_head_crc32 = head_crc;
    }
    if (!snap_meta.active_version[0]) {
        str_copy(snap_meta.active_version, s->version, (int)sizeof(snap_meta.active_version));
    }

    if (!snap_meta_commit()) {
        snap_meta = prev;
        return 0;
    }

    char msg[96];
    str_copy(msg, "Snapshot: created slot #", (int)sizeof(msg));
    append_u32(msg, (int)sizeof(msg), (u32)(idx + 1));
    append_str(msg, (int)sizeof(msg), " '");
    append_str(msg, (int)sizeof(msg), s->label);
    append_str(msg, (int)sizeof(msg), "'");
    snap_note_event(msg);
    return idx + 1;
}

/* Roll back to verified snapshot `slot` (1..3).
 * immediate_overwrite != 0: copies snapshot kernel into active boot extents & restores /etc configs.
 * immediate_overwrite == 0: sets boot_once_slot = slot for bootloader-driven rollback on next reboot. */
static int snapshot_rollback(int slot, int immediate_overwrite)
{
    if (!snapshot_verify(slot)) return 0;
    struct SnapSlotMeta target = snap_meta.slots[slot - 1];
    struct SnapMeta prev = snap_meta;

    if (!immediate_overwrite) {
        snap_meta.boot_once_slot = (u32)slot;
        if (!snap_meta_commit()) {
            snap_meta = prev;
            return 0;
        }
        char msg[96];
        str_copy(msg, "Snapshot: scheduled boot-once slot #", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), (u32)slot);
        snap_note_event(msg);
        return 1;
    }

    u32 old_sectors = snap_detect_active_sectors();
    u32 new_sectors = target.kernel_sectors;
    u32 head_crc = 0u;
    u32 done = 0u;
    while (done < new_sectors) {
        u32 batch = new_sectors - done;
        if (batch > SNAP_IO_SECTORS) batch = SNAP_IO_SECTORS;
        if (!ata_read_sectors(target.kernel_lba + done, batch, snap_io_buf)) return 0;
        if (done == 0u) {
            head_crc = vibe_crc32(0u, snap_io_buf, 512u);
        }
        if (!snap_write_active_chunk(done, batch, snap_io_buf)) return 0;
        done += batch;
    }
    if (old_sectors > new_sectors) {
        if (!snap_zero_active_range(new_sectors, old_sectors)) return 0;
    }
    if (!ata_flush()) return 0;

    /* Read-back verify active boot extents match exact snapshot CRC-32. */
    u32 check_crc = 0u;
    done = 0u;
    while (done < new_sectors) {
        u32 batch = new_sectors - done;
        if (batch > SNAP_IO_SECTORS) batch = SNAP_IO_SECTORS;
        if (!snap_read_active_chunk(done, batch, snap_io_buf)) return 0;
        check_crc = vibe_crc32(check_crc, snap_io_buf, batch * 512u);
        done += batch;
    }
    if (check_crc != target.kernel_crc32) return 0;

    /* Restore saved /etc config archive if present. */
    u32 restored_cfgs = 0u;
    if (target.cfg_bytes > 0u) {
        (void)snap_restore_configs(target.cfg_lba, target.cfg_bytes, target.cfg_crc32, &restored_cfgs);
    }

    snap_meta.active_kernel_sectors = new_sectors;
    snap_meta.active_kernel_crc32 = target.kernel_crc32;
    snap_meta.active_head_crc32 = head_crc;
    str_copy(snap_meta.active_version, target.version, (int)sizeof(snap_meta.active_version));
    snap_meta.pending_update = 0u;
    snap_meta.boot_attempts = 0u;
    snap_meta.boot_once_slot = 0u;

    if (!snap_meta_commit()) {
        snap_meta = prev;
        return 0;
    }

    char msg[96];
    str_copy(msg, "Snapshot: rolled back active kernel to slot #", (int)sizeof(msg));
    append_u32(msg, (int)sizeof(msg), (u32)slot);
    if (restored_cfgs > 0u) {
        append_str(msg, (int)sizeof(msg), " (");
        append_u32(msg, (int)sizeof(msg), restored_cfgs);
        append_str(msg, (int)sizeof(msg), " cfg)");
    }
    snap_note_event(msg);
    return 1;
}

static int snapshot_delete(int slot)
{
    if (slot < 1 || slot > SNAP_SLOTS) return 0;
    if (!snap_meta_loaded && !snap_meta_load()) return 0;
    if (!snap_meta.slots[slot - 1].valid) return 0;
    if (snap_meta.pending_update && snap_meta.rollback_slot == (u32)slot) {
        return 0; /* Protect active auto-rollback slot until sysupdate confirm. */
    }
    struct SnapMeta prev = snap_meta;
    k_memset(&snap_meta.slots[slot - 1], 0, sizeof(struct SnapSlotMeta));
    snap_meta.slots[slot - 1].kernel_lba = snap_slot_kernel_lba[slot - 1];
    snap_meta.slots[slot - 1].cfg_lba = snap_slot_cfg_lba[slot - 1];
    if (snap_meta.boot_once_slot == (u32)slot) snap_meta.boot_once_slot = 0u;
    if (snap_meta.rollback_slot == (u32)slot) snap_meta.rollback_slot = 0u;
    if (!snap_meta_commit()) {
        snap_meta = prev;
        return 0;
    }
    return 1;
}

static int snapshot_set_menu(int enabled)
{
    snap_meta_ensure();
    struct SnapMeta prev = snap_meta;
    snap_meta.boot_menu_flag = enabled ? 1u : 0u;
    if (!snap_meta_commit()) {
        snap_meta = prev;
        return 0;
    }
    return 1;
}

static int snapshot_set_boot_once(int slot)
{
    if (slot < 0 || slot > SNAP_SLOTS) return 0;
    if (slot == 0) {
        snap_meta_ensure();
        struct SnapMeta prev = snap_meta;
        snap_meta.boot_once_slot = 0u;
        if (!snap_meta_commit()) {
            snap_meta = prev;
            return 0;
        }
        return 1;
    }
    return snapshot_rollback(slot, 0);
}

/* ------------------------------------------------------------------------- */
/* Self-Updating Kernel Installer (.vku "VBEKU001", VibeFS or AppFS stream)  */
/* ------------------------------------------------------------------------- */

struct VkuSource {
    int is_appfs;
    int fs_node;
    AppFile app;
    u32 size;
};

static int vku_source_open(const char *path, struct VkuSource *src)
{
    if (!path || !path[0] || !src) return 0;
    k_memset(src, 0, sizeof(*src));
    int node = fs_resolve(path);
    if (node >= 0 && fs_is_file(node)) {
        src->is_appfs = 0;
        src->fs_node = node;
        src->size = fs_dir[node].size;
        return 1;
    }
    if (appfs_open(path, &src->app)) {
        src->is_appfs = 1;
        src->size = src->app.size;
        return 1;
    }
    return 0;
}

/* Streaming range read from AppFS (>64 KiB supported) or VibeFS without file_buf. */
static int vku_source_read(const struct VkuSource *src, u32 offset, void *dst, u32 len)
{
    if (offset > src->size || len > src->size - offset) return 0;
    if (len == 0u) return 1;
    if (src->is_appfs) {
        return appfs_read(&src->app, offset, dst, len);
    }
    u8 *out = (u8 *)dst;
    u32 base_lba = fs_dir[src->fs_node].start_lba;
    while (len > 0u) {
        u32 sec = offset / 512u;
        u32 off = offset % 512u;
        if (!ata_read_sector(base_lba + sec, snap_sec_buf)) return 0;
        u32 take = 512u - off;
        if (take > len) take = len;
        k_memcpy(out, snap_sec_buf + off, take);
        out += take;
        offset += take;
        len -= take;
    }
    return 1;
}

static int vku_validate_header(const struct VkuHeader *h, u32 file_size)
{
    if (!h) return 0;
    if (file_size < VKU_HEADER_SIZE) return 0;
    if (!snap_mem_eq(h->magic, "VBEKU001", 8u)) return 0;
    if (h->format_version != VKU_FORMAT_VERSION) return 0;
    if (h->reserved != 0u) return 0;
    u32 hcrc = vibe_crc32(0u, h, 60u);
    if (hcrc != h->header_crc32) return 0;
    if (h->payload_bytes == 0u || h->payload_bytes > SNAP_ACTIVE_MAX_SEC * 512u) return 0;
    if (file_size != VKU_HEADER_SIZE + h->payload_bytes) return 0;
    if (h->version[23] != 0 || h->version[0] == 0) return 0;
    for (int i = 0; i < 23 && h->version[i]; i++) {
        u8 c = (u8)h->version[i];
        if (c < 32u || c > 126u) return 0;
    }
    return 1;
}

static int sysupdate_apply_vku(const char *path)
{
    struct VkuSource src;
    if (!vku_source_open(path, &src)) return 0;

    /* Pass 1: verify 64-byte header + full streaming payload CRC-32 before any write. */
    struct VkuHeader hdr;
    if (!vku_source_read(&src, 0u, &hdr, VKU_HEADER_SIZE)) return 0;
    if (!vku_validate_header(&hdr, src.size)) return 0;

    u32 pcrc = 0u;
    u32 off = 0u;
    while (off < hdr.payload_bytes) {
        u32 chunk = hdr.payload_bytes - off;
        if (chunk > SNAP_IO_BYTES) chunk = SNAP_IO_BYTES;
        if (!vku_source_read(&src, VKU_HEADER_SIZE + off, snap_io_buf, chunk)) return 0;
        pcrc = vibe_crc32(pcrc, snap_io_buf, chunk);
        off += chunk;
    }
    if (pcrc != hdr.payload_crc32) return 0;

    /* Pass 2: automatically create verified pre-update rollback snapshot first. */
    snap_meta_ensure();
    u32 old_sectors = snap_detect_active_sectors();
    const char *prev_ver = snap_meta.active_version[0] ? snap_meta.active_version : "active";
    int pre_slot = snapshot_create("pre-update", prev_ver);
    if (pre_slot < 1 || pre_slot > SNAP_SLOTS) return 0;

    /* Pass 3: stream new kernel payload into active boot extents (LBA 16.. + LBA 4096..). */
    u32 new_sectors = (hdr.payload_bytes + 511u) / 512u;
    u32 written_sec_crc = 0u;
    u32 head_crc = 0u;
    u32 sec_idx = 0u;
    off = 0u;
    while (sec_idx < new_sectors) {
        u32 batch = new_sectors - sec_idx;
        if (batch > SNAP_IO_SECTORS) batch = SNAP_IO_SECTORS;
        u32 batch_bytes = batch * 512u;
        u32 avail = hdr.payload_bytes - off;
        u32 take = avail < batch_bytes ? avail : batch_bytes;
        if (take > 0u && !vku_source_read(&src, VKU_HEADER_SIZE + off, snap_io_buf, take)) {
            return 0;
        }
        if (take < batch_bytes) {
            k_memset(snap_io_buf + take, 0, batch_bytes - take);
        }
        if (sec_idx == 0u) {
            head_crc = vibe_crc32(0u, snap_io_buf, 512u);
        }
        written_sec_crc = vibe_crc32(written_sec_crc, snap_io_buf, batch_bytes);
        if (!snap_write_active_chunk(sec_idx, batch, snap_io_buf)) return 0;
        off += take;
        sec_idx += batch;
    }
    if (old_sectors > new_sectors) {
        if (!snap_zero_active_range(new_sectors, old_sectors)) return 0;
    }
    if (!ata_flush()) return 0;

    /* Read-back verify written active boot extents. */
    u32 check_crc = 0u;
    sec_idx = 0u;
    while (sec_idx < new_sectors) {
        u32 batch = new_sectors - sec_idx;
        if (batch > SNAP_IO_SECTORS) batch = SNAP_IO_SECTORS;
        if (!snap_read_active_chunk(sec_idx, batch, snap_io_buf)) return 0;
        check_crc = vibe_crc32(check_crc, snap_io_buf, batch * 512u);
        sec_idx += batch;
    }
    if (check_crc != written_sec_crc) return 0;

    /* Pass 4: atomically commit SNAP_META with pending_update=1 & rollback_slot. */
    struct SnapMeta prev = snap_meta;
    snap_meta.active_kernel_sectors = new_sectors;
    snap_meta.active_kernel_crc32 = written_sec_crc;
    snap_meta.active_head_crc32 = head_crc;
    str_copy(snap_meta.active_version, hdr.version, (int)sizeof(snap_meta.active_version));
    snap_meta.pending_update = 1u;
    snap_meta.boot_attempts = 0u;
    snap_meta.rollback_slot = (u32)pre_slot;
    snap_meta.boot_once_slot = 0u;
    if (!snap_meta_commit()) {
        snap_meta = prev;
        return 0;
    }

    char msg[96];
    str_copy(msg, "Sysupdate: installed ", (int)sizeof(msg));
    append_str(msg, (int)sizeof(msg), hdr.version);
    append_str(msg, (int)sizeof(msg), " (rollback #");
    append_u32(msg, (int)sizeof(msg), (u32)pre_slot);
    append_str(msg, (int)sizeof(msg), ")");
    snap_note_event(msg);
    return 1;
}

static int sysupdate_confirm(void)
{
    if (!snap_meta_loaded && !snap_meta_load()) return 0;
    if (boot_snapshot_slot() != 0u) return 0; /* Must be running active kernel to confirm. */
    if (!snap_meta.pending_update) return 1;
    struct SnapMeta prev = snap_meta;
    snap_meta.pending_update = 0u;
    snap_meta.boot_attempts = 0u;
    if (!snap_meta_commit()) {
        snap_meta = prev;
        return 0;
    }
    snap_note_event("Sysupdate: update confirmed and committed");
    return 1;
}

/* ------------------------------------------------------------------------- */
/* /proc/snapshots bounded formatter                                         */
/* ------------------------------------------------------------------------- */

static void snap_buf_puts(char *buf, int cap, int *pos, const char *s)
{
    if (!buf || cap <= 0 || !pos || !s) return;
    while (*s && *pos < cap - 1) {
        buf[(*pos)++] = *s++;
    }
    buf[*pos] = 0;
}

static void snap_buf_u32(char *buf, int cap, int *pos, u32 val)
{
    char tmp[16];
    tmp[0] = 0;
    append_u32(tmp, (int)sizeof(tmp), val);
    snap_buf_puts(buf, cap, pos, tmp);
}

static void snap_buf_hex32(char *buf, int cap, int *pos, u32 val)
{
    char tmp[12];
    tmp[0] = 0;
    append_hex32(tmp, (int)sizeof(tmp), val);
    snap_buf_puts(buf, cap, pos, tmp);
}

static int snapshot_proc_format(char *buf, int cap)
{
    if (!buf || cap <= 0) return 0;
    buf[0] = 0;
    int pos = 0;

    if (!snap_meta_loaded) (void)snap_meta_load();

    snap_buf_puts(buf, cap, &pos, "booted_slot=");
    snap_buf_u32(buf, cap, &pos, boot_snapshot_slot());
    snap_buf_puts(buf, cap, &pos, " boot_flags=0x");
    snap_buf_hex32(buf, cap, &pos, boot_flags());
    snap_buf_puts(buf, cap, &pos, " booted_sectors=");
    snap_buf_u32(buf, cap, &pos, boot_kernel_sectors());
    snap_buf_puts(buf, cap, &pos, "\nmeta_valid=");
    snap_buf_u32(buf, cap, &pos, snap_meta_loaded ? 1u : 0u);
    snap_buf_puts(buf, cap, &pos, " menu=");
    snap_buf_u32(buf, cap, &pos, snap_meta_loaded ? snap_meta.boot_menu_flag : 0u);
    snap_buf_puts(buf, cap, &pos, " boot_once=");
    snap_buf_u32(buf, cap, &pos, snap_meta_loaded ? snap_meta.boot_once_slot : 0u);
    snap_buf_puts(buf, cap, &pos, " pending_update=");
    snap_buf_u32(buf, cap, &pos, snap_meta_loaded ? snap_meta.pending_update : 0u);
    snap_buf_puts(buf, cap, &pos, " boot_attempts=");
    snap_buf_u32(buf, cap, &pos, snap_meta_loaded ? snap_meta.boot_attempts : 0u);
    snap_buf_puts(buf, cap, &pos, " rollback_slot=");
    snap_buf_u32(buf, cap, &pos, snap_meta_loaded ? snap_meta.rollback_slot : 0u);
    snap_buf_puts(buf, cap, &pos, "\nactive_version=");
    snap_buf_puts(buf, cap, &pos,
                  (snap_meta_loaded && snap_meta.active_version[0]) ? snap_meta.active_version : "active");
    snap_buf_puts(buf, cap, &pos, " active_sectors=");
    snap_buf_u32(buf, cap, &pos, snap_meta_loaded ? snap_meta.active_kernel_sectors : 0u);
    snap_buf_puts(buf, cap, &pos, " active_crc32=0x");
    snap_buf_hex32(buf, cap, &pos, snap_meta_loaded ? snap_meta.active_kernel_crc32 : 0u);
    snap_buf_puts(buf, cap, &pos, "\n");

    for (int i = 0; i < SNAP_SLOTS; i++) {
        snap_buf_puts(buf, cap, &pos, "slot ");
        snap_buf_u32(buf, cap, &pos, (u32)(i + 1));
        snap_buf_puts(buf, cap, &pos, ": ");
        if (!snap_meta_loaded || !snap_meta.slots[i].valid) {
            snap_buf_puts(buf, cap, &pos, "empty lba=");
            snap_buf_u32(buf, cap, &pos, snap_slot_kernel_lba[i]);
            snap_buf_puts(buf, cap, &pos, "\n");
            continue;
        }
        const struct SnapSlotMeta *s = &snap_meta.slots[i];
        snap_buf_puts(buf, cap, &pos, "label=");
        snap_buf_puts(buf, cap, &pos, s->label);
        snap_buf_puts(buf, cap, &pos, " ver=");
        snap_buf_puts(buf, cap, &pos, s->version);
        snap_buf_puts(buf, cap, &pos, " lba=");
        snap_buf_u32(buf, cap, &pos, s->kernel_lba);
        snap_buf_puts(buf, cap, &pos, " sec=");
        snap_buf_u32(buf, cap, &pos, s->kernel_sectors);
        snap_buf_puts(buf, cap, &pos, " crc=0x");
        snap_buf_hex32(buf, cap, &pos, s->kernel_crc32);
        snap_buf_puts(buf, cap, &pos, " cfg=");
        snap_buf_u32(buf, cap, &pos, s->cfg_bytes);
        snap_buf_puts(buf, cap, &pos, "B seq=");
        snap_buf_u32(buf, cap, &pos, s->created_seq);
        snap_buf_puts(buf, cap, &pos, "\n");
    }
    return pos;
}

/* ------------------------------------------------------------------------- */
/* Shell Commands: snapshot & sysupdate                                      */
/* ------------------------------------------------------------------------- */

static void snap_print_list(void)
{
    if (!snap_meta_loaded) (void)snap_meta_load();
    char line[144];
    term_println("VibeOS Bootloader Snapshots (LBA 147456):");

    str_copy(line, "  Booted: slot #", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), boot_snapshot_slot());
    append_str(line, (int)sizeof(line), boot_snapshot_slot() == 0u ? " (Active)" : " (Snapshot)");
    append_str(line, (int)sizeof(line), "  Menu: ");
    append_str(line, (int)sizeof(line), (snap_meta_loaded && snap_meta.boot_menu_flag) ? "ON" : "OFF");
    if (snap_meta_loaded && snap_meta.boot_once_slot) {
        append_str(line, (int)sizeof(line), "  Next-Boot: #");
        append_u32(line, (int)sizeof(line), snap_meta.boot_once_slot);
    }
    term_println(line);

    if (snap_meta_loaded && snap_meta.pending_update) {
        str_copy(line, "  Pending Update: ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), snap_meta.active_version);
        append_str(line, (int)sizeof(line), " (attempts=");
        append_u32(line, (int)sizeof(line), snap_meta.boot_attempts);
        append_str(line, (int)sizeof(line), "/2, rollback=#");
        append_u32(line, (int)sizeof(line), snap_meta.rollback_slot);
        append_str(line, (int)sizeof(line), ")");
        term_println(line);
    }

    for (int i = 0; i < SNAP_SLOTS; i++) {
        str_copy(line, "  [", (int)sizeof(line));
        append_u32(line, (int)sizeof(line), (u32)(i + 1));
        append_str(line, (int)sizeof(line), "] ");
        if (!snap_meta_loaded || !snap_meta.slots[i].valid) {
            append_str(line, (int)sizeof(line), "(empty)");
        } else {
            const struct SnapSlotMeta *s = &snap_meta.slots[i];
            append_str(line, (int)sizeof(line), s->label);
            append_str(line, (int)sizeof(line), " (");
            append_str(line, (int)sizeof(line), s->version);
            append_str(line, (int)sizeof(line), ")  ");
            append_u32(line, (int)sizeof(line), s->kernel_sectors);
            append_str(line, (int)sizeof(line), " sec  crc=0x");
            append_hex32(line, (int)sizeof(line), s->kernel_crc32);
            append_str(line, (int)sizeof(line), "  cfg=");
            append_u32(line, (int)sizeof(line), s->cfg_bytes);
            append_str(line, (int)sizeof(line), "B");
        }
        term_println(line);
    }
}

static void snapshot_shell_cmd(int argc, char **argv)
{
    if (argc == 1 || (argc == 2 && str_eq_ci(argv[1], "list"))) {
        snap_print_list();
        return;
    }
    if (argc == 3 && str_eq_ci(argv[1], "verify")) {
        u32 slot = 0u;
        if (!snap_parse_u32(argv[2], &slot) || slot < 1u || slot > (u32)SNAP_SLOTS) {
            term_println("snapshot: slot must be 1..3");
            return;
        }
        if (snapshot_verify((int)slot)) {
            char line[96];
            str_copy(line, "Snapshot #", (int)sizeof(line));
            append_u32(line, (int)sizeof(line), slot);
            append_str(line, (int)sizeof(line), ": VERIFIED OK (crc=0x");
            append_hex32(line, (int)sizeof(line), snap_meta.slots[slot - 1].kernel_crc32);
            append_str(line, (int)sizeof(line), ")");
            term_println(line);
        } else {
            term_println("snapshot: VERIFY FAILED (empty or corrupt CRC-32)");
        }
        return;
    }
#if !__STDC_HOSTED__
    if (account_count() > 0 && account_current() != 0) {
        term_println("snapshot: administrator sign-in required.");
        return;
    }
#endif
    if (argc >= 3 && str_eq_ci(argv[1], "create")) {
        const char *ver = (argc >= 4) ? argv[3] : NULL;
        int slot = snapshot_create(argv[2], ver);
        if (slot > 0) {
            char line[128];
            str_copy(line, "Snapshot created in slot #", (int)sizeof(line));
            append_u32(line, (int)sizeof(line), (u32)slot);
            append_str(line, (int)sizeof(line), " (");
            append_u32(line, (int)sizeof(line), snap_meta.slots[slot - 1].kernel_sectors);
            append_str(line, (int)sizeof(line), " sec, crc=0x");
            append_hex32(line, (int)sizeof(line), snap_meta.slots[slot - 1].kernel_crc32);
            append_str(line, (int)sizeof(line), ")");
            term_println(line);
        } else {
            term_println("snapshot: create failed");
        }
        return;
    }
    if ((argc == 3 || argc == 4) && str_eq_ci(argv[1], "rollback")) {
        u32 slot = 0u;
        if (!snap_parse_u32(argv[2], &slot) || slot < 1u || slot > (u32)SNAP_SLOTS) {
            term_println("snapshot: slot must be 1..3");
            return;
        }
        int immediate = 1;
        if (argc == 4 && str_eq_ci(argv[3], "next")) immediate = 0;
        if (snapshot_rollback((int)slot, immediate)) {
            term_println(immediate
                             ? "Snapshot restored to active kernel & /etc configs. Reboot to boot it."
                             : "Snapshot scheduled for next boot (boot-once). Reboot to test.");
        } else {
            term_println("snapshot: rollback failed (slot empty or CRC mismatch)");
        }
        return;
    }
    if (argc == 3 && str_eq_ci(argv[1], "boot")) {
        u32 slot = 0u;
        if (!snap_parse_u32(argv[2], &slot) || slot > (u32)SNAP_SLOTS) {
            term_println("snapshot: slot must be 0..3");
            return;
        }
        if (snapshot_set_boot_once((int)slot)) {
            char line[96];
            if (slot == 0u) {
                str_copy(line, "Next boot set to active kernel (slot #0)", (int)sizeof(line));
            } else {
                str_copy(line, "Next boot scheduled for snapshot slot #", (int)sizeof(line));
                append_u32(line, (int)sizeof(line), slot);
            }
            term_println(line);
        } else {
            term_println("snapshot: unable to schedule slot (empty or corrupt)");
        }
        return;
    }
    if (argc == 3 && str_eq_ci(argv[1], "delete")) {
        u32 slot = 0u;
        if (!snap_parse_u32(argv[2], &slot) || slot < 1u || slot > (u32)SNAP_SLOTS) {
            term_println("snapshot: slot must be 1..3");
            return;
        }
        if (snapshot_delete((int)slot)) {
            term_println("Snapshot deleted.");
        } else {
            term_println("snapshot: delete failed (empty or protected rollback slot)");
        }
        return;
    }
    if (argc == 3 && str_eq_ci(argv[1], "menu")) {
        if (str_eq_ci(argv[2], "on")) {
            term_println(snapshot_set_menu(1) ? "Bootloader menu: ON" : "snapshot: disk write failed");
            return;
        }
        if (str_eq_ci(argv[2], "off")) {
            term_println(snapshot_set_menu(0) ? "Bootloader menu: OFF" : "snapshot: disk write failed");
            return;
        }
    }
    term_println("Usage: snapshot [list|create <label> [ver]|rollback <1..3> [next]|boot <0..3>|verify <1..3>|delete <1..3>|menu on|off]");
}

static void sysupdate_shell_cmd(int argc, char **argv)
{
    if (argc == 1 || (argc == 2 && str_eq_ci(argv[1], "status"))) {
        if (!snap_meta_loaded) (void)snap_meta_load();
        char line[144];
        term_println("VibeOS Kernel Self-Updater (sysupdate):");
        str_copy(line, "  Active version: ", (int)sizeof(line));
        append_str(line, (int)sizeof(line),
                   (snap_meta_loaded && snap_meta.active_version[0]) ? snap_meta.active_version : "(unknown)");
        append_str(line, (int)sizeof(line), "  sectors=");
        append_u32(line, (int)sizeof(line), snap_detect_active_sectors());
        term_println(line);

        str_copy(line, "  Booted slot: #", (int)sizeof(line));
        append_u32(line, (int)sizeof(line), boot_snapshot_slot());
        append_str(line, (int)sizeof(line), "  boot_flags=0x");
        append_hex32(line, (int)sizeof(line), boot_flags());
        term_println(line);

        if (snap_meta_loaded && snap_meta.pending_update) {
            str_copy(line, "  Status: PENDING CONFIRMATION (attempts=", (int)sizeof(line));
            append_u32(line, (int)sizeof(line), snap_meta.boot_attempts);
            append_str(line, (int)sizeof(line), "/2, auto-rollback=#");
            append_u32(line, (int)sizeof(line), snap_meta.rollback_slot);
            append_str(line, (int)sizeof(line), ")");
            term_println(line);
        } else {
            term_println("  Status: COMMITTED (no pending update)");
        }
        return;
    }
    if (argc == 3 && str_eq_ci(argv[1], "apply")) {
#if !__STDC_HOSTED__
        if (account_count() > 0 && account_current() != 0) {
            term_println("sysupdate: administrator sign-in required.");
            return;
        }
#endif
        if (sysupdate_apply_vku(argv[2])) {
            char line[144];
            str_copy(line, "sysupdate: installed ", (int)sizeof(line));
            append_str(line, (int)sizeof(line), snap_meta.active_version);
            append_str(line, (int)sizeof(line), " (");
            append_u32(line, (int)sizeof(line), snap_meta.active_kernel_sectors);
            append_str(line, (int)sizeof(line), " sec, rollback=#");
            append_u32(line, (int)sizeof(line), snap_meta.rollback_slot);
            append_str(line, (int)sizeof(line), "). Reboot & run 'sysupdate confirm'.");
            term_println(line);
        } else {
            term_println("sysupdate: failed to validate or apply .vku bundle");
        }
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "confirm")) {
#if !__STDC_HOSTED__
        if (account_count() > 0 && account_current() != 0) {
            term_println("sysupdate: administrator sign-in required.");
            return;
        }
#endif
        if (sysupdate_confirm()) {
            term_println("sysupdate: update confirmed and committed.");
        } else {
            term_println("sysupdate: confirm failed (boot into active kernel first)");
        }
        return;
    }
    term_println("Usage: sysupdate [status | apply <path.vku> | confirm]");
}
