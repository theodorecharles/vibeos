#include "vibe_util.h"

namespace {

struct Options {
    bool reverse = false;
    bool numeric = false;
    bool unique = false;
    bool ignore_case = false;
    const char *out_path = nullptr;
};

struct FileSpec {
    const char *path;
    unsigned long offset;
    unsigned long size;
};

struct Line {
    const char *data;
    unsigned long len;
};

struct NumView {
    bool neg;
    const char *int_ptr;
    unsigned long int_len;
    const char *frac_ptr;
    unsigned long frac_len;
};

struct TerminalWriter {
    static constexpr unsigned CAP = 16384u;
    char buf[CAP];
    unsigned used;

    bool flush() {
        if (used == 0) return true;
        long wrote = vibe_write(1, buf, used);
        used = 0;
        return wrote >= 0;
    }

    bool write_bytes(const char *data, unsigned long len) {
        while (len > 0) {
            if (used == 0 && len >= CAP) {
                unsigned chunk = (len > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned)len;
                if (vibe_write(1, data, chunk) < 0) return false;
                data += chunk;
                len -= chunk;
                continue;
            }
            unsigned avail = CAP - used;
            unsigned take = (len < avail) ? (unsigned)len : avail;
            vu_memcpy(buf + used, data, take);
            used += take;
            data += take;
            len -= take;
            if (used == CAP) {
                if (!flush()) return false;
            }
        }
        return true;
    }

    bool write_char(char c) {
        if (used == CAP && !flush()) return false;
        buf[used++] = c;
        return true;
    }
};

TerminalWriter term_writer;

void write_str(unsigned fd, const char *s) {
    unsigned long len = vu_strlen(s);
    unsigned long off = 0;
    while (off < len) {
        unsigned chunk = (len - off > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned)(len - off);
        vibe_write(fd, s + off, chunk);
        off += chunk;
    }
}

void err_print(const char *s) {
    write_str(2, s);
}

void err_print_char(char c) {
    vibe_write(2, &c, 1);
}

const char *errno_text(long err, bool for_save) {
    switch (-err) {
    case VIBE_ENOENT:       return "no such file";
    case VIBE_EIO:          return "I/O error";
    case VIBE_ENOMEM:       return "out of memory";
    case VIBE_EACCES:       return for_save ? "permission denied (must be under /home/user)"
                                            : "permission denied";
    case VIBE_EEXIST:       return "file already exists";
    case VIBE_EISDIR:       return "is a directory";
    case VIBE_EINVAL:       return "invalid argument";
    case VIBE_ENOSPC:       return "no space left";
    case VIBE_ENAMETOOLONG: return "path too long";
    default:                return "operation failed";
    }
}

void print_usage(unsigned fd, bool verbose) {
    write_str(fd, "usage: run sort [-r] [-n] [-u] [-i] [-o /home/user/OUT] FILE [FILE ...]\n");
    if (verbose) {
        write_str(fd,
                  "  -r        reverse sort order\n"
                  "  -n        numeric sort (leading optional -/+ digits)\n"
                  "  -u        output unique lines only\n"
                  "  -i        case-insensitive comparison\n"
                  "  -o OUT    save sorted output to a new file under /home/user\n");
    }
}

void *alloc_checked(vu_u64 bytes) {
    if (bytes == 0 || bytes > 0x7ffff000ULL) return nullptr;
    return vibe_alloc((unsigned)bytes);
}

NumView parse_num(const Line &line) {
    NumView v{};
    unsigned long i = 0;
    while (i < line.len && (line.data[i] == ' ' || line.data[i] == '\t')) ++i;

    bool neg = false;
    if (i < line.len && line.data[i] == '-') {
        neg = true;
        ++i;
    } else if (i < line.len && line.data[i] == '+') {
        ++i;
    }

    while (i < line.len && line.data[i] == '0') ++i;
    v.int_ptr = line.data + i;
    while (i < line.len && line.data[i] >= '0' && line.data[i] <= '9') ++i;
    v.int_len = (unsigned long)((line.data + i) - v.int_ptr);

    if (i < line.len && line.data[i] == '.') {
        ++i;
        v.frac_ptr = line.data + i;
        while (i < line.len && line.data[i] >= '0' && line.data[i] <= '9') ++i;
        v.frac_len = (unsigned long)((line.data + i) - v.frac_ptr);
        while (v.frac_len > 0 && v.frac_ptr[v.frac_len - 1] == '0') --v.frac_len;
    }

    v.neg = neg && (v.int_len > 0 || v.frac_len > 0);
    return v;
}

int compare_num(const Line &la, const Line &lb) {
    NumView a = parse_num(la);
    NumView b = parse_num(lb);

    bool a_zero = (a.int_len == 0 && a.frac_len == 0);
    bool b_zero = (b.int_len == 0 && b.frac_len == 0);
    if (a_zero && b_zero) return 0;
    if (a.neg != b.neg) return a.neg ? -1 : 1;

    int mag = 0;
    if (a.int_len != b.int_len) {
        mag = (a.int_len < b.int_len) ? -1 : 1;
    } else {
        for (unsigned long k = 0; k < a.int_len; ++k) {
            if (a.int_ptr[k] != b.int_ptr[k]) {
                mag = (a.int_ptr[k] < b.int_ptr[k]) ? -1 : 1;
                break;
            }
        }
        if (mag == 0) {
            unsigned long min_f = (a.frac_len < b.frac_len) ? a.frac_len : b.frac_len;
            for (unsigned long k = 0; k < min_f; ++k) {
                if (a.frac_ptr[k] != b.frac_ptr[k]) {
                    mag = (a.frac_ptr[k] < b.frac_ptr[k]) ? -1 : 1;
                    break;
                }
            }
            if (mag == 0 && a.frac_len != b.frac_len) {
                mag = (a.frac_len < b.frac_len) ? -1 : 1;
            }
        }
    }

    return a.neg ? -mag : mag;
}

int compare_lex(const Line &a, const Line &b, bool ignore_case) {
    unsigned long n = (a.len < b.len) ? a.len : b.len;
    if (ignore_case) {
        for (unsigned long k = 0; k < n; ++k) {
            unsigned char ca = (unsigned char)vu_tolower(a.data[k]);
            unsigned char cb = (unsigned char)vu_tolower(b.data[k]);
            if (ca != cb) return (int)ca - (int)cb;
        }
    } else {
        for (unsigned long k = 0; k < n; ++k) {
            unsigned char ca = (unsigned char)a.data[k];
            unsigned char cb = (unsigned char)b.data[k];
            if (ca != cb) return (int)ca - (int)cb;
        }
    }
    if (a.len < b.len) return -1;
    if (a.len > b.len) return 1;
    return 0;
}

int compare_lines(const Line &a, const Line &b, const Options &opts) {
    int cmp = 0;
    if (opts.numeric) {
        cmp = compare_num(a, b);
    }
    if (cmp == 0) {
        cmp = compare_lex(a, b, opts.ignore_case);
    }
    return opts.reverse ? -cmp : cmp;
}

/* Iterative bottom-up merge sort: O(N log N), stable, O(1) stack space.
 * Returns pointer to the buffer (`a` or `b`) containing the sorted lines. */
Line *merge_sort(Line *a, Line *b, unsigned long n, const Options &opts) {
    if (n <= 1) return a;

    Line *src = a;
    Line *dst = b;

    for (unsigned long width = 1; width < n; width <<= 1) {
        for (unsigned long left = 0; left < n; left += width << 1) {
            unsigned long mid = left + width;
            if (mid > n) mid = n;
            unsigned long right = mid + width;
            if (right > n) right = n;

            if (mid < right && compare_lines(src[mid - 1], src[mid], opts) <= 0) {
                for (unsigned long t = left; t < right; ++t) {
                    dst[t].data = src[t].data;
                    dst[t].len = src[t].len;
                }
                continue;
            }

            unsigned long i = left;
            unsigned long j = mid;
            unsigned long k = left;

            while (i < mid && j < right) {
                if (compare_lines(src[i], src[j], opts) <= 0) {
                    dst[k].data = src[i].data;
                    dst[k].len = src[i].len;
                    ++i;
                } else {
                    dst[k].data = src[j].data;
                    dst[k].len = src[j].len;
                    ++j;
                }
                ++k;
            }
            while (i < mid) {
                dst[k].data = src[i].data;
                dst[k].len = src[i].len;
                ++i;
                ++k;
            }
            while (j < right) {
                dst[k].data = src[j].data;
                dst[k].len = src[j].len;
                ++j;
                ++k;
            }
        }
        Line *tmp = src;
        src = dst;
        dst = tmp;
    }

    return src;
}

unsigned long count_lines_in_slice(const char *buf, unsigned long len) {
    if (len == 0) return 0;
    unsigned long count = 0;
    for (unsigned long i = 0; i < len; ++i) {
        if (buf[i] == '\n') ++count;
    }
    if (buf[len - 1] != '\n') ++count;
    return count;
}

unsigned long split_lines_in_slice(const char *buf, unsigned long len, Line *out) {
    if (len == 0) return 0;
    unsigned long count = 0;
    unsigned long start = 0;
    for (unsigned long i = 0; i < len; ++i) {
        if (buf[i] == '\n') {
            out[count].data = buf + start;
            out[count].len = i - start;
            ++count;
            start = i + 1;
        }
    }
    if (start < len) {
        out[count].data = buf + start;
        out[count].len = len - start;
        ++count;
    }
    return count;
}

int parse_args(int argc, char **argv, Options &opts, unsigned long &file_count) {
    bool stop_opts = false;
    file_count = 0;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!stop_opts && arg[0] == '-' && arg[1] != '\0') {
            if (arg[1] == '-' && arg[2] == '\0') {
                stop_opts = true;
                continue;
            }
            if (vu_strcmp(arg, "--help") == 0) {
                return 1;
            }
            if (arg[1] == '-') {
                err_print("sort: unknown option: ");
                err_print(arg);
                err_print("\n");
                return 2;
            }
            for (unsigned long j = 1; arg[j] != '\0'; ++j) {
                char ch = arg[j];
                if (ch == 'r') {
                    opts.reverse = true;
                } else if (ch == 'n') {
                    opts.numeric = true;
                } else if (ch == 'u') {
                    opts.unique = true;
                } else if (ch == 'i') {
                    opts.ignore_case = true;
                } else if (ch == 'h') {
                    return 1;
                } else if (ch == 'o') {
                    if (arg[j + 1] != '\0') {
                        opts.out_path = arg + j + 1;
                    } else if (i + 1 < argc) {
                        opts.out_path = argv[++i];
                    } else {
                        err_print("sort: option -o requires an output path\n");
                        return 2;
                    }
                    if (!opts.out_path[0]) {
                        err_print("sort: output path cannot be empty\n");
                        return 2;
                    }
                    break;
                } else {
                    err_print("sort: unknown option: -");
                    err_print_char(ch);
                    err_print("\n");
                    return 2;
                }
            }
        } else {
            ++file_count;
        }
    }
    return 0;
}

void collect_files(int argc, char **argv, FileSpec *files) {
    bool stop_opts = false;
    unsigned long idx = 0;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (!stop_opts && arg[0] == '-' && arg[1] != '\0') {
            if (arg[1] == '-' && arg[2] == '\0') {
                stop_opts = true;
                continue;
            }
            for (unsigned long j = 1; arg[j] != '\0'; ++j) {
                if (arg[j] == 'o') {
                    if (arg[j + 1] == '\0' && i + 1 < argc) ++i;
                    break;
                }
            }
        } else {
            files[idx].path = arg;
            files[idx].offset = 0;
            files[idx].size = 0;
            ++idx;
        }
    }
}

int write_to_terminal(const Line *lines, unsigned long count) {
    for (unsigned long i = 0; i < count; ++i) {
        if (!term_writer.write_bytes(lines[i].data, lines[i].len) ||
            !term_writer.write_char('\n')) {
            err_print("sort: write failed\n");
            return 1;
        }
    }
    if (!term_writer.flush()) {
        err_print("sort: write failed\n");
        return 1;
    }
    return 0;
}

int save_to_file(const char *path, const Line *lines, unsigned long count) {
    vu_u64 total_out = 0;
    for (unsigned long i = 0; i < count; ++i) {
        vu_u64 add = (vu_u64)lines[i].len + 1ULL;
        if (add > VIBE_IO_MAX - total_out) {
            err_print("sort: output exceeds 65536-byte VibeFS save limit\n");
            return 1;
        }
        total_out += add;
    }

    const char *src = "";
    if (total_out > 0) {
        char *out_buf = (char *)alloc_checked(total_out);
        if (!out_buf) {
            err_print("sort: out of memory\n");
            return 1;
        }
        unsigned long pos = 0;
        for (unsigned long i = 0; i < count; ++i) {
            if (lines[i].len > 0) {
                vu_memcpy(out_buf + pos, lines[i].data, lines[i].len);
                pos += lines[i].len;
            }
            out_buf[pos++] = '\n';
        }
        src = out_buf;
    }

    long res = vibe_save_file(path, src, (unsigned)total_out);
    if (res < 0) {
        err_print("sort: cannot save ");
        err_print(path);
        err_print(": ");
        err_print(errno_text(res, true));
        err_print("\n");
        return 1;
    }
    return 0;
}

} // namespace

int main(int argc, char **argv) {
    Options opts{};
    unsigned long file_count = 0;

    int parse_rc = parse_args(argc, argv, opts, file_count);
    if (parse_rc == 1) {
        print_usage(1, true);
        return 0;
    }
    if (parse_rc != 0) {
        print_usage(2, false);
        return 2;
    }
    if (file_count == 0) {
        print_usage(2, false);
        return 2;
    }

    FileSpec stack_files[32];
    FileSpec *files = stack_files;
    if (file_count > 32) {
        if (file_count > 0x7ffff000ULL / sizeof(FileSpec)) {
            err_print("sort: too many input files\n");
            return 1;
        }
        files = (FileSpec *)alloc_checked((vu_u64)file_count * sizeof(FileSpec));
        if (!files) {
            err_print("sort: out of memory\n");
            return 1;
        }
    }
    collect_files(argc, argv, files);

    vu_u64 total_bytes = 0;
    for (unsigned long f = 0; f < file_count; ++f) {
        long sz = vibe_file_size(files[f].path);
        if (sz < 0) {
            err_print("sort: cannot open ");
            err_print(files[f].path);
            err_print(": ");
            err_print(errno_text(sz, false));
            err_print("\n");
            return 1;
        }
        vu_u64 usz = (vu_u64)sz;
        if (usz > 0x7ffff000ULL - total_bytes) {
            err_print("sort: input exceeds memory limit\n");
            return 1;
        }
        files[f].offset = (unsigned long)total_bytes;
        files[f].size = (unsigned long)usz;
        total_bytes += usz;
    }

    char *data_buf = nullptr;
    if (total_bytes > 0) {
        data_buf = (char *)alloc_checked(total_bytes);
        if (!data_buf) {
            err_print("sort: out of memory\n");
            return 1;
        }
        for (unsigned long f = 0; f < file_count; ++f) {
            unsigned long off = 0;
            while (off < files[f].size) {
                unsigned long rem = files[f].size - off;
                unsigned want = (rem > VIBE_IO_MAX) ? VIBE_IO_MAX : (unsigned)rem;
                long got = vibe_pread_file(files[f].path, data_buf + files[f].offset + off,
                                           want, (unsigned)off);
                if (got < 0) {
                    err_print("sort: cannot read ");
                    err_print(files[f].path);
                    err_print(": ");
                    err_print(errno_text(got, false));
                    err_print("\n");
                    return 1;
                }
                if (got == 0) {
                    files[f].size = off;
                    break;
                }
                off += (unsigned long)got;
            }
        }
    }

    unsigned long total_lines = 0;
    for (unsigned long f = 0; f < file_count; ++f) {
        if (files[f].size > 0) {
            total_lines += count_lines_in_slice(data_buf + files[f].offset, files[f].size);
        }
    }

    Line *sorted = nullptr;
    if (total_lines > 0) {
        if (total_lines > 0x7ffff000ULL / (2ULL * sizeof(Line))) {
            err_print("sort: too many lines\n");
            return 1;
        }
        vu_u64 table_bytes = (vu_u64)total_lines * sizeof(Line);
        Line *lines = (Line *)alloc_checked(table_bytes);
        Line *scratch = (Line *)alloc_checked(table_bytes);
        if (!lines || !scratch) {
            err_print("sort: out of memory\n");
            return 1;
        }

        unsigned long pos = 0;
        for (unsigned long f = 0; f < file_count; ++f) {
            if (files[f].size > 0) {
                pos += split_lines_in_slice(data_buf + files[f].offset, files[f].size, lines + pos);
            }
        }

        sorted = merge_sort(lines, scratch, total_lines, opts);

        if (opts.unique) {
            unsigned long out_count = 1;
            for (unsigned long i = 1; i < total_lines; ++i) {
                if (compare_lines(sorted[out_count - 1], sorted[i], opts) != 0) {
                    sorted[out_count].data = sorted[i].data;
                    sorted[out_count].len = sorted[i].len;
                    ++out_count;
                }
            }
            total_lines = out_count;
        }
    }

    if (opts.out_path) {
        return save_to_file(opts.out_path, sorted, total_lines);
    }
    return write_to_terminal(sorted, total_lines);
}
