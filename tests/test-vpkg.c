/* Hosted unit test for VibeOS Dedicated Package Management System (kernel/vpkg.inc).
 *
 * Compiles with:
 *   gcc -O2 -Wall -Wextra -Werror -fsanitize=address,undefined tests/test-vpkg.c -o build/antigravity/test-vpkg
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef int32_t  i32;

/* ------------------------------------------------------------------------- */
/* Minimal VibeOS kernel primitives for hosted testing                       */
/* ------------------------------------------------------------------------- */

static void k_memset(void *dst, u8 value, u32 count)
{
    memset(dst, value, count);
}

static void k_memcpy(void *dst, const void *src, u32 count)
{
    memcpy(dst, src, count);
}

static int k_strlen(const char *s)
{
    return (int)strlen(s);
}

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
    while (i < max - 1 && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static void append_str(char *dst, int max, const char *src)
{
    int i = k_strlen(dst);
    int j = 0;
    while (i < max - 1 && src[j]) {
        dst[i++] = src[j++];
    }
    dst[i] = 0;
}

static void append_u32(char *dst, int max, u32 value)
{
    char tmp[16];
    int n = 0;
    if (value == 0u) {
        append_str(dst, max, "0");
        return;
    }
    while (value && n < 15) {
        tmp[n++] = (char)('0' + (value % 10u));
        value /= 10u;
    }
    while (n > 0) {
        char ch[2];
        ch[0] = tmp[--n];
        ch[1] = 0;
        append_str(dst, max, ch);
    }
}

/* Captured terminal & serial output */
static char test_term[65536];
static size_t test_term_len;

static void term_reset(void)
{
    test_term_len = 0;
    test_term[0] = 0;
}

static void term_putc(char c)
{
    if (test_term_len + 1 < sizeof(test_term)) {
        test_term[test_term_len++] = c;
        test_term[test_term_len] = 0;
    }
}

static void term_print(const char *s)
{
    while (*s) term_putc(*s++);
}

static void term_println(const char *s)
{
    term_print(s);
    term_putc('\n');
}

static void serial_puts(const char *s)
{
    (void)s;
}

/* ------------------------------------------------------------------------- */
/* Mocked ATA disk covering LBA 168000..188415 (20,416 sectors = ~10 MiB)    */
/* ------------------------------------------------------------------------- */

#define MOCK_LBA_BASE   168000u
#define MOCK_LBA_COUNT  20416u /* 168000..188415 inclusive */

static u8 mock_disk[MOCK_LBA_COUNT][512];
static u32 mock_ata_reads;
static u32 mock_ata_writes;
static int mock_fail_read_lba = -1;
static int mock_fail_write_lba = -1;
static int mock_fail_flush = 0;

static void mock_disk_clear(void)
{
    memset(mock_disk, 0, sizeof(mock_disk));
    mock_ata_reads = 0;
    mock_ata_writes = 0;
    mock_fail_read_lba = -1;
    mock_fail_write_lba = -1;
    mock_fail_flush = 0;
}

static int ata_read_sector(u32 lba, void *buf)
{
    if ((int)lba == mock_fail_read_lba) return 0;
    if (lba < MOCK_LBA_BASE || lba >= MOCK_LBA_BASE + MOCK_LBA_COUNT) return 0;
    memcpy(buf, mock_disk[lba - MOCK_LBA_BASE], 512);
    mock_ata_reads++;
    return 1;
}

static int ata_write_data_sector(u32 lba, const void *buf)
{
    if ((int)lba == mock_fail_write_lba) return 0;
    if (lba < MOCK_LBA_BASE || lba >= MOCK_LBA_BASE + MOCK_LBA_COUNT) return 0;
    memcpy(mock_disk[lba - MOCK_LBA_BASE], buf, 512);
    mock_ata_writes++;
    return 1;
}

static int ata_flush(void)
{
    return mock_fail_flush ? 0 : 1;
}

static int ata_write_sector(u32 lba, const void *buf)
{
    return ata_write_data_sector(lba, buf) && ata_flush();
}

/* ------------------------------------------------------------------------- */
/* Mocked VibeFS (/home/user) & AppFS (/bin, /share/repo)                    */
/* ------------------------------------------------------------------------- */

#define FS_FILE_MAX 65536u
static u8 file_buf[FS_FILE_MAX + 1];

#define MOCK_FS_MAX 16
struct MockFsFile {
    int used;
    char path[128];
    u8 *data;
    u32 size;
};
static struct MockFsFile mock_vibefs[MOCK_FS_MAX];

static void mock_vibefs_clear(void)
{
    for (int i = 0; i < MOCK_FS_MAX; i++) {
        free(mock_vibefs[i].data);
        memset(&mock_vibefs[i], 0, sizeof(mock_vibefs[i]));
    }
}

static void mock_vibefs_put(const char *path, const u8 *data, u32 size)
{
    for (int i = 0; i < MOCK_FS_MAX; i++) {
        if (!mock_vibefs[i].used || str_eq_ci(mock_vibefs[i].path, path)) {
            free(mock_vibefs[i].data);
            mock_vibefs[i].used = 1;
            str_copy(mock_vibefs[i].path, path, (int)sizeof(mock_vibefs[i].path));
            mock_vibefs[i].data = (u8 *)malloc(size ? size : 1u);
            if (!mock_vibefs[i].data) abort();
            if (size) memcpy(mock_vibefs[i].data, data, size);
            mock_vibefs[i].size = size;
            return;
        }
    }
    abort();
}

static int fs_resolve(const char *path)
{
    for (int i = 0; i < MOCK_FS_MAX; i++) {
        if (mock_vibefs[i].used && str_eq_ci(mock_vibefs[i].path, path)) return i;
    }
    return -1;
}

static int fs_is_file(int node)
{
    return node >= 0 && node < MOCK_FS_MAX && mock_vibefs[node].used;
}

static int fs_read_node(int node, u8 *out, u32 cap, u32 *size_out)
{
    if (!fs_is_file(node) || mock_vibefs[node].size > cap) return 0;
    if (mock_vibefs[node].size) memcpy(out, mock_vibefs[node].data, mock_vibefs[node].size);
    if (size_out) *size_out = mock_vibefs[node].size;
    return 1;
}

/* Mock AppFS implementing kernel/appfs.h */
#include "../kernel/appfs.h"

#define MOCK_APPFS_MAX 32
struct MockAppEntry {
    int used;
    AppFile meta;
    u8 *data;
};
static struct MockAppEntry mock_appfs[MOCK_APPFS_MAX];
static unsigned mock_appfs_count;

static u32 host_crc32(const void *data, u32 len)
{
    static const u32 table[16] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu
    };
    const u8 *p = (const u8 *)data;
    u32 crc = ~0u;
    while (len--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ table[crc & 15u];
        crc = (crc >> 4) ^ table[crc & 15u];
    }
    return ~crc;
}

static void mock_appfs_clear(void)
{
    for (int i = 0; i < MOCK_APPFS_MAX; i++) {
        free(mock_appfs[i].data);
        memset(&mock_appfs[i], 0, sizeof(mock_appfs[i]));
    }
    mock_appfs_count = 0;
}

static void mock_appfs_put(const char *path, const u8 *data, u32 size)
{
    if (mock_appfs_count >= MOCK_APPFS_MAX) abort();
    unsigned idx = mock_appfs_count++;
    mock_appfs[idx].used = 1;
    memset(&mock_appfs[idx].meta, 0, sizeof(AppFile));
    str_copy(mock_appfs[idx].meta.path, path, APPFS_PATH);
    mock_appfs[idx].meta.size = size;
    mock_appfs[idx].meta.lba = 300000u + idx * 2048u;
    mock_appfs[idx].meta.crc = host_crc32(data, size);
    mock_appfs[idx].data = (u8 *)malloc(size ? size : 1u);
    if (!mock_appfs[idx].data) abort();
    if (size) memcpy(mock_appfs[idx].data, data, size);
}

unsigned appfs_count(void) { return mock_appfs_count; }

int appfs_entry(unsigned index, AppFile *out)
{
    if (!out || index >= mock_appfs_count) return 0;
    *out = mock_appfs[index].meta;
    return 1;
}

int appfs_open(const char *path, AppFile *out)
{
    if (!path || !out) return 0;
    for (unsigned i = 0; i < mock_appfs_count; i++) {
        if (strcmp(mock_appfs[i].meta.path, path) == 0) {
            *out = mock_appfs[i].meta;
            return 1;
        }
    }
    return 0;
}

int appfs_read(const AppFile *file, unsigned offset, void *out, unsigned bytes)
{
    if (!file) return 0;
    for (unsigned i = 0; i < mock_appfs_count; i++) {
        if (strcmp(mock_appfs[i].meta.path, file->path) == 0) {
            if (offset > file->size || bytes > file->size - offset) return 0;
            if (bytes) memcpy(out, mock_appfs[i].data + offset, bytes);
            return 1;
        }
    }
    return 0;
}

/* Include the real freestanding kernel package manager under test! */
#include "../kernel/vpkg.inc"

/* ------------------------------------------------------------------------- */
/* Test helpers & fixtures                                                   */
/* ------------------------------------------------------------------------- */

static int g_checks = 0;
#define CHECK(cond) do { \
    g_checks++; \
    if (!(cond)) { \
        fprintf(stderr, "FAIL line %d: %s (last_err=%d msg='%s')\nTerm:\n%s\n", \
                __LINE__, #cond, vpkg_last_err, vpkg_last_msg, test_term); \
        exit(1); \
    } \
} while (0)

/* Builds a syntactically valid ELF64 x86-64 payload of exact `size` bytes (>= 64). */
static u8 *make_elf64(u32 size, u8 seed)
{
    u8 *buf = (u8 *)calloc(1, size);
    if (!buf) abort();
    buf[0] = 0x7fu; buf[1] = 'E'; buf[2] = 'L'; buf[3] = 'F';
    buf[4] = 2u;    /* ELFCLASS64 */
    buf[5] = 1u;    /* ELFDATA2LSB */
    buf[6] = 1u;    /* EV_CURRENT */
    buf[16] = 2u;   /* ET_EXEC */
    buf[18] = 62u;  /* EM_X86_64 */
    buf[20] = 1u;   /* e_version */
    buf[52] = 64u;  /* e_ehsize */
    for (u32 i = 64u; i < size; i++) {
        buf[i] = (u8)((i * 37u + seed * 13u + 5u) & 0xffu);
    }
    return buf;
}

/* Builds a complete valid VPKG0001 package buffer (256B header + payload). */
static u8 *make_vpkg(const char *name, const char *version, const char *category,
                     const char *depends, const char *summary,
                     const u8 *payload, u32 payload_len, u32 *out_total)
{
    u32 total = (u32)sizeof(struct VpkgHeader) + payload_len;
    u8 *pkg = (u8 *)calloc(1, total);
    if (!pkg) abort();

    struct VpkgHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, "VPKG0001", 8);
    str_copy(hdr.name, name, sizeof(hdr.name));
    str_copy(hdr.version, version, sizeof(hdr.version));
    str_copy(hdr.category, category, sizeof(hdr.category));
    if (depends) str_copy(hdr.depends, depends, sizeof(hdr.depends));
    if (summary) str_copy(hdr.summary, summary, sizeof(hdr.summary));
    hdr.payload_bytes = payload_len;
    hdr.payload_crc32 = host_crc32(payload, payload_len);
    hdr.header_crc32 = host_crc32(&hdr, (u32)(sizeof(hdr) - 4u));

    memcpy(pkg, &hdr, sizeof(hdr));
    if (payload_len) memcpy(pkg + sizeof(hdr), payload, payload_len);
    *out_total = total;
    return pkg;
}

static void simulate_reboot(void)
{
    memset(&vpkg_db, 0, sizeof(vpkg_db));
    vpkg_initialized = 0;
    vpkg_disk_formatted = 0;
    vpkg_db_corrupt = 0;
    vpkg_last_err = 0;
    vpkg_last_msg[0] = 0;
}

static void run_vpkg_cmd(const char *a1, const char *a2, const char *a3)
{
    char *argv[4];
    int argc = 1;
    argv[0] = (char *)"vpkg";
    if (a1) argv[argc++] = (char *)a1;
    if (a2) argv[argc++] = (char *)a2;
    if (a3) argv[argc++] = (char *)a3;
    term_reset();
    vpkg_shell_cmd(argc, argv);
}

/* ------------------------------------------------------------------------- */
/* Test suite                                                                */
/* ------------------------------------------------------------------------- */

static u8 *slurp_file(const char *path, u32 *size_out)
{
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    if (fseek(f, 0, SEEK_END) != 0) { fclose(f); return NULL; }
    long sz = ftell(f);
    if (sz < 0 || sz > 2 * 1024 * 1024) { fclose(f); return NULL; }
    rewind(f);
    u8 *buf = (u8 *)malloc((size_t)(sz ? sz : 1));
    if (!buf) { fclose(f); return NULL; }
    if (sz > 0 && fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    *size_out = (u32)sz;
    return buf;
}

static void test_real_repo_dir(const char *repo_dir)
{
    static const char *files[] = {
        "index.txt", "vhello.vpkg", "vhello-2.vpkg", "vsysinfo.vpkg", "vhash.vpkg", "wc.vpkg"
    };
    mock_disk_clear();
    mock_vibefs_clear();
    mock_appfs_clear();
    simulate_reboot();

    u8 *base_wc = make_elf64(1176, 0x11);
    mock_appfs_put("/bin/wc", base_wc, 1176);
    free(base_wc);

    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        char host_path[512];
        char app_path[128];
        snprintf(host_path, sizeof(host_path), "%s/%s", repo_dir, files[i]);
        snprintf(app_path, sizeof(app_path), "/share/repo/%s", files[i]);
        u32 sz = 0;
        u8 *data = slurp_file(host_path, &sz);
        CHECK(data != NULL && sz > 0);
        mock_appfs_put(app_path, data, sz);
        free(data);
    }

    CHECK(vpkg_init() == 1);
    run_vpkg_cmd("repo", NULL, NULL);
    CHECK(strstr(test_term, "vhello v1.0.0") != NULL);
    CHECK(strstr(test_term, "vhello v2.0.0") != NULL);
    CHECK(strstr(test_term, "vsysinfo v1.0.0") != NULL);
    CHECK(strstr(test_term, "vhash v1.0.0") != NULL);
    CHECK(strstr(test_term, "wc v2.0.0") != NULL);

    /* Dependency failure before vhello installed */
    run_vpkg_cmd("install", "vhash", NULL);
    CHECK(strstr(test_term, "missing dependency: vhello") != NULL);
    CHECK(vpkg_exists("vhash") == 0);

    /* Install vhello v1.0.0, then vhash, then vsysinfo */
    run_vpkg_cmd("install", "vhello", NULL);
    CHECK(strstr(test_term, "Installed vhello v1.0.0") != NULL);
    run_vpkg_cmd("install", "vhash", NULL);
    CHECK(strstr(test_term, "Installed vhash v1.0.0") != NULL);
    run_vpkg_cmd("install", "vsysinfo", NULL);
    CHECK(strstr(test_term, "Installed vsysinfo v1.0.0") != NULL);

    /* Upgrade vhello v1.0.0 -> v2.0.0 and overlay wc v2.0.0 */
    run_vpkg_cmd("upgrade", "vhello", NULL);
    CHECK(strstr(test_term, "Upgraded vhello v1.0.0 -> v2.0.0") != NULL);
    run_vpkg_cmd("upgrade", "wc", NULL);
    CHECK(strstr(test_term, "Upgraded wc v2.0.0") != NULL);

    /* Persist across simulated reboot and verify all CRCs */
    simulate_reboot();
    CHECK(vpkg_init() == 1);
    CHECK(vpkg_count() == 4);
    CHECK(vpkg_verify_all() == VPKG_OK);

    /* Verify readback payload matches the .vpkg payload after 256B header */
    u32 vhello2_sz = 0;
    char vhello2_host[512];
    snprintf(vhello2_host, sizeof(vhello2_host), "%s/vhello-2.vpkg", repo_dir);
    u8 *vhello2_pkg = slurp_file(vhello2_host, &vhello2_sz);
    CHECK(vhello2_pkg != NULL && vhello2_sz > 256u);
    u8 *out = (u8 *)malloc(vhello2_sz);
    u32 out_sz = 0;
    CHECK(vpkg_read_binary("/bin/vhello", out, vhello2_sz, &out_sz) == 1);
    CHECK(out_sz == vhello2_sz - 256u);
    CHECK(memcmp(out, vhello2_pkg + 256u, out_sz) == 0);
    free(out);
    free(vhello2_pkg);

    mock_vibefs_clear();
    mock_appfs_clear();
}

int main(int argc, char **argv)
{
    /* 1. Unformatted blank disk boot: must NOT write to disk! */
    mock_disk_clear();
    mock_vibefs_clear();
    mock_appfs_clear();
    simulate_reboot();

    u8 *base_wc = make_elf64(1176, 0x11);
    u8 *base_probe = make_elf64(3136, 0x22);
    mock_appfs_put("/bin/wc", base_wc, 1176);
    mock_appfs_put("/bin/probe", base_probe, 3136);

    CHECK(vpkg_init() == 1);
    CHECK(mock_ata_writes == 0);
    CHECK(vpkg_count() == 0);
    CHECK(vpkg_exists("vhello") == 0);
    CHECK(vpkg_exists("/bin/wc") == 0);
    CHECK(vpkg_verify_all() == VPKG_OK);

    char proc_buf[4096];
    int plen = vpkg_proc_format(proc_buf, (int)sizeof(proc_buf));
    CHECK(plen > 0);
    CHECK(strstr(proc_buf, "version=VPKGDB01\n") != NULL);
    CHECK(strstr(proc_buf, "status=empty\n") != NULL);
    CHECK(strstr(proc_buf, "db_lba=168000\n") != NULL);
    CHECK(strstr(proc_buf, "data_lba=168008\n") != NULL);
    CHECK(strstr(proc_buf, "data_sectors=20408\n") != NULL);
    CHECK(strstr(proc_buf, "installed=0\n") != NULL);
    CHECK(strstr(proc_buf, "base_bin=2\n") != NULL);

    /* 2. Malformed / corrupt package rejection (zero disk writes!) */
    u8 *elf_v1 = make_elf64(1500, 0x33);
    u32 pkg_len = 0;
    u8 *pkg_v1 = make_vpkg("vhello", "1.0.0", "utility", "", "Hello package v1", elf_v1, 1500, &pkg_len);

    CHECK(vpkg_install_buffer(pkg_v1, 100, 0) == VPKG_ERR_INVALID); /* truncated */
    pkg_v1[0] = 'X';
    CHECK(vpkg_install_buffer(pkg_v1, pkg_len, 0) == VPKG_ERR_INVALID); /* bad magic */
    pkg_v1[0] = 'V';
    pkg_v1[12] ^= 0x01; /* corrupt name byte -> header CRC mismatch */
    CHECK(vpkg_install_buffer(pkg_v1, pkg_len, 0) == VPKG_ERR_HDR_CRC);
    pkg_v1[12] ^= 0x01;
    pkg_v1[sizeof(struct VpkgHeader) + 200] ^= 0x80; /* corrupt payload byte -> payload CRC mismatch */
    CHECK(vpkg_install_buffer(pkg_v1, pkg_len, 0) == VPKG_ERR_PAYLOAD_CRC);
    pkg_v1[sizeof(struct VpkgHeader) + 200] ^= 0x80;

    /* Non-ELF64 payload with valid header + matching CRC-32 must be rejected */
    u8 bad_text[128];
    memset(bad_text, 'A', sizeof(bad_text));
    u32 bad_len = 0;
    u8 *pkg_text = make_vpkg("badtxt", "1.0.0", "utility", "", "Not an ELF", bad_text, sizeof(bad_text), &bad_len);
    CHECK(vpkg_install_buffer(pkg_text, bad_len, 0) == VPKG_ERR_ELF);
    free(pkg_text);

    /* 32-bit ELF (e_ident[4] == 1) must be rejected */
    u8 elf32[128];
    memset(elf32, 0, sizeof(elf32));
    elf32[0] = 0x7fu; elf32[1] = 'E'; elf32[2] = 'L'; elf32[3] = 'F'; elf32[4] = 1u; elf32[5] = 1u;
    u8 *pkg_e32 = make_vpkg("bad32", "1.0.0", "utility", "", "ELF32", elf32, sizeof(elf32), &bad_len);
    CHECK(vpkg_install_buffer(pkg_e32, bad_len, 0) == VPKG_ERR_ELF);
    free(pkg_e32);

    /* Payload > 512 KiB must be rejected */
    u8 *huge_elf = make_elf64(VPKG_MAX_PAYLOAD + 1u, 0x44);
    u8 *pkg_huge = make_vpkg("toobig", "1.0.0", "utility", "", "Too big", huge_elf, VPKG_MAX_PAYLOAD + 1u, &bad_len);
    CHECK(vpkg_install_buffer(pkg_huge, bad_len, 0) == VPKG_ERR_TOO_LARGE);
    free(pkg_huge);
    free(huge_elf);

    /* Invalid uppercase package name in header */
    u8 *pkg_badname = make_vpkg("BadName", "1.0.0", "utility", "", "Upper", elf_v1, 1500, &bad_len);
    CHECK(vpkg_install_buffer(pkg_badname, bad_len, 0) == VPKG_ERR_INVALID);
    free(pkg_badname);

    /* Non-zero reserved header byte rejected even with valid header CRC */
    struct VpkgHeader bad_res_hdr;
    memcpy(&bad_res_hdr, pkg_v1, sizeof(bad_res_hdr));
    bad_res_hdr.reserved[10] = 1u;
    bad_res_hdr.header_crc32 = host_crc32(&bad_res_hdr, (u32)(sizeof(bad_res_hdr) - 4u));
    u8 *pkg_res = (u8 *)malloc(pkg_len);
    memcpy(pkg_res, pkg_v1, pkg_len);
    memcpy(pkg_res, &bad_res_hdr, sizeof(bad_res_hdr));
    CHECK(vpkg_install_buffer(pkg_res, pkg_len, 0) == VPKG_ERR_INVALID);
    free(pkg_res);

    CHECK(mock_ata_writes == 0); /* Still zero disk writes after all rejections! */

    /* 3. Clean install, duplicate rejection, and overlay lookup */
    CHECK(vpkg_install_buffer(pkg_v1, pkg_len, 0) == VPKG_OK);
    CHECK(mock_ata_writes > 0);
    CHECK(vpkg_count() == 1);
    CHECK(vpkg_install_buffer(pkg_v1, pkg_len, 0) == VPKG_ERR_EXISTS);

    CHECK(vpkg_exists("vhello") == 1);
    CHECK(vpkg_exists("/bin/vhello") == 1);
    CHECK(vpkg_exists("VHELLO") == 1);
    CHECK(vpkg_exists("/BIN/VHELLO") == 1);
    CHECK(vpkg_exists("/home/user/vhello") == 0);
    CHECK(vpkg_exists("/bin/sub/vhello") == 0);

    u32 lba_v1 = 0, bytes_v1 = 0;
    CHECK(vpkg_find_binary("/bin/vhello", &lba_v1, &bytes_v1) == 1);
    CHECK(lba_v1 == VPKG_DATA_LBA);
    CHECK(bytes_v1 == 1500u);

    u8 read_buf[4096];
    u32 out_sz = 0;
    CHECK(vpkg_read_binary("vhello", read_buf, 1499u, &out_sz) == 0); /* cap too small */
    CHECK(vpkg_read_binary("/bin/vhello", read_buf, sizeof(read_buf), &out_sz) == 1);
    CHECK(out_sz == 1500u);
    CHECK(memcmp(read_buf, elf_v1, 1500u) == 0);
    CHECK(vpkg_verify("vhello") == VPKG_OK);
    CHECK(vpkg_verify_all() == VPKG_OK);

    /* 4. Copy-on-write upgrade v1.0.0 -> v2.0.0 */
    u8 *elf_v2 = make_elf64(2300, 0x77);
    u32 pkg_v2_len = 0;
    u8 *pkg_v2 = make_vpkg("vhello", "2.0.0", "utility", "", "Hello package v2", elf_v2, 2300, &pkg_v2_len);
    CHECK(vpkg_install_buffer(pkg_v2, pkg_v2_len, 1) == VPKG_OK);
    CHECK(vpkg_count() == 1);

    u32 lba_v2 = 0, bytes_v2 = 0;
    CHECK(vpkg_find_binary("vhello", &lba_v2, &bytes_v2) == 1);
    CHECK(lba_v2 != lba_v1); /* Copy-on-write placed v2 outside v1's extent! */
    CHECK(lba_v2 >= VPKG_DATA_LBA && lba_v2 + 5u <= VPKG_DATA_END_LBA);
    CHECK(bytes_v2 == 2300u);
    CHECK(vpkg_read_binary("vhello", read_buf, sizeof(read_buf), &out_sz) == 1);
    CHECK(out_sz == 2300u && memcmp(read_buf, elf_v2, 2300u) == 0);

    /* 5. Overlay override of base AppFS /bin/wc & base removal protection */
    CHECK(vpkg_remove("wc") == VPKG_ERR_BASE_PKG);
    CHECK(vpkg_remove("nonexistent") == VPKG_ERR_NOT_FOUND);

    u8 *elf_wc2 = make_elf64(1900, 0x88);
    u32 pkg_wc2_len = 0;
    u8 *pkg_wc2 = make_vpkg("wc", "2.0.0", "utility", "", "Upgraded wc", elf_wc2, 1900, &pkg_wc2_len);
    CHECK(vpkg_install_buffer(pkg_wc2, pkg_wc2_len, 1) == VPKG_OK);
    CHECK(vpkg_exists("/bin/wc") == 1);
    CHECK(vpkg_read_binary("/bin/wc", read_buf, sizeof(read_buf), &out_sz) == 1);
    CHECK(out_sz == 1900u && memcmp(read_buf, elf_wc2, 1900u) == 0);
    CHECK(vpkg_remove("wc") == VPKG_OK);
    CHECK(vpkg_exists("/bin/wc") == 0);
    CHECK(vpkg_remove("wc") == VPKG_ERR_BASE_PKG); /* Back to base read-only AppFS */

    /* 6. Dependency checks (vpkg DB + base AppFS /bin/ + reverse-dep guard) */
    u8 *elf_dep = make_elf64(900, 0x99);
    u32 dep_len = 0;
    u8 *pkg_miss = make_vpkg("depfail", "1.0.0", "utility", "nope_pkg", "Missing dep", elf_dep, 900, &dep_len);
    CHECK(vpkg_install_buffer(pkg_miss, dep_len, 0) == VPKG_ERR_DEPENDS);
    free(pkg_miss);

    u8 *pkg_self = make_vpkg("selfdep", "1.0.0", "utility", "selfdep", "Self dep", elf_dep, 900, &dep_len);
    CHECK(vpkg_install_buffer(pkg_self, dep_len, 0) == VPKG_ERR_DEPENDS);
    free(pkg_self);

    /* Depends on BOTH installed vhello (vpkg) and base wc (AppFS /bin/wc) */
    u8 *pkg_okdep = make_vpkg("vhash", "1.0.0", "utility", "vhello, wc", "Needs vhello+wc", elf_dep, 900, &dep_len);
    CHECK(vpkg_install_buffer(pkg_okdep, dep_len, 0) == VPKG_OK);
    CHECK(vpkg_remove("vhello") == VPKG_ERR_IN_USE); /* Protected by vhash */
    CHECK(vpkg_remove("vhash") == VPKG_OK);
    CHECK(vpkg_remove("vhello") == VPKG_OK);
    CHECK(vpkg_count() == 0);

    /* 7. Install from VibeFS path AND AppFS streaming (including full 512 KiB package!) */
    u8 *elf_local = make_elf64(1777, 0xAA);
    u32 local_len = 0;
    u8 *pkg_local = make_vpkg("localtool", "1.2.3", "tools", "", "From VibeFS", elf_local, 1777, &local_len);
    mock_vibefs_put("/home/user/localtool.vpkg", pkg_local, local_len);
    CHECK(vpkg_install_path("/home/user/localtool.vpkg", 0) == VPKG_OK);
    CHECK(vpkg_exists("localtool") == 1);

    /* Full 512 KiB ELF64 package streamed from AppFS (larger than 64 KiB file_buf!) */
    u8 *elf_big = make_elf64(VPKG_MAX_PAYLOAD, 0xBB);
    u32 big_pkg_len = 0;
    u8 *pkg_big = make_vpkg("bigapp", "3.0.0", "creative", "", "Max 512 KiB ELF64", elf_big, VPKG_MAX_PAYLOAD, &big_pkg_len);
    mock_appfs_put("/share/repo/bigapp.vpkg", pkg_big, big_pkg_len);
    CHECK(vpkg_install_path("/share/repo/bigapp.vpkg", 0) == VPKG_OK);
    CHECK(vpkg_verify("bigapp") == VPKG_OK);

    u8 *big_readback = (u8 *)malloc(VPKG_MAX_PAYLOAD);
    CHECK(big_readback != NULL);
    CHECK(vpkg_read_binary("bigapp", big_readback, VPKG_MAX_PAYLOAD, &out_sz) == 1);
    CHECK(out_sz == VPKG_MAX_PAYLOAD && memcmp(big_readback, elf_big, VPKG_MAX_PAYLOAD) == 0);

    /* 8. Persistence reload across simulated reboot */
    simulate_reboot();
    CHECK(vpkg_init() == 1);
    CHECK(vpkg_count() == 2);
    CHECK(vpkg_exists("localtool") == 1);
    CHECK(vpkg_exists("bigapp") == 1);
    CHECK(vpkg_verify_all() == VPKG_OK);
    memset(big_readback, 0, VPKG_MAX_PAYLOAD);
    CHECK(vpkg_read_binary("/bin/bigapp", big_readback, VPKG_MAX_PAYLOAD, &out_sz) == 1);
    CHECK(out_sz == VPKG_MAX_PAYLOAD && memcmp(big_readback, elf_big, VPKG_MAX_PAYLOAD) == 0);
    free(big_readback);

    /* 9. On-disk CRC-32 corruption detection (payload sector & DB sector) */
    u32 loc_lba = 0, loc_bytes = 0;
    CHECK(vpkg_find_binary("localtool", &loc_lba, &loc_bytes) == 1);
    mock_disk[loc_lba - MOCK_LBA_BASE + 1][42] ^= 0x20u; /* Flip 1 bit on disk */
    CHECK(vpkg_verify("localtool") == VPKG_ERR_PAYLOAD_CRC);
    CHECK(vpkg_verify_all() == VPKG_ERR_PAYLOAD_CRC);
    memset(read_buf, 0xCC, sizeof(read_buf));
    CHECK(vpkg_read_binary("localtool", read_buf, sizeof(read_buf), &out_sz) == 0);
    /* Destination must be wiped clean on CRC failure */
    for (u32 i = 0; i < loc_bytes; i++) CHECK(read_buf[i] == 0);
    mock_disk[loc_lba - MOCK_LBA_BASE + 1][42] ^= 0x20u; /* Restore bit */
    CHECK(vpkg_verify("localtool") == VPKG_OK);

    /* Flip 1 bit in DB header sector */
    mock_disk[0][80] ^= 0x04u;
    CHECK(vpkg_verify_all() == VPKG_ERR_DB_CORRUPT);
    simulate_reboot();
    CHECK(vpkg_init() == 0);
    CHECK(vpkg_count() == 0);
    CHECK(vpkg_exists("localtool") == 0);
    CHECK(vpkg_install_buffer(pkg_v1, pkg_len, 0) == VPKG_ERR_DB_CORRUPT); /* Protects corrupt DB */
    mock_disk[0][80] ^= 0x04u; /* Restore bit */
    simulate_reboot();
    CHECK(vpkg_init() == 1);
    CHECK(vpkg_count() == 2);
    CHECK(vpkg_verify_all() == VPKG_OK);

    /* 10. Disk write failure rollback */
    mock_fail_write_lba = (int)VPKG_DB_LBA;
    CHECK(vpkg_install_buffer(pkg_v1, pkg_len, 0) == VPKG_ERR_IO);
    CHECK(vpkg_count() == 2 && vpkg_exists("vhello") == 0);
    CHECK(vpkg_remove("localtool") == VPKG_ERR_IO);
    CHECK(vpkg_count() == 2 && vpkg_exists("localtool") == 1);
    mock_fail_write_lba = -1;
    CHECK(vpkg_verify_all() == VPKG_OK);

    /* 11. Full 16-package slot capacity, upgrade while full, remove & reuse */
    CHECK(vpkg_remove("localtool") == VPKG_OK);
    CHECK(vpkg_remove("bigapp") == VPKG_OK);
    CHECK(vpkg_count() == 0);

    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        char nm[24];
        snprintf(nm, sizeof(nm), "pkg%02d", i);
        u8 *e = make_elf64(1024 + (u32)i * 64u, (u8)i);
        u32 plen_i = 0;
        u8 *p = make_vpkg(nm, "1.0.0", "utility", "", "Capacity test", e, 1024 + (u32)i * 64u, &plen_i);
        CHECK(vpkg_install_buffer(p, plen_i, 0) == VPKG_OK);
        free(p);
        free(e);
    }
    CHECK(vpkg_count() == VPKG_MAX_PKGS);
    CHECK(vpkg_install_buffer(pkg_v1, pkg_len, 0) == VPKG_ERR_FULL);

    /* Upgrade slot 5 while all 16 slots are occupied */
    u8 *e5 = make_elf64(2048, 0x55);
    u32 p5_len = 0;
    u8 *p5 = make_vpkg("pkg05", "2.0.0", "utility", "", "Upgraded slot 5", e5, 2048, &p5_len);
    CHECK(vpkg_install_buffer(p5, p5_len, 1) == VPKG_OK);
    CHECK(vpkg_verify_all() == VPKG_OK);
    free(p5);
    free(e5);

    /* Remove all 16 cleanly */
    for (int i = 0; i < VPKG_MAX_PKGS; i++) {
        char nm[24];
        snprintf(nm, sizeof(nm), "pkg%02d", i);
        CHECK(vpkg_remove(nm) == VPKG_OK);
    }
    CHECK(vpkg_count() == 0);

    /* 12. Full CLI workflow (`vpkg repo`, `search`, `install`, `upgrade`, `info`, `verify`, `list`, `remove`) */
    mock_appfs_put("/share/repo/vhello.vpkg", pkg_v1, pkg_len);
    mock_appfs_put("/share/repo/vhello-2.vpkg", pkg_v2, pkg_v2_len);
    mock_appfs_put("/share/repo/wc.vpkg", pkg_wc2, pkg_wc2_len);
    mock_appfs_put("/share/repo/vhash.vpkg", pkg_okdep, dep_len);

    const char *repo_index =
        "# VibeOS Package Repository Index (VPKG0001)\n"
        "vhash|1.0.0|utility|900|vhello,wc|vhash.vpkg|Hashing utility\n"
        "vhello|1.0.0|utility|1500||vhello.vpkg|Demo greeting v1\n"
        "vhello|2.0.0|utility|2300||vhello-2.vpkg|Demo greeting v2\n"
        "wc|2.0.0|utility|1900||wc.vpkg|Upgraded word counter\n";
    mock_appfs_put("/share/repo/index.txt", (const u8 *)repo_index, (u32)strlen(repo_index));

    run_vpkg_cmd("repo", NULL, NULL);
    CHECK(strstr(test_term, "vhello v1.0.0") != NULL);
    CHECK(strstr(test_term, "vhello v2.0.0") != NULL);
    CHECK(strstr(test_term, "[base /bin]") != NULL);
    CHECK(strstr(test_term, "Repository packages: 4") != NULL);

    run_vpkg_cmd("search", "word", NULL);
    CHECK(strstr(test_term, "wc v2.0.0") != NULL);
    CHECK(strstr(test_term, "Repository packages: 1") != NULL);

    run_vpkg_cmd("install", "vhello", NULL);
    CHECK(strstr(test_term, "Installed vhello v1.0.0") != NULL);
    CHECK(vpkg_exists("vhello") == 1);

    run_vpkg_cmd("repo", NULL, NULL);
    CHECK(strstr(test_term, "[installed]") != NULL);
    CHECK(strstr(test_term, "[upgrade from 1.0.0]") != NULL);

    run_vpkg_cmd("info", "vhello", NULL);
    CHECK(strstr(test_term, "Version:  1.0.0") != NULL);
    CHECK(strstr(test_term, "Source:   vpkg store (installed)") != NULL);

    run_vpkg_cmd("upgrade", "all", NULL);
    CHECK(strstr(test_term, "Upgraded vhello v1.0.0 -> v2.0.0") != NULL);
    CHECK(strstr(test_term, "Upgraded 1 package(s).") != NULL);

    run_vpkg_cmd("upgrade", "vhello", NULL);
    CHECK(strstr(test_term, "already up to date (v2.0.0)") != NULL);

    run_vpkg_cmd("upgrade", "wc", NULL);
    CHECK(strstr(test_term, "Upgraded wc v2.0.0") != NULL);
    CHECK(strstr(test_term, "[overrides /bin]") != NULL);

    run_vpkg_cmd("list", NULL, NULL);
    CHECK(strstr(test_term, "2/16 overlay, 2 base /bin/") != NULL);
    CHECK(strstr(test_term, "vhello v2.0.0") != NULL);
    CHECK(strstr(test_term, "wc v2.0.0") != NULL);

    run_vpkg_cmd("verify", NULL, NULL);
    CHECK(strstr(test_term, "OK   DB") != NULL);
    CHECK(strstr(test_term, "OK   vhello v2.0.0") != NULL);
    CHECK(strstr(test_term, "OK   wc v2.0.0") != NULL);
    CHECK(strstr(test_term, "2 ok, 0 failed") != NULL);

    run_vpkg_cmd("verify", "probe", NULL);
    CHECK(strstr(test_term, "OK   /bin/probe (base AppFS") != NULL);

    /* 13. /proc/vpkg formatting & strict truncation bounds */
    plen = vpkg_proc_format(proc_buf, (int)sizeof(proc_buf));
    CHECK(plen > 0);
    CHECK(strstr(proc_buf, "status=mounted\n") != NULL);
    CHECK(strstr(proc_buf, "installed=2\n") != NULL);
    CHECK(strstr(proc_buf, "pkg=vhello version=2.0.0") != NULL);
    CHECK(strstr(proc_buf, "pkg=wc version=2.0.0") != NULL);
    CHECK(strstr(proc_buf, "source=overlay\n") != NULL);

    /* Bounds safety with tiny buffers under ASan */
    CHECK(vpkg_proc_format(NULL, 16) == 0);
    CHECK(vpkg_proc_format(proc_buf, 0) == 0);
    char tiny1[1];
    CHECK(vpkg_proc_format(tiny1, 1) == 0 && tiny1[0] == 0);
    char tiny12[12];
    int tlen = vpkg_proc_format(tiny12, 12);
    CHECK(tlen == 11 && tiny12[11] == 0 && strncmp(tiny12, "version=VPK", 11) == 0);

    run_vpkg_cmd("remove", "wc", NULL);
    CHECK(strstr(test_term, "Removed wc (reverted to base /bin)") != NULL);
    run_vpkg_cmd("remove", "wc", NULL);
    CHECK(strstr(test_term, "cannot remove read-only base AppFS package") != NULL);
    run_vpkg_cmd("remove", "vhello", NULL);
    CHECK(strstr(test_term, "Removed vhello") != NULL);
    CHECK(vpkg_count() == 0);

    free(base_wc);
    free(base_probe);
    free(elf_v1);
    free(pkg_v1);
    free(elf_v2);
    free(pkg_v2);
    free(elf_wc2);
    free(pkg_wc2);
    free(elf_dep);
    free(pkg_okdep);
    free(elf_local);
    free(pkg_local);
    free(elf_big);
    free(pkg_big);
    mock_vibefs_clear();
    mock_appfs_clear();

    if (argc == 3 && strcmp(argv[1], "--repo") == 0) {
        test_real_repo_dir(argv[2]);
    } else if (argc != 1) {
        fprintf(stderr, "Usage: %s [--repo REPO_DIR]\n", argv[0]);
        return 2;
    }

    printf("PASS: %d vpkg checks passed (BSS=%zu bytes <= 8192)\n",
           g_checks,
           sizeof(vpkg_db) + sizeof(vpkg_initialized) + sizeof(vpkg_disk_formatted) +
           sizeof(vpkg_db_corrupt) + sizeof(vpkg_last_err) + sizeof(vpkg_last_msg));
    return 0;
}
