// Host regression runner for the exact parser archive and URL filter that
// get linked into the guest. Memory and process exit are the host's here.
#include <cstdio>
#include <cstddef>
#include <cstdlib>
#include <cstring>

using Byte = unsigned char;
extern "C" long lady_render(const Byte*, size_t, Byte*, size_t, const char*, size_t);
extern "C" long lady_page(const Byte*, size_t, Byte*, size_t, const char*, size_t, const unsigned*, size_t);
extern "C" long lady_resource(unsigned, Byte*, unsigned) { return -1; }

extern "C" void* lady_alloc(size_t size, size_t alignment)
{
    if (alignment <= alignof(max_align_t))
        return std::malloc(size);
    return std::aligned_alloc(alignment, (size + alignment - 1) & ~(alignment - 1));
}
extern "C" void lady_free(void* data, size_t, size_t) { std::free(data); }
extern "C" [[noreturn]] void lady_abort() { std::abort(); }
extern "C" [[noreturn]] void ak_verification_failed(char const*) { std::abort(); }

int main(int argc, char** argv)
{
    static Byte input[131072], output[1024 * 1024];
    auto length = std::fread(input, 1, sizeof(input), stdin);
    const char* base = argc >= 2 ? argv[1] : "";
    unsigned view[66] {};
    if (argc > 68) return 2;
    for (int i = 2; i < argc; ++i)
        view[i - 2] = unsigned(std::strtoul(argv[i], nullptr, 10));
    long result = argc >= 4
        ? lady_page(input, length, output, sizeof(output), base, std::strlen(base), view, argc - 2)
        : lady_render(input, length, output, 131071, base, std::strlen(base));
    if (result < 0) return 1;
    return std::fwrite(output, 1, result, stdout) == size_t(result) ? 0 : 2;
}
