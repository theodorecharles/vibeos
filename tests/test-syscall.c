/* Freestanding i386 test. Link above both slots with -Wl,-Ttext-segment=0x12000000
 * so the real paging and syscall code can use their usual physical addresses. */
#include "../kernel/x64/syscall.h"
#include "../kernel/x64/elf.h"

const unsigned x64_vectors[34] = {0}; /* No long-mode transitions on the host. */

static void finish(unsigned result)
{
    __asm__ volatile("int $0x80" : : "a"(1), "b"(result));
    __builtin_unreachable();
}
#define CHECK(expr) do { if (!(expr)) finish((__LINE__ - 1) % 255 + 1); } while (0)

static void map_arena(unsigned base, unsigned length)
{
    /* Linux i386 old_mmap, anonymous RW, MAP_FIXED_NOREPLACE. */
    unsigned args[] = { base, length, 3, 0x100022, ~0u, 0 };
    unsigned result;
    __asm__ volatile("int $0x80" : "=a"(result) : "a"(90), "b"(args) : "memory");
    CHECK(result == base);
}

static unsigned writes, calls, saved;
static void put(char ch)
{
    CHECK(ch == "hi"[writes % 2]);
    ++writes;
}
static unsigned ticks(void) { return 0xfffffff1u; }

static long long read_file(unsigned op, const char *path, unsigned char *dst,
                           unsigned capacity, unsigned offset)
{
    ++calls;
    if (path[0] != '/' || path[1] != 'f' || path[2]) return -VIBE_ENOENT;
    if (op == VIBE_FILE_SIZE) return 0xffffffffu;
    if (op == VIBE_READ_FILE && capacity < 2) return -VIBE_ENOSPC;
    if (offset >= 2 || !capacity) return 0;
    unsigned count = 2 - offset;
    if (count > capacity) count = capacity;
    for (unsigned i = 0; i < count; ++i) dst[i] = "hi"[offset + i];
    /* The caller may have used the same user buffer for path and output. */
    CHECK(path[0] == '/' && path[1] == 'f' && path[2] == 0);
    return count;
}

static int save(const char *path, const unsigned char *src, unsigned len)
{
    CHECK(path[0] == '/' && path[1] == 'f' && path[2] == 0);
    CHECK(len == 0 || (len == 2 && src[0] == 'h' && src[1] == 'i'));
    ++saved;
    return (int)len;
}

static struct X64Services services = { put, ticks, read_file, save, 0, 0 };
typedef unsigned long long u64;
static long long invoke(u64 op, u64 a, u64 b, u64 c, u64 d)
{
    struct X64Context t = { .rax = op, .rdi = a, .rsi = b, .rdx = c, .rcx = d };
    CHECK(x64_dispatch(&t, &services) == (op == VIBE_EXIT));
    CHECK(t.rdi == a && t.rsi == b && t.rdx == c && t.rcx == d);
    return (long long)t.rax;
}

static unsigned canvas_calls, canvas_op, canvas_a, canvas_b, canvas_c, text_length;
static int draw(unsigned op, unsigned a, unsigned b, unsigned c, const char *text)
{
    ++canvas_calls;
    canvas_op = op; canvas_a = a; canvas_b = b; canvas_c = c;
    if (op == VIBE_CANVAS_TEXT || (op >= VIBE_UI_BEGIN && op <= VIBE_UI_SLIDER)) {
        CHECK(text && c == 0);
        CHECK((unsigned)text < X64_ARENA || (unsigned)text >= X64_END + X64_SLOT_STRIDE);
        text_length = 0;
        while (text[text_length]) {
            CHECK(text_length < VIBE_CANVAS_TEXT_MAX && text[text_length] == 'x');
            ++text_length;
        }
    } else if (op == VIBE_CANVAS_BLIT) {
        CHECK(text && c == 0);
    } else CHECK(!text);
    if (op == VIBE_CANVAS_KEY) return 'a';
    if (op == VIBE_CANVAS_CIRCLE) return -VIBE_ENOSPC;
    if (op == VIBE_UI_BUTTON || op == VIBE_UI_CHECK) return 1;
    if (op == VIBE_UI_SLIDER) return 73;
    return 0;
}

static void check_ui(unsigned last)
{
    /* Reuse the 80-byte label at the edge of the readable page. */
    const unsigned label = last - VIBE_CANVAS_TEXT_MAX;
    const u64 high = 1ull << 32;
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_BEGIN, 0, 0, label) == 0);
    CHECK(canvas_op == VIBE_UI_BEGIN && text_length == VIBE_CANVAS_TEXT_MAX);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_LABEL, high, high, last) == 0);
    CHECK(canvas_op == VIBE_UI_LABEL && !text_length && !canvas_a && !canvas_b);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_BUTTON, 0, 0, label) == 1);
    CHECK(canvas_op == VIBE_UI_BUTTON && text_length == VIBE_CANVAS_TEXT_MAX);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_CHECK, 1, high, label) == 1);
    CHECK(canvas_op == VIBE_UI_CHECK && canvas_a == 1 && !canvas_b);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_SLIDER, 0xffffffffu, 0, label) == 73);
    CHECK(canvas_op == VIBE_UI_SLIDER && canvas_a == 0xffffffffu && !canvas_b);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_PROGRESS, 55, high, high) == 0);
    CHECK(canvas_op == VIBE_UI_PROGRESS && canvas_a == 55 && !canvas_b && !canvas_c);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_ROW, 3, 0, 0) == 0);
    CHECK(canvas_op == VIBE_UI_ROW && canvas_a == 3);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_END, high, high, high) == 0);
    CHECK(canvas_op == VIBE_UI_END && !canvas_a && !canvas_b && !canvas_c);
    unsigned accepted = canvas_calls;
    for (unsigned op = VIBE_UI_BEGIN; op <= VIBE_UI_SLIDER; ++op)
        CHECK(invoke(VIBE_CANVAS, op, 0, 0, high + label) == -VIBE_EFAULT);
    for (unsigned op = VIBE_UI_CHECK; op <= VIBE_UI_ROW; ++op)
        CHECK(invoke(VIBE_CANVAS, op, high, 0, label) == -VIBE_EINVAL);
    CHECK(canvas_calls == accepted);
}

static void check_canvas(unsigned rw)
{
    const u64 high = 1ull << 32;
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_OPEN, 0, 0, 0) == -VIBE_ENOSYS);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_BEGIN, 0, 0, rw) == -VIBE_ENOSYS);
    services.canvas = draw;
    for (unsigned op = 0; op <= VIBE_CANVAS_MOUSE_Y; ++op) {
        if (op != VIBE_CANVAS_OPEN && op < VIBE_CANVAS_SHOW) continue;
        CHECK(invoke(VIBE_CANVAS, op, high, high, high) == (op == VIBE_CANVAS_KEY ? 'a' : 0));
        CHECK(canvas_op == op && !canvas_a && !canvas_b && !canvas_c);
    }
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_COLOR, 0xffffff, high, high) == 0);
    CHECK(canvas_op == VIBE_CANVAS_COLOR && canvas_a == 0xffffff && !canvas_b && !canvas_c);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_RECT, 65535, 0, 0xfffeffffu) == 0);
    CHECK(canvas_op == VIBE_CANVAS_RECT && canvas_a == 65535 && !canvas_b && canvas_c == 0xfffeffffu);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_CIRCLE, 1, 65535, 65535) == -VIBE_ENOSPC);
    CHECK(canvas_op == VIBE_CANVAS_CIRCLE && canvas_a == 1 && canvas_b == 65535 && canvas_c == 65535);

    /* Put the NUL exactly at the page boundary, then remove it. */
    unsigned last = rw + X64_PAGE - 1;
    char *page = (char *)rw;
    page[X64_PAGE - 1] = 0;
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 0, 0, last) == 0 && !text_length);
    for (unsigned i = 1; i <= VIBE_CANVAS_TEXT_MAX; ++i) page[X64_PAGE - 1 - i] = 'x';
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 12, 42, last - VIBE_CANVAS_TEXT_MAX) == 0);
    CHECK(canvas_a == 12 && canvas_b == 42 && text_length == VIBE_CANVAS_TEXT_MAX);
    check_ui(last);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT, 10u | (20u << 16), 2u | (2u << 16), rw) == 0);
    CHECK(canvas_op == VIBE_CANVAS_BLIT && canvas_a == (10u | (20u << 16)) && canvas_b == (2u | (2u << 16)));
    unsigned accepted = canvas_calls;
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT, 0, 0, rw) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT, 640u, 1u | (1u << 16), rw) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT, 0, 641u | (1u << 16), rw) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT, 0, 1u | (361u << 16), rw) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT, high, 1u | (1u << 16), rw) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT, 0, 1u | (1u << 16), rw + high) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT, 0, 1u | (1u << 16), rw + X64_PAGE - 2) == -VIBE_EFAULT);
    page[X64_PAGE - 1] = 'x';
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 1, 2, last) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 1, 2, last - VIBE_CANVAS_TEXT_MAX) == -VIBE_ENAMETOOLONG);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_LABEL, 0, 0, last - VIBE_CANVAS_TEXT_MAX) == -VIBE_ENAMETOOLONG);
    page[X64_PAGE - 1] = 0;
    page[X64_PAGE - 2] = '\n';
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 1, 2, last - 1) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_UI_BUTTON, 0, 0, last - 1) == -VIBE_EINVAL);
    page[X64_PAGE - 2] = (char)0xff;
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 1, 2, last - 1) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 1, 2, last + high) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 65536, 0, last) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_RECT, 0, high, 1) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_RECT, 0, 0, high) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_CIRCLE, 0, 0, 65536) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_COLOR, 0x1000000, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_OPEN + high, 0, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_BLIT + 1, 0, 0, 0) == -VIBE_EINVAL);
    CHECK(canvas_calls == accepted);
}

static unsigned audio_calls, audio_op, audio_a, audio_b, audio_c;
static const void *audio_ptr;
static short audio_first_sample;
static int audio_svc(unsigned op, unsigned a, unsigned b, unsigned c, const void *ptr)
{
    ++audio_calls;
    audio_op = op; audio_a = a; audio_b = b; audio_c = c; audio_ptr = ptr;
    if (op == VIBE_AUDIO_PCM_PUSH) {
        CHECK(ptr && a == 0);
        audio_first_sample = *(const short *)ptr;
        return (int)b;
    }
    CHECK(!ptr);
    if (op == VIBE_AUDIO_INFO) return (int)(1u | (0u << 1) | (80u << 8) | (3u << 16));
    if (op == VIBE_AUDIO_BUS_GET) return (int)(75u | (1u << 8) | (0u << 9) | (120u << 16));
    if (op == VIBE_AUDIO_BUS_PEAK) return a == 255u ? (int)(90u | (85u << 8)) : (int)(40u | (50u << 8));
    if (op == VIBE_AUDIO_SYNTH) return (int)(a & 0xffu);
    return 0;
}

static void check_audio(unsigned rw)
{
    const u64 high = 1ull << 32;
    /* Missing audio callback returns -VIBE_ENOSYS for all ops. */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_INFO, 0, 0, 0) == -VIBE_ENOSYS);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_MASTER, 50, 0, 0) == -VIBE_ENOSYS);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_GET, 0, 0, 0) == -VIBE_ENOSYS);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 1, 48000) == -VIBE_ENOSYS);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_STOP, 0, 0, 0) == -VIBE_ENOSYS);
    CHECK(invoke(VIBE_AUDIO, 99, 0, 0, 0) == -VIBE_ENOSYS);
    CHECK(audio_calls == 0);

    services.audio = audio_svc;

    /* Op 0: VIBE_AUDIO_INFO */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_INFO, high, high, high) ==
          (long long)(1u | (80u << 8) | (3u << 16)));
    CHECK(audio_op == VIBE_AUDIO_INFO && !audio_a && !audio_b && !audio_c && !audio_ptr);

    /* Op 1: VIBE_AUDIO_MASTER */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_MASTER, 0, 0, high) == 0);
    CHECK(audio_op == VIBE_AUDIO_MASTER && audio_a == 0 && audio_b == 0 && !audio_c);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_MASTER, 100, 1, 0) == 0);
    CHECK(audio_op == VIBE_AUDIO_MASTER && audio_a == 100 && audio_b == 1);

    /* Op 2: VIBE_AUDIO_BUS_GET */
    for (unsigned bus = 0; bus < VIBE_AUDIO_BUSES; ++bus) {
        CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_GET, bus, high, high) ==
              (long long)(75u | (1u << 8) | (120u << 16)));
        CHECK(audio_op == VIBE_AUDIO_BUS_GET && audio_a == bus && !audio_b && !audio_c);
    }

    /* Op 3: VIBE_AUDIO_BUS_SET */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, 0, 0, 0) == 0);
    CHECK(audio_op == VIBE_AUDIO_BUS_SET && audio_a == 0 && audio_b == 0 && audio_c == 0);
    unsigned packed_max = 100u | (1u << 8) | (1u << 9);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, VIBE_AUDIO_BUSES - 1u, packed_max, 200u) == 0);
    CHECK(audio_op == VIBE_AUDIO_BUS_SET && audio_a == VIBE_AUDIO_BUSES - 1u &&
          audio_b == packed_max && audio_c == 200u);

    /* Op 4: VIBE_AUDIO_BUS_PEAK */
    for (unsigned bus = 0; bus < VIBE_AUDIO_BUSES; ++bus) {
        CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_PEAK, bus, high, high) ==
              (long long)(40u | (50u << 8)));
        CHECK(audio_op == VIBE_AUDIO_BUS_PEAK && audio_a == bus && !audio_b && !audio_c);
    }
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_PEAK, 255u, 0, 0) == (long long)(90u | (85u << 8)));
    CHECK(audio_op == VIBE_AUDIO_BUS_PEAK && audio_a == 255u);

    /* Op 5: VIBE_AUDIO_SYNTH */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 0, 0, 0) == 0);
    CHECK(audio_op == VIBE_AUDIO_SYNTH && !audio_a && !audio_b && !audio_c);
    unsigned s_max_a = 3u | ((VIBE_AUDIO_BUSES - 1u) << 8) | (3u << 16);
    unsigned s_max_b = 20000u | (100u << 16);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, s_max_a, s_max_b, 5000u) == 3);
    CHECK(audio_op == VIBE_AUDIO_SYNTH && audio_a == s_max_a && audio_b == s_max_b && audio_c == 5000u);
    unsigned s_mid_a = 2u | (4u << 8) | (1u << 16);
    unsigned s_mid_b = 440u | (80u << 16);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, s_mid_a, s_mid_b, 250u) == 2);
    CHECK(audio_op == VIBE_AUDIO_SYNTH && audio_a == s_mid_a && audio_b == s_mid_b && audio_c == 250u);

    /* Op 6: VIBE_AUDIO_PCM_PUSH (mono/stereo boundary and max 4096 stereo frames) */
    short *samples = (short *)rw;
    samples[0] = 1234;
    samples[X64_PAGE / 2 - 2] = -5678;
    samples[X64_PAGE / 2 - 1] = 4321;
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw + X64_PAGE - 2, 1u, 4000u) == 1);
    CHECK(audio_op == VIBE_AUDIO_PCM_PUSH && audio_b == 1u && audio_c == 4000u &&
          audio_ptr == (const void *)(rw + X64_PAGE - 2) && audio_first_sample == 4321);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw + X64_PAGE - 4, 1u, 96000u | (1u << 24)) == 1);
    CHECK(audio_op == VIBE_AUDIO_PCM_PUSH && audio_b == 1u && audio_c == (96000u | (1u << 24)) &&
          audio_ptr == (const void *)(rw + X64_PAGE - 4) && audio_first_sample == -5678);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 2048u, 48000u) == 2048);
    CHECK(audio_ptr == (const void *)rw && audio_first_sample == 1234);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 1024u, 44100u | (1u << 24)) == 1024);

    unsigned pcm_big = rw + 16 * X64_PAGE;
    CHECK(x64_map(pcm_big, 4 * X64_PAGE, X64_READ));
    *(short *)pcm_big = 2222;
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, pcm_big, 4096u, 48000u | (1u << 24)) == 4096);
    CHECK(audio_ptr == (const void *)pcm_big && audio_first_sample == 2222);

    /* Op 7: VIBE_AUDIO_STOP */
    for (unsigned scope = 0; scope <= 3u; ++scope) {
        CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_STOP, scope, high, high) == 0);
        CHECK(audio_op == VIBE_AUDIO_STOP && audio_a == scope && !audio_b && !audio_c);
    }

    /* Invalid ops, out-of-range arguments, and faulting buffers must not reach callback. */
    unsigned accepted = audio_calls;
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_STOP + 1u, 0, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, 255u, 0, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, high + VIBE_AUDIO_INFO, 0, 0, 0) == -VIBE_EINVAL);

    /* Master bounds */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_MASTER, 101u, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_MASTER, high + 50u, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_MASTER, 50u, 2u, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_MASTER, 50u, high + 1u, 0) == -VIBE_EINVAL);

    /* Bus get/set/peak bounds */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_GET, VIBE_AUDIO_BUSES, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_GET, 255u, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_GET, high, 0, 0) == -VIBE_EINVAL);

    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, VIBE_AUDIO_BUSES, 50u, 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, high, 50u, 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, 0, 101u, 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, 0, 101u | (1u << 8) | (1u << 9), 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, 0, (1u << 10) | 50u, 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, 0, high | 50u, 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, 0, 50u, 201u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_SET, 0, 50u, high + 100u) == -VIBE_EINVAL);

    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_PEAK, VIBE_AUDIO_BUSES, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_PEAK, 254u, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_PEAK, 256u, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_PEAK, high, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_BUS_PEAK, high + 255u, 0, 0) == -VIBE_EINVAL);

    /* Synth bounds */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 4u, 440u | (50u << 16), 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, VIBE_AUDIO_BUSES << 8, 440u | (50u << 16), 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 4u << 16, 440u | (50u << 16), 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 1u << 24, 440u | (50u << 16), 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, high, 440u | (50u << 16), 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 0, 20001u | (50u << 16), 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 0, 440u | (101u << 16), 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 0, high | 440u, 100u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 0, 440u | (50u << 16), 5001u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_SYNTH, 0, 440u | (50u << 16), high + 100u) == -VIBE_EINVAL);

    /* PCM push bounds and EFAULT */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 0, 48000u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 4097u, 48000u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, high + 1u, 48000u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 1u, 3999u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 1u, 96001u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 1u, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 1u, (2u << 24) | 48000u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 1u, high | 48000u) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, 0, 1u, 48000u) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw + high, 1u, 48000u) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, ~0ull, 1u, 48000u) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw + X64_PAGE - 1, 1u, 48000u) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw + X64_PAGE - 2, 1u, 48000u | (1u << 24)) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, pcm_big + 2, 4096u, 48000u | (1u << 24)) == -VIBE_EFAULT);

    /* Stop bounds */
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_STOP, 4u, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_STOP, 255u, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_STOP, high, 0, 0) == -VIBE_EINVAL);

    CHECK(audio_calls == accepted);
}

static void check_slots(unsigned path, unsigned rw)
{
    /* Both tasks allocate the same virtual page but keep different data and
     * break positions. Only the first 4 MiB are needed for the tables and test pages. */
    unsigned base = rw + 2 * X64_PAGE;
    x64_heap_init(base);
    CHECK(invoke(VIBE_ALLOC, 1, 0, 0, 0) == base);
    *(char *)base = 'A';
    *(char *)(path + 1) = 'z';
    *(char *)rw = 'X';

    x64_select(1);
    CHECK(x64_offset == X64_SLOT_STRIDE);
    map_arena(X64_ARENA + x64_offset, 4 * 1024 * 1024);
    x64_reset();
    CHECK(invoke(VIBE_FILE_SIZE, path, 0, 0, 0) == -VIBE_EFAULT);
    CHECK(x64_map(X64_BASE, X64_PAGE, X64_READ));
    CHECK(x64_map(rw, X64_PAGE, X64_READ | X64_WRITE));
    char *p = (char *)(path + x64_offset), *dst = (char *)(rw + x64_offset);
    p[0] = '/'; p[1] = 'f'; p[2] = 0;
    CHECK(invoke(VIBE_READ_FILE, path, rw, 2, 0) == 2);
    CHECK(dst[0] == 'h' && dst[1] == 'i' && *(char *)rw == 'X');
    CHECK(invoke(VIBE_WRITE, 1, rw, 2, 0) == 2);
    CHECK(invoke(VIBE_WRITE, 1, rw + x64_offset, 2, 0) == -VIBE_EFAULT);
    services.save_file = save;
    CHECK(invoke(VIBE_SAVE_FILE, path, rw, 2, 0) == 2);
    dst[0] = 'x'; dst[1] = 0;
    CHECK(invoke(VIBE_CANVAS, VIBE_CANVAS_TEXT, 1, 2, rw) == 0 && text_length == 1);
    *(short *)dst = 7777;
    CHECK(invoke(VIBE_AUDIO, VIBE_AUDIO_PCM_PUSH, rw, 1u, 48000u) == 1);
    CHECK(audio_ptr == (const void *)dst && audio_first_sample == 7777);
    char *other = (char *)(base + x64_offset);
    other[0] = other[2 * X64_PAGE - 1] = 'B';
    x64_heap_init(base);
    CHECK(invoke(VIBE_ALLOC, 2 * X64_PAGE, 0, 0, 0) == base);
    CHECK(!other[0] && !other[2 * X64_PAGE - 1] && *(char *)base == 'A');
    other[X64_PAGE] = 'C';

    x64_select(0);
    CHECK(!x64_offset && invoke(VIBE_FILE_SIZE, path, 0, 0, 0) == -VIBE_ENOENT);
    CHECK(invoke(VIBE_ALLOC, 1, 0, 0, 0) == base + X64_PAGE);
    CHECK(other[X64_PAGE] == 'C');
    x64_select(1);
    CHECK(invoke(VIBE_ALLOC, 1, 0, 0, 0) == base + 2 * X64_PAGE);
    x64_select(0);
}

__attribute__((force_align_arg_pointer)) void _start(void)
{
    map_arena(X64_ARENA, X64_END - X64_ARENA);
    x64_select(0);
    x64_reset();
    unsigned ro = X64_BASE, rw = X64_BASE + 2 * X64_PAGE;
    unsigned path = ro + X64_PAGE - 3, guard = rw + X64_PAGE;
    CHECK(x64_map(ro, X64_PAGE, X64_READ | X64_EXEC));
    CHECK(x64_map(rw, X64_PAGE, X64_READ | X64_WRITE));
    char *p = (char *)path;
    p[0] = '/'; p[1] = 'f'; p[2] = 0;
    char *buf = (char *)rw;
    const u64 high = 1ull << 32;

    CHECK(invoke(VIBE_EXIT, high + 9, 0, 0, 0) == 9);
    CHECK(invoke(high + VIBE_EXIT, 0, 0, 0, 0) == -VIBE_ENOSYS);
    CHECK(invoke(VIBE_CLOCK_MS, 0, 0, 0, 0) == 0xfffffff1u);
    CHECK(invoke(VIBE_SLEEP, 0, 0, 0, 0) == 0);
    CHECK(invoke(VIBE_SLEEP, VIBE_SLEEP_MAX_MS, 0, 0, 0) == 0);
    CHECK(invoke(VIBE_SLEEP, VIBE_SLEEP_MAX_MS + 1u, 0, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_SLEEP, high + 1, 0, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_SLEEP, ~0ull, 0, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_FILE_SIZE, path, 0, 0, 0) == 0xffffffffu);
    CHECK(invoke(VIBE_READ_FILE, path, rw, 2, 0) == 2);
    CHECK(buf[0] == 'h' && buf[1] == 'i');
    CHECK(invoke(VIBE_WRITE, 1, rw, 2, 0) == 2);
    CHECK(invoke(VIBE_WRITE, 2, rw, 2, 0) == 2);
    CHECK(invoke(VIBE_WRITE, high + 1, rw, 2, 0) == -VIBE_EBADF);
    CHECK(invoke(VIBE_WRITE, 1, rw + high, 2, 0) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_WRITE, 1, guard - 1, 2, 0) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_WRITE, 1, rw, high + 2, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_WRITE, 1, 0, 0, 0) == 0 && writes == 4);
    CHECK(invoke(VIBE_SAVE_FILE, path, rw, 2, 0) == 2);
    CHECK(invoke(VIBE_SAVE_FILE, path, 0, 0, 0) == 0);
    CHECK(invoke(VIBE_SAVE_FILE, path, 0, 1, 0) == -VIBE_EFAULT && saved == 2);
    services.save_file = 0;
    CHECK(invoke(VIBE_SAVE_FILE, path, rw, 2, 0) == -VIBE_EACCES);

    /* No callback on an invalid buffer, size, offset, or pathname. */
    CHECK(invoke(VIBE_READ_FILE, path, ro, 2, 0) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_READ_FILE, path, guard - 1, 2, 0) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_READ_FILE, path, ~0ull, 2, 0) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_READ_FILE, path, rw, VIBE_IO_MAX + 1, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_READ_FILE, path + high, rw, 2, 0) == -VIBE_EFAULT);
    CHECK(invoke(VIBE_READ_FILE, path + 2, rw, 2, 0) == -VIBE_ENOENT);
    CHECK(invoke(VIBE_PREAD_FILE, path, rw, 1, high) == -VIBE_EINVAL);
    p[2] = 'x';
    CHECK(invoke(VIBE_READ_FILE, path, rw, 2, 0) == -VIBE_EFAULT);
    p[2] = 0;
    for (unsigned i = 0; i < VIBE_PATH_MAX; ++i) buf[i] = 'x';
    CHECK(invoke(VIBE_FILE_SIZE, rw, 0, 0, 0) == -VIBE_ENAMETOOLONG);
    CHECK(calls == 2);
    CHECK(invoke(VIBE_READ_FILE, path, rw, 1, 0) == -VIBE_ENOSPC);
    CHECK(invoke(VIBE_PREAD_FILE, path, rw, 2, 1) == 1 && buf[0] == 'i');
    CHECK(invoke(VIBE_PREAD_FILE, path, rw, 2, 2) == 0);
    buf[0] = '/'; buf[1] = 'f'; buf[2] = 0;
    CHECK(invoke(VIBE_READ_FILE, rw, rw, 2, 0) == 2 && buf[0] == 'h');

    unsigned heap = ELF64_HEAP_END - 2 * X64_PAGE;
    char *old = (char *)heap;
    old[0] = old[2 * X64_PAGE - 1] = 'x';
    x64_heap_init(heap);
    CHECK(invoke(VIBE_ALLOC, high, 0, 0, 0) == -VIBE_ENOMEM);
    CHECK(invoke(VIBE_ALLOC, 0, 0, 0, 0) == -VIBE_EINVAL);
    CHECK(invoke(VIBE_ALLOC, X64_PAGE + 1, 0, 0, 0) == heap);
    CHECK(x64_access(heap, 2 * X64_PAGE, X64_READ | X64_WRITE));
    CHECK(!x64_access(heap, 1, X64_EXEC));
    CHECK(!old[0] && !old[2 * X64_PAGE - 1]);
    CHECK(invoke(VIBE_ALLOC, 1, 0, 0, 0) == -VIBE_ENOMEM);
    CHECK(!x64_access(ELF64_HEAP_END, 1, X64_READ));
    x64_heap_init(ro);
    CHECK(invoke(VIBE_ALLOC, 1, 0, 0, 0) == -VIBE_ENOMEM && p[0] == '/');
    check_canvas(rw);
    check_audio(rw);
    check_slots(path, rw);
    finish(0);
}
