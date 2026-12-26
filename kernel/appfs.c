/* VibeOS read-only application volume. scripts/appfs.py writes this format.
 * Header and records use little-endian x86 integers and IEEE CRC-32. */
#include "appfs.h"

#define SECTOR 512u
#define MAX_FILES 65536u
#define ATA_LIMIT (1u << 28)
#define ENTRIES_PER_SECTOR 2u

struct Header {
    unsigned char magic[8];
    unsigned count;
    unsigned end; /* Exclusive absolute LBA */
    unsigned directory_crc;
    unsigned char reserved[488];
    unsigned crc;
};

_Static_assert(sizeof(struct Header) == SECTOR, "AppFS header layout");
_Static_assert(sizeof(AppFile) * ENTRIES_PER_SECTOR == SECTOR, "AppFS index layout");

static int (*read_disk)(unsigned, unsigned, void *);
static unsigned files, first_data, end_data;

static unsigned crc32(unsigned previous, const void *data, unsigned size)
{
    /* Two nibble lookups per byte keep the kernel table small. */
    static const unsigned table[] = {
        0x00000000u, 0x1db71064u, 0x3b6e20c8u, 0x26d930acu,
        0x76dc4190u, 0x6b6b51f4u, 0x4db26158u, 0x5005713cu,
        0xedb88320u, 0xf00f9344u, 0xd6d6a3e8u, 0xcb61b38cu,
        0x9b64c2b0u, 0x86d3d2d4u, 0xa00ae278u, 0xbdbdf21cu
    };
    const unsigned char *p = data;
    unsigned crc = ~previous;
    while (size--) {
        crc ^= *p++;
        crc = (crc >> 4) ^ table[crc & 15u];
        crc = (crc >> 4) ^ table[crc & 15u];
    }
    return ~crc;
}

static unsigned sectors(unsigned bytes)
{
    return bytes / SECTOR + (bytes % SECTOR != 0);
}

/* Never scan beyond the path field, even for a corrupt disk record. */
static unsigned path_length(const char *path)
{
    if (!path || path[0] != '/') return 0;
    unsigned start = 1;
    for (unsigned i = 1; i < APPFS_PATH; i++) {
        unsigned char c = path[i];
        if (!c || c == '/') {
            if (i == start || (path[start] == '.' &&
                (i == start + 1 || (i == start + 2 && path[start + 1] == '.')))) return 0;
            if (!c) return i;
            start = i + 1;
        } else if (c < 32 || c > 126 || c == '\\') return 0;
    }
    return 0;
}

static int compare(const char *a, const char *b)
{
    while (*a && *a == *b) { a++; b++; }
    return *a - *b;
}

static int zero(const void *data, unsigned length)
{
    const unsigned char *p = data;
    while (length--) if (*p++) return 0;
    return 1;
}

static int valid(const AppFile *file, unsigned first, unsigned end)
{
    unsigned length = path_length(file->path);
    return length && zero(file->path + length, APPFS_PATH - length) &&
           file->lba >= first && file->lba <= end &&
           sectors(file->size) <= end - file->lba &&
           file->record_crc == crc32(0, file, sizeof(*file) - 4);
}

int appfs_mount(int (*read_sectors)(unsigned, unsigned, void *))
{
    struct Header header;
    files = 0;
    read_disk = 0;
    if (!read_sectors || !read_sectors(APPFS_LBA, 1, &header)) return 0;
    for (unsigned i = 0; i < sizeof(header.magic); i++)
        if (header.magic[i] != "VIBEAPP1"[i]) return 0;
    if (header.crc != crc32(0, &header, sizeof(header) - 4) ||
        !zero(header.reserved, sizeof(header.reserved)) ||
        !header.count || header.count > MAX_FILES || header.end > ATA_LIMIT) return 0;

    unsigned first = APPFS_LBA + 1 + sectors(header.count * sizeof(AppFile));
    if (first > header.end) return 0;
    /* Check the entire directory once without retaining it in kernel RAM.
     * Require a canonical, tightly packed layout with no aliased extents. */
    AppFile batch[4], previous;
    unsigned next = first, crc = 0, processed = 0;
    for (unsigned lba = APPFS_LBA + 1; lba < first; ) {
        unsigned n = first - lba;
        if (n > sizeof(batch) / SECTOR) n = sizeof(batch) / SECTOR;
        if (!read_sectors(lba, n, batch)) return 0;
        crc = crc32(crc, batch, n * SECTOR);
        for (unsigned i = 0; i < n * ENTRIES_PER_SECTOR; i++) {
            const AppFile *file = &batch[i];
            if (processed == header.count) {
                if (!zero(file, sizeof(*file))) return 0;
                break;
            }
            if (!valid(file, next, header.end) || file->lba != next ||
                (processed && compare(previous.path, file->path) >= 0)) return 0;
            next += sectors(file->size);
            previous = *file;
            processed++;
        }
        lba += n;
    }
    if (crc != header.directory_crc || next != header.end ||
        (next > first && !read_sectors(next - 1, 1, batch))) return 0;

    read_disk = read_sectors;
    files = header.count;
    first_data = first;
    end_data = next;
    return 1;
}

unsigned appfs_count(void) { return files; }

int appfs_entry(unsigned index, AppFile *out)
{
    AppFile pair[ENTRIES_PER_SECTOR];
    if (!out || index >= files ||
        !read_disk(APPFS_LBA + 1 + index / ENTRIES_PER_SECTOR, 1, pair)) return 0;
    const AppFile *file = &pair[index % ENTRIES_PER_SECTOR];
    if (!valid(file, first_data, end_data)) return 0;
    *out = *file;
    return 1;
}

int appfs_open(const char *path, AppFile *out)
{
    if (!out || !path_length(path)) return 0;
    unsigned low = 0, high = files;
    while (low < high) {
        unsigned mid = low + (high - low) / 2;
        AppFile file;
        if (!appfs_entry(mid, &file)) return 0;
        int order = compare(path, file.path);
        if (!order) {
            *out = file;
            return 1;
        }
        if (order > 0) low = mid + 1;
        else high = mid;
    }
    return 0;
}

int appfs_read(const AppFile *file, unsigned offset, void *out, unsigned bytes)
{
    if (!read_disk || !file || !valid(file, first_data, end_data) ||
        offset > file->size || bytes > file->size - offset || (!out && bytes)) return 0;
    unsigned char *dst = out;
    unsigned lba = file->lba + offset / SECTOR;
    unsigned skip = offset % SECTOR;
    while (bytes) {
        unsigned count;
        if (skip || bytes < SECTOR) {
            unsigned char block[SECTOR] __attribute__((aligned(4)));
            if (!read_disk(lba++, 1, block)) return 0;
            count = SECTOR - skip;
            if (count > bytes) count = bytes;
            for (unsigned i = 0; i < count; i++) dst[i] = block[skip + i];
            skip = 0;
        } else {
            unsigned n = bytes / SECTOR;
            if (n > 128) n = 128;
            if (!read_disk(lba, n, dst)) return 0;
            count = n * SECTOR;
            lba += n;
        }
        dst += count;
        bytes -= count;
    }
    return 1;
}

int appfs_load(const AppFile *file, void *out, unsigned capacity)
{
    return file && file->size <= capacity && appfs_read(file, 0, out, file->size) &&
           crc32(0, out, file->size) == file->crc;
}
