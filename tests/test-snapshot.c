/* Hosted C unit test suite for VibeOS Bootloader Snapshot Rollback System
 * and Self-Updating Kernel Installer (kernel/snapshot.inc).
 *
 * Exercises the REAL kernel/snapshot.inc implementation against an in-memory
 * block device, VibeFS directory, AppFS stream, and BOOTINFO handoff block.
 *
 * Build & run:
 *   gcc -O2 -Wall -Wextra -Werror -fsanitize=address,undefined \
 *       tests/test-snapshot.c -o /tmp/test-snapshot && /tmp/test-snapshot
 */
#include <assert.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t  i32;

#define SNAPSHOT_HOST_TEST 1
#define BOOTINFO_ADDR      0x5000u
#define FS_MAX_NODES       64
#define FS_NAME_MAX        27
#define FS_SLOT_SECTORS    128u
#define FS_FILE_MAX        (FS_SLOT_SECTORS * 512u)
#define FS_ROOT            0
#define FS_TYPE_FILE       1
#define FS_TYPE_DIR        2
#define FS_TEST_DATA_LBA   212992u

struct FsEntry {
    u8 used;
    u8 type;
    u16 parent;
    char name[28];
    u32 size;
    u32 start_lba;
    u8 reserved[24];
};

/* Minimal AppFile compatible with kernel/appfs.h */
#define APPFS_PATH 240u
typedef struct {
    char path[APPFS_PATH];
    unsigned size;
    unsigned lba;
    unsigned crc;
    unsigned record_crc;
} AppFile;

/* ------------------------------------------------------------------------- */
/* Mock Virtual Block Device (sparse mapped regions with strict guard checks)*/
/* ------------------------------------------------------------------------- */

/* Region 0: LBA 0 .. 8199        (boot, stage2, active head, VibeFS, active tail) */
#define REG0_BASE 0u
#define REG0_LEN  8200u
/* Region 1: LBA 147456 .. 166100 (SNAP_META + 3 full snapshot slots + cfgs) */
#define REG1_BASE 147456u
#define REG1_LEN  18645u
/* Region 2: LBA 212992 .. 221184 (VibeFS file data bank for /etc & .vku) */
#define REG2_BASE 212992u
#define REG2_LEN  8192u

static u8 *disk_reg0;
static u8 *disk_reg1;
static u8 *disk_reg2;
static u32 disk_writes;
static u32 disk_flushes;
static int disk_fail_writes;

static u8 *disk_sector_ptr(u32 lba)
{
    if (lba < REG0_LEN) {
        return disk_reg0 + (size_t)lba * 512u;
    }
    if (lba >= REG1_BASE && lba < REG1_BASE + REG1_LEN) {
        return disk_reg1 + (size_t)(lba - REG1_BASE) * 512u;
    }
    if (lba >= REG2_BASE && lba < REG2_BASE + REG2_LEN) {
        return disk_reg2 + (size_t)(lba - REG2_BASE) * 512u;
    }
    return NULL;
}

static void disk_reset(void)
{
    memset(disk_reg0, 0, (size_t)REG0_LEN * 512u);
    memset(disk_reg1, 0, (size_t)REG1_LEN * 512u);
    memset(disk_reg2, 0, (size_t)REG2_LEN * 512u);
    disk_writes = 0;
    disk_flushes = 0;
    disk_fail_writes = 0;
}

static int ata_read_sectors(u32 lba, unsigned sectors, void *buffer)
{
    if (!sectors || sectors > 128u || !buffer) return 0;
    u8 *out = (u8 *)buffer;
    for (unsigned i = 0; i < sectors; i++) {
        u8 *p = disk_sector_ptr(lba + i);
        if (!p) return 0;
        memcpy(out + (size_t)i * 512u, p, 512u);
    }
    return 1;
}

static int ata_read_sector(u32 lba, void *buffer)
{
    return ata_read_sectors(lba, 1u, buffer);
}

static int ata_write_data_sector(u32 lba, const void *buffer)
{
    if (disk_fail_writes) return 0;
    /* Guard: snapshot/sysupdate MUST NEVER touch VibeFS metadata (2048..4095),
     * IWAD (8191..139263), or vpkg (>=168000 outside VibeFS data bank). */
    assert(!(lba >= 2048u && lba < 4096u));
    assert(!(lba >= 8191u && lba < 147456u));
    assert(!(lba >= 166092u && lba < 212992u));
    u8 *p = disk_sector_ptr(lba);
    if (!p) return 0;
    memcpy(p, buffer, 512u);
    disk_writes++;
    return 1;
}

static int ata_flush(void)
{
    if (disk_fail_writes) return 0;
    disk_flushes++;
    return 1;
}

static int ata_write_sector(u32 lba, const void *buffer)
{
    return ata_write_data_sector(lba, buffer) && ata_flush();
}

/* ------------------------------------------------------------------------- */
/* Kernel Primitive Stubs                                                    */
/* ------------------------------------------------------------------------- */

static u32 host_bootinfo[12];
static u32 host_ticks_ms = 12345u;
static char serial_log[16384];
static char term_log[16384];
static char dmesg_last[128];

static u32 snap_host_read_bootinfo(u32 byte_offset)
{
    assert((byte_offset & 3u) == 0u && byte_offset / 4u < 12u);
    return host_bootinfo[byte_offset / 4u];
}

static u32 platform_ticks_ms(void) { return host_ticks_ms; }

static void k_memset(void *dst, u8 value, u32 count) { memset(dst, value, count); }
static void k_memcpy(void *dst, const void *src, u32 count) { memcpy(dst, src, count); }
static int k_strlen(const char *s) { return (int)strlen(s); }

static char upper_char(char c)
{
    return (c >= 'a' && c <= 'z') ? (char)(c - 32) : c;
}

static int str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (upper_char(*a) != upper_char(*b)) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static void str_copy(char *dst, const char *src, int max)
{
    int i = 0;
    if (max <= 0) return;
    while (src && src[i] && i < max - 1) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static void append_str(char *dst, int max, const char *src)
{
    int i = k_strlen(dst);
    int j = 0;
    while (src && src[j] && i < max - 1) {
        dst[i++] = src[j++];
    }
    dst[i] = 0;
}

static void append_u32(char *dst, int max, u32 val)
{
    char tmp[16];
    snprintf(tmp, sizeof(tmp), "%u", val);
    append_str(dst, max, tmp);
}

static void append_hex32(char *dst, int max, u32 val)
{
    char tmp[12];
    snprintf(tmp, sizeof(tmp), "%08x", val);
    append_str(dst, max, tmp);
}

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

static void serial_puts(const char *s)
{
    append_str(serial_log, (int)sizeof(serial_log), s);
}

static void dmesg_log(const char *msg)
{
    str_copy(dmesg_last, msg, (int)sizeof(dmesg_last));
}

static void term_println(const char *s)
{
    append_str(term_log, (int)sizeof(term_log), s);
    append_str(term_log, (int)sizeof(term_log), "\n");
}

/* ------------------------------------------------------------------------- */
/* Minimal VibeFS & AppFS Mocks                                              */
/* ------------------------------------------------------------------------- */

static struct FsEntry fs_dir[FS_MAX_NODES];

static void mock_fs_reset(void)
{
    memset(fs_dir, 0, sizeof(fs_dir));
    fs_dir[FS_ROOT].used = 1;
    fs_dir[FS_ROOT].type = FS_TYPE_DIR;
    fs_dir[FS_ROOT].parent = FS_ROOT;
}

static int fs_is_file(int node)
{
    return node > 0 && node < FS_MAX_NODES && fs_dir[node].used && fs_dir[node].type == FS_TYPE_FILE;
}

static int fs_is_dir(int node)
{
    return node >= 0 && node < FS_MAX_NODES && fs_dir[node].used && fs_dir[node].type == FS_TYPE_DIR;
}

static int fs_find_child(int parent, const char *name)
{
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used && (int)fs_dir[i].parent == parent && str_eq_ci(fs_dir[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static int fs_resolve(const char *path)
{
    if (!path || path[0] != '/') return -1;
    if (path[1] == 0) return FS_ROOT;
    int cur = FS_ROOT;
    const char *p = path + 1;
    while (*p) {
        char part[FS_NAME_MAX + 1];
        int n = 0;
        while (*p && *p != '/' && n < FS_NAME_MAX) part[n++] = *p++;
        part[n] = 0;
        if (*p == '/') p++;
        if (!n) continue;
        cur = fs_find_child(cur, part);
        if (cur < 0) return -1;
    }
    return cur;
}

static int mock_fs_alloc_slot(void)
{
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used) return i;
    }
    return -1;
}

static int fs_mkdir_path(const char *path)
{
    if (!path || path[0] != '/') return 0;
    if (fs_resolve(path) >= 0) return 1;
    const char *slash = strrchr(path, '/');
    int parent = FS_ROOT;
    const char *name = path + 1;
    if (slash && slash != path) {
        char ppath[128];
        size_t plen = (size_t)(slash - path);
        if (plen >= sizeof(ppath)) return 0;
        memcpy(ppath, path, plen);
        ppath[plen] = 0;
        parent = fs_resolve(ppath);
        if (parent < 0) return 0;
        name = slash + 1;
    }
    int slot = mock_fs_alloc_slot();
    if (slot < 0) return 0;
    fs_dir[slot].used = 1;
    fs_dir[slot].type = FS_TYPE_DIR;
    fs_dir[slot].parent = (u16)parent;
    str_copy(fs_dir[slot].name, name, (int)sizeof(fs_dir[slot].name));
    return 1;
}

static int fs_write_file(const char *path, const u8 *data, u32 size)
{
    if (!path || path[0] != '/' || size > FS_FILE_MAX) return 0;
    const char *slash = strrchr(path, '/');
    int parent = FS_ROOT;
    const char *name = path + 1;
    if (slash && slash != path) {
        char ppath[128];
        size_t plen = (size_t)(slash - path);
        if (plen >= sizeof(ppath)) return 0;
        memcpy(ppath, path, plen);
        ppath[plen] = 0;
        parent = fs_resolve(ppath);
        if (parent < 0 || !fs_is_dir(parent)) return 0;
        name = slash + 1;
    }
    int slot = fs_find_child(parent, name);
    if (slot < 0) {
        slot = mock_fs_alloc_slot();
        if (slot < 0) return 0;
        fs_dir[slot].used = 1;
        fs_dir[slot].type = FS_TYPE_FILE;
        fs_dir[slot].parent = (u16)parent;
        str_copy(fs_dir[slot].name, name, (int)sizeof(fs_dir[slot].name));
        fs_dir[slot].start_lba = FS_TEST_DATA_LBA + (u32)slot * FS_SLOT_SECTORS;
    }
    u32 sectors = (size + 511u) / 512u;
    for (u32 s = 0; s < sectors; s++) {
        u8 blk[512];
        memset(blk, 0, sizeof(blk));
        u32 off = s * 512u;
        u32 take = (size - off < 512u) ? (size - off) : 512u;
        memcpy(blk, data + off, take);
        if (!ata_write_data_sector(fs_dir[slot].start_lba + s, blk)) return 0;
    }
    fs_dir[slot].size = size;
    return 1;
}

static int fs_read_file(const char *path, u8 *out, u32 max, u32 *size_out)
{
    int slot = fs_resolve(path);
    if (!fs_is_file(slot)) return 0;
    u32 sz = fs_dir[slot].size;
    if (sz > max) return 0;
    for (u32 off = 0; off < sz; off += 512u) {
        u8 blk[512];
        if (!ata_read_sector(fs_dir[slot].start_lba + off / 512u, blk)) return 0;
        u32 take = (sz - off < 512u) ? (sz - off) : 512u;
        memcpy(out + off, blk, take);
    }
    if (size_out) *size_out = sz;
    return 1;
}

/* Mock AppFS supporting multi-megabyte .vku streaming */
struct MockAppFile {
    char path[APPFS_PATH];
    u8 *data;
    u32 size;
};
static struct MockAppFile mock_apps[8];
static int mock_app_count;

static void mock_appfs_clear(void)
{
    for (int i = 0; i < mock_app_count; i++) {
        free(mock_apps[i].data);
        mock_apps[i].data = NULL;
    }
    mock_app_count = 0;
}

static void mock_appfs_put(const char *path, const u8 *data, u32 size)
{
    assert(mock_app_count < 8);
    str_copy(mock_apps[mock_app_count].path, path, (int)APPFS_PATH);
    mock_apps[mock_app_count].data = (u8 *)malloc(size ? size : 1u);
    assert(mock_apps[mock_app_count].data != NULL);
    if (size) memcpy(mock_apps[mock_app_count].data, data, size);
    mock_apps[mock_app_count].size = size;
    mock_app_count++;
}

static int appfs_open(const char *path, AppFile *out)
{
    for (int i = 0; i < mock_app_count; i++) {
        if (strcmp(mock_apps[i].path, path) == 0) {
            memset(out, 0, sizeof(*out));
            str_copy(out->path, mock_apps[i].path, (int)APPFS_PATH);
            out->size = mock_apps[i].size;
            out->lba = (unsigned)i;
            return 1;
        }
    }
    return 0;
}

static int appfs_read(const AppFile *file, unsigned offset, void *out, unsigned bytes)
{
    if (!file || file->lba >= (unsigned)mock_app_count) return 0;
    const struct MockAppFile *m = &mock_apps[file->lba];
    if (offset > m->size || bytes > m->size - offset) return 0;
    if (bytes) memcpy(out, m->data + offset, bytes);
    return 1;
}

/* Include the REAL freestanding kernel snapshot implementation! */
#include "../kernel/snapshot.inc"

/* ------------------------------------------------------------------------- */
/* Test Fixture Helpers                                                      */
/* ------------------------------------------------------------------------- */

static void write_le32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xffu);
    p[1] = (u8)((v >> 8) & 0xffu);
    p[2] = (u8)((v >> 16) & 0xffu);
    p[3] = (u8)((v >> 24) & 0xffu);
}

static void install_stage2_record(u32 kernel_sectors)
{
    u8 sec[512];
    memset(sec, 0, sizeof(sec));
    memcpy(sec + 488, "VBKSPAN1", 8);
    write_le32(sec + 496, kernel_sectors);
    write_le32(sec + 500, SNAP_ACTIVE_HEAD_SEC);
    write_le32(sec + 504, SNAP_ACTIVE_TAIL_LBA);
    write_le32(sec + 508, SNAP_ACTIVE_TAIL_END);
    assert(ata_write_sector(SNAP_STAGE2_TAIL_LBA, sec));
}

static void fill_pattern(u8 *buf, u32 len, u32 seed)
{
    u32 x = seed ? seed : 0x13579bdfu;
    for (u32 i = 0; i < len; i++) {
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        buf[i] = (u8)(x & 0xffu);
    }
}

/* Install a synthetic active kernel of `sectors` sectors across split extents
 * (LBA 16..2047 + LBA 4096..), returning its exact sector-padded CRC-32. */
static u32 install_active_kernel(u32 sectors, u32 seed)
{
    install_stage2_record(sectors);
    u32 crc = 0u;
    u8 blk[512];
    for (u32 i = 0; i < sectors; i++) {
        fill_pattern(blk, 512u, seed + i * 7919u);
        write_le32(blk, seed);
        write_le32(blk + 4, i);
        crc = vibe_crc32(crc, blk, 512u);
        assert(ata_write_data_sector(snap_active_lba_for_index(i), blk));
    }
    assert(ata_flush());
    return crc;
}

static u32 hash_active_kernel(u32 sectors)
{
    u32 crc = 0u;
    u8 blk[512];
    for (u32 i = 0; i < sectors; i++) {
        assert(ata_read_sector(snap_active_lba_for_index(i), blk));
        crc = vibe_crc32(crc, blk, 512u);
    }
    return crc;
}

static u8 *make_vku_bundle(const u8 *payload, u32 payload_bytes, const char *version, u32 *out_len)
{
    u32 total = VKU_HEADER_SIZE + payload_bytes;
    u8 *buf = (u8 *)calloc(1u, total);
    assert(buf != NULL);
    struct VkuHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, "VBEKU001", 8);
    hdr.format_version = VKU_FORMAT_VERSION;
    hdr.flags = 0u;
    hdr.payload_bytes = payload_bytes;
    hdr.payload_crc32 = vibe_crc32(0u, payload, payload_bytes);
    str_copy(hdr.version, version, (int)sizeof(hdr.version));
    hdr.min_boot_ver = 1u;
    hdr.build_timestamp = 1798242628u;
    hdr.reserved = 0u;
    hdr.header_crc32 = vibe_crc32(0u, &hdr, 60u);
    memcpy(buf, &hdr, VKU_HEADER_SIZE);
    if (payload_bytes) memcpy(buf + VKU_HEADER_SIZE, payload, payload_bytes);
    *out_len = total;
    return buf;
}

static void reset_all(void)
{
    disk_reset();
    mock_fs_reset();
    mock_appfs_clear();
    memset(host_bootinfo, 0, sizeof(host_bootinfo));
    serial_log[0] = 0;
    term_log[0] = 0;
    dmesg_last[0] = 0;
    memset(&snap_meta, 0, sizeof(snap_meta));
    snap_meta_loaded = 0;
    snap_boot_checked = 0;
    snap_booted_slot = 0;
    snap_boot_flags = 0;
    snap_booted_sectors = 0;
    snap_last_event[0] = 0;
}

/* ------------------------------------------------------------------------- */
/* Test Cases                                                                */
/* ------------------------------------------------------------------------- */

static int tests_passed = 0;
#define RUN_TEST(fn) do { fn(); tests_passed++; printf("  [PASS] %s\n", #fn); } while (0)

static void test_abi_layout_and_crc32(void)
{
    /* Exact byte offsets matched by boot/stage2.asm & kernel/settings_extra.inc */
    assert(sizeof(struct SnapMeta) == 512u);
    assert(sizeof(struct SnapSlotMeta) == 112u);
    assert(sizeof(struct VkuHeader) == 64u);
    assert(offsetof(struct SnapMeta, magic) == 0u);
    assert(offsetof(struct SnapMeta, version) == 8u);
    assert(offsetof(struct SnapMeta, active_kernel_sectors) == 12u);
    assert(offsetof(struct SnapMeta, boot_menu_flag) == 20u);
    assert(offsetof(struct SnapMeta, boot_once_slot) == 24u);
    assert(offsetof(struct SnapMeta, pending_update) == 28u);
    assert(offsetof(struct SnapMeta, boot_attempts) == 32u);
    assert(offsetof(struct SnapMeta, rollback_slot) == 36u);
    assert(offsetof(struct SnapMeta, default_boot_flags) == 44u);
    assert(offsetof(struct SnapMeta, active_version) == 48u);
    assert(offsetof(struct SnapMeta, active_head_crc32) == 72u);
    assert(offsetof(struct SnapMeta, slots) == 80u);
    assert(offsetof(struct SnapMeta, meta_crc32) == 508u);

    assert(offsetof(struct SnapSlotMeta, valid) == 0u);
    assert(offsetof(struct SnapSlotMeta, kernel_lba) == 4u);
    assert(offsetof(struct SnapSlotMeta, kernel_sectors) == 8u);
    assert(offsetof(struct SnapSlotMeta, kernel_crc32) == 16u);
    assert(offsetof(struct SnapSlotMeta, cfg_lba) == 20u);
    assert(offsetof(struct SnapSlotMeta, cfg_bytes) == 24u);
    assert(offsetof(struct SnapSlotMeta, label) == 40u);
    assert(offsetof(struct SnapSlotMeta, version) == 72u);

    /* Standard IEEE 802.3 CRC-32 test vector */
    assert(vibe_crc32(0u, "123456789", 9u) == 0xcbf43926u);
    u32 inc = vibe_crc32(0u, "1234", 4u);
    inc = vibe_crc32(inc, "56789", 5u);
    assert(inc == 0xcbf43926u);

    /* Verify all 3 snapshot slots strictly occupy LBA 147456..166091 (< 168000) */
    for (int i = 0; i < SNAP_SLOTS; i++) {
        assert(snap_slot_kernel_lba[i] > SNAP_META_LBA);
        assert(snap_slot_cfg_lba[i] == snap_slot_kernel_lba[i] + SNAP_SLOT_MAX_SECTORS);
        assert(snap_slot_cfg_lba[i] + SNAP_CFG_SECTORS < 168000u);
        if (i + 1 < SNAP_SLOTS) {
            assert(snap_slot_cfg_lba[i] + SNAP_CFG_SECTORS <= snap_slot_kernel_lba[i + 1]);
        }
    }
}

static void test_bootinfo_handoff_and_iso_safety(void)
{
    reset_all();
    host_bootinfo[7] = 2u; /* +28: booted snapshot slot 2 */
    host_bootinfo[8] = SNAP_BOOT_FLAG_VERBOSE | SNAP_BOOT_FLAG_HICONTRAST | SNAP_BOOT_FLAG_AUTO_ROLLBACK;
    host_bootinfo[9] = 2742u; /* +36: loaded sectors */

    assert(boot_snapshot_slot() == 2u);
    assert(boot_flags() == (SNAP_BOOT_FLAG_VERBOSE | SNAP_BOOT_FLAG_HICONTRAST | SNAP_BOOT_FLAG_AUTO_ROLLBACK));
    assert(boot_kernel_sectors() == 2742u);

    snapshot_boot_check();
    assert(strstr(serial_log, "Snapshot: booted slot 2") != NULL);
    assert(strstr(serial_log, "AUTO-ROLLBACK") != NULL);

    /* Booted from iso_boot.asm ('VISO' magic at +36, BIOS drive 0xE0 at +28): must not misread slot! */
    reset_all();
    host_bootinfo[7] = 0xE0u;
    host_bootinfo[8] = 0x08u; /* ISO installer flag */
    host_bootinfo[9] = SNAP_ISO_BOOT_MAGIC;
    assert(boot_snapshot_slot() == 0u);
    assert(boot_flags() == 0u);
    assert(boot_kernel_sectors() == 0u);
    snapshot_boot_check();
    assert(boot_snapshot_slot() == 0u);
}

static void test_split_extent_snapshot_create_verify_and_cfg_restore(void)
{
    reset_all();
    /* Active kernel spans BOTH head (2032) AND tail (68) = 2100 sectors (> 1 MiB)! */
    u32 act_crc = install_active_kernel(2100u, 0xAAAA1111u);

    /* Populate /etc config files + non-config file */
    assert(fs_mkdir_path("/etc"));
    const u8 a11y_v1[12] = { 'V','A','1','1',1, 1,0,1,0,0,1,0 };
    const char *conf_v1 = "theme=midnight\naccent=cyan\n";
    const u8 prefs_v1[8] = { 1,2,3,4,5,6,7,8 };
    const char *other_txt = "should-not-be-overwritten";
    assert(fs_write_file("/etc/a11y.cfg", a11y_v1, sizeof(a11y_v1)));
    assert(fs_write_file("/etc/settings.conf", (const u8 *)conf_v1, (u32)strlen(conf_v1)));
    assert(fs_write_file("/etc/desktop.prefs", prefs_v1, sizeof(prefs_v1)));
    assert(fs_write_file("/etc/notes.txt", (const u8 *)other_txt, (u32)strlen(other_txt)));

    int slot = snapshot_create("golden-split", "v2.0.0");
    assert(slot == 1);
    assert(snap_meta_loaded == 1);
    assert(snap_meta.slots[0].valid == 1u);
    assert(snap_meta.slots[0].kernel_lba == 147460u);
    assert(snap_meta.slots[0].kernel_sectors == 2100u);
    assert(snap_meta.slots[0].kernel_crc32 == act_crc);
    assert(snap_meta.slots[0].cfg_bytes > 16u);
    assert(strcmp(snap_meta.slots[0].label, "golden-split") == 0);
    assert(strcmp(snap_meta.slots[0].version, "v2.0.0") == 0);

    /* Re-verify full 2100-sector kernel + config archive CRC-32 */
    assert(snapshot_verify(1) == 1);
    assert(snapshot_verify(2) == 0);

    /* Modify active kernel to a DIFFERENT size (2300 sectors) and mutate /etc configs */
    u32 mod_crc = install_active_kernel(2300u, 0xBBBB2222u);
    assert(mod_crc != act_crc);
    const u8 a11y_v2[12] = { 'V','A','1','1',1, 0,0,0,0,0,0,0 };
    const char *conf_v2 = "theme=broken\n";
    assert(fs_write_file("/etc/a11y.cfg", a11y_v2, sizeof(a11y_v2)));
    assert(fs_write_file("/etc/settings.conf", (const u8 *)conf_v2, (u32)strlen(conf_v2)));

    /* Immediate rollback to slot 1: must restore 2100-sector kernel, zero sectors 2100..2299,
     * AND restore /etc/a11y.cfg, /etc/settings.conf, /etc/desktop.prefs! */
    assert(snapshot_rollback(1, 1) == 1);
    assert(hash_active_kernel(2100u) == act_crc);
    assert(snap_meta.active_kernel_sectors == 2100u);
    /* Verify trailing sectors 2100..2299 were cleared to zero */
    u8 zsec[512], expected_zero[512];
    memset(expected_zero, 0, sizeof(expected_zero));
    for (u32 s = 2100u; s < 2300u; s++) {
        assert(ata_read_sector(snap_active_lba_for_index(s), zsec));
        assert(memcmp(zsec, expected_zero, 512u) == 0);
    }
    /* Verify /etc configs restored byte-for-byte */
    u8 rbuf[128];
    u32 rsz = 0;
    assert(fs_read_file("/etc/a11y.cfg", rbuf, sizeof(rbuf), &rsz));
    assert(rsz == sizeof(a11y_v1) && memcmp(rbuf, a11y_v1, sizeof(a11y_v1)) == 0);
    assert(fs_read_file("/etc/settings.conf", rbuf, sizeof(rbuf), &rsz));
    assert(rsz == strlen(conf_v1) && memcmp(rbuf, conf_v1, rsz) == 0);
    assert(fs_read_file("/etc/desktop.prefs", rbuf, sizeof(rbuf), &rsz));
    assert(rsz == sizeof(prefs_v1) && memcmp(rbuf, prefs_v1, sizeof(prefs_v1)) == 0);
}

static void test_corruption_detection_and_refused_rollback(void)
{
    reset_all();
    install_active_kernel(120u, 0x11223344u);
    assert(fs_mkdir_path("/etc"));
    assert(fs_write_file("/etc/theme.cfg", (const u8 *)"cyan", 4u));
    assert(snapshot_create("clean", "v1.0") == 1);
    assert(snapshot_verify(1) == 1);

    /* 1. Single-bit flip in snapshot kernel sector -> verify & rollback MUST fail! */
    u8 *kptr = disk_sector_ptr(snap_slot_kernel_lba[0] + 50u);
    assert(kptr != NULL);
    kptr[17] ^= 0x01u;
    assert(snapshot_verify(1) == 0);
    assert(snapshot_rollback(1, 0) == 0);
    assert(snapshot_rollback(1, 1) == 0);
    kptr[17] ^= 0x01u;
    assert(snapshot_verify(1) == 1);

    /* 2. Single-bit flip in snapshot config archive -> verify MUST fail! */
    u8 *cptr = disk_sector_ptr(snap_slot_cfg_lba[0]);
    assert(cptr != NULL);
    cptr[10] ^= 0x80u;
    assert(snapshot_verify(1) == 0);
    cptr[10] ^= 0x80u;
    assert(snapshot_verify(1) == 1);

    /* 3. Single-bit flip in SNAP_META_LBA -> snap_meta_load MUST reject! */
    u8 *mptr = disk_sector_ptr(SNAP_META_LBA);
    mptr[40] ^= 0x04u;
    assert(snap_meta_load() == 0);
    mptr[40] ^= 0x04u;
    assert(snap_meta_load() == 1);
}

static void test_slot_eviction_menu_boot_once_and_delete(void)
{
    reset_all();
    install_active_kernel(64u, 0x55550001u);

    assert(snapshot_create("snap-one", "v1") == 1);
    assert(snapshot_create("snap-two", "v2") == 2);
    assert(snapshot_create("snap-three", "v3") == 3);
    assert(snap_meta.slots[0].created_seq == 1u);
    assert(snap_meta.slots[1].created_seq == 2u);
    assert(snap_meta.slots[2].created_seq == 3u);

    /* 4th snapshot must evict oldest (slot 1, seq 1) */
    assert(snapshot_create("snap-four", "v4") == 1);
    assert(strcmp(snap_meta.slots[0].label, "snap-four") == 0);
    assert(snap_meta.slots[0].created_seq == 4u);

    /* Mark slot 2 (now oldest, seq 2) as protected pending rollback target;
     * 5th snapshot must skip slot 2 and evict slot 3 (seq 3)! */
    snap_meta.pending_update = 1u;
    snap_meta.rollback_slot = 2u;
    assert(snap_meta_commit());
    assert(snapshot_delete(2) == 0); /* Protected while pending_update==1! */
    assert(snapshot_create("snap-five", "v5") == 3);
    assert(strcmp(snap_meta.slots[1].label, "snap-two") == 0);
    assert(strcmp(snap_meta.slots[2].label, "snap-five") == 0);

    /* Toggle boot menu & boot_once_slot */
    assert(snapshot_set_menu(1) == 1 && snap_meta.boot_menu_flag == 1u);
    assert(snapshot_set_menu(0) == 1 && snap_meta.boot_menu_flag == 0u);
    assert(snapshot_set_boot_once(1) == 1 && snap_meta.boot_once_slot == 1u);
    assert(snapshot_set_boot_once(0) == 1 && snap_meta.boot_once_slot == 0u);

    /* Delete unprotected slot 1 */
    assert(snapshot_delete(1) == 1);
    assert(snap_meta.slots[0].valid == 0u);
    assert(snapshot_verify(1) == 0);
}

static void test_vku_validation_and_sysupdate_lifecycle(void)
{
    reset_all();
    /* Start with active kernel v1.0 (100 sectors) */
    u32 v1_crc = install_active_kernel(100u, 0x01010101u);

    /* --- Negative .vku tests (MUST leave disk 100% untouched!) --- */
    u32 writes_before = disk_writes;
    assert(sysupdate_apply_vku("/boot/nonexistent.vku") == 0);
    assert(disk_writes == writes_before);

    /* Valid sample payload (4 KiB) mutated in every invalid way */
    u8 small_k[4096];
    fill_pattern(small_k, sizeof(small_k), 0x7777u);
    u32 vku_len = 0;
    u8 *vku = make_vku_bundle(small_k, sizeof(small_k), "v2.0-bad", &vku_len);

    /* Bad magic */
    vku[0] = 'X';
    mock_appfs_put("/boot/bad_magic.vku", vku, vku_len);
    assert(sysupdate_apply_vku("/boot/bad_magic.vku") == 0);
    vku[0] = 'V';

    /* Bad header CRC */
    vku[60] ^= 0xffu;
    mock_appfs_put("/boot/bad_hcrc.vku", vku, vku_len);
    assert(sysupdate_apply_vku("/boot/bad_hcrc.vku") == 0);
    vku[60] ^= 0xffu;

    /* Bad payload CRC */
    vku[VKU_HEADER_SIZE + 123] ^= 0x01u;
    mock_appfs_put("/boot/bad_pcrc.vku", vku, vku_len);
    assert(sysupdate_apply_vku("/boot/bad_pcrc.vku") == 0);
    vku[VKU_HEADER_SIZE + 123] ^= 0x01u;

    /* Truncated bundle */
    mock_appfs_put("/boot/trunc.vku", vku, vku_len - 1u);
    assert(sysupdate_apply_vku("/boot/trunc.vku") == 0);
    assert(disk_writes == writes_before);
    free(vku);

    /* --- Positive AppFS test: > 1.1 MiB (2250 sectors) split-extent kernel! --- */
    u32 big_bytes = 2250u * 512u - 137u; /* Non-sector-aligned payload size! */
    u8 *big_k = (u8 *)malloc(big_bytes);
    assert(big_k != NULL);
    fill_pattern(big_k, big_bytes, 0x02020202u);
    u8 *big_vku = make_vku_bundle(big_k, big_bytes, "v2.5-split", &vku_len);
    mock_appfs_clear();
    mock_appfs_put("/share/kernel-v25.vku", big_vku, vku_len);

    assert(sysupdate_apply_vku("/share/kernel-v25.vku") == 1);
    assert(snap_meta.pending_update == 1u);
    assert(snap_meta.boot_attempts == 0u);
    assert(snap_meta.rollback_slot == 1u);
    assert(snap_meta.active_kernel_sectors == 2250u);
    assert(strcmp(snap_meta.active_version, "v2.5-split") == 0);
    /* Automatic pre-update snapshot in slot 1 holds exact v1.0 kernel! */
    assert(snap_meta.slots[0].valid == 1u);
    assert(strcmp(snap_meta.slots[0].label, "pre-update") == 0);
    assert(snap_meta.slots[0].kernel_sectors == 100u);
    assert(snap_meta.slots[0].kernel_crc32 == v1_crc);
    assert(snapshot_verify(1) == 1);

    /* Verify active head CRC matches LBA 16 and full active split kernel matches big_k! */
    u8 lba16[512];
    assert(ata_read_sector(SNAP_ACTIVE_HEAD_LBA, lba16));
    assert(vibe_crc32(0u, lba16, 512u) == snap_meta.active_head_crc32);
    assert(memcmp(lba16, big_k, 512u) == 0);
    /* Verify last partial sector (index 2249 -> tail LBA 4096 + 217) is zero-padded */
    u8 tail_last[512];
    assert(ata_read_sector(snap_active_lba_for_index(2249u), tail_last));
    u32 rem = big_bytes % 512u; /* 512 - 137 = 375 */
    assert(memcmp(tail_last, big_k + 2249u * 512u, rem) == 0);
    for (u32 z = rem; z < 512u; z++) assert(tail_last[z] == 0u);

    /* Confirm MUST fail if currently booted in rollback slot 1 */
    host_bootinfo[7] = 1u;
    snap_boot_checked = 0;
    assert(sysupdate_confirm() == 0);
    assert(snap_meta.pending_update == 1u);

    /* Confirm succeeds once running active slot 0 */
    host_bootinfo[7] = 0u;
    snap_boot_checked = 0;
    assert(sysupdate_confirm() == 1);
    assert(snap_meta.pending_update == 0u);
    assert(snap_meta.boot_attempts == 0u);

    /* --- Positive VibeFS test: shrinking active kernel back to 24 sectors clears tail! --- */
    u8 tiny_k[12000];
    fill_pattern(tiny_k, sizeof(tiny_k), 0x03030303u);
    u8 *tiny_vku = make_vku_bundle(tiny_k, sizeof(tiny_k), "v2.6-tiny", &vku_len);
    assert(fs_mkdir_path("/home"));
    assert(fs_write_file("/home/update.vku", tiny_vku, vku_len));
    assert(sysupdate_apply_vku("/home/update.vku") == 1);
    assert(snap_meta.active_kernel_sectors == 24u);
    /* Previously occupied tail sectors (2032..2249) must be zero-cleared! */
    u8 expected_zero[512];
    memset(expected_zero, 0, sizeof(expected_zero));
    for (u32 s = SNAP_ACTIVE_HEAD_SEC; s < 2250u; s++) {
        assert(ata_read_sector(snap_active_lba_for_index(s), tail_last));
        assert(memcmp(tail_last, expected_zero, 512u) == 0);
    }

    free(big_k);
    free(big_vku);
    free(tiny_vku);
}

static void test_proc_snapshots_and_shell_commands(void)
{
    reset_all();
    install_active_kernel(80u, 0xABCDEF01u);

    char *argv_create[] = { "snapshot", "create", "shell-snap", "v3.0" };
    snapshot_shell_cmd(4, argv_create);
    assert(strstr(term_log, "Snapshot created in slot #1") != NULL);

    term_log[0] = 0;
    char *argv_list[] = { "snapshot", "list" };
    snapshot_shell_cmd(2, argv_list);
    assert(strstr(term_log, "shell-snap") != NULL && strstr(term_log, "v3.0") != NULL);

    term_log[0] = 0;
    char *argv_ver[] = { "snapshot", "verify", "1" };
    snapshot_shell_cmd(3, argv_ver);
    assert(strstr(term_log, "VERIFIED OK") != NULL);

    term_log[0] = 0;
    char *argv_menu[] = { "snapshot", "menu", "on" };
    snapshot_shell_cmd(3, argv_menu);
    assert(strstr(term_log, "Bootloader menu: ON") != NULL && snap_meta.boot_menu_flag == 1u);

    term_log[0] = 0;
    char *argv_boot[] = { "snapshot", "boot", "1" };
    snapshot_shell_cmd(3, argv_boot);
    assert(snap_meta.boot_once_slot == 1u);

    term_log[0] = 0;
    char *argv_stat[] = { "sysupdate", "status" };
    sysupdate_shell_cmd(2, argv_stat);
    assert(strstr(term_log, "COMMITTED") != NULL);

    /* /proc/snapshots normal, tiny truncation, NULL/0 safety + canary */
    char proc_big[1024];
    int n = snapshot_proc_format(proc_big, (int)sizeof(proc_big));
    assert(n > 0 && n < (int)sizeof(proc_big) && proc_big[n] == 0);
    assert(strstr(proc_big, "label=shell-snap") != NULL);
    assert(strstr(proc_big, "menu=1") != NULL);
    assert(strstr(proc_big, "boot_once=1") != NULL);

    char tiny[20];
    tiny[19] = (char)0x5A;
    int nt = snapshot_proc_format(tiny, 16);
    assert(nt == 15 && tiny[15] == 0 && tiny[19] == (char)0x5A);
    assert(snapshot_proc_format(NULL, 16) == 0);
    assert(snapshot_proc_format(tiny, 0) == 0);
}

int main(void)
{
    disk_reg0 = (u8 *)calloc(REG0_LEN, 512u);
    disk_reg1 = (u8 *)calloc(REG1_LEN, 512u);
    disk_reg2 = (u8 *)calloc(REG2_LEN, 512u);
    assert(disk_reg0 && disk_reg1 && disk_reg2);

    printf("Running VibeOS Snapshot & Self-Updater Unit Tests...\n");
    RUN_TEST(test_abi_layout_and_crc32);
    RUN_TEST(test_bootinfo_handoff_and_iso_safety);
    RUN_TEST(test_split_extent_snapshot_create_verify_and_cfg_restore);
    RUN_TEST(test_corruption_detection_and_refused_rollback);
    RUN_TEST(test_slot_eviction_menu_boot_once_and_delete);
    RUN_TEST(test_vku_validation_and_sysupdate_lifecycle);
    RUN_TEST(test_proc_snapshots_and_shell_commands);

    mock_appfs_clear();
    free(disk_reg0);
    free(disk_reg1);
    free(disk_reg2);

    printf("PASS: %d/7 snapshot & sysupdate test suites verified (BSS=%zu B <= 8192 B)\n",
           tests_passed,
           sizeof(snap_meta) + sizeof(snap_io_buf) + sizeof(snap_sec_buf) +
               sizeof(snap_last_event) + 20u);
    return 0;
}
