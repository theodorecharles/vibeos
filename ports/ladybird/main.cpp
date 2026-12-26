// VibeOS process entry, storage and allocator for the LibWeb HTML reader.
#include <vibe.h>
#include <AK/StringView.h>
#include "../../kernel/net/net.h"

using Byte = unsigned char;
static Byte input[2 * VIBE_IO_MAX], output[1024 * 1024];
extern "C" long lady_render(const Byte*, size_t, Byte*, size_t, const char*, size_t);
extern "C" long lady_page(const Byte*, size_t, Byte*, size_t, const char*, size_t, const unsigned*, size_t);

// Resources are numbered capabilities. Networking stays in the browser.
extern "C" long lady_resource(unsigned id, Byte* dst, unsigned capacity)
{
    if (id >= 32) return -1;
    char path[] = "/dev/res/00";
    path[9] = '0' + id / 10;
    path[10] = '0' + id % 10;
    long size = vibe_file_size(path);
    if (!dst || size < 0) return size;
    if (size_t(size) > capacity) return -1;
    unsigned n = 0;
    while (n < size_t(size)) {
        unsigned count = min(unsigned(size) - n, VIBE_IO_MAX);
        long result = vibe_pread_file(path, dst + n, count, n);
        if (result <= 0 || result > count) return -1;
        n += result;
    }
    return n;
}

static int fail(StringView message)
{
    vibe_write(2, message.characters_without_null_termination(), message.length());
    return 1;
}

extern "C" [[noreturn]] void lady_abort()
{
    vibe_exit(fail("LibWeb parser could not finish this document.\n"sv));
}

extern "C" void ak_verification_failed(char const*)
{
    lady_abort();
}

// Rust supplies the original Layout to dealloc. Recycle power-of-two blocks
// within this launch and let the kernel reclaim all pages together at exit.
struct FreeBlock { FreeBlock* next; };
static FreeBlock* free_blocks[26];

static unsigned size_class(size_t bytes, size_t alignment)
{
    if (bytes > (1u << 25) || alignment > 4096)
        lady_abort();
    unsigned bin = 4;
    while ((1u << bin) < bytes || (1u << bin) < alignment)
        ++bin;
    return bin;
}

extern "C" void lady_free(void* address, size_t bytes, size_t alignment)
{
    unsigned bin = size_class(bytes, alignment);
    auto* block = static_cast<FreeBlock*>(address);
    block->next = free_blocks[bin];
    free_blocks[bin] = block;
}

extern "C" void* lady_alloc(size_t bytes, size_t alignment)
{
    unsigned bin = size_class(bytes, alignment);
    if (!free_blocks[bin]) {
        unsigned size = 1u << bin;
        unsigned chunk = size < 16384 ? 16384 : size;
        auto* base = static_cast<Byte*>(vibe_alloc(chunk));
        if (!base) lady_abort();
        for (unsigned i = 0; i < chunk; i += size)
            lady_free(base + i, bytes, alignment);
    }
    auto* block = free_blocks[bin];
    free_blocks[bin] = block->next;
    return block;
}

extern "C" void* memcpy(void* d, const void* s, size_t n) noexcept
{
    auto* target = static_cast<Byte*>(d);
    auto* source = static_cast<const Byte*>(s);
    __asm__ volatile ("rep movsb" : "+D"(target), "+S"(source), "+c"(n) :: "memory");
    return d;
}

extern "C" void* memmove(void* d, const void* s, size_t n) noexcept
{
    if (reinterpret_cast<uintptr_t>(d) <= reinterpret_cast<uintptr_t>(s))
        return memcpy(d, s, n);
    while (n) {
        --n;
        static_cast<Byte*>(d)[n] = static_cast<const Byte*>(s)[n];
    }
    return d;
}

extern "C" void* memset(void* d, int value, size_t n) noexcept
{
    auto* target = static_cast<Byte*>(d);
    __asm__ volatile ("rep stosb" : "+D"(target), "+c"(n) : "a"(value) : "memory");
    return d;
}

extern "C" int memcmp(const void* a, const void* b, size_t n) noexcept
{
    for (size_t i = 0; i < n; ++i) {
        int delta = static_cast<const Byte*>(a)[i] - static_cast<const Byte*>(b)[i];
        if (delta) return delta;
    }
    return 0;
}

extern "C" int bcmp(const void* a, const void* b, size_t n) noexcept
{
    return memcmp(a, b, n);
}

int main(int argc, char** argv)
{
    bool interactive = false;
    size_t length = 0;
    if (argc == 1) {
        constexpr auto example = "<title>Ladybird LibWeb HTML parser</title>"
            "<p>VibeOS &amp; LibWeb are reading this page."
            "<p>Usage: run lady /Downloads/page.html"
            "<ul><li>HTML tree construction<li>Named characters and UTF-8</ul>"sv;
        length = example.length();
        memcpy(input, example.characters_without_null_termination(), length);
    } else if (argc == 2) {
        const char* path = argv[1];
        size_t n = 0;
        while (path[n]) ++n;
        interactive = StringView(path, n) == "/dev/page"sv;
        long size = vibe_file_size(path);
        if (size < 0) return fail("Unable to open HTML file.\n"sv);
        if (size_t(size) > sizeof(input)) return fail("Page exceeds 128 KiB.\n"sv);
        while (length < size_t(size)) {
            size_t bytes = min(size_t(size) - length, size_t(VIBE_IO_MAX));
            long read = vibe_pread_file(path, input + length, bytes, length);
            if (read <= 0 || size_t(read) > bytes) return fail("Unable to read HTML file.\n"sv);
            length += read;
        }
    } else {
        return fail("Usage: run lady /Downloads/page.html\n"sv);
    }
    char base[WEB_URL_MAX];
    long count = interactive ? vibe_read_file("/dev/base", base, sizeof(base)) : 0;
    if (count < 0) return fail("Unable to read document URL.\n"sv);
    unsigned view[66];
    long request = interactive ? vibe_read_file("/dev/view", view, sizeof(view)) : 0;
    long result = request >= 8 && !(request & 3)
        ? lady_page(input, length, output, sizeof(output), base, count, view, size_t(request) / 4)
        : lady_render(input, length, output, sizeof(input) - 1, base, count);
    if (result < 0) return fail("Parsed page exceeds output limit.\n"sv);
    for (long sent = 0; sent < result;) {
        long n = min(result - sent, long(VIBE_IO_MAX));
        if (vibe_write(1, output + sent, n) != n) return 1;
        sent += n;
    }
    return 0;
}
