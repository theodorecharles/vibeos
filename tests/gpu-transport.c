/* Booted by scripts/test-gpu-transport.py in place of the desktop. */
#include "transport.h"

static void log_line(const char *s)
{
    while (*s) __asm__ volatile ("outb %b0,$0xe9" :: "a"(*s++));
    __asm__ volatile ("outb %b0,$0xe9" :: "a"('\n'));
}

static void stop(const char *s)
{
    log_line(s);
    for (;;) __asm__ volatile ("hlt");
}

#define CHECK(expr) do { if (!(expr)) { log_line(vgpu_error()); stop("FAIL " #expr); } } while (0)

/* No interrupts needed. The test runner provides a wall-clock timeout. */
unsigned platform_ticks_ms(void) { return 0; }
void timer_interrupt(void) {}
void kernel_fault(void) { stop("FAIL exception"); }

void kmain(void)
{
    unsigned display[6] = {0x100}, reply[102];
    if (!vgpu_init()) stop(vgpu_error());
    int gl = vgpu_virgl();

    /* Out-of-range buffers must never reach DMA or break the next submit. */
    CHECK(!vgpu_command(display, sizeof(display) - 1, reply, sizeof(reply)));
    CHECK(!vgpu_command(display, VGPU_REQUEST_MAX + 1, reply, sizeof(reply)));
    CHECK(!vgpu_command(display, sizeof(display), reply, VGPU_RESPONSE_MAX + 1));

    /* Issue GET_DISPLAY_INFO across a 16-bit queue index rollover. */
    for (unsigned i = 0; i < 65538; ++i) {
        CHECK(vgpu_command(display, sizeof(display), reply, sizeof(reply)) == sizeof(reply));
        CHECK(reply[0] == 0x1101 && reply[8] && reply[9]);
    }
    vgpu_reset();
    CHECK(!vgpu_command(display, sizeof(display), reply, sizeof(reply)));
    CHECK(vgpu_init() && vgpu_virgl() == gl);
    if (gl) {
        unsigned capset[8] = {0x108};  /* GET_CAPSET_INFO */
        CHECK(vgpu_command(capset, sizeof(capset), reply, sizeof(reply)) == 40);
        CHECK(reply[0] == 0x1102 && reply[6] == 1 && reply[8]);
    }

    /* Distinguish top, bottom and hotspot column at the host display. */
    static unsigned pixels[64 * 64];
    for (unsigned i = 0; i < 64; ++i) {
        pixels[i] = 0xffff0000;
        pixels[63 * 64 + i] = 0xff00ff00;
    }
    for (unsigned i = 0; i < 64; ++i) pixels[i * 64 + 9] = 0xff0000ff;
    CHECK(!vgpu_cursor(40, 80, 1, 0));
    CHECK(vgpu_cursor(40, 80, 1, pixels));
    for (unsigned i = 0; i < 1024; ++i) CHECK(vgpu_cursor(40 + i, 80, 1, 0));
    CHECK(vgpu_cursor(0, 0, 0, 0));
    CHECK(vgpu_cursor(100, 60, 1, 0));
    stop(gl ? "PASS VirGL" : "PASS 2D");
}
