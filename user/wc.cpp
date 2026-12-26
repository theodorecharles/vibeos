#include "vibe.h"

namespace {
struct Count {
    unsigned long lines = 0;
    unsigned long words = 0;
    unsigned long bytes = 0;
    bool in_word = false;

    void add(const char *input, unsigned length) {
        bytes += length;
        for (unsigned i = 0; i < length; ++i) {
            char c = input[i];
            lines += c == '\n';
            bool space = c == ' ' || (c >= '\t' && c <= '\r');
            words += !space && !in_word;
            in_word = !space;
        }
    }

    void print(const char *name) const {
        vibe_print_uint(lines);
        vibe_print(" ");
        vibe_print_uint(words);
        vibe_print(" ");
        vibe_print_uint(bytes);
        vibe_print(" ");
        vibe_print(name);
        vibe_print("\n");
    }
};

char content[VIBE_IO_MAX];

bool count_file(const char *path, Count &count) {
    long size = vibe_file_size(path);
    if (size < 0) return false;
    while (count.bytes < (unsigned long)size) {
        long n = vibe_pread_file(path, content, sizeof(content), count.bytes);
        if (n <= 0) return false;
        count.add(content, n);
    }
    return true;
}
}

int main(int argc, char **argv) {
    if (argc < 2) {
        vibe_print("usage: run wc FILE [FILE ...]\n");
        return 2;
    }

    int errors = 0;
    Count total;
    for (int i = 1; i < argc; ++i) {
        Count count;
        if (!count_file(argv[i], count)) {
            vibe_print("wc: cannot read ");
            vibe_print(argv[i]);
            vibe_print("\n");
            ++errors;
            continue;
        }
        count.print(argv[i]);
        total.lines += count.lines;
        total.words += count.words;
        total.bytes += count.bytes;
    }
    if (argc > 2) total.print("total");
    return errors != 0;
}
