/* vpak: freestanding VibePack multi-file archive utility for VibeOS.
 *
 * Binary format (little-endian):
 *   Header (12 bytes):
 *     magic[4]  = "VPAK"
 *     version   = u32 (1)
 *     count     = u32 (number of entries)
 *   Entry (repeated `count` times):
 *     name_len  = u16 (1..255, no NUL)
 *     data_len  = u32
 *     crc32     = u32 (IEEE 802.3 CRC-32 of data bytes)
 *     name      = name_len bytes
 *     data      = data_len bytes
 */
#include "vibe_util.h"

#define VPAK_VERSION      1u
#define VPAK_HDR_SIZE     12u
#define VPAK_ENT_HDR_SIZE 10u
#define VPAK_NAME_MAX     255u

static vu_u8 pack_buf[VIBE_IO_MAX];

static void put_u16(vu_u8 *p, vu_u16 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
}

static void put_u32(vu_u8 *p, vu_u32 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
    p[2] = (vu_u8)((v >> 16) & 0xffu);
    p[3] = (vu_u8)((v >> 24) & 0xffu);
}

static vu_u16 get_u16(const vu_u8 *p) {
    return (vu_u16)((vu_u16)p[0] | ((vu_u16)p[1] << 8));
}

static vu_u32 get_u32(const vu_u8 *p) {
    return (vu_u32)p[0]
         | ((vu_u32)p[1] << 8)
         | ((vu_u32)p[2] << 16)
         | ((vu_u32)p[3] << 24);
}

static const char *err_str(long err) {
    long code = err < 0 ? -err : err;
    switch (code) {
    case VIBE_ENOENT:       return "no such file";
    case VIBE_EIO:          return "I/O error";
    case VIBE_EBADF:        return "bad descriptor";
    case VIBE_ENOMEM:       return "out of memory";
    case VIBE_EACCES:       return "permission denied (must be under /home/user)";
    case VIBE_EFAULT:       return "invalid address";
    case VIBE_EEXIST:       return "file already exists";
    case VIBE_EISDIR:       return "is a directory";
    case VIBE_EINVAL:       return "invalid argument";
    case VIBE_ENOSPC:       return "no space left";
    case VIBE_ENAMETOOLONG: return "name too long";
    case VIBE_ENOSYS:       return "unsupported syscall";
    default:                return "error";
    }
}

static void print_usage(void) {
    vibe_print(
        "usage:\n"
        "  run vpak -c /home/user/archive.vpk FILE1 [FILE2 ...]\n"
        "  run vpak -l ARCHIVE\n"
        "  run vpak -v ARCHIVE\n"
        "  run vpak -x ARCHIVE /home/user/PREFIX-\n"
    );
}

static const char *basename_n(const char *path, unsigned long len, unsigned long *out_len) {
    unsigned long start = 0;
    for (unsigned long i = 0; i < len; ++i) {
        if (path[i] == '/' || path[i] == '\\') start = i + 1;
    }
    *out_len = len - start;
    return path + start;
}

static int valid_basename(const char *name, unsigned long len) {
    if (len == 0 || len > VPAK_NAME_MAX) return 0;
    if (len == 1 && name[0] == '.') return 0;
    if (len == 2 && name[0] == '.' && name[1] == '.') return 0;
    for (unsigned long i = 0; i < len; ++i) {
        if (name[i] == '\0' || name[i] == '/' || name[i] == '\\') return 0;
    }
    return 1;
}

static void print_u32_padded(vu_u32 v, int width) {
    char digits[12];
    int n = 0;
    do {
        digits[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && n < 12);
    for (int i = n; i < width; ++i) vu_putc(' ');
    for (int i = n - 1; i >= 0; --i) vu_putc(digits[i]);
}

struct VpakEntry {
    const char *name;
    vu_u16 name_len;
    const vu_u8 *data;
    vu_u32 data_len;
    vu_u32 crc32;
};

static int parse_header(const vu_u8 *buf, unsigned long size, vu_u32 *count_out) {
    if (size < VPAK_HDR_SIZE) {
        vibe_print("vpak: corrupt archive (truncated header)\n");
        return 0;
    }
    if (buf[0] != 'V' || buf[1] != 'P' || buf[2] != 'A' || buf[3] != 'K') {
        vibe_print("vpak: invalid archive magic (expected VPAK)\n");
        return 0;
    }
    vu_u32 version = get_u32(buf + 4);
    if (version != VPAK_VERSION) {
        vibe_print("vpak: unsupported archive version ");
        vibe_print_uint(version);
        vibe_print("\n");
        return 0;
    }
    vu_u32 count = get_u32(buf + 8);
    unsigned long max_entries = (size - VPAK_HDR_SIZE) / VPAK_ENT_HDR_SIZE;
    if ((unsigned long)count > max_entries) {
        vibe_print("vpak: corrupt archive (entry count exceeds archive size)\n");
        return 0;
    }
    *count_out = count;
    return 1;
}

static int parse_entry(const vu_u8 *buf, unsigned long size, unsigned long *pos_io,
                       vu_u32 index, struct VpakEntry *ent) {
    unsigned long pos = *pos_io;
    if (size - pos < VPAK_ENT_HDR_SIZE) {
        vibe_print("vpak: corrupt archive (truncated entry #");
        vibe_print_uint(index);
        vibe_print(" header)\n");
        return 0;
    }
    vu_u16 name_len = get_u16(buf + pos);
    vu_u32 data_len = get_u32(buf + pos + 2);
    vu_u32 crc32 = get_u32(buf + pos + 6);
    pos += VPAK_ENT_HDR_SIZE;

    if (name_len == 0 || (unsigned long)name_len > size - pos) {
        vibe_print("vpak: corrupt archive (invalid entry #");
        vibe_print_uint(index);
        vibe_print(" name length)\n");
        return 0;
    }
    const char *name = (const char *)(buf + pos);
    for (vu_u16 i = 0; i < name_len; ++i) {
        if (name[i] == '\0') {
            vibe_print("vpak: corrupt archive (NUL byte in entry #");
            vibe_print_uint(index);
            vibe_print(" name)\n");
            return 0;
        }
    }
    pos += name_len;

    if ((unsigned long)data_len > size - pos) {
        vibe_print("vpak: corrupt archive (truncated entry #");
        vibe_print_uint(index);
        vibe_print(" data)\n");
        return 0;
    }
    const vu_u8 *data = buf + pos;
    pos += data_len;

    ent->name = name;
    ent->name_len = name_len;
    ent->data = data;
    ent->data_len = data_len;
    ent->crc32 = crc32;
    *pos_io = pos;
    return 1;
}

static int cmd_create(int argc, char **argv) {
    if (argc < 4) {
        print_usage();
        return 2;
    }
    const char *out_path = argv[2];
    vu_u32 count = (vu_u32)(argc - 3);

    /* Reject duplicate basenames upfront so extraction never collides. */
    for (int i = 3; i < argc; ++i) {
        unsigned long len_i = 0;
        const char *base_i = basename_n(argv[i], vu_strlen(argv[i]), &len_i);
        if (!valid_basename(base_i, len_i)) {
            vibe_print("vpak: invalid input filename: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            return 1;
        }
        for (int j = i + 1; j < argc; ++j) {
            unsigned long len_j = 0;
            const char *base_j = basename_n(argv[j], vu_strlen(argv[j]), &len_j);
            if (len_i == len_j && vu_memcmp(base_i, base_j, len_i) == 0) {
                vibe_print("vpak: duplicate entry name: ");
                vu_print_n(base_i, len_i);
                vibe_print("\n");
                return 1;
            }
        }
    }

    pack_buf[0] = 'V';
    pack_buf[1] = 'P';
    pack_buf[2] = 'A';
    pack_buf[3] = 'K';
    put_u32(pack_buf + 4, VPAK_VERSION);
    put_u32(pack_buf + 8, count);
    unsigned long pos = VPAK_HDR_SIZE;

    for (int i = 3; i < argc; ++i) {
        const char *path = argv[i];
        unsigned long name_len = 0;
        const char *base = basename_n(path, vu_strlen(path), &name_len);

        long sz = vibe_file_size(path);
        if (sz < 0) {
            vibe_print("vpak: cannot read ");
            vibe_print(path);
            vibe_print(": ");
            vibe_print(err_str(sz));
            vibe_print("\n");
            return 1;
        }
        unsigned long u_sz = (unsigned long)sz;
        unsigned long overhead = VPAK_ENT_HDR_SIZE + name_len;
        if (u_sz > VIBE_IO_MAX || overhead > VIBE_IO_MAX - pos || u_sz > VIBE_IO_MAX - pos - overhead) {
            vibe_print("vpak: archive exceeds 65536-byte limit at ");
            vibe_print(path);
            vibe_print("\n");
            return 1;
        }

        unsigned long hdr_off = pos;
        unsigned long name_off = hdr_off + VPAK_ENT_HDR_SIZE;
        unsigned long data_off = name_off + name_len;

        vu_memcpy(pack_buf + name_off, base, name_len);

        unsigned long read_done = 0;
        while (read_done < u_sz) {
            unsigned want = (unsigned)(u_sz - read_done);
            long got = vibe_pread_file(path, pack_buf + data_off + read_done, want, (unsigned)read_done);
            if (got <= 0) {
                vibe_print("vpak: read failed on ");
                vibe_print(path);
                if (got < 0) {
                    vibe_print(": ");
                    vibe_print(err_str(got));
                }
                vibe_print("\n");
                return 1;
            }
            read_done += (unsigned long)got;
        }

        vu_u32 crc = vu_crc32_update(0u, pack_buf + data_off, u_sz);
        put_u16(pack_buf + hdr_off, (vu_u16)name_len);
        put_u32(pack_buf + hdr_off + 2, (vu_u32)u_sz);
        put_u32(pack_buf + hdr_off + 6, crc);

        pos = data_off + u_sz;
    }

    long saved = vibe_save_file(out_path, pack_buf, (unsigned)pos);
    if (saved < 0 || (unsigned long)saved != pos) {
        vibe_print("vpak: cannot save ");
        vibe_print(out_path);
        vibe_print(": ");
        vibe_print(saved < 0 ? err_str(saved) : "short write");
        vibe_print("\n");
        return 1;
    }

    vibe_print("vpak: packed ");
    vibe_print_uint(count);
    vibe_print(count == 1u ? " file (" : " files (");
    vibe_print_uint(pos);
    vibe_print(" bytes) -> ");
    vibe_print(out_path);
    vibe_print("\n");
    return 0;
}

static const vu_u8 *load_archive(const char *path, unsigned long *size_out) {
    long sz = vibe_file_size(path);
    if (sz < 0) {
        vibe_print("vpak: cannot open ");
        vibe_print(path);
        vibe_print(": ");
        vibe_print(err_str(sz));
        vibe_print("\n");
        return (const vu_u8 *)0;
    }
    char *raw = vu_read_all(path, size_out);
    if (!raw) {
        vibe_print("vpak: failed to read ");
        vibe_print(path);
        vibe_print("\n");
        return (const vu_u8 *)0;
    }
    return (const vu_u8 *)raw;
}

static int cmd_list(int argc, char **argv) {
    if (argc != 3) {
        print_usage();
        return 2;
    }
    unsigned long arch_size = 0;
    const vu_u8 *buf = load_archive(argv[2], &arch_size);
    if (!buf) return 1;

    vu_u32 count = 0;
    if (!parse_header(buf, arch_size, &count)) return 1;

    vibe_print("    SIZE  CRC32       NAME\n");
    unsigned long pos = VPAK_HDR_SIZE;
    unsigned long total_data = 0;
    for (vu_u32 i = 0; i < count; ++i) {
        struct VpakEntry ent;
        if (!parse_entry(buf, arch_size, &pos, i, &ent)) return 1;
        print_u32_padded(ent.data_len, 8);
        vibe_print("  0x");
        vu_print_hex(ent.crc32, 8);
        vibe_print("  ");
        vu_print_n(ent.name, ent.name_len);
        vu_putc('\n');
        total_data += ent.data_len;
    }

    if (pos != arch_size) {
        vibe_print("vpak: warning: ");
        vibe_print_uint(arch_size - pos);
        vibe_print(" trailing byte(s) after archive entries\n");
        return 1;
    }

    vibe_print_uint(count);
    vibe_print(count == 1u ? " file, " : " files, ");
    vibe_print_uint(total_data);
    vibe_print(" bytes payload (");
    vibe_print_uint(arch_size);
    vibe_print(" bytes archive)\n");
    return 0;
}

static int verify_archive(const vu_u8 *buf, unsigned long arch_size, int verbose, vu_u32 *count_out) {
    vu_u32 count = 0;
    if (!parse_header(buf, arch_size, &count)) return 0;

    unsigned long pos = VPAK_HDR_SIZE;
    int ok = 1;
    for (vu_u32 i = 0; i < count; ++i) {
        struct VpakEntry ent;
        if (!parse_entry(buf, arch_size, &pos, i, &ent)) return 0;
        vu_u32 actual = vu_crc32_update(0u, ent.data, ent.data_len);
        if (actual != ent.crc32) {
            vibe_print("FAIL ");
            vu_print_n(ent.name, ent.name_len);
            vibe_print(": crc mismatch (stored 0x");
            vu_print_hex(ent.crc32, 8);
            vibe_print(", computed 0x");
            vu_print_hex(actual, 8);
            vibe_print(")\n");
            ok = 0;
        } else if (verbose) {
            vibe_print("OK   0x");
            vu_print_hex(actual, 8);
            vibe_print("  ");
            print_u32_padded(ent.data_len, 8);
            vibe_print("  ");
            vu_print_n(ent.name, ent.name_len);
            vu_putc('\n');
        }
    }

    if (pos != arch_size) {
        vibe_print("vpak: corrupt archive (");
        vibe_print_uint(arch_size - pos);
        vibe_print(" unexpected trailing byte(s))\n");
        return 0;
    }

    if (count_out) *count_out = count;
    return ok;
}

static int cmd_verify(int argc, char **argv) {
    if (argc != 3) {
        print_usage();
        return 2;
    }
    unsigned long arch_size = 0;
    const vu_u8 *buf = load_archive(argv[2], &arch_size);
    if (!buf) return 1;

    vu_u32 count = 0;
    if (!verify_archive(buf, arch_size, 1, &count)) {
        vibe_print("vpak: verification failed\n");
        return 1;
    }

    vibe_print("vpak: verified ");
    vibe_print_uint(count);
    vibe_print(count == 1u ? " file, OK\n" : " files, OK\n");
    return 0;
}

static int cmd_extract(int argc, char **argv) {
    if (argc != 4) {
        print_usage();
        return 2;
    }
    const char *arch_path = argv[2];
    const char *prefix = argv[3];
    unsigned long prefix_len = vu_strlen(prefix);
    if (prefix_len == 0 || prefix_len >= VIBE_PATH_MAX) {
        vibe_print("vpak: invalid extraction prefix\n");
        return 1;
    }

    unsigned long arch_size = 0;
    const vu_u8 *buf = load_archive(arch_path, &arch_size);
    if (!buf) return 1;

    /* Verify archive integrity and every entry CRC-32 before creating files. */
    vu_u32 count = 0;
    if (!verify_archive(buf, arch_size, 0, &count)) {
        vibe_print("vpak: aborting extraction due to corrupt archive\n");
        return 1;
    }

    char out_path[VIBE_PATH_MAX];
    unsigned long pos = VPAK_HDR_SIZE;
    vu_u32 extracted = 0;
    int errors = 0;

    for (vu_u32 i = 0; i < count; ++i) {
        struct VpakEntry ent;
        if (!parse_entry(buf, arch_size, &pos, i, &ent)) return 1;

        unsigned long base_len = 0;
        const char *base = basename_n(ent.name, ent.name_len, &base_len);
        if (!valid_basename(base, base_len)) {
            vibe_print("vpak: unsafe entry name skipped: ");
            vu_print_n(ent.name, ent.name_len);
            vu_putc('\n');
            ++errors;
            continue;
        }
        if (prefix_len + base_len >= VIBE_PATH_MAX) {
            vibe_print("vpak: output path too long for ");
            vu_print_n(base, base_len);
            vu_putc('\n');
            ++errors;
            continue;
        }
        if (ent.data_len > VIBE_IO_MAX) {
            vibe_print("vpak: entry exceeds 65536-byte VibeFS limit: ");
            vu_print_n(base, base_len);
            vu_putc('\n');
            ++errors;
            continue;
        }

        vu_memcpy(out_path, prefix, prefix_len);
        vu_memcpy(out_path + prefix_len, base, base_len);
        out_path[prefix_len + base_len] = '\0';

        long saved = vibe_save_file(out_path, ent.data, ent.data_len);
        if (saved < 0 || (vu_u32)saved != ent.data_len) {
            vibe_print("vpak: cannot extract ");
            vibe_print(out_path);
            vibe_print(": ");
            vibe_print(saved < 0 ? err_str(saved) : "short write");
            vibe_print("\n");
            ++errors;
            continue;
        }

        vibe_print("extracted ");
        vibe_print(out_path);
        vibe_print(" (");
        vibe_print_uint(ent.data_len);
        vibe_print(" bytes, crc 0x");
        vu_print_hex(ent.crc32, 8);
        vibe_print(")\n");
        ++extracted;
    }

    vibe_print("vpak: extracted ");
    vibe_print_uint(extracted);
    vibe_print("/");
    vibe_print_uint(count);
    vibe_print(count == 1u ? " file\n" : " files\n");
    return errors != 0 ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }
    if (vu_strcmp(argv[1], "-h") == 0 || vu_strcmp(argv[1], "--help") == 0) {
        print_usage();
        return 0;
    }
    if (vu_strcmp(argv[1], "-c") == 0) return cmd_create(argc, argv);
    if (vu_strcmp(argv[1], "-l") == 0) return cmd_list(argc, argv);
    if (vu_strcmp(argv[1], "-v") == 0) return cmd_verify(argc, argv);
    if (vu_strcmp(argv[1], "-x") == 0) return cmd_extract(argc, argv);

    vibe_print("vpak: unknown option: ");
    vibe_print(argv[1]);
    vibe_print("\n");
    print_usage();
    return 2;
}
