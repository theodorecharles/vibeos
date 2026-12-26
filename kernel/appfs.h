#ifndef VIBEOS_APPFS_H
#define VIBEOS_APPFS_H

/* The optional application volume starts after the existing 128 MiB disk.
 * Its flat, sorted index stores absolute, case-sensitive ASCII paths. */
#define APPFS_LBA 262144u
#define APPFS_PATH 240u

typedef struct {
    char path[APPFS_PATH];
    unsigned size;
    unsigned lba;
    unsigned crc;
    unsigned record_crc;
} AppFile;

/* All operations return 1 on success, 0 on failure except appfs_count.
 * Call mount once at startup. Failure leaves the volume unmounted. */
int appfs_mount(int (*read_sectors)(unsigned lba, unsigned sectors, void *out));
unsigned appfs_count(void);
int appfs_entry(unsigned index, AppFile *out);
int appfs_open(const char *path, AppFile *out);

/* read requires the entire byte range to fit. load additionally verifies
 * the complete payload CRC. Discard the destination after any failure. */
int appfs_read(const AppFile *file, unsigned offset, void *out, unsigned bytes);
int appfs_load(const AppFile *file, void *out, unsigned capacity);

#endif
