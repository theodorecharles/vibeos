/* VibeOS Base64 utility (/bin/base64).
 * Standard RFC 4648 Base64 encoding (with 76-character line wrap on file
 * output) and strict decoding (ignores ASCII whitespace, validates alphabet,
 * quantum length, padding syntax, and canonical zero padding bits). */
#include "vibe_util.h"

static const char b64_alphabet[] =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

static int b64_is_space(vu_u8 c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\v' || c == '\f';
}

static int b64_val(vu_u8 c) {
    if (c >= 'A' && c <= 'Z') return (int)(c - 'A');
    if (c >= 'a' && c <= 'z') return (int)(c - 'a') + 26;
    if (c >= '0' && c <= '9') return (int)(c - '0') + 52;
    if (c == '+') return 62;
    if (c == '/') return 63;
    return -1;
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
    vibe_print("usage: run base64 -e FILE [-o /home/user/OUT]\n");
    vibe_print("       run base64 -d FILE [-o /home/user/OUT]\n");
    vibe_print("       run base64 -e -s TEXT [-o /home/user/OUT]\n");
    vibe_print("       run base64 -d -s B64TEXT [-o /home/user/OUT]\n");
}

static void emit_b64_char(vu_u8 *out, unsigned long *out_pos,
                          unsigned *col, int wrap, char ch) {
    out[(*out_pos)++] = (vu_u8)ch;
    if (wrap) {
        ++(*col);
        if (*col == 76u) {
            out[(*out_pos)++] = '\n';
            *col = 0;
        }
    }
}

static unsigned long b64_encode(const vu_u8 *in, unsigned long in_len,
                                vu_u8 *out, int wrap) {
    unsigned long out_pos = 0;
    unsigned col = 0;
    unsigned long i = 0;

    if (in_len == 0) return 0;

    while (i + 3ul <= in_len) {
        vu_u32 v = ((vu_u32)in[i] << 16) | ((vu_u32)in[i + 1ul] << 8) | (vu_u32)in[i + 2ul];
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[(v >> 18) & 63u]);
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[(v >> 12) & 63u]);
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[(v >> 6) & 63u]);
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[v & 63u]);
        i += 3ul;
    }

    unsigned long rem = in_len - i;
    if (rem == 1ul) {
        vu_u32 v = (vu_u32)in[i] << 16;
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[(v >> 18) & 63u]);
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[(v >> 12) & 63u]);
        emit_b64_char(out, &out_pos, &col, wrap, '=');
        emit_b64_char(out, &out_pos, &col, wrap, '=');
    } else if (rem == 2ul) {
        vu_u32 v = ((vu_u32)in[i] << 16) | ((vu_u32)in[i + 1ul] << 8);
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[(v >> 18) & 63u]);
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[(v >> 12) & 63u]);
        emit_b64_char(out, &out_pos, &col, wrap, b64_alphabet[(v >> 6) & 63u]);
        emit_b64_char(out, &out_pos, &col, wrap, '=');
    }

    if (!wrap || col > 0u) {
        out[out_pos++] = '\n';
    }
    return out_pos;
}

/* Returns 0 on success, -1 on corrupt RFC 4648 input. */
static int b64_decode(const vu_u8 *in, unsigned long in_len,
                      vu_u8 *out, unsigned long *out_len_out,
                      const char **err_out) {
    vu_u8 q[4];
    unsigned qn = 0;
    unsigned long out_pos = 0;
    int seen_pad = 0;

    for (unsigned long i = 0; i < in_len; ++i) {
        vu_u8 c = in[i];
        if (b64_is_space(c)) continue;

        if (seen_pad) {
            *err_out = "unexpected data after padding";
            return -1;
        }
        if (c != '=' && b64_val(c) < 0) {
            *err_out = "invalid base64 character";
            return -1;
        }

        q[qn++] = c;
        if (qn == 4u) {
            qn = 0;
            if (q[0] == '=' || q[1] == '=') {
                *err_out = "invalid padding position";
                return -1;
            }
            int v0 = b64_val(q[0]);
            int v1 = b64_val(q[1]);
            if (q[2] == '=') {
                if (q[3] != '=') {
                    *err_out = "invalid padding sequence";
                    return -1;
                }
                if ((v1 & 0x0F) != 0) {
                    *err_out = "non-zero canonical padding bits";
                    return -1;
                }
                out[out_pos++] = (vu_u8)((v0 << 2) | (v1 >> 4));
                seen_pad = 1;
            } else if (q[3] == '=') {
                int v2 = b64_val(q[2]);
                if ((v2 & 0x03) != 0) {
                    *err_out = "non-zero canonical padding bits";
                    return -1;
                }
                out[out_pos++] = (vu_u8)((v0 << 2) | (v1 >> 4));
                out[out_pos++] = (vu_u8)(((v1 & 0x0F) << 4) | (v2 >> 2));
                seen_pad = 1;
            } else {
                int v2 = b64_val(q[2]);
                int v3 = b64_val(q[3]);
                out[out_pos++] = (vu_u8)((v0 << 2) | (v1 >> 4));
                out[out_pos++] = (vu_u8)(((v1 & 0x0F) << 4) | (v2 >> 2));
                out[out_pos++] = (vu_u8)(((v2 & 0x03) << 6) | v3);
            }
        }
    }

    if (qn != 0u) {
        *err_out = "truncated base64 input (length not a multiple of 4)";
        return -1;
    }

    *out_len_out = out_pos;
    return 0;
}

static vu_u8 *read_input_file(const char *path, unsigned long *size_out) {
    long sz = vibe_file_size(path);
    if (sz < 0) {
        vibe_print("base64: cannot read ");
        vibe_print(path);
        if (sz == -VIBE_ENOENT) vibe_print(" (file not found)\n");
        else if (sz == -VIBE_EISDIR) vibe_print(" (is a directory)\n");
        else vibe_print("\n");
        return (vu_u8 *)0;
    }
    if (sz > 16L * 1024L * 1024L) {
        vibe_print("base64: file exceeds 16 MiB limit: ");
        vibe_print(path);
        vibe_print("\n");
        return (vu_u8 *)0;
    }
    char *buf = vu_read_all(path, size_out);
    if (!buf) {
        vibe_print("base64: failed to load ");
        vibe_print(path);
        vibe_print("\n");
        return (vu_u8 *)0;
    }
    return (vu_u8 *)buf;
}

int main(int argc, char **argv) {
    int mode = 0; /* 1 = encode, 2 = decode */
    int use_str = 0;
    const char *str_in = (const char *)0;
    const char *in_path = (const char *)0;
    const char *out_path = (const char *)0;

    if (argc < 2) {
        print_usage();
        return 2;
    }

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (vu_strcmp(arg, "-h") == 0 || vu_strcmp(arg, "--help") == 0) {
            print_usage();
            return 0;
        } else if (vu_strcmp(arg, "-e") == 0) {
            if (mode != 0) {
                vibe_print("base64: specify only one of -e or -d\n");
                return 2;
            }
            mode = 1;
        } else if (vu_strcmp(arg, "-d") == 0) {
            if (mode != 0) {
                vibe_print("base64: specify only one of -e or -d\n");
                return 2;
            }
            mode = 2;
        } else if (vu_strcmp(arg, "-s") == 0) {
            if (use_str || in_path) {
                vibe_print("base64: multiple inputs specified\n");
                return 2;
            }
            if (i + 1 >= argc) {
                vibe_print("base64: -s requires a text argument\n");
                return 2;
            }
            use_str = 1;
            str_in = argv[++i];
        } else if (vu_strcmp(arg, "-o") == 0) {
            if (out_path) {
                vibe_print("base64: multiple -o outputs specified\n");
                return 2;
            }
            if (i + 1 >= argc) {
                vibe_print("base64: -o requires an output path\n");
                return 2;
            }
            out_path = argv[++i];
        } else if (arg[0] == '-' && arg[1] != '\0') {
            vibe_print("base64: unknown option ");
            vibe_print(arg);
            vibe_print("\n");
            print_usage();
            return 2;
        } else {
            if (use_str || in_path) {
                vibe_print("base64: unexpected argument ");
                vibe_print(arg);
                vibe_print("\n");
                print_usage();
                return 2;
            }
            in_path = arg;
        }
    }

    if (mode == 0 || (!use_str && !in_path)) {
        print_usage();
        return 2;
    }

    const vu_u8 *in_buf = (const vu_u8 *)0;
    unsigned long in_len = 0;

    if (use_str) {
        in_buf = (const vu_u8 *)str_in;
        in_len = vu_strlen(str_in);
    } else {
        in_buf = read_input_file(in_path, &in_len);
        if (!in_buf) return 1;
    }

    vu_u8 *out_buf = (vu_u8 *)0;
    unsigned long out_len = 0;

    if (mode == 1) {
        int wrap = (!use_str || out_path != (const char *)0);
        unsigned long raw_chars = in_len ? (((in_len + 2ul) / 3ul) * 4ul) : 0ul;
        unsigned long nl_count = raw_chars ? (wrap ? ((raw_chars + 75ul) / 76ul) : 1ul) : 0ul;
        unsigned long alloc_len = raw_chars + nl_count + 1ul;
        if (alloc_len > 32ul * 1024ul * 1024ul) {
            vibe_print("base64: encoded output exceeds memory limit\n");
            return 1;
        }
        out_buf = (vu_u8 *)vibe_alloc((unsigned)alloc_len);
        if (!out_buf) {
            vibe_print("base64: out of memory\n");
            return 1;
        }
        out_len = b64_encode(in_buf, in_len, out_buf, wrap);
    } else {
        unsigned long alloc_len = (in_len / 4ul) * 3ul + 4ul;
        out_buf = (vu_u8 *)vibe_alloc((unsigned)alloc_len);
        if (!out_buf) {
            vibe_print("base64: out of memory\n");
            return 1;
        }
        const char *err = "corrupt input";
        if (b64_decode(in_buf, in_len, out_buf, &out_len, &err) != 0) {
            vibe_print("base64: decode error: ");
            vibe_print(err);
            vibe_print("\n");
            return 1;
        }
    }

    if (out_path) {
        if (out_len > VIBE_IO_MAX) {
            vibe_print("base64: output (");
            vibe_print_uint(out_len);
            vibe_print(" bytes) exceeds 64 KiB VibeFS save limit\n");
            return 1;
        }
        long rc = vibe_save_file(out_path, out_buf, (unsigned)out_len);
        if (rc < 0) {
            vibe_print("base64: cannot save ");
            vibe_print(out_path);
            vibe_print(": ");
            vibe_print(save_err_str(rc));
            vibe_print("\n");
            return 1;
        }
        vibe_print(mode == 1 ? "base64: encoded " : "base64: decoded ");
        vibe_print_uint(in_len);
        vibe_print(" -> ");
        vibe_print_uint(out_len);
        vibe_print(" bytes (");
        vibe_print(out_path);
        vibe_print(")\n");
    } else if (out_len > 0) {
        vu_print_n((const char *)out_buf, out_len);
    }

    return 0;
}
