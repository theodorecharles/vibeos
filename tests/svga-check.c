/* Exercise the extended FIFO protocol absent from QEMU's legacy adapter.
 * Freestanding i386 harness. SYNC deliberately consumes one packet at a
 * time to exercise partial drains even after BUSY clears. */
typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

enum { MAX_SCREEN_W = 1920, MAX_SCREEN_H = 1080, DISPLAY_VMWARE = 1 };
enum { WIDTH = 96, HEIGHT = 96 };
static u32 screen_w = WIDTH, screen_h = HEIGHT, screen_pitch = WIDTH * 4;
static u32 frame_count = 1;
static u32 backbuffer[WIDTH * HEIGHT];
static u32 front[WIDTH * HEIGHT] __attribute__((aligned(16)));
static u8 updated[WIDTH * HEIGHT];
static unsigned packets, pixels;
static u32 fifo[4096] __attribute__((aligned(16)));
static u32 reg[64];
static volatile u8 *framebuffer = (volatile u8 *)front;
static u32 display_base, display_device;
static u16 svga_port;
static int doom_windowed, frame_invalid, mouse_x = 84, mouse_y = 16;
static int cursor_drawn_x = 84, cursor_drawn_y = 16;
static int damage_count, repairs, cursors, stuck, stale;

static void check(int condition, int code)
{
    if (!condition) {
        __asm__ volatile ("int $0x80" : : "a"(1), "b"(code));
        __builtin_unreachable();
    }
}

static void damage_all(void) { damage_count++; }
static void serial_puts(const char *s) { (void)s; }
static void term_println(const char *s) { (void)s; }
static void append_u32(char *out, int n, u32 v) { (void)out; (void)n; (void)v; }
static void append_str(char *out, int n, const char *s) { (void)out; (void)n; (void)s; }
static u32 platform_ticks_ms(void) { return 1000; }
static int doom_is_running(void) { return 0; }
static void draw_cursor(void) { cursors++; }
static void present_rect(int x, int y, int w, int h)
{
    check(!x && !y && w == WIDTH && h == HEIGHT, 10);
    repairs++;
}
static void pci_enable(unsigned bdf, unsigned bits) { check(bdf == 1 && bits == 3, 11); }
static u32 pci_read32(unsigned bdf, unsigned offset)
{
    check(bdf == 1, 12);
    return offset == 0x10 ? 0xc051 : offset == 0x14 ? (u32)front : (u32)fifo;
}
static void svga_write(u32 i, u32 value);
static u32 svga_read(u32 i) { return reg[i]; }
#include "../kernel/svga.inc"

static u32 consume(void)
{
    check(fifo[SV_STOP] != fifo[SV_NEXT], 13);
    u32 data = fifo[fifo[SV_STOP] / 4];
    fifo[SV_STOP] += 4;
    if (fifo[SV_STOP] == fifo[SV_MAX]) fifo[SV_STOP] = fifo[SV_MIN];
    return data;
}

static void svga_write(u32 i, u32 value)
{
    reg[i] = value;
    if (i != SV_SYNC) return;
    check(!fifo[SV_RESERVED], 14);
    reg[SV_BUSY] = stuck;
    if (stuck || fifo[SV_STOP] == fifo[SV_NEXT]) return;
    switch (consume()) {
    case SV_CMD_COPY: {
        unsigned x = consume(), y = consume(), dx = consume(), dy = consume();
        unsigned w = consume(), h = consume();
        check(x + w <= WIDTH && dx + w <= WIDTH && y + h <= HEIGHT && dy + h <= HEIGHT, 15);
        if (!stale) {
            for (unsigned j = 0; j < h; j++) for (unsigned k = 0; k < w; k++)
                front[(dy + j) * WIDTH + dx + k] = front[(y + j) * WIDTH + x + k];
        }
        break;
    }
    case SV_CMD_UPDATE: {
        unsigned x = consume(), y = consume(), w = consume(), h = consume();
        check(w && h && x + w <= WIDTH && y + h <= HEIGHT, 17);
        packets++;
        pixels += w * h;
        for (unsigned j = 0; j < h; j++) for (unsigned k = 0; k < w; k++)
            updated[(y + j) * WIDTH + x + k] = 1;
        break;
    }
    case SV_CMD_FENCE:
        fifo[SV_FENCE] = consume();
        break;
    default:
        check(0, 16);
    }
}

static void reset_updates(void)
{
    pixels = packets = 0;
    for (unsigned i = 0; i < WIDTH * HEIGHT; ++i) updated[i] = 0;
}

static void check_damage(void)
{
    /* Move from corner to corner. Only the visible parts of the old and
     * new cursor rectangles need to be presented, under a single fence. */
    reset_updates();
    u32 fence = fifo[SV_FENCE];
    svga_damage(-9, -9, 22, 26);
    mouse_x = cursor_drawn_x = WIDTH - 1;
    mouse_y = cursor_drawn_y = HEIGHT - 1;
    svga_flush();
    check(packets == 2 && pixels == 13 * 17 + 10 * 10 && fifo[SV_FENCE] == fence + 1, 18);
    check(updated[0] && updated[WIDTH * HEIGHT - 1] && !updated[48 * WIDTH + 48], 19);

    /* Fragmentation exceeding the packet limit must never lose pixels. */
    reset_updates();
    for (int i = 0; i < 24; i++) svga_damage(4 + i % 8 * 12, 4 + i / 8 * 24, 1, 1);
    svga_flush();
    check(packets <= SV_MAX_DAMAGE && updated[WIDTH * HEIGHT - 1], 20);
    for (int i = 0; i < 24; i++) check(updated[(4 + i / 8 * 24) * WIDTH + 4 + i % 8 * 12], 21);

    reset_updates();
    for (int y = 0; y < HEIGHT; y += 32) for (int x = 0; x < WIDTH; x += 32)
        svga_damage(x, y, 32, 32);
    svga_flush();
    check(packets == 1 && pixels == WIDTH * HEIGHT, 22);
}

static int paint_tile(int x, int y, u32 color, int different_last_pixel)
{
    for (int j = 0; j < 32; j++) for (int i = 0; i < 32; i++)
        backbuffer[(y + j) * WIDTH + x + i] = color + i;
    backbuffer[(y + 31) * WIDTH + x + 31] += different_last_pixel;
    if (svga_blit(x, y, 32, 32)) return 1;
    for (int j = 0; j < 32; j++) for (int i = 0; i < 32; i++) {
        int pos = (y + j) * WIDTH + x + i;
        front[pos] = backbuffer[pos];
    }
    return 0;
}

static void check_tiles(void)
{
    check(!paint_tile(0, 0, 1, 0) && !paint_tile(32, 0, 2, 0), 23);
    check(paint_tile(64, 0, 1, 0) && paint_tile(0, 32, 1, 0), 24);
    /* Same first pixel, different last pixel. Only the exact match copies. */
    check(!paint_tile(32, 32, 1, 1) && paint_tile(64, 32, 1, 1), 25);
    svga_flush();
    /* Neither stale frames nor the old/new cursor areas are eligible. */
    mouse_x = 44; mouse_y = 76;
    check(!paint_tile(0, 64, 1, 1), 26);
    check(!paint_tile(32, 64, 1, 1) && !paint_tile(64, 64, 1, 1), 27);
    svga_flush();
    for (unsigned i = 0; i < WIDTH * HEIGHT; i++) check(backbuffer[i] == front[i], 28);
}

/* Freestanding process entry has no return address on the i386 stack. */
__attribute__((force_align_arg_pointer)) void _start(void)
{
    reg[SV_CAPS] = SV_CAP_EXTENDED | SV_CAP_COPY;
    reg[SV_MEM_SIZE] = sizeof(fifo);
    reg[SV_MEM_REGS] = 291;
    reg[SV_MAX_WIDTH] = MAX_SCREEN_W;
    reg[SV_MAX_HEIGHT] = MAX_SCREEN_H;
    reg[SV_PITCH] = screen_pitch;
    reg[SV_VRAM_SIZE] = sizeof(front);
    fifo[SV_FIFO_CAPS] = SV_CAP_FENCE | SV_CAP_RESERVE;
    fifo[SV_FENCE] = ~0u;
    svga_detect(1);
    check(svga.enabled && svga.min == 291 * 4, 1);
    for (unsigned y = 0; y < 32; y++) for (unsigned x = 0; x < 32; x++) {
        unsigned pos = y * WIDTH + x;
        front[pos] = backbuffer[pos] = backbuffer[pos + 32] = 0xabc000 + x;
    }
    /* Ignore the first probe to model a pending mode switch. */
    stale = 1;
    check(!svga_blit(0, 0, 32, 32) && !svga_blit(32, 0, 32, 32), 2);
    svga_flush();
    check(fifo[SV_FENCE] == 1 && !svga.copies, 3);
    stale = 0;
    for (unsigned i = 0; i < 1000; i++) {
        check(!svga_blit(0, 0, 32, 32) && svga_blit(32, 0, 32, 32), 4);
        svga_flush();
        check(fifo[SV_FENCE] == i + 2 && svga.enabled, 5);
    }
    check(svga.wraps >= 3 && svga.updates == 1001 && svga.copies == 1000, 6);
    for (unsigned i = 0; i < WIDTH * HEIGHT; i++) check(backbuffer[i] == front[i], 7);
    check_damage();
    check_tiles();

    /* Failure has to be bounded even before the timer starts ticking. */
    stuck = 1;
    svga_flush();
    check(!svga.enabled && svga.failed && damage_count == 1 && frame_invalid, 8);
    svga_flush();
    check(!reg[SV_CONFIG_DONE] && repairs == 1 && cursors == 1, 9);
    __asm__ volatile ("int $0x80" : : "a"(1), "b"(0));
    __builtin_unreachable();
}
