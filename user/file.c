#include "vibe.h"

/* Identify common VibeOS assets by magic bytes, not filename extensions.
 * Read a prefix, so even large AppFS resources stay inexpensive to inspect. */
typedef unsigned char byte;

static const char *identify(const byte *p, unsigned n) {
    if (!n) return "empty";
    if (n >= 20 && p[0] == 0x7f && p[1] == 'E' && p[2] == 'L' && p[3] == 'F') {
        if (p[4] == 2 && p[5] == 1 && p[16] == 2 && !p[17] && p[18] == 62 && !p[19])
            return "ELF64 x86-64 executable";
        return "ELF";
    }
    if (n >= 8 && p[0] == 0x89 && p[1] == 'P' && p[2] == 'N' && p[3] == 'G'
               && p[4] == 13 && p[5] == 10 && p[6] == 26 && p[7] == 10)
        return "PNG image";
    if (n >= 3 && p[0] == 0xff && p[1] == 0xd8 && p[2] == 0xff)
        return "JPEG image";
    if (n >= 12 && p[0] == 'R' && p[1] == 'I' && p[2] == 'F' && p[3] == 'F'
                && p[8] == 'W' && p[9] == 'A' && p[10] == 'V' && p[11] == 'E')
        return "WAV audio";
    if (n >= 4 && p[0] == 'M' && p[1] == 'T' && p[2] == 'h' && p[3] == 'd')
        return "MIDI";
    if (n >= 4 && (p[0] == 'I' || p[0] == 'P') && p[1] == 'W' && p[2] == 'A' && p[3] == 'D')
        return "WAD";
    for (unsigned i = 0; i < n; ++i)
        if (p[i] < 9 || (p[i] > 13 && p[i] < 32) || p[i] == 127)
            return "binary data";
    return "text";
}

int main(int argc, char **argv) {
    if (argc < 2) {
        vibe_print("usage: run file FILE [FILE ...]\n");
        return 2;
    }
    int status = 0;
    for (int i = 1; i < argc; ++i) {
        byte header[512];
        long size = vibe_file_size(argv[i]);
        long n = size < 0 ? size : vibe_pread_file(argv[i], header, sizeof(header), 0);
        vibe_print(argv[i]);
        vibe_print(": ");
        if (n < 0) {
            vibe_print("cannot read\n");
            status = 1;
            continue;
        }
        vibe_print(identify(header, n));
        vibe_print(", ");
        vibe_print_uint((unsigned long)size);
        vibe_print(" bytes\n");
    }
    return status;
}
