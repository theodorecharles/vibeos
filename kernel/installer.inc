/* VibeOS Bare-Metal & VMware Guided Disk Installer Subsystem.
 *
 * Provides:
 *   - Multi-channel IDE/ATA + ATAPI drive scanner across all 4 legacy channels:
 *       0: Primary Master   (0x1F0 / 0x3F6, drive 0xE0)
 *       1: Primary Slave    (0x1F0 / 0x3F6, drive 0xF0)
 *       2: Secondary Master (0x170 / 0x376, drive 0xE0)
 *       3: Secondary Slave  (0x170 / 0x376, drive 0xF0)
 *   - Real ATA IDENTIFY (0xEC) + ATAPI IDENTIFY PACKET DEVICE (0xA1) probing,
 *     strict ATAPI CD/DVD-ROM detection (0x14/0xEB, 0x69/0x96) so optical media
 *     is always marked read-only and never selectable as an install target.
 *   - Real target disk installer streaming MBR (boot.bin), Stage2 (stage2.bin),
 *     Kernel Extents 1 & 2, fresh VibeFS2 initialization + clean account journal,
 *     and AppFS volume copy, followed by post-write IEEE CRC-32 readback
 *     verification across boot sector, stage2, kernel extents, and AppFS.
 *   - Unified install source discovery supporting:
 *       1) Embedded AppFS /share/install/{boot.bin,stage2.bin,kernel.bin}
 *       2) Live ISO /VIBEOS/VIBEOS.IMG (via BOOTINFO+48 img_iso_lba or ISO-9660
 *          scan on ATAPI CD/DVD or Hybrid USB/ATA ISO media)
 *       3) Live ISO /VIBEOS/{BOOT.BIN,STAGE2.BIN,KERNEL.BIN} individual payload
 *       4) Live boot disk via kernel ata_read_sectors()
 *       5) Alternate ATA hard disk source
 *   - Shell command `install [scan|disks|status|to <0..3> --confirm]`
 *   - `/proc/disks` formatter `installer_proc_format(char *buf, int cap)`
 *
 * Included in kernel/kernel.c right before `#include "x64/process.inc"`.
 * Freestanding 32-bit i386 C99: zero libc, zero 64-bit divmod, <= 8 KiB BSS.
 */

#include "appfs.h"

#define INSTALLER_MAX_DRIVES 4

/* Matches boot/iso_boot.asm BOOTINFO ABI at 0x5000:
 *   +28 (u32): boot_drive       (zero-extended BIOS DL)
 *   +32 (u32): boot_flags       (0x08=INSTALLER, 0x04=LIVE, 0x01=SAFE)
 *   +36 (u32): iso_magic        (0x4F534956 'VISO' when booted from iso_boot)
 *   +40 (u32): iso_sector_size  (512 or 2048)
 *   +44 (u32): kernel_bytes     (loaded kernel byte length)
 *   +48 (u32): img_iso_lba      (2048-byte ISO LBA of /VIBEOS/VIBEOS.IMG or 0)
 *   +52 (u32): img_bytes        (byte length of /VIBEOS/VIBEOS.IMG or 0)
 */
#ifndef BOOT_FLAG_SAFE
#define BOOT_FLAG_SAFE      0x01u
#endif
#ifndef BOOT_FLAG_LIVE
#define BOOT_FLAG_LIVE      0x04u
#endif
#ifndef BOOT_FLAG_INSTALLER
#define BOOT_FLAG_INSTALLER 0x08u
#endif

#define BOOTINFO_ISO_MAGIC        0x4F534956u /* 'VISO' */
#define BOOTINFO_DRIVE_OFFSET     28u
#define BOOTINFO_FLAGS_OFFSET     32u
#define BOOTINFO_ISOMAGIC_OFFSET  36u
#define BOOTINFO_SECSIZE_OFFSET   40u
#define BOOTINFO_KBYTES_OFFSET    44u
#define BOOTINFO_IMGLBA_OFFSET    48u
#define BOOTINFO_IMGBYTES_OFFSET  52u

#ifndef ACCOUNT_FIRST_LBA
#define ACCOUNT_FIRST_LBA 3584u
#endif

#ifndef ACCOUNT_SECTORS
#define ACCOUNT_SECTORS 128u
#endif

/* Exact VibeOS disk layout constants matching scripts/build-image.py & stage2.asm */
#define INST_STAGE_LBA       1u
#define INST_STAGE_SECTORS   8u
#define INST_KERNEL_LBA      16u
#define INST_HEAD_SECTORS    (2048u - INST_KERNEL_LBA) /* 2032 */
#define INST_TAIL_LBA        4096u
#define INST_TAIL_END        8191u
#define INST_MAX_KSECTORS    (INST_HEAD_SECTORS + INST_TAIL_END - INST_TAIL_LBA) /* 6127 */
#define INST_IWAD_HEADER_LBA 8191u
#define INST_MIN_DISK_MIB    132u
#define INST_MIN_SECTORS     (INST_MIN_DISK_MIB * 2048u)
#define INST_MAX_LBA28       0x0FFFFFFFu

#define INST_BATCH_SECTORS   8u /* 8 * 512 = 4096 B transfer buffer */

enum InstDevType {
    INST_DEV_NONE  = 0,
    INST_DEV_ATA   = 1,
    INST_DEV_ATAPI = 2
};

enum InstDiskStatus {
    INST_STAT_NONE      = 0,
    INST_STAT_BLANK     = 1,
    INST_STAT_VIBEOS    = 2,
    INST_STAT_MBR_DATA  = 3,
    INST_STAT_HAS_DATA  = 4,
    INST_STAT_READONLY  = 5,
    INST_STAT_TOO_SMALL = 6,
    INST_STAT_ISO_MEDIA = 7
};

enum InstSourceKind {
    INST_SRC_NONE          = 0,
    INST_SRC_APPFS_PAYLOAD = 1, /* AppFS /share/install/{boot,stage2,kernel}.bin */
    INST_SRC_ISO_IMG       = 2, /* /VIBEOS/VIBEOS.IMG inside ATAPI or Hybrid ATA ISO */
    INST_SRC_ISO_FILES     = 3, /* /VIBEOS/{BOOT,STAGE2,KERNEL}.BIN inside ISO-9660 */
    INST_SRC_LIVE_DISK     = 4, /* kernel ata_read_sectors() boot disk */
    INST_SRC_ALT_ATA       = 5  /* Another ATA hard disk */
};

struct InstChannelDesc {
    u16 io;
    u16 ctrl;
    u8 slave;
    const char *short_name;
    const char *proc_name;
};

static const struct InstChannelDesc inst_channels[INSTALLER_MAX_DRIVES] = {
    { 0x1F0u, 0x3F6u, 0u, "Pri Master", "pri_master" },
    { 0x1F0u, 0x3F6u, 1u, "Pri Slave ", "pri_slave"  },
    { 0x170u, 0x376u, 0u, "Sec Master", "sec_master" },
    { 0x170u, 0x376u, 1u, "Sec Slave ", "sec_slave"  }
};

struct InstallerDrive {
    u8 present;
    u8 type;
    u8 writable;
    u8 status;
    u8 has_mbr;
    u8 has_vibefs;
    u8 has_appfs;
    u8 has_vbkspan;
    u16 io_base;
    u16 ctrl_base;
    u8 slave;
    u8 is_hybrid_iso;
    u8 pad1;
    u8 pad2;
    u32 sectors;
    u32 size_mib;
    char model[44];
};

struct InstSource {
    int kind;
    int src_drive;
    int src_is_atapi;
    u32 iso_base_lba512;   /* 512B LBA of VIBEOS.IMG for INST_SRC_ISO_IMG */
    u32 iso_boot_lba512;   /* 512B LBA of /VIBEOS/BOOT.BIN for INST_SRC_ISO_FILES */
    u32 iso_stage2_lba512; /* 512B LBA of /VIBEOS/STAGE2.BIN for INST_SRC_ISO_FILES */
    u32 iso_kernel_lba512; /* 512B LBA of /VIBEOS/KERNEL.BIN for INST_SRC_ISO_FILES */
    u32 iso_kernel_bytes;
    u32 kernel_sectors;
    u32 head_sectors;
    u32 tail_sectors;
    int has_appfs;
    int appfs_from_kind;
    int appfs_drive;
    int appfs_is_atapi;
    u32 appfs_iso_base;
    u32 appfs_end_lba;
    u32 appfs_count;
    u32 appfs_dir_crc;
    AppFile f_boot;
    AppFile f_stage2;
    AppFile f_kernel;
};

/* Static BSS footprint:
 *   inst_drives[4]          :  272 B
 *   inst_xfer_buf[4096]     : 4096 B
 *   inst_iso_cache[2048]    : 2048 B
 *   scalars & CRC telemetry :   48 B
 *   TOTAL                   : 6464 B (6.31 KiB <= 8 KiB budget)
 */
static struct InstallerDrive inst_drives[INSTALLER_MAX_DRIVES];
static u8 inst_xfer_buf[INST_BATCH_SECTORS * 512u] __attribute__((aligned(4)));
static u8 inst_iso_cache[2048] __attribute__((aligned(4)));
static int inst_probed;
static int inst_iso_cache_drive;
static u32 inst_iso_cache_lba;
static int inst_iso_cache_valid;
static int inst_last_target;
static int inst_last_ok;
static u32 inst_last_sectors_written;
static u32 inst_last_crc_boot;
static u32 inst_last_crc_stage2;
static u32 inst_last_crc_k1;
static u32 inst_last_crc_k2;
static u32 inst_last_crc_appfs;

/* ------------------------------------------------------------------------- */
/* Small freestanding helpers (zero libc, zero 64-bit divmod)                */
/* ------------------------------------------------------------------------- */

static u32 inst_rd32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static int inst_bytes_zero(const u8 *p, u32 len)
{
    for (u32 i = 0; i < len; i++) {
        if (p[i] != 0) return 0;
    }
    return 1;
}

static int inst_mem_eq(const u8 *a, const char *b, u32 len)
{
    for (u32 i = 0; i < len; i++) {
        if (a[i] != (u8)b[i]) return 0;
    }
    return 1;
}

static void inst_append_hex32(char *dst, int cap, u32 val)
{
    static const char hex[] = "0123456789abcdef";
    char tmp[11];
    tmp[0] = '0';
    tmp[1] = 'x';
    for (int i = 0; i < 8; i++) {
        tmp[2 + i] = hex[(val >> (28 - i * 4)) & 15u];
    }
    tmp[10] = 0;
    append_str(dst, cap, tmp);
}

static void inst_append_padded(char *dst, int cap, const char *src, int width)
{
    int len = k_strlen(src);
    append_str(dst, cap, src);
    for (int i = len; i < width; i++) {
        append_str(dst, cap, " ");
    }
}

static void inst_print_kv_hex(const char *label, u32 val, const char *suffix)
{
    char line[96];
    str_copy(line, label, (int)sizeof(line));
    inst_append_hex32(line, (int)sizeof(line), val);
    if (suffix && *suffix) append_str(line, (int)sizeof(line), suffix);
    term_println(line);
}

static u32 inst_pct32(u32 done, u32 total)
{
    if (!total || done >= total) return 100u;
    if (done <= 40000000u) return (done * 100u) / total;
    u32 denom = total / 100u;
    return denom ? (done / denom) : 100u;
}

/* ------------------------------------------------------------------------- */
/* BootInfo inspection (BOOT_FLAG_INSTALLER / Live ISO vs Installed HDD)     */
/* ------------------------------------------------------------------------- */

static u32 installer_bootinfo_u32(u32 byte_offset)
{
#if __STDC_HOSTED__
    (void)byte_offset;
    return 0u;
#else
    const volatile u32 *bi = (const volatile u32 *)BOOTINFO_ADDR;
    if (bi[0] != BOOTINFO_MAGIC_VBE && bi[0] != BOOTINFO_MAGIC_VGA) return 0u;
    return bi[byte_offset / 4u];
#endif
}

static int installer_is_iso_boot(void)
{
    return installer_bootinfo_u32(BOOTINFO_ISOMAGIC_OFFSET) == BOOTINFO_ISO_MAGIC;
}

static u32 installer_boot_flags(void)
{
#if __STDC_HOSTED__
    return 0u;
#elif defined(VIBEOS_BOOT_FLAGS_EXPR)
    return (u32)(VIBEOS_BOOT_FLAGS_EXPR);
#else
    return installer_bootinfo_u32(BOOTINFO_FLAGS_OFFSET);
#endif
}

static u32 installer_boot_drive(void)
{
    return installer_bootinfo_u32(BOOTINFO_DRIVE_OFFSET) & 0xFFu;
}

static u32 installer_boot_img_iso_lba(void)
{
    if (!installer_is_iso_boot()) return 0u;
    return installer_bootinfo_u32(BOOTINFO_IMGLBA_OFFSET);
}

static int installer_is_live(void)
{
    if (!installer_is_iso_boot()) return 0;
    return (installer_boot_flags() & (BOOT_FLAG_INSTALLER | BOOT_FLAG_LIVE)) != 0u;
}

/* ------------------------------------------------------------------------- */
/* Multi-Channel ATA PIO & ATAPI PACKET Low-Level Hardware Drivers           */
/* ------------------------------------------------------------------------- */

static void inst_ata_delay400(u16 ctrl)
{
    for (int i = 0; i < 15; i++) {
        (void)inb(ctrl);
    }
}

static void inst_ata_select_primary_master(void)
{
    outb(0x1F6u, 0xE0u);
    inst_ata_delay400(0x3F6u);
}

static int inst_ata_wait_not_busy(u16 io, int limit)
{
    while (limit-- > 0) {
        u8 st = inb((u16)(io + 7u));
        if (st == 0xFFu) return 0;
        if (!(st & 0x80u)) return 1;
    }
    return 0;
}

static int inst_ata_wait_drq(u16 io, int limit)
{
    while (limit-- > 0) {
        u8 st = inb((u16)(io + 7u));
        if (st == 0xFFu) return 0;
        if (st & 0x80u) continue;
        if (st & 0x21u) return 0; /* ERR or DF */
        if (st & 0x08u) return 1; /* DRQ */
    }
    return 0;
}

static int inst_ata_read_sectors(int drive_idx, u32 lba, u32 sectors, void *buffer)
{
    if (drive_idx < 0 || drive_idx >= INSTALLER_MAX_DRIVES || !sectors || sectors > 64u || !buffer) {
        return 0;
    }
    if (lba > INST_MAX_LBA28 || sectors > INST_MAX_LBA28 - lba + 1u) {
        return 0;
    }
    u16 io = inst_channels[drive_idx].io;
    u16 ctrl = inst_channels[drive_idx].ctrl;
    u8 head = (u8)((inst_channels[drive_idx].slave ? 0xF0u : 0xE0u) | ((lba >> 24) & 0x0Fu));
    u16 *words = (u16 *)buffer;

    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;
    outb(ctrl, 0x02u); /* nIEN: keep polled PIO clean */
    outb((u16)(io + 6u), head);
    inst_ata_delay400(ctrl);
    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;

    outb((u16)(io + 2u), (u8)sectors);
    outb((u16)(io + 3u), (u8)(lba & 0xFFu));
    outb((u16)(io + 4u), (u8)((lba >> 8) & 0xFFu));
    outb((u16)(io + 5u), (u8)((lba >> 16) & 0xFFu));
    outb((u16)(io + 7u), 0x20u); /* READ SECTORS (PIO LBA28) */

    for (u32 s = 0; s < sectors; s++) {
        if (!inst_ata_wait_drq(io, 2000000)) return 0;
        u32 count = 256u;
        __asm__ volatile ("rep insw" : "+D"(words), "+c"(count) : "d"(io) : "memory");
    }
    inst_ata_delay400(ctrl);
    return inst_ata_wait_not_busy(io, 1000000) && !(inb((u16)(io + 7u)) & 0x21u);
}

static int inst_ata_write_sectors(int drive_idx, u32 lba, u32 sectors, const void *buffer)
{
    if (drive_idx < 0 || drive_idx >= INSTALLER_MAX_DRIVES || !sectors || sectors > 64u || !buffer) {
        return 0;
    }
    if (lba > INST_MAX_LBA28 || sectors > INST_MAX_LBA28 - lba + 1u) {
        return 0;
    }
    u16 io = inst_channels[drive_idx].io;
    u16 ctrl = inst_channels[drive_idx].ctrl;
    u8 head = (u8)((inst_channels[drive_idx].slave ? 0xF0u : 0xE0u) | ((lba >> 24) & 0x0Fu));
    const u16 *words = (const u16 *)buffer;

    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;
    outb(ctrl, 0x02u);
    outb((u16)(io + 6u), head);
    inst_ata_delay400(ctrl);
    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;

    outb((u16)(io + 2u), (u8)sectors);
    outb((u16)(io + 3u), (u8)(lba & 0xFFu));
    outb((u16)(io + 4u), (u8)((lba >> 8) & 0xFFu));
    outb((u16)(io + 5u), (u8)((lba >> 16) & 0xFFu));
    outb((u16)(io + 7u), 0x30u); /* WRITE SECTORS (PIO LBA28) */

    for (u32 s = 0; s < sectors; s++) {
        if (!inst_ata_wait_drq(io, 2000000)) return 0;
        u32 count = 256u;
        __asm__ volatile ("rep outsw" : "+S"(words), "+c"(count) : "d"(io) : "memory");
        inst_ata_delay400(ctrl);
    }
    return inst_ata_wait_not_busy(io, 2000000) && !(inb((u16)(io + 7u)) & 0x21u);
}

static int inst_ata_flush(int drive_idx)
{
    if (drive_idx < 0 || drive_idx >= INSTALLER_MAX_DRIVES) return 0;
    u16 io = inst_channels[drive_idx].io;
    u16 ctrl = inst_channels[drive_idx].ctrl;
    u8 head = inst_channels[drive_idx].slave ? 0xF0u : 0xE0u;

    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;
    outb((u16)(io + 6u), head);
    inst_ata_delay400(ctrl);
    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;
    outb((u16)(io + 7u), 0xE7u); /* CACHE FLUSH */
    inst_ata_delay400(ctrl);
    return inst_ata_wait_not_busy(io, 4000000) && !(inb((u16)(io + 7u)) & 0x21u);
}

/* Read one 2048-byte ISO-9660 sector from an ATAPI CD/DVD drive via PACKET READ(10). */
static int inst_atapi_read_sector2048_once(int drive_idx, u32 iso_lba, u8 out[2048])
{
    if (drive_idx < 0 || drive_idx >= INSTALLER_MAX_DRIVES || !out) return 0;
    u16 io = inst_channels[drive_idx].io;
    u16 ctrl = inst_channels[drive_idx].ctrl;
    u8 sel = inst_channels[drive_idx].slave ? 0xB0u : 0xA0u;

    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;
    outb(ctrl, 0x02u);
    outb((u16)(io + 6u), sel);
    inst_ata_delay400(ctrl);
    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;

    outb((u16)(io + 1u), 0x00u); /* PIO mode */
    outb((u16)(io + 4u), 0x00u); /* Byte Count Low  = 2048 & 0xFF */
    outb((u16)(io + 5u), 0x08u); /* Byte Count High = 2048 >> 8   */
    outb((u16)(io + 7u), 0xA0u); /* ATAPI PACKET */
    inst_ata_delay400(ctrl);

    if (!inst_ata_wait_drq(io, 2000000)) return 0;

    u8 cdb[12];
    k_memset(cdb, 0, sizeof(cdb));
    cdb[0] = 0x28u; /* SCSI READ(10) */
    cdb[2] = (u8)((iso_lba >> 24) & 0xFFu);
    cdb[3] = (u8)((iso_lba >> 16) & 0xFFu);
    cdb[4] = (u8)((iso_lba >> 8) & 0xFFu);
    cdb[5] = (u8)(iso_lba & 0xFFu);
    cdb[8] = 0x01u; /* 1 sector (2048 bytes) */

    for (int i = 0; i < 6; i++) {
        u16 w = (u16)cdb[i * 2] | ((u16)cdb[i * 2 + 1] << 8);
        outw(io, w);
    }

    u32 got = 0;
    for (int chunk = 0; chunk < 16; chunk++) {
        inst_ata_delay400(ctrl);
        if (!inst_ata_wait_not_busy(io, 4000000)) return 0;
        u8 st = inb((u16)(io + 7u));
        if (st & 0x01u) return 0; /* ERR / CHECK CONDITION */
        if (!(st & 0x08u)) break; /* DRQ cleared -> transfer complete */
        u32 bc = (u32)inb((u16)(io + 4u)) | ((u32)inb((u16)(io + 5u)) << 8);
        if (!bc) break;
        u32 words = (bc + 1u) >> 1;
        for (u32 w = 0; w < words; w++) {
            u16 val = inw(io);
            if (got < 2048u) out[got] = (u8)(val & 0xFFu);
            if (got + 1u < 2048u) out[got + 1u] = (u8)(val >> 8);
            got += 2u;
        }
    }
    inst_ata_delay400(ctrl);
    if (!inst_ata_wait_not_busy(io, 1000000)) return 0;
    return got >= 2048u;
}

static int inst_atapi_read_sector2048(int drive_idx, u32 iso_lba, u8 out[2048])
{
    /* Retry up to 3 times to clear initial ATAPI UNIT ATTENTION after media reset. */
    for (int attempt = 0; attempt < 3; attempt++) {
        if (inst_atapi_read_sector2048_once(drive_idx, iso_lba, out)) {
            return 1;
        }
    }
    return 0;
}

/* Unified 2048-byte ISO sector reader for BOTH ATAPI CD-ROM and Hybrid USB/ATA ISO. */
static int inst_media_read_iso2048(int drive_idx, int is_atapi, u32 iso_lba, u8 out[2048])
{
    if (is_atapi) {
        return inst_atapi_read_sector2048(drive_idx, iso_lba, out);
    }
    return inst_ata_read_sectors(drive_idx, iso_lba * 4u, 4u, out);
}

/* Cached 512-byte sector reader over ATAPI CD-ROM (or direct ATA read for Hybrid ISO). */
static int inst_media_read_lba512(int drive_idx, int is_atapi, u32 lba512, u32 count, void *dst)
{
    if (!is_atapi) {
        return inst_ata_read_sectors(drive_idx, lba512, count, dst);
    }
    u8 *out = (u8 *)dst;
    for (u32 i = 0; i < count; i++) {
        u32 cur = lba512 + i;
        u32 iso_sec = cur >> 2;
        u32 sub = (cur & 3u) * 512u;
        if (!inst_iso_cache_valid || inst_iso_cache_drive != drive_idx ||
            inst_iso_cache_lba != iso_sec) {
            if (!inst_atapi_read_sector2048(drive_idx, iso_sec, inst_iso_cache)) {
                inst_iso_cache_valid = 0;
                return 0;
            }
            inst_iso_cache_drive = drive_idx;
            inst_iso_cache_lba = iso_sec;
            inst_iso_cache_valid = 1;
        }
        k_memcpy(out + i * 512u, inst_iso_cache + sub, 512u);
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* ATA IDENTIFY (0xEC) & ATAPI IDENTIFY PACKET (0xA1) Drive Scanner          */
/* ------------------------------------------------------------------------- */

static void inst_extract_model(const u16 id[256], char out[44])
{
    char raw[41];
    for (int w = 0; w < 20; w++) {
        u16 val = id[27 + w];
        char hi = (char)(val >> 8);
        char lo = (char)(val & 0xFFu);
        raw[w * 2]     = (hi >= 32 && hi <= 126) ? hi : ' ';
        raw[w * 2 + 1] = (lo >= 32 && lo <= 126) ? lo : ' ';
    }
    raw[40] = 0;

    int start = 0;
    while (raw[start] == ' ') start++;
    int end = 40;
    while (end > start && raw[end - 1] == ' ') end--;

    int n = 0;
    for (int i = start; i < end && n < 43; i++) {
        out[n++] = raw[i];
    }
    out[n] = 0;
    if (!out[0]) str_copy(out, "Generic IDE Drive", 44);
}

static int inst_is_atapi_sig(u8 mid, u8 hi)
{
    return (mid == 0x14u && hi == 0xEBu) || (mid == 0x69u && hi == 0x96u);
}

static void inst_probe_atapi_model(int drive_idx, struct InstallerDrive *d)
{
    u16 io = inst_channels[drive_idx].io;
    u16 ctrl = inst_channels[drive_idx].ctrl;
    u8 sel = inst_channels[drive_idx].slave ? 0xB0u : 0xA0u;
    u16 id[256];

    d->present = 1;
    d->type = INST_DEV_ATAPI;
    d->writable = 0;
    d->sectors = 0;
    d->size_mib = 0;
    d->status = INST_STAT_READONLY;
    str_copy(d->model, "ATAPI CD/DVD-ROM", (int)sizeof(d->model));

    outb(ctrl, 0x02u);
    outb((u16)(io + 6u), sel);
    inst_ata_delay400(ctrl);
    if (!inst_ata_wait_not_busy(io, 200000)) return;

    outb((u16)(io + 2u), 0);
    outb((u16)(io + 3u), 0);
    outb((u16)(io + 4u), 0);
    outb((u16)(io + 5u), 0);
    outb((u16)(io + 7u), 0xA1u); /* IDENTIFY PACKET DEVICE */
    inst_ata_delay400(ctrl);

    if (!inst_ata_wait_drq(io, 400000)) return;
    u16 *dst = id;
    u32 count = 256u;
    __asm__ volatile ("rep insw" : "+D"(dst), "+c"(count) : "d"(io) : "memory");
    inst_extract_model(id, d->model);
}

static void inst_inspect_ata_contents(int drive_idx, struct InstallerDrive *d)
{
    u8 sec[512];
    int lba0_zero = 1;
    int lba2048_zero = 1;
    int has_mbr_parts = 0;

    if (inst_ata_read_sectors(drive_idx, 0u, 1u, sec)) {
        lba0_zero = inst_bytes_zero(sec, 512u);
        if (sec[510] == 0x55u && sec[511] == 0xAAu) {
            d->has_mbr = 1;
            if (inst_mem_eq(sec + 0x40u, "VIBEISO1", 8u)) {
                d->is_hybrid_iso = 1;
            }
            for (int p = 0; p < 4; p++) {
                const u8 *pe = sec + 446 + p * 16;
                if (pe[4] != 0 || inst_rd32(pe + 12) != 0) {
                    has_mbr_parts = 1;
                }
            }
        }
    }

    if (d->is_hybrid_iso) {
        d->writable = 0;
        d->status = INST_STAT_ISO_MEDIA;
        return;
    }

    if (d->sectors > INST_STAGE_LBA + INST_STAGE_SECTORS - 1u &&
        inst_ata_read_sectors(drive_idx, INST_STAGE_LBA + INST_STAGE_SECTORS - 1u, 1u, sec)) {
        if (inst_mem_eq(sec + 512u - 24u, "VBKSPAN1", 8u)) {
            d->has_vbkspan = 1;
        }
    }

    if (d->sectors > FS_START_LBA &&
        inst_ata_read_sectors(drive_idx, FS_START_LBA, 1u, sec)) {
        lba2048_zero = inst_bytes_zero(sec, 512u);
        if (inst_mem_eq(sec, "VIBEFS2", 7u)) {
            d->has_vibefs = 1;
        }
    }

    if (d->sectors > APPFS_LBA &&
        inst_ata_read_sectors(drive_idx, APPFS_LBA, 1u, sec)) {
        if (inst_mem_eq(sec, "VIBEAPP1", 8u)) {
            d->has_appfs = 1;
        }
    }

    if (d->size_mib < INST_MIN_DISK_MIB) {
        d->status = INST_STAT_TOO_SMALL;
    } else if (d->has_mbr && d->has_vbkspan) {
        d->status = INST_STAT_VIBEOS;
    } else if (d->has_mbr || has_mbr_parts) {
        d->status = INST_STAT_MBR_DATA;
    } else if (!lba0_zero || (!lba2048_zero && !(installer_is_live() && drive_idx == 0 && !d->has_appfs))) {
        d->status = INST_STAT_HAS_DATA;
    } else {
        d->status = INST_STAT_BLANK;
    }
}

static void inst_probe_single_channel(int idx)
{
    struct InstallerDrive *d = &inst_drives[idx];
    u16 io = inst_channels[idx].io;
    u16 ctrl = inst_channels[idx].ctrl;
    u8 sel = inst_channels[idx].slave ? 0xB0u : 0xA0u;

    k_memset(d, 0, sizeof(*d));
    d->io_base = io;
    d->ctrl_base = ctrl;
    d->slave = inst_channels[idx].slave;

    /* Floating bus check: 0xFF indicates no controller/drives on this channel. */
    if (inb((u16)(io + 7u)) == 0xFFu) return;

    outb(ctrl, 0x02u);
    outb((u16)(io + 6u), sel);
    inst_ata_delay400(ctrl);

    u8 pre_st = inb((u16)(io + 7u));
    if (pre_st == 0xFFu) return;
    if (!inst_ata_wait_not_busy(io, 200000)) return;

    outb((u16)(io + 2u), 0);
    outb((u16)(io + 3u), 0);
    outb((u16)(io + 4u), 0);
    outb((u16)(io + 5u), 0);
    outb((u16)(io + 7u), 0xECu); /* ATA IDENTIFY */
    inst_ata_delay400(ctrl);

    u8 st = inb((u16)(io + 7u));
    if (st == 0x00u || st == 0xFFu) return;

    if (!inst_ata_wait_not_busy(io, 400000)) return;

    u8 lba_mid = inb((u16)(io + 4u));
    u8 lba_hi = inb((u16)(io + 5u));
    if (inst_is_atapi_sig(lba_mid, lba_hi)) {
        inst_probe_atapi_model(idx, d);
        return;
    }
    if (lba_mid != 0u || lba_hi != 0u) {
        return;
    }

    int drq_ok = 0;
    for (int guard = 0; guard < 400000; guard++) {
        st = inb((u16)(io + 7u));
        if (st == 0xFFu) return;
        if (st & 0x80u) continue;
        if (st & 0x21u) {
            /* Some controllers raise ERR on 0xEC for ATAPI before publishing signature. */
            lba_mid = inb((u16)(io + 4u));
            lba_hi = inb((u16)(io + 5u));
            if (inst_is_atapi_sig(lba_mid, lba_hi)) {
                inst_probe_atapi_model(idx, d);
            }
            return;
        }
        if (st & 0x08u) {
            drq_ok = 1;
            break;
        }
    }
    if (!drq_ok) return;

    u16 id[256];
    u16 *dst = id;
    u32 count = 256u;
    __asm__ volatile ("rep insw" : "+D"(dst), "+c"(count) : "d"(io) : "memory");

    /* Word 0 bit 15 = 1 identifies a non-ATA (ATAPI) device. */
    if (id[0] & 0x8000u) {
        d->present = 1;
        d->type = INST_DEV_ATAPI;
        d->writable = 0;
        d->status = INST_STAT_READONLY;
        inst_extract_model(id, d->model);
        return;
    }

    u32 lba28 = (u32)id[60] | ((u32)id[61] << 16);
    if (lba28 == 0u && (id[83] & (1u << 10))) {
        u32 lba48_lo = (u32)id[100] | ((u32)id[101] << 16);
        u32 lba48_hi = (u32)id[102] | ((u32)id[103] << 16);
        lba28 = (lba48_hi || lba48_lo > INST_MAX_LBA28) ? INST_MAX_LBA28 : lba48_lo;
    }
    if (lba28 > INST_MAX_LBA28) lba28 = INST_MAX_LBA28;

    d->present = 1;
    d->type = INST_DEV_ATA;
    d->writable = 1;
    d->sectors = lba28;
    d->size_mib = lba28 / 2048u;
    inst_extract_model(id, d->model);
    inst_inspect_ata_contents(idx, d);
}

/* Probe all 4 IDE/ATA channels. Returns count of detected drives (0..4). */
static int installer_probe_drives(void)
{
    int found = 0;
    inst_iso_cache_valid = 0;
    for (int i = 0; i < INSTALLER_MAX_DRIVES; i++) {
        inst_probe_single_channel(i);
        if (inst_drives[i].present) found++;
    }
    inst_ata_select_primary_master();
    inst_probed = 1;
    return found;
}

/* ------------------------------------------------------------------------- */
/* Install Source Discovery (AppFS, ISO VIBEOS.IMG / Files, Live Disk, ATA)  */
/* ------------------------------------------------------------------------- */

static int inst_validate_boot_stage2(const u8 boot512[512], const u8 stage4096[4096],
                                     u32 *ksectors_out)
{
    if (boot512[510] != 0x55u || boot512[511] != 0xAAu) return 0;
    const u8 *rec = stage4096 + 4096u - 24u;
    if (!inst_mem_eq(rec, "VBKSPAN1", 8u)) return 0;
    u32 count = inst_rd32(rec + 8u);
    u32 head  = inst_rd32(rec + 12u);
    u32 tail  = inst_rd32(rec + 16u);
    u32 end   = inst_rd32(rec + 20u);
    if (!count || count > INST_MAX_KSECTORS) return 0;
    if (head != INST_HEAD_SECTORS || tail != INST_TAIL_LBA || end != INST_TAIL_END) return 0;
    if (ksectors_out) *ksectors_out = count;
    return 1;
}

static int inst_validate_appfs_hdr(const u8 hdr[512], u32 *count_out,
                                   u32 *end_out, u32 *dir_crc_out)
{
    if (!inst_mem_eq(hdr, "VIBEAPP1", 8u)) return 0;
    u32 count = inst_rd32(hdr + 8u);
    u32 end   = inst_rd32(hdr + 12u);
    u32 dcrc  = inst_rd32(hdr + 16u);
    u32 hcrc  = inst_rd32(hdr + 508u);
    if (!count || count > 65536u || end <= APPFS_LBA || end > INST_MAX_LBA28) return 0;
    if (vibe_crc32(0u, hdr, 508u) != hcrc) return 0;
    if (count_out) *count_out = count;
    if (end_out) *end_out = end;
    if (dir_crc_out) *dir_crc_out = dcrc;
    return 1;
}

static int inst_iso_name_eq(const u8 *iso_name, u8 len, const char *target)
{
    int tlen = k_strlen(target);
    int effective = (int)len;
    for (int i = 0; i < (int)len; i++) {
        if (iso_name[i] == ';') {
            effective = i;
            break;
        }
    }
    if (effective != tlen) return 0;
    for (int i = 0; i < effective; i++) {
        if (upper_char((char)iso_name[i]) != upper_char(target[i])) return 0;
    }
    return 1;
}

static void inst_set_kernel_extents(struct InstSource *src, u32 ksec)
{
    src->kernel_sectors = ksec;
    src->head_sectors = (ksec > INST_HEAD_SECTORS) ? INST_HEAD_SECTORS : ksec;
    src->tail_sectors = (ksec > INST_HEAD_SECTORS) ? (ksec - INST_HEAD_SECTORS) : 0u;
}

/* Search one ISO-9660 directory extent for an exact entry (file or directory). */
static int inst_iso_dir_find(int drive_idx, int is_atapi, u32 dir_iso_lba, u32 dir_bytes,
                             const char *name, int want_dir, u32 *lba_out, u32 *size_out)
{
    u8 sec2048[2048];
    u32 secs = (dir_bytes + 2047u) / 2048u;
    if (!secs) secs = 1u;
    if (secs > 8u) secs = 8u;

    for (u32 s = 0; s < secs; s++) {
        if (!inst_media_read_iso2048(drive_idx, is_atapi, dir_iso_lba + s, sec2048)) return 0;
        u32 pos = 0;
        while (pos + 34u <= 2048u) {
            u8 rec_len = sec2048[pos];
            if (!rec_len || pos + rec_len > 2048u) break;
            u8 flags = sec2048[pos + 25u];
            u8 nlen = sec2048[pos + 32u];
            int is_dir = (flags & 0x02u) != 0u;
            if (is_dir == want_dir && pos + 33u + nlen <= pos + rec_len &&
                inst_iso_name_eq(sec2048 + pos + 33u, nlen, name)) {
                if (lba_out) *lba_out = inst_rd32(sec2048 + pos + 2u);
                if (size_out) *size_out = inst_rd32(sec2048 + pos + 10u);
                return 1;
            }
            pos += rec_len;
        }
    }
    return 0;
}

static int inst_check_iso_img_candidate(int drive_idx, int is_atapi, u32 base_lba512,
                                        struct InstSource *src)
{
    u8 boot512[512];
    u32 ksec = 0;
    if (!inst_media_read_lba512(drive_idx, is_atapi, base_lba512, 1u, boot512)) return 0;
    if (!inst_media_read_lba512(drive_idx, is_atapi, base_lba512 + INST_STAGE_LBA,
                                INST_STAGE_SECTORS, inst_xfer_buf)) {
        return 0;
    }
    if (!inst_validate_boot_stage2(boot512, inst_xfer_buf, &ksec)) return 0;

    src->kind = INST_SRC_ISO_IMG;
    src->src_drive = drive_idx;
    src->src_is_atapi = is_atapi;
    src->iso_base_lba512 = base_lba512;
    inst_set_kernel_extents(src, ksec);

    u8 hdr[512];
    if (inst_media_read_lba512(drive_idx, is_atapi, base_lba512 + APPFS_LBA, 1u, hdr) &&
        inst_validate_appfs_hdr(hdr, &src->appfs_count, &src->appfs_end_lba, &src->appfs_dir_crc)) {
        src->has_appfs = 1;
        src->appfs_from_kind = INST_SRC_ISO_IMG;
        src->appfs_drive = drive_idx;
        src->appfs_is_atapi = is_atapi;
        src->appfs_iso_base = base_lba512;
    }
    return 1;
}

/* Probe an ATAPI CD-ROM or Hybrid USB/ATA ISO-9660 volume for VibeOS install payload. */
static int inst_probe_iso_source_on_drive(int drive_idx, int is_atapi, struct InstSource *src)
{
    u8 sec2048[2048];

    /* 1. Fast path: BOOTINFO+48 img_iso_lba stamped by boot/iso_boot.asm. */
    u32 hint_iso_lba = installer_boot_img_iso_lba();
    if (hint_iso_lba > 0u) {
        if (inst_check_iso_img_candidate(drive_idx, is_atapi, hint_iso_lba * 4u, src)) {
            return 1;
        }
    }

    /* 2. Parse ISO-9660 Primary Volume Descriptor (sector 16). */
    if (inst_media_read_iso2048(drive_idx, is_atapi, 16u, sec2048) &&
        sec2048[0] == 0x01u && inst_mem_eq(sec2048 + 1u, "CD001", 5u)) {
        u32 root_lba = inst_rd32(sec2048 + 156u + 2u);
        u32 root_len = inst_rd32(sec2048 + 156u + 10u);

        /* 2a. Check /VIBEOS/ directory created by scripts/build-iso.py. */
        u32 vdir_lba = 0u, vdir_len = 0u;
        if (inst_iso_dir_find(drive_idx, is_atapi, root_lba, root_len,
                              "VIBEOS", 1, &vdir_lba, &vdir_len)) {
            u32 img_lba = 0u, img_sz = 0u;
            if (inst_iso_dir_find(drive_idx, is_atapi, vdir_lba, vdir_len,
                                  "VIBEOS.IMG", 0, &img_lba, &img_sz) &&
                inst_check_iso_img_candidate(drive_idx, is_atapi, img_lba * 4u, src)) {
                return 1;
            }

            /* 2b. Minimal ISO fallback: /VIBEOS/{BOOT.BIN, STAGE2.BIN, KERNEL.BIN}. */
            u32 blba = 0u, bsz = 0u, slba = 0u, ssz = 0u, klba = 0u, ksz = 0u;
            if (inst_iso_dir_find(drive_idx, is_atapi, vdir_lba, vdir_len, "BOOT.BIN", 0, &blba, &bsz) &&
                inst_iso_dir_find(drive_idx, is_atapi, vdir_lba, vdir_len, "STAGE2.BIN", 0, &slba, &ssz) &&
                inst_iso_dir_find(drive_idx, is_atapi, vdir_lba, vdir_len, "KERNEL.BIN", 0, &klba, &ksz) &&
                bsz == 512u && ssz == INST_STAGE_SECTORS * 512u && ksz > 0u) {
                u8 boot512[512];
                u32 ksec = 0u;
                if (inst_media_read_lba512(drive_idx, is_atapi, blba * 4u, 1u, boot512) &&
                    inst_media_read_lba512(drive_idx, is_atapi, slba * 4u, INST_STAGE_SECTORS, inst_xfer_buf) &&
                    inst_validate_boot_stage2(boot512, inst_xfer_buf, &ksec) &&
                    (ksz + 511u) / 512u == ksec) {
                    src->kind = INST_SRC_ISO_FILES;
                    src->src_drive = drive_idx;
                    src->src_is_atapi = is_atapi;
                    src->iso_boot_lba512 = blba * 4u;
                    src->iso_stage2_lba512 = slba * 4u;
                    src->iso_kernel_lba512 = klba * 4u;
                    src->iso_kernel_bytes = ksz;
                    inst_set_kernel_extents(src, ksec);
                    return 1;
                }
            }
        }

        /* 2c. Root-level VIBEOS.IMG / INSTALL.IMG fallback. */
        u32 img_lba = 0u, img_sz = 0u;
        if ((inst_iso_dir_find(drive_idx, is_atapi, root_lba, root_len, "VIBEOS.IMG", 0, &img_lba, &img_sz) ||
             inst_iso_dir_find(drive_idx, is_atapi, root_lba, root_len, "INSTALL.IMG", 0, &img_lba, &img_sz)) &&
            inst_check_iso_img_candidate(drive_idx, is_atapi, img_lba * 4u, src)) {
            return 1;
        }
    }

    /* 3. El Torito Boot Catalog Hard-Disk-Emulation fallback (ISO sector 17). */
    if (inst_media_read_iso2048(drive_idx, is_atapi, 17u, sec2048) &&
        sec2048[0] == 0x00u && inst_mem_eq(sec2048 + 1u, "CD001", 5u) &&
        inst_mem_eq(sec2048 + 7u, "EL TORITO SPECIFICATION", 23u)) {
        u32 cat_lba = inst_rd32(sec2048 + 71u);
        if (cat_lba > 0u && cat_lba < 1000000u &&
            inst_media_read_iso2048(drive_idx, is_atapi, cat_lba, sec2048) &&
            sec2048[0] == 0x01u && sec2048[30] == 0x55u && sec2048[31] == 0xAAu &&
            sec2048[32] == 0x88u) {
            u32 load_rba = inst_rd32(sec2048 + 32u + 8u);
            if (inst_check_iso_img_candidate(drive_idx, is_atapi, load_rba * 4u, src)) {
                return 1;
            }
        }
    }

    return 0;
}

static void inst_find_appfs_source(int target_drive, struct InstSource *src)
{
    u8 hdr[512];
    if (src->has_appfs) return;

    if ((installer_is_live() || target_drive != 0) &&
        ata_read_sectors(APPFS_LBA, 1u, hdr) &&
        inst_validate_appfs_hdr(hdr, &src->appfs_count, &src->appfs_end_lba, &src->appfs_dir_crc)) {
        src->has_appfs = 1;
        src->appfs_from_kind = INST_SRC_LIVE_DISK;
        return;
    }

    for (int d = 0; d < INSTALLER_MAX_DRIVES; d++) {
        if (!inst_drives[d].present) continue;
        if (inst_drives[d].type == INST_DEV_ATAPI || inst_drives[d].is_hybrid_iso) {
            if (d == target_drive) continue;
            struct InstSource probe;
            k_memset(&probe, 0, sizeof(probe));
            if (inst_probe_iso_source_on_drive(d, inst_drives[d].type == INST_DEV_ATAPI, &probe) &&
                probe.has_appfs) {
                src->has_appfs = 1;
                src->appfs_from_kind = probe.appfs_from_kind;
                src->appfs_drive = probe.appfs_drive;
                src->appfs_is_atapi = probe.appfs_is_atapi;
                src->appfs_iso_base = probe.appfs_iso_base;
                src->appfs_count = probe.appfs_count;
                src->appfs_end_lba = probe.appfs_end_lba;
                src->appfs_dir_crc = probe.appfs_dir_crc;
                return;
            }
        }
    }

    for (int d = 0; d < INSTALLER_MAX_DRIVES; d++) {
        if (d == target_drive || !inst_drives[d].present || inst_drives[d].type != INST_DEV_ATA) continue;
        if (inst_drives[d].sectors > APPFS_LBA &&
            inst_ata_read_sectors(d, APPFS_LBA, 1u, hdr) &&
            inst_validate_appfs_hdr(hdr, &src->appfs_count, &src->appfs_end_lba, &src->appfs_dir_crc)) {
            src->has_appfs = 1;
            src->appfs_from_kind = INST_SRC_ALT_ATA;
            src->appfs_drive = d;
            return;
        }
    }
}

static int inst_detect_source(int target_drive, struct InstSource *src)
{
    u8 boot512[512];
    u8 hdr[512];
    u32 ksec = 0;

    k_memset(src, 0, sizeof(*src));
    src->src_drive = -1;
    src->appfs_drive = -1;

    /* Priority 1: Embedded AppFS payload under /share/install/ */
    if (appfs_count() > 0u &&
        appfs_open("/share/install/boot.bin", &src->f_boot) &&
        appfs_open("/share/install/stage2.bin", &src->f_stage2) &&
        appfs_open("/share/install/kernel.bin", &src->f_kernel) &&
        src->f_boot.size == 512u &&
        src->f_stage2.size == INST_STAGE_SECTORS * 512u &&
        src->f_kernel.size > 0u) {
        if (appfs_read(&src->f_boot, 0u, boot512, 512u) &&
            appfs_read(&src->f_stage2, 0u, inst_xfer_buf, INST_STAGE_SECTORS * 512u) &&
            inst_validate_boot_stage2(boot512, inst_xfer_buf, &ksec) &&
            (src->f_kernel.size + 511u) / 512u == ksec) {
            src->kind = INST_SRC_APPFS_PAYLOAD;
            inst_set_kernel_extents(src, ksec);
            inst_find_appfs_source(target_drive, src);
            return 1;
        }
    }

    /* Priority 2: Direct ATAPI CD/DVD or Hybrid USB/ATA ISO-9660 payload */
    for (int d = 0; d < INSTALLER_MAX_DRIVES; d++) {
        if (!inst_drives[d].present) continue;
        if (inst_drives[d].type == INST_DEV_ATAPI) {
            if (inst_probe_iso_source_on_drive(d, 1, src)) {
                return 1;
            }
        } else if (inst_drives[d].is_hybrid_iso && d != target_drive) {
            if (inst_probe_iso_source_on_drive(d, 0, src)) {
                return 1;
            }
        }
    }

    /* Priority 3: Kernel live boot disk backend (ata_read_sectors) */
    if (installer_is_live() || target_drive != 0) {
        if (ata_read_sectors(0u, 1u, boot512) &&
            ata_read_sectors(INST_STAGE_LBA, INST_STAGE_SECTORS, inst_xfer_buf) &&
            inst_validate_boot_stage2(boot512, inst_xfer_buf, &ksec)) {
            src->kind = INST_SRC_LIVE_DISK;
            inst_set_kernel_extents(src, ksec);
            if (ata_read_sectors(APPFS_LBA, 1u, hdr) &&
                inst_validate_appfs_hdr(hdr, &src->appfs_count, &src->appfs_end_lba, &src->appfs_dir_crc)) {
                src->has_appfs = 1;
                src->appfs_from_kind = INST_SRC_LIVE_DISK;
            }
            return 1;
        }
    }

    /* Priority 4: Alternate ATA hard disk source (excluding target_drive) */
    for (int d = 0; d < INSTALLER_MAX_DRIVES; d++) {
        if (d == target_drive || !inst_drives[d].present || inst_drives[d].type != INST_DEV_ATA) continue;
        if (inst_drives[d].sectors > INST_STAGE_LBA + INST_STAGE_SECTORS &&
            inst_ata_read_sectors(d, 0u, 1u, boot512) &&
            inst_ata_read_sectors(d, INST_STAGE_LBA, INST_STAGE_SECTORS, inst_xfer_buf) &&
            inst_validate_boot_stage2(boot512, inst_xfer_buf, &ksec)) {
            src->kind = INST_SRC_ALT_ATA;
            src->src_drive = d;
            inst_set_kernel_extents(src, ksec);
            if (inst_drives[d].sectors > APPFS_LBA &&
                inst_ata_read_sectors(d, APPFS_LBA, 1u, hdr) &&
                inst_validate_appfs_hdr(hdr, &src->appfs_count, &src->appfs_end_lba, &src->appfs_dir_crc)) {
                src->has_appfs = 1;
                src->appfs_from_kind = INST_SRC_ALT_ATA;
                src->appfs_drive = d;
            }
            return 1;
        }
    }

    return 0;
}

static const char *inst_source_label(int kind)
{
    if (kind == INST_SRC_APPFS_PAYLOAD) return "AppFS /share/install payload";
    if (kind == INST_SRC_ISO_IMG)       return "ISO-9660 /VIBEOS/VIBEOS.IMG";
    if (kind == INST_SRC_ISO_FILES)     return "ISO-9660 /VIBEOS/{BOOT,STAGE2,KERNEL}.BIN";
    if (kind == INST_SRC_LIVE_DISK)     return "Live boot disk";
    if (kind == INST_SRC_ALT_ATA)       return "Alternate ATA disk";
    return "None";
}

static int inst_read_source_lba(int kind, int drv, int is_atapi, u32 iso_base,
                                u32 lba, u32 count, void *dst)
{
    if (kind == INST_SRC_LIVE_DISK) {
        return ata_read_sectors(lba, count, dst);
    }
    if (kind == INST_SRC_ISO_IMG) {
        return inst_media_read_lba512(drv, is_atapi, iso_base + lba, count, dst);
    }
    if (kind == INST_SRC_ALT_ATA) {
        return inst_ata_read_sectors(drv, lba, count, dst);
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Fresh Target VibeFS2 Formatter & Clean Account Journal Initializer        */
/* ------------------------------------------------------------------------- */

static int inst_write_zero_range(int drive_idx, u32 start_lba, u32 sectors)
{
    k_memset(inst_xfer_buf, 0, sizeof(inst_xfer_buf));
    u32 done = 0;
    while (done < sectors) {
        u32 n = sectors - done;
        if (n > INST_BATCH_SECTORS) n = INST_BATCH_SECTORS;
        if (!inst_ata_write_sectors(drive_idx, start_lba + done, n, inst_xfer_buf)) {
            return 0;
        }
        done += n;
    }
    return 1;
}

static int inst_init_target_vibefs(int drive_idx)
{
    struct FsEntry *dir = (struct FsEntry *)inst_xfer_buf;
    u8 sec[512];

    static const char readme[]  = "VibeOS filesystem hierarchy. Try TREE, LS /, CD /home/user, EDIT /home/user/notes.txt.";
    static const char welcome[] = "Welcome to VibeOS. Press F1 for apps. Use Files and Editor for GUI work.";
    static const char notes[]   = "This file lives in /home/user.\nUse EDIT /home/user/notes.txt or open it from Files.";
    static const char conf[]    = "accent=blue\nwallpaper=teal\n";

    static const struct {
        u16 parent;
        const char *name;
        const char *content;
    } seed_files[7] = {
        { 0u, "README.TXT",    readme  },
        { 0u, "WELCOME.TXT",   welcome },
        { 6u, "notes.txt",     notes   },
        { 3u, "settings.conf", conf    },
        { 4u, "editor.app",    "Text Editor" },
        { 4u, "files.app",     "Files" },
        { 4u, "settings.app",  "Settings" }
    };
    static const struct {
        u16 parent;
        const char *name;
    } seed_dirs[6] = {
        { 0u, "bin"  },
        { 0u, "home" },
        { 0u, "etc"  },
        { 0u, "apps" },
        { 0u, "docs" },
        { 2u, "user" }
    };

    /* 1. Build canonical 64-entry VibeFS2 directory directly in inst_xfer_buf (4096 B). */
    k_memset(dir, 0, sizeof(struct FsEntry) * FS_MAX_NODES);
    dir[FS_ROOT].used = 1u;
    dir[FS_ROOT].type = FS_TYPE_DIR;
    dir[FS_ROOT].parent = FS_ROOT;
    dir[FS_ROOT].start_lba = FS_DATA_LBA;

    for (u32 i = 0; i < 6u; i++) {
        u32 slot = 1u + i;
        dir[slot].used = 1u;
        dir[slot].type = FS_TYPE_DIR;
        dir[slot].parent = seed_dirs[i].parent;
        str_copy(dir[slot].name, seed_dirs[i].name, (int)sizeof(dir[slot].name));
        dir[slot].start_lba = FS_DATA_LBA + slot * FS_LEGACY_SECTORS;
        dir[slot].size = 0u;
    }

    for (u32 i = 0; i < 7u; i++) {
        u32 slot = 7u + i;
        u32 len = (u32)k_strlen(seed_files[i].content);
        u32 bank_lba = FS_BANK_LBA + slot * FS_SLOT_SECTORS;
        dir[slot].used = 1u;
        dir[slot].type = FS_TYPE_FILE;
        dir[slot].parent = seed_files[i].parent;
        str_copy(dir[slot].name, seed_files[i].name, (int)sizeof(dir[slot].name));
        dir[slot].start_lba = bank_lba;
        dir[slot].size = len;

        k_memset(sec, 0, sizeof(sec));
        k_memcpy(sec, seed_files[i].content, len);
        if (!inst_ata_write_sectors(drive_idx, bank_lba, 1u, sec)) return 0;
    }

    /* 2. Write VibeFS2 directory sectors (LBA 2049..2056). */
    if (!inst_ata_write_sectors(drive_idx, FS_START_LBA + 1u, FS_DIR_SECTORS, inst_xfer_buf)) {
        return 0;
    }

    /* 3. Write VibeFS2 superblock (LBA 2048). */
    k_memset(sec, 0, sizeof(sec));
    sec[0] = 'V'; sec[1] = 'I'; sec[2] = 'B'; sec[3] = 'E';
    sec[4] = 'F'; sec[5] = 'S'; sec[6] = '2'; sec[7] = 0;
    sec[8] = 2u;
    if (!inst_ata_write_sectors(drive_idx, FS_START_LBA, 1u, sec)) return 0;

    /* 4. Zero secondary account VibeFS volumes (accounts 1..2 at FS_EXTRA_LBA). */
    u32 extra_secs = (FS_VOLUME_COUNT > 1u) ? (FS_VOLUME_COUNT - 1u) * (1u + FS_DIR_SECTORS) : 0u;
    if (extra_secs && !inst_write_zero_range(drive_idx, FS_EXTRA_LBA, extra_secs)) return 0;

    /* 5. Zero account credential journal (LBA 3584..3711) for clean first-boot setup. */
    if (!inst_write_zero_range(drive_idx, ACCOUNT_FIRST_LBA, ACCOUNT_SECTORS)) return 0;

    /* 6. Zero IWAD header (LBA 8191) to avoid stale metadata on reused drives. */
    if (!inst_write_zero_range(drive_idx, INST_IWAD_HEADER_LBA, 1u)) return 0;

    return inst_ata_flush(drive_idx);
}

/* ------------------------------------------------------------------------- */
/* Target Disk Installer with Live Progress & Post-Write CRC-32 Verification */
/* ------------------------------------------------------------------------- */

static int inst_copy_kernel_extent(int drive_idx, const struct InstSource *src,
                                   u32 target_lba, u32 src_lba, u32 kfile_byte_off,
                                   u32 sectors, u32 *crc_out, u32 *written_acc)
{
    u32 crc = 0u;
    u32 done = 0u;
    while (done < sectors) {
        u32 n = sectors - done;
        if (n > INST_BATCH_SECTORS) n = INST_BATCH_SECTORS;
        u32 bytes = n * 512u;

        if (src->kind == INST_SRC_APPFS_PAYLOAD) {
            k_memset(inst_xfer_buf, 0, bytes);
            u32 off = kfile_byte_off + done * 512u;
            u32 avail = (off < src->f_kernel.size) ? (src->f_kernel.size - off) : 0u;
            u32 to_read = (avail < bytes) ? avail : bytes;
            if (to_read && !appfs_read(&src->f_kernel, off, inst_xfer_buf, to_read)) {
                return 0;
            }
        } else if (src->kind == INST_SRC_ISO_FILES) {
            u32 sec_off = (kfile_byte_off / 512u) + done;
            if (!inst_media_read_lba512(src->src_drive, src->src_is_atapi,
                                        src->iso_kernel_lba512 + sec_off, n, inst_xfer_buf)) {
                return 0;
            }
            /* Zero-pad tail bytes past exact iso_kernel_bytes on the final sector. */
            u32 batch_start = sec_off * 512u;
            if (batch_start + bytes > src->iso_kernel_bytes) {
                u32 keep = (batch_start < src->iso_kernel_bytes)
                               ? (src->iso_kernel_bytes - batch_start) : 0u;
                if (keep < bytes) k_memset(inst_xfer_buf + keep, 0, bytes - keep);
            }
        } else {
            if (!inst_read_source_lba(src->kind, src->src_drive, src->src_is_atapi,
                                      src->iso_base_lba512, src_lba + done, n, inst_xfer_buf)) {
                return 0;
            }
        }

        crc = vibe_crc32(crc, inst_xfer_buf, bytes);
        if (!inst_ata_write_sectors(drive_idx, target_lba + done, n, inst_xfer_buf)) {
            return 0;
        }
        done += n;
        *written_acc += n;
    }
    *crc_out = crc;
    return 1;
}

static int inst_verify_target_crc(int drive_idx, u32 lba, u32 sectors, u32 expected_crc, u32 *actual_out)
{
    u32 crc = 0u;
    u32 done = 0u;
    while (done < sectors) {
        u32 n = sectors - done;
        if (n > INST_BATCH_SECTORS) n = INST_BATCH_SECTORS;
        if (!inst_ata_read_sectors(drive_idx, lba + done, n, inst_xfer_buf)) {
            return 0;
        }
        crc = vibe_crc32(crc, inst_xfer_buf, n * 512u);
        done += n;
    }
    if (actual_out) *actual_out = crc;
    return crc == expected_crc;
}

static int installer_install_drive(int drive_idx, int confirm_wipe)
{
    if (drive_idx < 0 || drive_idx >= INSTALLER_MAX_DRIVES) {
        term_println("INSTALL ERROR: Drive index must be 0..3.");
        return 0;
    }

    installer_probe_drives();
    const struct InstallerDrive *tgt = &inst_drives[drive_idx];

    if (!tgt->present) {
        char msg[80];
        str_copy(msg, "INSTALL ERROR: No drive detected on channel ", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), (u32)drive_idx);
        append_str(msg, (int)sizeof(msg), ".");
        term_println(msg);
        return 0;
    }

    if (tgt->type != INST_DEV_ATA || !tgt->writable) {
        char msg[96];
        str_copy(msg, "INSTALL REFUSED: Drive ", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), (u32)drive_idx);
        append_str(msg, (int)sizeof(msg), " (");
        append_str(msg, (int)sizeof(msg), tgt->model);
        append_str(msg, (int)sizeof(msg), tgt->is_hybrid_iso
                                             ? ") is VibeOS ISO installation media."
                                             : ") is read-only ATAPI CD/DVD.");
        term_println(msg);
        return 0;
    }

    if (tgt->size_mib < INST_MIN_DISK_MIB || tgt->sectors < INST_MIN_SECTORS) {
        char msg[96];
        str_copy(msg, "INSTALL REFUSED: Drive ", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), (u32)drive_idx);
        append_str(msg, (int)sizeof(msg), " is ");
        append_u32(msg, (int)sizeof(msg), tgt->size_mib);
        append_str(msg, (int)sizeof(msg), " MiB (minimum required: 132 MiB).");
        term_println(msg);
        return 0;
    }

    if (!confirm_wipe) {
        char msg[96];
        str_copy(msg, "INSTALL SAFETY STOP: Installing to Drive ", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), (u32)drive_idx);
        append_str(msg, (int)sizeof(msg), " (");
        append_str(msg, (int)sizeof(msg), tgt->model);
        append_str(msg, (int)sizeof(msg), ", ");
        append_u32(msg, (int)sizeof(msg), tgt->size_mib);
        append_str(msg, (int)sizeof(msg), " MiB) overwrites its disk.");
        term_println(msg);
        str_copy(msg, "Run: install to ", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), (u32)drive_idx);
        append_str(msg, (int)sizeof(msg), " --confirm");
        term_println(msg);
        return 0;
    }

    if (!installer_is_live() && drive_idx == 0 && tgt->status == INST_STAT_VIBEOS) {
        term_println("INSTALL REFUSED: Cannot overwrite active boot disk 0 while running from HDD.");
        term_println("Boot from vibeos-installer.iso or target a secondary disk (1..3).");
        return 0;
    }

    struct InstSource src;
    if (!inst_detect_source(drive_idx, &src)) {
        term_println("INSTALL ERROR: Could not locate valid VibeOS boot/kernel source image.");
        term_println("Expected /share/install payload, ISO-9660 /VIBEOS/, or Live boot disk.");
        inst_ata_select_primary_master();
        return 0;
    }

    if (src.has_appfs && tgt->sectors < src.appfs_end_lba) {
        u32 need_mib = (src.appfs_end_lba + 2047u) / 2048u;
        char msg[96];
        str_copy(msg, "INSTALL REFUSED: Target disk is ", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), tgt->size_mib);
        append_str(msg, (int)sizeof(msg), " MiB but AppFS requires ");
        append_u32(msg, (int)sizeof(msg), need_mib);
        append_str(msg, (int)sizeof(msg), " MiB.");
        term_println(msg);
        inst_ata_select_primary_master();
        return 0;
    }

    {
        char hdr[96];
        str_copy(hdr, "VibeOS Installer -> Drive ", (int)sizeof(hdr));
        append_u32(hdr, (int)sizeof(hdr), (u32)drive_idx);
        append_str(hdr, (int)sizeof(hdr), " (");
        append_str(hdr, (int)sizeof(hdr), inst_channels[drive_idx].short_name);
        append_str(hdr, (int)sizeof(hdr), ", ");
        append_str(hdr, (int)sizeof(hdr), tgt->model);
        append_str(hdr, (int)sizeof(hdr), ", ");
        append_u32(hdr, (int)sizeof(hdr), tgt->size_mib);
        append_str(hdr, (int)sizeof(hdr), " MiB)");
        term_println(hdr);

        str_copy(hdr, "Source: ", (int)sizeof(hdr));
        append_str(hdr, (int)sizeof(hdr), inst_source_label(src.kind));
        append_str(hdr, (int)sizeof(hdr), " | Kernel: ");
        append_u32(hdr, (int)sizeof(hdr), src.kernel_sectors);
        append_str(hdr, (int)sizeof(hdr), " sectors");
        if (src.has_appfs) {
            append_str(hdr, (int)sizeof(hdr), " | AppFS: ");
            append_u32(hdr, (int)sizeof(hdr), src.appfs_count);
            append_str(hdr, (int)sizeof(hdr), " files");
        }
        term_println(hdr);
    }

    u32 crc_boot = 0u, crc_stage2 = 0u, crc_k1 = 0u, crc_k2 = 0u, crc_appfs = 0u;
    u32 sectors_written = 0u;

    /* Stage 1/5: Write MBR (boot.bin, LBA 0) + Stage2 (stage2.bin, LBA 1..8) + zero LBA 9..15 */
    term_println("[1/5] Writing MBR boot sector (LBA 0) & Stage2 loader (LBA 1..8)...");
    {
        u8 boot512[512];
        int ok = 0;
        if (src.kind == INST_SRC_APPFS_PAYLOAD) {
            ok = appfs_read(&src.f_boot, 0u, boot512, 512u);
        } else if (src.kind == INST_SRC_ISO_FILES) {
            ok = inst_media_read_lba512(src.src_drive, src.src_is_atapi,
                                        src.iso_boot_lba512, 1u, boot512);
        } else {
            ok = inst_read_source_lba(src.kind, src.src_drive, src.src_is_atapi,
                                      src.iso_base_lba512, 0u, 1u, boot512);
        }
        if (!ok || boot512[510] != 0x55u || boot512[511] != 0xAAu) {
            term_println("INSTALL ERROR: Failed to read valid MBR boot.bin.");
            inst_ata_select_primary_master();
            return 0;
        }
        crc_boot = vibe_crc32(0u, boot512, 512u);
        if (!inst_ata_write_sectors(drive_idx, 0u, 1u, boot512)) {
            term_println("INSTALL ERROR: Failed writing MBR LBA 0 to target drive.");
            inst_ata_select_primary_master();
            return 0;
        }
        sectors_written += 1u;

        if (src.kind == INST_SRC_APPFS_PAYLOAD) {
            ok = appfs_read(&src.f_stage2, 0u, inst_xfer_buf, INST_STAGE_SECTORS * 512u);
        } else if (src.kind == INST_SRC_ISO_FILES) {
            ok = inst_media_read_lba512(src.src_drive, src.src_is_atapi,
                                        src.iso_stage2_lba512, INST_STAGE_SECTORS, inst_xfer_buf);
        } else {
            ok = inst_read_source_lba(src.kind, src.src_drive, src.src_is_atapi,
                                      src.iso_base_lba512, INST_STAGE_LBA,
                                      INST_STAGE_SECTORS, inst_xfer_buf);
        }
        if (!ok) {
            term_println("INSTALL ERROR: Failed to read stage2.bin.");
            inst_ata_select_primary_master();
            return 0;
        }
        crc_stage2 = vibe_crc32(0u, inst_xfer_buf, INST_STAGE_SECTORS * 512u);
        if (!inst_ata_write_sectors(drive_idx, INST_STAGE_LBA, INST_STAGE_SECTORS, inst_xfer_buf)) {
            term_println("INSTALL ERROR: Failed writing Stage2 LBA 1..8.");
            inst_ata_select_primary_master();
            return 0;
        }
        sectors_written += INST_STAGE_SECTORS;

        if (!inst_write_zero_range(drive_idx, INST_STAGE_LBA + INST_STAGE_SECTORS,
                                   INST_KERNEL_LBA - (INST_STAGE_LBA + INST_STAGE_SECTORS))) {
            term_println("INSTALL ERROR: Failed clearing reserved boot gap LBA 9..15.");
            inst_ata_select_primary_master();
            return 0;
        }
        sectors_written += INST_KERNEL_LBA - (INST_STAGE_LBA + INST_STAGE_SECTORS);
        if (!inst_ata_flush(drive_idx)) {
            term_println("INSTALL ERROR: Target disk cache flush failed after Stage 1.");
            inst_ata_select_primary_master();
            return 0;
        }
    }

    /* Stage 2/5: Write Kernel Extent 1 (LBA 16..2047) & Extent 2 (LBA 4096..) */
    {
        char msg[96];
        str_copy(msg, "[2/5] Writing Kernel Extent 1 (", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), src.head_sectors);
        append_str(msg, (int)sizeof(msg), " sec)");
        if (src.tail_sectors) {
            append_str(msg, (int)sizeof(msg), " & Extent 2 (");
            append_u32(msg, (int)sizeof(msg), src.tail_sectors);
            append_str(msg, (int)sizeof(msg), " sec)");
        }
        append_str(msg, (int)sizeof(msg), "...");
        term_println(msg);

        if (!inst_copy_kernel_extent(drive_idx, &src, INST_KERNEL_LBA, INST_KERNEL_LBA,
                                     0u, src.head_sectors, &crc_k1, &sectors_written)) {
            term_println("INSTALL ERROR: Failed writing Kernel Extent 1.");
            inst_ata_select_primary_master();
            return 0;
        }
        if (src.tail_sectors) {
            if (!inst_copy_kernel_extent(drive_idx, &src, INST_TAIL_LBA, INST_TAIL_LBA,
                                         src.head_sectors * 512u, src.tail_sectors,
                                         &crc_k2, &sectors_written)) {
                term_println("INSTALL ERROR: Failed writing Kernel Extent 2.");
                inst_ata_select_primary_master();
                return 0;
            }
        }
        if (!inst_ata_flush(drive_idx)) {
            term_println("INSTALL ERROR: Target disk cache flush failed after Stage 2.");
            inst_ata_select_primary_master();
            return 0;
        }
    }

    /* Stage 3/5: Initialize fresh VibeFS2 & clear account journal */
    term_println("[3/5] Initializing VibeFS2 (LBA 2048) & clearing account journal...");
    if (!inst_init_target_vibefs(drive_idx)) {
        term_println("INSTALL ERROR: Failed initializing VibeFS2 on target drive.");
        inst_ata_select_primary_master();
        return 0;
    }
    sectors_written += 1u + FS_DIR_SECTORS + 7u + ACCOUNT_SECTORS;

    /* Stage 4/5: Copy AppFS volume (LBA 262144 .. appfs_end_lba - 1) */
    if (src.has_appfs) {
        u32 total_appfs = src.appfs_end_lba - APPFS_LBA;
        char msg[96];
        str_copy(msg, "[4/5] Copying AppFS volume (", (int)sizeof(msg));
        append_u32(msg, (int)sizeof(msg), total_appfs);
        append_str(msg, (int)sizeof(msg), " sectors, ");
        append_u32(msg, (int)sizeof(msg), src.appfs_count);
        append_str(msg, (int)sizeof(msg), " files)...");
        term_println(msg);

        u32 done = 0u;
        u32 next_pct = 25u;
        while (done < total_appfs) {
            u32 n = total_appfs - done;
            if (n > INST_BATCH_SECTORS) n = INST_BATCH_SECTORS;
            if (!inst_read_source_lba(src.appfs_from_kind, src.appfs_drive, src.appfs_is_atapi,
                                      src.appfs_iso_base, APPFS_LBA + done, n, inst_xfer_buf)) {
                term_println("INSTALL ERROR: Source read failed during AppFS copy.");
                inst_ata_select_primary_master();
                return 0;
            }
            crc_appfs = vibe_crc32(crc_appfs, inst_xfer_buf, n * 512u);
            if (!inst_ata_write_sectors(drive_idx, APPFS_LBA + done, n, inst_xfer_buf)) {
                term_println("INSTALL ERROR: Target write failed during AppFS copy.");
                inst_ata_select_primary_master();
                return 0;
            }
            done += n;
            sectors_written += n;
            if ((done & 511u) == 0u) {
                (void)inst_ata_flush(drive_idx);
            }
            u32 pct = inst_pct32(done, total_appfs);
            if (pct >= next_pct) {
                str_copy(msg, "  AppFS progress: ", (int)sizeof(msg));
                append_u32(msg, (int)sizeof(msg), pct);
                append_str(msg, (int)sizeof(msg), "% (");
                append_u32(msg, (int)sizeof(msg), done);
                append_str(msg, (int)sizeof(msg), "/");
                append_u32(msg, (int)sizeof(msg), total_appfs);
                append_str(msg, (int)sizeof(msg), " sectors)");
                term_println(msg);
                while (next_pct <= pct) next_pct += 25u;
            }
        }
        if (!inst_ata_flush(drive_idx)) {
            term_println("INSTALL ERROR: Target disk cache flush failed after AppFS copy.");
            inst_ata_select_primary_master();
            return 0;
        }
    } else {
        term_println("[4/5] No AppFS volume on source (skipping LBA 262144).");
    }

    /* Stage 5/5: Post-write IEEE CRC-32 readback verification */
    term_println("[5/5] Verifying installed sectors via IEEE CRC-32 readback...");
    u32 actual = 0u;

    if (!inst_verify_target_crc(drive_idx, 0u, 1u, crc_boot, &actual)) {
        inst_print_kv_hex("INSTALL VERIFY FAILED: MBR CRC mismatch, got ", actual, "");
        inst_ata_select_primary_master();
        return 0;
    }
    inst_print_kv_hex("  Boot MBR CRC-32:   ", crc_boot, " OK");

    if (!inst_verify_target_crc(drive_idx, INST_STAGE_LBA, INST_STAGE_SECTORS, crc_stage2, &actual)) {
        inst_print_kv_hex("INSTALL VERIFY FAILED: Stage2 CRC mismatch, got ", actual, "");
        inst_ata_select_primary_master();
        return 0;
    }
    inst_print_kv_hex("  Stage2 CRC-32:     ", crc_stage2, " OK");

    if (!inst_verify_target_crc(drive_idx, INST_KERNEL_LBA, src.head_sectors, crc_k1, &actual)) {
        inst_print_kv_hex("INSTALL VERIFY FAILED: Kernel E1 CRC mismatch, got ", actual, "");
        inst_ata_select_primary_master();
        return 0;
    }
    inst_print_kv_hex("  Kernel E1 CRC-32:  ", crc_k1, " OK");

    if (src.tail_sectors) {
        if (!inst_verify_target_crc(drive_idx, INST_TAIL_LBA, src.tail_sectors, crc_k2, &actual)) {
            inst_print_kv_hex("INSTALL VERIFY FAILED: Kernel E2 CRC mismatch, got ", actual, "");
            inst_ata_select_primary_master();
            return 0;
        }
        inst_print_kv_hex("  Kernel E2 CRC-32:  ", crc_k2, " OK");
    }

    /* Verify VibeFS2 superblock at LBA 2048 */
    {
        u8 sb[512];
        if (!inst_ata_read_sectors(drive_idx, FS_START_LBA, 1u, sb) ||
            !inst_mem_eq(sb, "VIBEFS2", 7u)) {
            term_println("INSTALL VERIFY FAILED: VibeFS2 superblock missing at LBA 2048.");
            inst_ata_select_primary_master();
            return 0;
        }
        term_println("  VibeFS2 LBA 2048:  VIBEFS2 OK");
    }

    if (src.has_appfs) {
        u32 total_appfs = src.appfs_end_lba - APPFS_LBA;
        if (!inst_verify_target_crc(drive_idx, APPFS_LBA, total_appfs, crc_appfs, &actual)) {
            inst_print_kv_hex("INSTALL VERIFY FAILED: AppFS CRC mismatch, got ", actual, "");
            inst_ata_select_primary_master();
            return 0;
        }
        inst_print_kv_hex("  AppFS CRC-32:      ", crc_appfs, " OK");
    }

    inst_last_target = drive_idx;
    inst_last_ok = 1;
    inst_last_sectors_written = sectors_written;
    inst_last_crc_boot = crc_boot;
    inst_last_crc_stage2 = crc_stage2;
    inst_last_crc_k1 = crc_k1;
    inst_last_crc_k2 = crc_k2;
    inst_last_crc_appfs = crc_appfs;

    /* Re-probe so /proc/disks and `install scan` immediately show VIBEOS on target. */
    installer_probe_drives();

    {
        char done_msg[96];
        str_copy(done_msg, "INSTALL COMPLETE: Drive ", (int)sizeof(done_msg));
        append_u32(done_msg, (int)sizeof(done_msg), (u32)drive_idx);
        append_str(done_msg, (int)sizeof(done_msg), " (");
        append_str(done_msg, (int)sizeof(done_msg), inst_drives[drive_idx].model);
        append_str(done_msg, (int)sizeof(done_msg), ") verified (");
        append_u32(done_msg, (int)sizeof(done_msg), sectors_written);
        append_str(done_msg, (int)sizeof(done_msg), " sectors).");
        term_println(done_msg);
        term_println("Remove installation media and run `reboot` or `shutdown`.");
    }
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Status Labels, /proc/disks Formatter, Boot Init, and Shell `install` CLI  */
/* ------------------------------------------------------------------------- */

static const char *inst_status_label(u8 status)
{
    switch (status) {
    case INST_STAT_BLANK:     return "BLANK";
    case INST_STAT_VIBEOS:    return "VIBEOS";
    case INST_STAT_MBR_DATA:  return "MBR DATA";
    case INST_STAT_HAS_DATA:  return "HAS DATA";
    case INST_STAT_READONLY:  return "READ-ONLY";
    case INST_STAT_TOO_SMALL: return "TOO SMALL";
    case INST_STAT_ISO_MEDIA: return "ISO MEDIA";
    default:                  return "-";
    }
}

static const char *inst_status_proc(u8 status)
{
    switch (status) {
    case INST_STAT_BLANK:     return "BLANK";
    case INST_STAT_VIBEOS:    return "VIBEOS";
    case INST_STAT_MBR_DATA:  return "MBR_DATA";
    case INST_STAT_HAS_DATA:  return "HAS_DATA";
    case INST_STAT_READONLY:  return "READ_ONLY";
    case INST_STAT_TOO_SMALL: return "TOO_SMALL";
    case INST_STAT_ISO_MEDIA: return "ISO_MEDIA";
    default:                  return "NONE";
    }
}

/* Format live hardware disk probe data for /proc/disks. Returns byte length written. */
static int installer_proc_format(char *buf, int cap)
{
    if (!buf || cap <= 0) return 0;
    buf[0] = 0;

    if (!inst_probed) installer_probe_drives();

    u32 present_count = 0u;
    u32 target_count = 0u;
    for (int i = 0; i < INSTALLER_MAX_DRIVES; i++) {
        if (!inst_drives[i].present) continue;
        present_count++;
        if (inst_drives[i].type == INST_DEV_ATA && inst_drives[i].writable &&
            inst_drives[i].size_mib >= INST_MIN_DISK_MIB) {
            target_count++;
        }
    }

    int live = installer_is_live();
    append_str(buf, cap, "boot_mode=");
    append_str(buf, cap, live ? "live_iso\n" : "installed_disk\n");
    append_str(buf, cap, "boot_flags=");
    inst_append_hex32(buf, cap, installer_boot_flags());
    append_str(buf, cap, "\n");
    append_str(buf, cap, "live_installer=");
    append_u32(buf, cap, (u32)(live ? 1u : 0u));
    append_str(buf, cap, "\n");
    append_str(buf, cap, "boot_drive=");
    inst_append_hex32(buf, cap, installer_boot_drive());
    append_str(buf, cap, "\n");
    append_str(buf, cap, "min_mib=");
    append_u32(buf, cap, INST_MIN_DISK_MIB);
    append_str(buf, cap, "\n");
    append_str(buf, cap, "drive_count=");
    append_u32(buf, cap, present_count);
    append_str(buf, cap, "\n");
    append_str(buf, cap, "target_count=");
    append_u32(buf, cap, target_count);
    append_str(buf, cap, "\n");

    for (int i = 0; i < INSTALLER_MAX_DRIVES; i++) {
        const struct InstallerDrive *d = &inst_drives[i];
        const char *type_s = (d->type == INST_DEV_ATA) ? "ata"
                           : (d->type == INST_DEV_ATAPI) ? "atapi" : "none";
        append_str(buf, cap, "disk ");
        append_u32(buf, cap, (u32)i);
        append_str(buf, cap, " channel=");
        append_str(buf, cap, inst_channels[i].proc_name);
        append_str(buf, cap, " type=");
        append_str(buf, cap, type_s);
        append_str(buf, cap, " writable=");
        append_u32(buf, cap, (u32)d->writable);
        append_str(buf, cap, " sectors=");
        append_u32(buf, cap, d->sectors);
        append_str(buf, cap, " size_mib=");
        append_u32(buf, cap, d->size_mib);
        append_str(buf, cap, " status=");
        append_str(buf, cap, inst_status_proc(d->status));
        append_str(buf, cap, " mbr=");
        append_u32(buf, cap, (u32)d->has_mbr);
        append_str(buf, cap, " vibefs=");
        append_u32(buf, cap, (u32)d->has_vibefs);
        append_str(buf, cap, " appfs=");
        append_u32(buf, cap, (u32)d->has_appfs);
        append_str(buf, cap, " model=\"");
        append_str(buf, cap, d->present ? d->model : "");
        append_str(buf, cap, "\"\n");
    }

    return k_strlen(buf);
}

static int inst_live_appfs_drive = -1;
static int inst_live_appfs_atapi;
static u32 inst_live_appfs_base_lba512;

static int inst_live_appfs_read(unsigned lba, unsigned count, void *dst)
{
    if (inst_live_appfs_drive < 0) return 0;
    int ok = inst_media_read_lba512(inst_live_appfs_drive, inst_live_appfs_atapi,
                                    inst_live_appfs_base_lba512 + lba, count, dst);
    if (inst_live_appfs_drive == 1) inst_ata_select_primary_master();
    return ok;
}

/* Optional boot-time initializer: logs Live ISO vs HDD mode and probes IDE drives.
 * In Live ISO mode when Pri Master has no AppFS (e.g. blank target HDD), mounts
 * AppFS directly out of the ISO's /VIBEOS/VIBEOS.IMG so /bin/vibeinstall, all
 * apps, wallpapers, and offline Help work out of the box in Live mode. */
static void installer_init(void)
{
    int found = installer_probe_drives();
    if (installer_is_live()) {
        if (installer_boot_flags() & BOOT_FLAG_INSTALLER) {
            serial_puts("Installer: Live ISO mode (BOOT_FLAG_INSTALLER)\n");
        } else {
            serial_puts("Installer: Live ISO mode (BOOT_FLAG_LIVE)\n");
        }
        if (appfs_count() == 0u) {
            for (int d = 0; d < INSTALLER_MAX_DRIVES; d++) {
                if (!inst_drives[d].present) continue;
                if (inst_drives[d].type != INST_DEV_ATAPI && !inst_drives[d].is_hybrid_iso)
                    continue;
                struct InstSource probe;
                k_memset(&probe, 0, sizeof(probe));
                if (inst_probe_iso_source_on_drive(d, inst_drives[d].type == INST_DEV_ATAPI, &probe) &&
                    probe.has_appfs) {
                    inst_live_appfs_drive = probe.appfs_drive;
                    inst_live_appfs_atapi = probe.appfs_is_atapi;
                    inst_live_appfs_base_lba512 = probe.appfs_iso_base;
                    if (appfs_mount(inst_live_appfs_read)) {
                        serial_puts("AppFS mounted from Live ISO, files: ");
                        serial_put_u32(appfs_count());
                        serial_puts("\n");
                        break;
                    }
                    inst_live_appfs_drive = -1;
                }
            }
        }
    } else {
        serial_puts("Installer: Installed disk mode\n");
    }
    serial_puts("Installer: IDE drives detected: ");
    serial_put_u32((u32)found);
    serial_puts("\n");
}

static void inst_print_scan_table(void)
{
    installer_probe_drives();
    term_println("VibeOS IDE/ATA Disk Scanner (4 Channels):");
    term_println("ID  CHANNEL     TYPE          SIZE       STATUS     MODEL");
    term_println("--  ----------  ------------  ---------  ---------  ----------------------------");

    u32 targets = 0u;
    for (int i = 0; i < INSTALLER_MAX_DRIVES; i++) {
        const struct InstallerDrive *d = &inst_drives[i];
        char line[128];
        char sz[16];
        line[0] = 0;

        append_str(line, (int)sizeof(line), " ");
        append_u32(line, (int)sizeof(line), (u32)i);
        append_str(line, (int)sizeof(line), "  ");
        inst_append_padded(line, (int)sizeof(line), inst_channels[i].short_name, 12);

        if (!d->present) {
            inst_append_padded(line, (int)sizeof(line), "NONE", 14);
            inst_append_padded(line, (int)sizeof(line), "-", 11);
            inst_append_padded(line, (int)sizeof(line), "-", 11);
            append_str(line, (int)sizeof(line), "-");
        } else if (d->type == INST_DEV_ATAPI) {
            inst_append_padded(line, (int)sizeof(line), "ATAPI CD/DVD", 14);
            inst_append_padded(line, (int)sizeof(line), "RO", 11);
            inst_append_padded(line, (int)sizeof(line), inst_status_label(d->status), 11);
            append_str(line, (int)sizeof(line), d->model);
        } else {
            inst_append_padded(line, (int)sizeof(line), d->is_hybrid_iso ? "USB/ISO IMG" : "ATA HDD", 14);
            sz[0] = 0;
            append_u32(sz, (int)sizeof(sz), d->size_mib);
            append_str(sz, (int)sizeof(sz), " MiB");
            inst_append_padded(line, (int)sizeof(line), sz, 11);
            inst_append_padded(line, (int)sizeof(line), inst_status_label(d->status), 11);
            append_str(line, (int)sizeof(line), d->model);
            if (d->writable && d->size_mib >= INST_MIN_DISK_MIB) targets++;
        }
        term_println(line);
    }

    {
        char foot[96];
        str_copy(foot, "Writable targets (>= 132 MiB): ", (int)sizeof(foot));
        append_u32(foot, (int)sizeof(foot), targets);
        if (targets > 0u) {
            append_str(foot, (int)sizeof(foot), "   Install: install to <id> --confirm");
        }
        term_println(foot);
    }
}

static void inst_print_status(void)
{
    if (!inst_probed) installer_probe_drives();
    int live = installer_is_live();
    u32 flags = installer_boot_flags();

    if (live) {
        if (flags & BOOT_FLAG_INSTALLER) {
            term_println("BOOT MODE: LIVE INSTALLER ISO (BOOT_FLAG_INSTALLER)");
        } else {
            term_println("BOOT MODE: LIVE ISO (BOOT_FLAG_LIVE)");
        }
    } else {
        term_println("BOOT MODE: INSTALLED HARD DISK");
    }
    inst_print_kv_hex("BOOT FLAGS: ", flags, "");

    u32 present = 0u, targets = 0u, atapi = 0u;
    for (int i = 0; i < INSTALLER_MAX_DRIVES; i++) {
        if (!inst_drives[i].present) continue;
        present++;
        if (inst_drives[i].type == INST_DEV_ATAPI) atapi++;
        else if (inst_drives[i].writable && inst_drives[i].size_mib >= INST_MIN_DISK_MIB) targets++;
    }

    char line[96];
    str_copy(line, "DETECTED DRIVES: ", (int)sizeof(line));
    append_u32(line, (int)sizeof(line), present);
    append_str(line, (int)sizeof(line), " (writable ATA >=132 MiB: ");
    append_u32(line, (int)sizeof(line), targets);
    append_str(line, (int)sizeof(line), ", ATAPI CD/DVD: ");
    append_u32(line, (int)sizeof(line), atapi);
    append_str(line, (int)sizeof(line), ")");
    term_println(line);

    struct InstSource src;
    int probe_target = live ? 0 : 1;
    if (inst_detect_source(probe_target, &src)) {
        str_copy(line, "INSTALL SOURCE: ", (int)sizeof(line));
        append_str(line, (int)sizeof(line), inst_source_label(src.kind));
        append_str(line, (int)sizeof(line), " (kernel=");
        append_u32(line, (int)sizeof(line), src.kernel_sectors);
        append_str(line, (int)sizeof(line), " sec, appfs=");
        append_u32(line, (int)sizeof(line), src.has_appfs ? src.appfs_count : 0u);
        append_str(line, (int)sizeof(line), " files)");
        term_println(line);
    } else {
        term_println("INSTALL SOURCE: Unavailable");
    }

    if (inst_last_ok) {
        str_copy(line, "LAST INSTALL: Drive ", (int)sizeof(line));
        append_u32(line, (int)sizeof(line), (u32)inst_last_target);
        append_str(line, (int)sizeof(line), " OK (");
        append_u32(line, (int)sizeof(line), inst_last_sectors_written);
        append_str(line, (int)sizeof(line), " sectors, MBR=");
        inst_append_hex32(line, (int)sizeof(line), inst_last_crc_boot);
        append_str(line, (int)sizeof(line), ", S2=");
        inst_append_hex32(line, (int)sizeof(line), inst_last_crc_stage2);
        append_str(line, (int)sizeof(line), ", K1=");
        inst_append_hex32(line, (int)sizeof(line), inst_last_crc_k1);
        if (inst_last_crc_k2) {
            append_str(line, (int)sizeof(line), ", K2=");
            inst_append_hex32(line, (int)sizeof(line), inst_last_crc_k2);
        }
        if (inst_last_crc_appfs) {
            append_str(line, (int)sizeof(line), ", APP=");
            inst_append_hex32(line, (int)sizeof(line), inst_last_crc_appfs);
        }
        append_str(line, (int)sizeof(line), ")");
        term_println(line);
    }
}

static void installer_shell_cmd(int argc, char **argv)
{
    if (argc < 2 || str_eq_ci(argv[1], "help") || str_eq_ci(argv[1], "--help")) {
        term_println("VibeOS Bare-Metal & VMware Disk Installer:");
        term_println("  install scan                  Scan all 4 IDE/ATA channels");
        term_println("  install disks                 Alias for install scan");
        term_println("  install status                Show Live ISO / HDD boot mode & source");
        term_println("  install to <0..3> --confirm   Install VibeOS to target ATA disk");
        term_println("  run vibeinstall               Launch graphical 4-step installer wizard");
        return;
    }

    if (str_eq_ci(argv[1], "scan") || str_eq_ci(argv[1], "disks")) {
        inst_print_scan_table();
        return;
    }

    if (str_eq_ci(argv[1], "status")) {
        inst_print_status();
        return;
    }

    if (str_eq_ci(argv[1], "to")) {
#if !__STDC_HOSTED__
        if (account_count() > 0 && account_current() != 0) {
            term_println("INSTALL ERROR: Administrator sign-in required.");
            return;
        }
#endif
        if (argc < 3 || argc > 4) {
            term_println("USAGE: install to <0..3> --confirm");
            return;
        }
        if (k_strlen(argv[2]) != 1 || argv[2][0] < '0' || argv[2][0] > '3') {
            term_println("INSTALL ERROR: Target drive must be 0, 1, 2, or 3.");
            return;
        }
        int drive_idx = argv[2][0] - '0';
        int confirm = 0;
        if (argc == 4) {
            if (str_eq_ci(argv[3], "--confirm") || str_eq_ci(argv[3], "confirm")) {
                confirm = 1;
            } else {
                term_println("USAGE: install to <0..3> --confirm");
                return;
            }
        }
        (void)installer_install_drive(drive_idx, confirm);
        return;
    }

    term_println("UNKNOWN INSTALL SUBCOMMAND. Usage: install [scan|disks|status|to <0..3> --confirm]");
}
