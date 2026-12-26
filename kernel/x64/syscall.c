#include "syscall.h"
#include "elf.h"

typedef unsigned long long u64;
static unsigned heap_next[2];

/* The two processes share virtual addresses. Only translate checked virtual
 * addresses, and only for dereferences by the kernel while paging is off. */
static void *physical(unsigned addr)
{
    return (void *)(unsigned long)(addr + x64_offset);
}

void x64_heap_init(unsigned first_free_page)
{
    unsigned slot = x64_offset != 0;
    heap_next[slot] = 0;
    if (first_free_page >= X64_BASE && first_free_page < ELF64_HEAP_END &&
        !(first_free_page & (X64_PAGE - 1u)))
        heap_next[slot] = first_free_page;
}

static int alloc_pages(u64 bytes)
{
    unsigned slot = x64_offset != 0;
    unsigned addr = heap_next[slot];
    if (!bytes) return -VIBE_EINVAL;
    if (!addr || bytes > ELF64_HEAP_END - addr) return -VIBE_ENOMEM;
    unsigned len = ((unsigned)bytes + X64_PAGE - 1u) & ~(X64_PAGE - 1u);
    if (!x64_map(addr, len, X64_READ | X64_WRITE)) return -VIBE_ENOMEM;

    /* Page tables are live only on reentry. Clear previous user data first. */
    unsigned *p = physical(addr);
    for (unsigned i = 0; i < len / sizeof(*p); ++i) p[i] = 0;
    heap_next[slot] += len;
    return (int)addr;
}

/* Check the full register before narrowing it for the i386 kernel. */
static unsigned char *user_buffer(u64 addr, unsigned len, unsigned flags)
{
    if (addr < X64_BASE || addr >= X64_END || len > X64_END - addr ||
        !x64_access((unsigned)addr, len, flags))
        return 0;
    return physical((unsigned)addr);
}

static int copy_string(char *out, unsigned capacity, u64 addr)
{
    /* A valid string may end on the very last byte of a readable page. */
    for (unsigned n = 0; n < capacity;) {
        unsigned chunk = X64_PAGE - ((unsigned)addr & (X64_PAGE - 1u));
        if (chunk > capacity - n) chunk = capacity - n;
        const unsigned char *src = user_buffer(addr, chunk, X64_READ);
        if (!src) return -VIBE_EFAULT;
        for (unsigned i = 0; i < chunk; ++i) {
            out[n] = (char)src[i];
            if (!out[n]) return 0;
            ++n;
        }
        addr += chunk;
    }
    return -VIBE_ENAMETOOLONG;
}

static long long file_call(const struct X64Context *t, const struct X64Services *s)
{
    char path[VIBE_PATH_MAX];
    int result = copy_string(path, sizeof(path), t->rdi);
    if (result) return result;
    if (!path[0]) return -VIBE_ENOENT;
    if (t->rax == VIBE_FILE_SIZE)
        return s->read_file ? s->read_file(VIBE_FILE_SIZE, path, 0, 0, 0) : -VIBE_ENOSYS;

    if (t->rdx > VIBE_IO_MAX) return -VIBE_EINVAL;
    unsigned len = (unsigned)t->rdx;
    unsigned flags = t->rax == VIBE_SAVE_FILE ? X64_READ : X64_WRITE;
    unsigned char *data = len ? user_buffer(t->rsi, len, flags) : 0;
    if (len && !data) return -VIBE_EFAULT;
    if (t->rax == VIBE_SAVE_FILE)
        return s->save_file ? s->save_file(path, data, len) : -VIBE_EACCES;

    unsigned offset = 0;
    if (t->rax == VIBE_PREAD_FILE) {
        if (t->rcx > 0xffffffffu) return -VIBE_EINVAL;
        offset = (unsigned)t->rcx;
    }
    return s->read_file ? s->read_file((unsigned)t->rax, path, data, len, offset)
                        : -VIBE_ENOSYS;
}

static int canvas_text(const struct X64Services *s, unsigned op, unsigned a,
                       unsigned b, u64 address)
{
    char text[VIBE_CANVAS_TEXT_MAX + 1];
    int result = copy_string(text, sizeof(text), address);
    if (result) return result;
    for (unsigned i = 0; text[i]; ++i)
        if ((unsigned char)text[i] < 32 || (unsigned char)text[i] > 126)
            return -VIBE_EINVAL;
    return s->canvas(op, a, b, 0, text);
}

static int canvas(const struct X64Context *t, const struct X64Services *s)
{
    if (!s->canvas) return -VIBE_ENOSYS;
    if (t->rdi > VIBE_CANVAS_BLIT) return -VIBE_EINVAL;
    unsigned op = (unsigned)t->rdi;
    if (op == VIBE_CANVAS_BLIT) {
        if (t->rsi > 0xffffffffu || t->rdx > 0xffffffffu) return -VIBE_EINVAL;
        unsigned x = (unsigned)t->rsi & 0xffffu;
        unsigned y = (unsigned)t->rsi >> 16;
        unsigned w = (unsigned)t->rdx & 0xffffu;
        unsigned h = (unsigned)t->rdx >> 16;
        if (!w || !h || w > 640u || h > 360u || x > 640u - w || y > 360u - h)
            return -VIBE_EINVAL;
        unsigned bytes = w * h * 4u;
        const unsigned char *src = user_buffer(t->rcx, bytes, X64_READ);
        if (!src) return -VIBE_EFAULT;
        return s->canvas(op, (unsigned)t->rsi, (unsigned)t->rdx, 0, (const char *)src);
    }
    if (op >= VIBE_UI_BEGIN) {
        unsigned value = 0;
        if (op >= VIBE_UI_CHECK && op <= VIBE_UI_ROW) {
            if (t->rsi > 0xffffffffu) return -VIBE_EINVAL;
            value = (unsigned)t->rsi;
        }
        if (op <= VIBE_UI_SLIDER) return canvas_text(s, op, value, 0, t->rcx);
        return s->canvas(op, value, 0, 0, 0);
    }
    if (op == VIBE_CANVAS_COLOR) {
        if (t->rsi > 0xffffffu) return -VIBE_EINVAL;
        return s->canvas(op, (unsigned)t->rsi, 0, 0, 0);
    }
    if (op == VIBE_CANVAS_OPEN || op >= VIBE_CANVAS_SHOW)
        return s->canvas(op, 0, 0, 0, 0);
    if (t->rsi > 0xffffu || t->rdx > 0xffffu) return -VIBE_EINVAL;
    unsigned x = (unsigned)t->rsi, y = (unsigned)t->rdx;
    if (op == VIBE_CANVAS_TEXT) return canvas_text(s, op, x, y, t->rcx);
    /* A rectangle packs two 16-bit sizes, a circle has just one radius. */
    if (t->rcx > (op == VIBE_CANVAS_RECT ? 0xffffffffu : 0xffffu))
        return -VIBE_EINVAL;
    return s->canvas(op, x, y, (unsigned)t->rcx, 0);
}

static int audio(const struct X64Context *t, const struct X64Services *s)
{
    if (!s->audio) return -VIBE_ENOSYS;
    if (t->rdi > VIBE_AUDIO_STOP) return -VIBE_EINVAL;
    unsigned op = (unsigned)t->rdi;
    switch (op) {
    case VIBE_AUDIO_INFO:
        return s->audio(op, 0, 0, 0, 0);
    case VIBE_AUDIO_MASTER:
        if (t->rsi > 100u || t->rdx > 1u) return -VIBE_EINVAL;
        return s->audio(op, (unsigned)t->rsi, (unsigned)t->rdx, 0, 0);
    case VIBE_AUDIO_BUS_GET:
        if (t->rsi >= VIBE_AUDIO_BUSES) return -VIBE_EINVAL;
        return s->audio(op, (unsigned)t->rsi, 0, 0, 0);
    case VIBE_AUDIO_BUS_SET:
        if (t->rsi >= VIBE_AUDIO_BUSES || t->rdx > 0x3ffu ||
            (t->rdx & 0xffu) > 100u || t->rcx > 200u)
            return -VIBE_EINVAL;
        return s->audio(op, (unsigned)t->rsi, (unsigned)t->rdx, (unsigned)t->rcx, 0);
    case VIBE_AUDIO_BUS_PEAK:
        if (t->rsi >= VIBE_AUDIO_BUSES && t->rsi != 255u) return -VIBE_EINVAL;
        return s->audio(op, (unsigned)t->rsi, 0, 0, 0);
    case VIBE_AUDIO_SYNTH: {
        if (t->rsi > 0xffffffu || t->rdx > 0xffffffffu || t->rcx > 5000u)
            return -VIBE_EINVAL;
        unsigned a = (unsigned)t->rsi;
        unsigned b = (unsigned)t->rdx;
        unsigned voice = a & 0xffu;
        unsigned bus = (a >> 8) & 0xffu;
        unsigned wave = (a >> 16) & 0xffu;
        unsigned freq = b & 0xffffu;
        unsigned vol = (b >> 16) & 0xffffu;
        if (voice >= 4u || bus >= VIBE_AUDIO_BUSES || wave >= 4u ||
            freq > 20000u || vol > 100u)
            return -VIBE_EINVAL;
        return s->audio(op, a, b, (unsigned)t->rcx, 0);
    }
    case VIBE_AUDIO_PCM_PUSH: {
        if (!t->rdx || t->rdx > 4096u || t->rcx > 0x1ffffffu)
            return -VIBE_EINVAL;
        unsigned frames = (unsigned)t->rdx;
        unsigned c = (unsigned)t->rcx;
        unsigned rate = c & 0xffffffu;
        unsigned stereo = (c >> 24) & 1u;
        if (rate < 4000u || rate > 96000u) return -VIBE_EINVAL;
        unsigned bytes = frames * (stereo ? 4u : 2u);
        const unsigned char *src = user_buffer(t->rsi, bytes, X64_READ);
        if (!src) return -VIBE_EFAULT;
        return s->audio(op, 0, frames, c, src);
    }
    case VIBE_AUDIO_STOP:
        if (t->rsi > 3u) return -VIBE_EINVAL;
        return s->audio(op, (unsigned)t->rsi, 0, 0, 0);
    default:
        return -VIBE_EINVAL;
    }
}

static long long call(const struct X64Context *t, const struct X64Services *s)
{
    switch (t->rax) {
    case VIBE_WRITE: {
        if (t->rdi != 1 && t->rdi != 2) return -VIBE_EBADF;
        if (!s->putc) return -VIBE_ENOSYS;
        if (t->rdx > VIBE_IO_MAX) return -VIBE_EINVAL;
        if (!t->rdx) return 0;
        const unsigned char *src = user_buffer(t->rsi, (unsigned)t->rdx, X64_READ);
        if (!src) return -VIBE_EFAULT;
        for (unsigned i = 0; i < t->rdx; ++i) s->putc((char)src[i]);
        return (long long)t->rdx;
    }
    case VIBE_CLOCK_MS:
        if (!s->clock_ms) return -VIBE_ENOSYS;
        return s->clock_ms();
    case VIBE_SLEEP:
        /* native_poll schedules the wakeup after a successful return. */
        return t->rdi <= VIBE_SLEEP_MAX_MS ? 0 : -VIBE_EINVAL;
    case VIBE_ALLOC:
        return alloc_pages(t->rdi);
    case VIBE_CANVAS:
        return canvas(t, s);
    case VIBE_AUDIO:
        return audio(t, s);
    case VIBE_READ_FILE:
    case VIBE_PREAD_FILE:
    case VIBE_FILE_SIZE:
    case VIBE_SAVE_FILE:
        return file_call(t, s);
    default:
        return -VIBE_ENOSYS;
    }
}

int x64_dispatch(struct X64Context *trap, const struct X64Services *services)
{
    if (trap->rax == VIBE_EXIT) {
        trap->rax = (unsigned)trap->rdi;
        return 1;
    }
    trap->rax = (u64)call(trap, services);
    return 0;
}
