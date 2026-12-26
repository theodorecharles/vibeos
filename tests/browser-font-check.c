/* Standalone browser font check. Pass an atlas path, then an optional PPM path.
 * python3 scripts/browser-font.py build/fonts/reader.vf
 * cc -O1 -g -fsanitize=address,undefined tests/browser-font-check.c -o build/fonts/check
 * build/fonts/check
 * build/fonts/check build/fonts/reader.vf build/fonts/sample.ppm
 */
#include <assert.h>
#include <limits.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/appfs.h"

typedef uint8_t u8;
typedef uint32_t u32;
#define k_memset memset
#define FONT_H 12
#define FONT_W 8
#define W 860
#define H 468
static u32 backbuffer[W*H];
static unsigned screen_w = W;
static int clip_x, clip_y, clip_right = W, clip_bottom = H;
static const char *file_path;
static struct WebFace storage;
#define WEB_FACE_ADDRESS (&storage)
static unsigned glass_over(u32 a, u32 b, unsigned opacity)
{
    u32 r = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        unsigned x = (a >> shift) & 255, y = (b >> shift) & 255;
        r |= ((x * (256 - opacity) + y * opacity) >> 8) << shift;
    }
    return r;
}

static int memory_usable(u32 lo, u32 hi)
{
    assert(lo == 0x07800000 && hi == 0x07900000);
    return 1;
}
int appfs_open(const char *path, AppFile *file)
{
    assert(!strcmp(path, "/share/fonts/reader.vf"));
    if (!file_path) return 0;
    FILE *f = fopen(file_path, "rb");
    assert(f && fseek(f, 0, SEEK_END) == 0);
    file->size = ftell(f);
    fclose(f);
    return 1;
}
int appfs_load(const AppFile *file, void *out, unsigned cap)
{
    if (file->size > cap) return 0;
    FILE *f = fopen(file_path, "rb");
    assert(f && fread(out, 1, file->size, f) == file->size);
    fclose(f);
    return 1;
}
#include "../kernel/font.inc"
#include "../kernel/net/font.inc"

static void line(int x, int y, const char *text, int size, int flags, u32 ink)
{
    for (unsigned i = 0, n = strlen(text); i < n;) {
        unsigned length;
        unsigned cp = web_codepoint(text + i, n - i, &length);
        web_glyph(x, y, cp, size, flags, ink);
        x += web_advance(cp, size, flags);
        i += length;
    }
}

static void expect_utf8(const char *text, unsigned n, unsigned expected, unsigned length)
{
    unsigned consumed;
    assert(web_codepoint(text, n, &consumed) == expected && consumed == length);
}

static void check(void)
{
    expect_utf8(NULL, 0, 0, 0);
    expect_utf8("a", 1, 97, 1);
    expect_utf8("é", 2, 0xe9, 2);
    expect_utf8("€", 3, 0x20ac, 3);
    expect_utf8("😀", 4, 0x1f600, 4);
    expect_utf8("\xf4\x8f\xbf\xbf", 4, 0x10ffff, 4);
    expect_utf8("\x80", 1, 0xfffd, 1);
    expect_utf8("\xc1\x96", 2, 0xfffd, 1);
    expect_utf8("\xe0\x80\x80", 3, 0xfffd, 1);
    expect_utf8("\xe0\xa0\x01", 3, 0xfffd, 1);
    expect_utf8("\xed\xa0\x80", 3, 0xfffd, 1);
    expect_utf8("\xf4\x90\x80\x80", 4, 0xfffd, 1);
    for (unsigned n=1; n<4; ++n) expect_utf8("😀", n, 0xfffd, 1);
    for (unsigned cp = 32; cp <= 127; cp++) {
        int advance = strchr(" !'.,:;Iijl|\x60", cp) ? 4 : strchr("()[]{}ft", cp) ? 6 :
            strchr("MWmw@%", cp) ? 10 : 8;
        for (int size = 8; size <= 128; size++) {
            assert(web_advance(cp, size, 1) == (size * advance + 6) / 12);
            assert(web_advance(cp, size, 8) == (size * 8 + 6) / 12);
        }
    }
    assert(web_advance(0xa0, 12, 0) == 4 && !web_advance(0x301, 12, 0));
    assert(!web_advance(0x200d, 16, 8) && !web_advance(0xfe0f, 16, 0));
    assert(!web_advance(0x2060, 16, 1) && !web_advance(0x202e, 16, 2));
    assert(!web_advance(0xfeff, 16, 0) && web_advance(0x2026, 16, 0) == 11);
    assert(!!web_face() == !!file_path);
    if (file_path) {
        const struct WebFace *face = web_face();
        assert(web_letter(face, 0x1f600)->cp == 0xfffd);
        for (unsigned ch = 32; ch <= 0x44f; ++ch) {
            if (ch == 127 || (ch >= 128 && ch < 160)) continue;
            if (ch > 0x17f && !(ch >= 0x391 && ch <= 0x3ce && ch != 0x3a2)
                && !(ch >= 0x410 && ch <= 0x44f)) continue;
            assert(web_letter(face, ch)->cp == ch);
        }
        for (unsigned i = 0; i < face->count; i++) {
            unsigned cp = face->letters[i].cp;
            assert(web_letter(face, cp) == &face->letters[i]);
            for (int size = 8; size <= 56; size += 6) {
                web_glyph(-size / 3, 0, cp, size, i & 15, 0x172546);
                web_glyph(W - 3, H - size / 3, cp, size, i & 15, 0xb5c2a8);
            }
        }
    }
    memset(backbuffer, 0, sizeof backbuffer);
    clip_x = 3; clip_y = 2; clip_right = 15; clip_bottom = 19;
    for (int size = 0; size <= 257; size++) {
        for (int flags = 0; flags < 16; flags++) {
            web_glyph(12 - size / 2, 10 - size / 2, 'W', size, flags, 0x3344ff);
            web_glyph(INT_MIN, INT_MIN, 'a', size, flags, 0xbcee22);
            web_glyph(INT_MAX, INT_MAX, 'a', size, flags, 0xbcee22);
        }
    }
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            if (x < clip_x || x >= clip_right || y < clip_y || y >= clip_bottom)
                assert(!backbuffer[y * W + x]);
    clip_x = clip_y = 0; clip_right = W; clip_bottom = H;
    /* Repaint the same text after changing size, style and COLOR. Reused
     * coverage masks must not retain any tint or pixels from older glyphs. */
    if (file_path) {
        static u32 expected[W*H];
        memset(backbuffer, 0, sizeof backbuffer);
        line(10, 20, "aA Éé Ωω Жж ✓", 27, 1, 0xa8412b);
        memcpy(expected, backbuffer, sizeof expected);
        line(10, 20, "aA Éé Ωω Жж ✓", 26, 10, 0xff0000);
        line(10, 20, "aA Éé Ωω Жж ✓", 27, 1, 0x123456);
        memset(backbuffer, 0, sizeof backbuffer);
        line(10, 20, "aA Éé Ωω Жж ✓", 27, 1, 0xa8412b);
        assert(!memcmp(backbuffer, expected, sizeof expected));
        assert(memcmp(web_letter(web_face(), 'e')->field, web_letter(web_face(), 0xe9)->field, 24*36));
    }
}

int main(int argc, char **argv)
{
    file_path = argc > 1 ? argv[1] : NULL;
    check();
    if (argc > 2) {
        memset(backbuffer, 0xff, sizeof backbuffer);
        line(20, 10, "The VibeOS browser", 48, 1, 0x0d2958);
        line(20, 70, "Original type & glyphs for the Web", 28, 1, 0x126071);
        line(20, 110, "Crazy Fredrick bought many very exquisite opal jewels.", 20, 0, 0x152039);
        line(20, 140, "ABCDEFGHIJKLMNOPQRSTUVWXYZ abcdefghijklmnopqrstuvwxyz 0123456789", 17, 0, 0x172543);
        line(20, 170, "Open an HTML document → click a link or type a URL in the address bar.", 16, 0, 0x213455);
        line(20, 198, "How quickly daft jumping zebras vex. 12pt sans serif!", 16, 2, 0x242c3a);
        line(20, 225, "© VibeOS · Élève — café & crème · Año • Löwe · zażółć gęślą jaźń", 17, 0, 0x213455);
        line(20, 253, "Dégustez une délicieuse pâtisserie ! Résumé, Χαίρετε, Привет, мир.", 17, 1, 0x213455);
        line(20, 280, "<pre>  if (width <= 123) return 0;    // hello, world! </pre>", 16, 8, 0x205655);
        line(20, 308, "0123456789 0123456789 0123456789 0123456789", 14, 0, 0x151e2b);
        line(20, 330, "Read a page, jump across a link. Symbols: €, £, ½, → ← ↑ ↓ ≤ ≥ ✓", 12, 0, 0x172543);
        line(20, 355, "Reader → 123", 80, 1, 0x263960);
        FILE *out = fopen(argv[2], "wb");
        assert(out);
        fprintf(out, "P6\n%d %d\n255\n", W, H);
        for (unsigned i = 0; i < W*H; ++i) {
            fputc(backbuffer[i] >> 16, out); fputc(backbuffer[i] >> 8, out); fputc(backbuffer[i], out);
        }
        fclose(out);
    }
    puts("PASS: browser UTF-8, glyph metrics and clipping");
}
