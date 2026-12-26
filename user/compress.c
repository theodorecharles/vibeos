/* VibeOS LZ77+RLE file compressor/decompressor (/bin/compress).
 *
 * File format (.vlz):
 *   Header (16 bytes, little-endian):
 *     [0..3]   Magic "VBLZ"
 *     [4..7]   Version (u32 = 1)
 *     [8..11]  Original uncompressed size in bytes (u32)
 *     [12..15] Original IEEE 802.3 CRC-32 checksum (u32)
 *
 *   Payload (flag-grouped LZ77 + extended RLE stream):
 *     Each group begins with 1 flag byte covering up to 8 items (LSB first):
 *       bit == 0: 1 literal byte
 *       bit == 1: 2-byte little-endian match token:
 *                   bits 0..11  = dist - 1  (sliding window distance 1..4096)
 *                   bits 12..15 = len  - 3  (match length 3..18)
 *                 When dist == 1 and len == 18 (RLE run of previous byte),
 *                 1 additional byte extra_len (0..255) immediately follows,
 *                 extending the run length to 18 + extra_len (up to 273).
 */
#include "vibe_util.h"

#define VBLZ_HEADER_SIZE   16u
#define VBLZ_VERSION       1u
#define VBLZ_WINDOW_SIZE   4096u
#define VBLZ_WINDOW_MASK   (VBLZ_WINDOW_SIZE - 1u)
#define VBLZ_MIN_MATCH     3u
#define VBLZ_MAX_MATCH     18u
#define VBLZ_MAX_RLE       (VBLZ_MAX_MATCH + 255u)
#define VBLZ_HASH_BITS     12u
#define VBLZ_HASH_SIZE     (1u << VBLZ_HASH_BITS)
#define VBLZ_MAX_CHAIN     64u
#define VBLZ_MAX_ORIG_SIZE (16u * 1024u * 1024u)

static int lz_head[VBLZ_HASH_SIZE];
static int lz_prev[VBLZ_WINDOW_SIZE];

static vu_u32 read_le32(const vu_u8 *p) {
    return (vu_u32)p[0] |
           ((vu_u32)p[1] << 8) |
           ((vu_u32)p[2] << 16) |
           ((vu_u32)p[3] << 24);
}

static void write_le32(vu_u8 *p, vu_u32 v) {
    p[0] = (vu_u8)(v & 0xFFu);
    p[1] = (vu_u8)((v >> 8) & 0xFFu);
    p[2] = (vu_u8)((v >> 16) & 0xFFu);
    p[3] = (vu_u8)((v >> 24) & 0xFFu);
}

static unsigned lz_hash3(vu_u8 b0, vu_u8 b1, vu_u8 b2) {
    vu_u32 v = ((vu_u32)b0 << 16) | ((vu_u32)b1 << 8) | (vu_u32)b2;
    return (unsigned)((v * 2654435761u) >> (32u - VBLZ_HASH_BITS));
}

static void lz_insert(const vu_u8 *in, unsigned in_len, unsigned pos) {
    if (pos + 2u >= in_len) return;
    unsigned h = lz_hash3(in[pos], in[pos + 1u], in[pos + 2u]);
    lz_prev[pos & VBLZ_WINDOW_MASK] = lz_head[h];
    lz_head[h] = (int)pos;
}

static const char *save_err_str(long rc) {
    switch (-rc) {
    case VIBE_EEXIST:       return "file already exists";
    case VIBE_EACCES:       return "output path must be under /home/user";
    case VIBE_ENOSPC:       return "no space left on device";
    case VIBE_EINVAL:       return "invalid path or size exceeds 64 KiB limit";
    case VIBE_ENAMETOOLONG: return "path too long";
    case VIBE_EIO:          return "disk write error";
    default:                return "save failed";
    }
}

static void print_usage(void) {
    vibe_print("usage: run compress -c INFILE /home/user/OUT.vlz\n");
    vibe_print("       run compress -d INFILE.vlz /home/user/OUT\n");
    vibe_print("       run compress -t INFILE.vlz\n");
}

static vu_u8 *read_input_file(const char *path, unsigned long *size_out) {
    long sz = vibe_file_size(path);
    if (sz < 0) {
        vibe_print("compress: cannot read ");
        vibe_print(path);
        if (sz == -VIBE_ENOENT) vibe_print(" (file not found)\n");
        else if (sz == -VIBE_EISDIR) vibe_print(" (is a directory)\n");
        else vibe_print("\n");
        return (vu_u8 *)0;
    }
    if ((unsigned long)sz > VBLZ_MAX_ORIG_SIZE) {
        vibe_print("compress: file exceeds 16 MiB limit: ");
        vibe_print(path);
        vibe_print("\n");
        return (vu_u8 *)0;
    }
    char *buf = vu_read_all(path, size_out);
    if (!buf) {
        vibe_print("compress: failed to load ");
        vibe_print(path);
        vibe_print("\n");
        return (vu_u8 *)0;
    }
    return (vu_u8 *)buf;
}

/* Compress in[0..in_len) into out[0..out_cap) with 16-byte VBLZ header.
 * Returns total output bytes on success, or 0 on buffer overflow. */
static unsigned long vblz_compress(const vu_u8 *in, unsigned in_len,
                                   vu_u8 *out, unsigned long out_cap,
                                   vu_u32 crc32) {
    if (out_cap < VBLZ_HEADER_SIZE) return 0;

    out[0] = 'V';
    out[1] = 'B';
    out[2] = 'L';
    out[3] = 'Z';
    write_le32(out + 4, VBLZ_VERSION);
    write_le32(out + 8, (vu_u32)in_len);
    write_le32(out + 12, crc32);

    unsigned long out_pos = VBLZ_HEADER_SIZE;
    if (in_len == 0u) return out_pos;

    for (unsigned i = 0; i < VBLZ_HASH_SIZE; ++i) lz_head[i] = -1;
    for (unsigned i = 0; i < VBLZ_WINDOW_SIZE; ++i) lz_prev[i] = -1;

    vu_u8 group_buf[24];
    unsigned group_len = 0;
    unsigned group_bits = 0;
    vu_u8 group_flags = 0;

    unsigned pos = 0;
    while (pos < in_len) {
        unsigned best_len = 0;
        unsigned best_dist = 0;

        /* Check RLE run repeating the immediately preceding byte (dist == 1). */
        unsigned rle_len = 0;
        if (pos > 0u && in[pos] == in[pos - 1u]) {
            vu_u8 b = in[pos - 1u];
            unsigned max_r = in_len - pos;
            if (max_r > VBLZ_MAX_RLE) max_r = VBLZ_MAX_RLE;
            while (rle_len < max_r && in[pos + rle_len] == b) ++rle_len;
        }

        if (rle_len > VBLZ_MAX_MATCH) {
            best_len = rle_len;
            best_dist = 1u;
        } else {
            if (rle_len >= VBLZ_MIN_MATCH) {
                best_len = rle_len;
                best_dist = 1u;
            }
            if (pos + VBLZ_MIN_MATCH <= in_len) {
                unsigned max_len = in_len - pos;
                if (max_len > VBLZ_MAX_MATCH) max_len = VBLZ_MAX_MATCH;
                unsigned h = lz_hash3(in[pos], in[pos + 1u], in[pos + 2u]);
                int cand = lz_head[h];
                unsigned steps = 0;
                while (cand >= 0 && steps < VBLZ_MAX_CHAIN) {
                    unsigned ucand = (unsigned)cand;
                    unsigned dist = pos - ucand;
                    if (dist == 0u || dist > VBLZ_WINDOW_SIZE) break;

                    if (in[ucand] == in[pos] &&
                        in[ucand + 1u] == in[pos + 1u] &&
                        in[ucand + 2u] == in[pos + 2u]) {
                        int skip = 0;
                        if (best_len >= VBLZ_MIN_MATCH && best_len < max_len &&
                            in[ucand + best_len] != in[pos + best_len]) {
                            skip = 1;
                        }
                        if (!skip) {
                            unsigned mlen = VBLZ_MIN_MATCH;
                            while (mlen < max_len && in[ucand + mlen] == in[pos + mlen]) {
                                ++mlen;
                            }
                            if (mlen > best_len ||
                                (mlen == VBLZ_MAX_MATCH && best_len == VBLZ_MAX_MATCH &&
                                 best_dist == 1u && dist > 1u)) {
                                best_len = mlen;
                                best_dist = dist;
                                if (best_len == max_len &&
                                    !(best_len == VBLZ_MAX_MATCH && best_dist == 1u)) {
                                    break;
                                }
                            }
                        }
                    }

                    int next = lz_prev[ucand & VBLZ_WINDOW_MASK];
                    if (next >= cand) break;
                    cand = next;
                    ++steps;
                }
            }
        }

        if (best_len >= VBLZ_MIN_MATCH) {
            group_flags = (vu_u8)(group_flags | (1u << group_bits));
            unsigned enc_len = (best_len > VBLZ_MAX_MATCH) ? VBLZ_MAX_MATCH : best_len;
            unsigned pair = ((best_dist - 1u) & 0x0FFFu) |
                            (((enc_len - VBLZ_MIN_MATCH) & 0x0Fu) << 12);
            group_buf[group_len++] = (vu_u8)(pair & 0xFFu);
            group_buf[group_len++] = (vu_u8)((pair >> 8) & 0xFFu);
            if (best_dist == 1u && enc_len == VBLZ_MAX_MATCH) {
                group_buf[group_len++] = (vu_u8)(best_len - VBLZ_MAX_MATCH);
            }

            if (best_dist == 1u && best_len > VBLZ_MAX_MATCH) {
                /* Avoid flooding one hash bucket on long runs while keeping boundary trigrams. */
                lz_insert(in, in_len, pos);
                if (best_len >= 4u) lz_insert(in, in_len, pos + best_len - 3u);
                if (best_len >= 3u) lz_insert(in, in_len, pos + best_len - 2u);
                lz_insert(in, in_len, pos + best_len - 1u);
            } else {
                for (unsigned k = 0; k < best_len; ++k) {
                    lz_insert(in, in_len, pos + k);
                }
            }
            pos += best_len;
        } else {
            group_buf[group_len++] = in[pos];
            lz_insert(in, in_len, pos);
            ++pos;
        }

        ++group_bits;
        if (group_bits == 8u) {
            if (out_pos + 1ul + group_len > out_cap) return 0;
            out[out_pos++] = group_flags;
            for (unsigned k = 0; k < group_len; ++k) out[out_pos++] = group_buf[k];
            group_len = 0;
            group_bits = 0;
            group_flags = 0;
        }
    }

    if (group_bits > 0u) {
        if (out_pos + 1ul + group_len > out_cap) return 0;
        out[out_pos++] = group_flags;
        for (unsigned k = 0; k < group_len; ++k) out[out_pos++] = group_buf[k];
    }

    return out_pos;
}

struct VblzInfo {
    vu_u32 orig_size;
    vu_u32 orig_crc;
    vu_u32 actual_crc;
};

/* Validate header, allocate output buffer, decompress, and verify CRC-32.
 * Returns pointer to decompressed data (valid even when orig_size == 0),
 * or NULL on any error (with *err_out populated). */
static vu_u8 *vblz_decompress(const vu_u8 *in, unsigned long in_len,
                              struct VblzInfo *info, const char **err_out) {
    if (in_len < VBLZ_HEADER_SIZE) {
        *err_out = "file too short for VBLZ header";
        return (vu_u8 *)0;
    }
    if (in[0] != 'V' || in[1] != 'B' || in[2] != 'L' || in[3] != 'Z') {
        *err_out = "invalid magic (expected VBLZ)";
        return (vu_u8 *)0;
    }
    vu_u32 version = read_le32(in + 4);
    if (version != VBLZ_VERSION) {
        *err_out = "unsupported VBLZ version";
        return (vu_u8 *)0;
    }
    vu_u32 orig_size = read_le32(in + 8);
    vu_u32 orig_crc = read_le32(in + 12);
    if (orig_size > VBLZ_MAX_ORIG_SIZE) {
        *err_out = "header original size exceeds 16 MiB limit";
        return (vu_u8 *)0;
    }

    info->orig_size = orig_size;
    info->orig_crc = orig_crc;
    info->actual_crc = 0;

    vu_u8 *out = (vu_u8 *)vibe_alloc(orig_size > 0u ? orig_size : 1u);
    if (!out) {
        *err_out = "out of memory";
        return (vu_u8 *)0;
    }

    unsigned long in_pos = VBLZ_HEADER_SIZE;
    vu_u32 out_pos = 0;

    while (out_pos < orig_size) {
        if (in_pos >= in_len) {
            *err_out = "truncated compressed stream (missing flags)";
            return (vu_u8 *)0;
        }
        vu_u8 flags = in[in_pos++];
        unsigned bit = 0;
        for (; bit < 8u && out_pos < orig_size; ++bit) {
            if ((flags & (1u << bit)) == 0u) {
                if (in_pos >= in_len) {
                    *err_out = "truncated compressed stream (missing literal)";
                    return (vu_u8 *)0;
                }
                out[out_pos++] = in[in_pos++];
            } else {
                if (in_pos + 2ul > in_len) {
                    *err_out = "truncated compressed stream (missing match token)";
                    return (vu_u8 *)0;
                }
                unsigned pair = (unsigned)in[in_pos] | ((unsigned)in[in_pos + 1ul] << 8);
                in_pos += 2ul;
                unsigned dist = (pair & 0x0FFFu) + 1u;
                unsigned len = ((pair >> 12) & 0x0Fu) + VBLZ_MIN_MATCH;
                if (dist == 1u && len == VBLZ_MAX_MATCH) {
                    if (in_pos >= in_len) {
                        *err_out = "truncated compressed stream (missing RLE length)";
                        return (vu_u8 *)0;
                    }
                    len += (unsigned)in[in_pos++];
                }
                if (dist > out_pos) {
                    *err_out = "corrupt backreference distance";
                    return (vu_u8 *)0;
                }
                if (len > orig_size - out_pos) {
                    *err_out = "corrupt match exceeds original size";
                    return (vu_u8 *)0;
                }
                for (unsigned k = 0; k < len; ++k) {
                    out[out_pos] = out[out_pos - dist];
                    ++out_pos;
                }
            }
        }
        if (out_pos == orig_size && bit < 8u && (flags >> bit) != 0u) {
            *err_out = "corrupt trailing flag bits";
            return (vu_u8 *)0;
        }
    }

    if (in_pos != in_len) {
        *err_out = "unexpected trailing data after compressed stream";
        return (vu_u8 *)0;
    }

    vu_u32 actual_crc = vu_crc32_update(0u, out, orig_size);
    info->actual_crc = actual_crc;
    if (actual_crc != orig_crc) {
        *err_out = "CRC-32 mismatch";
        return (vu_u8 *)0;
    }

    return out;
}

static int cmd_compress(const char *in_path, const char *out_path) {
    unsigned long in_len = 0;
    vu_u8 *in_buf = read_input_file(in_path, &in_len);
    if (!in_buf) return 1;

    vu_u32 orig_crc = vu_crc32_update(0u, in_buf, in_len);
    unsigned long out_cap = VBLZ_HEADER_SIZE + in_len + (in_len + 7ul) / 8ul + 32ul;
    vu_u8 *out_buf = (vu_u8 *)vibe_alloc((unsigned)out_cap);
    if (!out_buf) {
        vibe_print("compress: out of memory\n");
        return 1;
    }

    unsigned long comp_len = vblz_compress(in_buf, (unsigned)in_len, out_buf, out_cap, orig_crc);
    if (comp_len == 0ul) {
        vibe_print("compress: internal compression buffer overflow\n");
        return 1;
    }

    if (comp_len > VIBE_IO_MAX) {
        vibe_print("compress: compressed output (");
        vibe_print_uint(comp_len);
        vibe_print(" bytes) exceeds 64 KiB VibeFS save limit\n");
        return 1;
    }

    long rc = vibe_save_file(out_path, out_buf, (unsigned)comp_len);
    if (rc < 0) {
        vibe_print("compress: cannot save ");
        vibe_print(out_path);
        vibe_print(": ");
        vibe_print(save_err_str(rc));
        vibe_print("\n");
        return 1;
    }

    vibe_print("compress: ");
    vibe_print_uint(in_len);
    vibe_print(" -> ");
    vibe_print_uint(comp_len);
    vibe_print(" bytes (ratio ");
    if (in_len > 0ul) {
        vu_u64 pct10 = ((vu_u64)comp_len * 1000u + (vu_u64)(in_len / 2ul)) / (vu_u64)in_len;
        vibe_print_uint((unsigned long)(pct10 / 10u));
        vibe_print(".");
        vibe_print_uint((unsigned long)(pct10 % 10u));
        vibe_print("%");
    } else {
        vibe_print("n/a");
    }
    vibe_print(", crc32=0x");
    vu_print_hex(orig_crc, 8);
    vibe_print(") -> ");
    vibe_print(out_path);
    vibe_print("\n");
    return 0;
}

static int cmd_decompress(const char *in_path, const char *out_path, int test_only) {
    unsigned long in_len = 0;
    vu_u8 *in_buf = read_input_file(in_path, &in_len);
    if (!in_buf) return 1;

    struct VblzInfo info;
    info.orig_size = 0;
    info.orig_crc = 0;
    info.actual_crc = 0;
    const char *err = "corrupt archive";
    vu_u8 *out_buf = vblz_decompress(in_buf, in_len, &info, &err);
    if (!out_buf) {
        vibe_print("compress: ");
        vibe_print(err);
        if (vu_strcmp(err, "CRC-32 mismatch") == 0) {
            vibe_print(" (expected 0x");
            vu_print_hex(info.orig_crc, 8);
            vibe_print(", got 0x");
            vu_print_hex(info.actual_crc, 8);
            vibe_print(")");
        }
        vibe_print("\n");
        return 1;
    }

    if (test_only) {
        vibe_print("TEST OK: ");
        vibe_print_uint(in_len);
        vibe_print(" -> ");
        vibe_print_uint((unsigned long)info.orig_size);
        vibe_print(" bytes (crc32=0x");
        vu_print_hex(info.actual_crc, 8);
        vibe_print(")\n");
        return 0;
    }

    if (info.orig_size > VIBE_IO_MAX) {
        vibe_print("compress: decompressed output (");
        vibe_print_uint((unsigned long)info.orig_size);
        vibe_print(" bytes) exceeds 64 KiB VibeFS save limit\n");
        return 1;
    }

    long rc = vibe_save_file(out_path, out_buf, info.orig_size);
    if (rc < 0) {
        vibe_print("compress: cannot save ");
        vibe_print(out_path);
        vibe_print(": ");
        vibe_print(save_err_str(rc));
        vibe_print("\n");
        return 1;
    }

    vibe_print("DECOMPRESSED OK (");
    vibe_print_uint(in_len);
    vibe_print(" -> ");
    vibe_print_uint((unsigned long)info.orig_size);
    vibe_print(" bytes, crc32=0x");
    vu_print_hex(info.actual_crc, 8);
    vibe_print(") -> ");
    vibe_print(out_path);
    vibe_print("\n");
    return 0;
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

    if (vu_strcmp(argv[1], "-c") == 0) {
        if (argc != 4) {
            print_usage();
            return 2;
        }
        return cmd_compress(argv[2], argv[3]);
    }

    if (vu_strcmp(argv[1], "-d") == 0) {
        if (argc != 4) {
            print_usage();
            return 2;
        }
        return cmd_decompress(argv[2], argv[3], 0);
    }

    if (vu_strcmp(argv[1], "-t") == 0) {
        if (argc != 3) {
            print_usage();
            return 2;
        }
        return cmd_decompress(argv[2], (const char *)0, 1);
    }

    vibe_print("compress: unknown option ");
    vibe_print(argv[1]);
    vibe_print("\n");
    print_usage();
    return 2;
}
