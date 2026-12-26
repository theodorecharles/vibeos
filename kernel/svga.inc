/* VMware SVGA II (PCI 15ad:0405), legacy framebuffer with a 2D command FIFO.
 * Register and packet layout: VMware's public svga_reg.h. The BIOS owns VGA
 * until we have negotiated ID 2. Rendering stays in the desktop backbuffer. */
enum {
    SV_ID = 0, SV_ENABLE = 1, SV_WIDTH = 2, SV_HEIGHT = 3,
    SV_MAX_WIDTH = 4, SV_MAX_HEIGHT = 5, SV_BPP = 7, SV_PITCH = 12,
    SV_FB_OFFSET = 14, SV_VRAM_SIZE = 15, SV_CAPS = 17, SV_MEM_SIZE = 19,
    SV_CONFIG_DONE = 20, SV_SYNC = 21, SV_BUSY = 22, SV_MEM_REGS = 30,
    SV_CAP_COPY = 2, SV_CAP_EXTENDED = 0x8000,
    SV_MIN = 0, SV_MAX = 1, SV_NEXT = 2, SV_STOP = 3, SV_FIFO_CAPS = 4,
    SV_FENCE = 6, SV_RESERVED = 14,
    SV_CAP_FENCE = 1, SV_CAP_RESERVE = 64,
    SV_CMD_UPDATE = 1, SV_CMD_COPY = 3, SV_CMD_FENCE = 30,
    SV_MAX_DAMAGE = 8
};

struct SvgaRect { int x, y, right, bottom; };

static struct {
    volatile u32 *fifo;
    u32 min, max, next, caps, fifo_caps, fence;
    u32 updates, copies, wraps;
    int enabled, failed, repair, copy_ready, probed, deferred;
    struct SvgaRect damage[SV_MAX_DAMAGE];
    int damage_count;
    struct { u16 x, y; } tiles[32];
    u32 tile_valid;
} svga;

static void svga_barrier(void)
{
    /* Order normal memory, frame and FIFO stores even on older x86 CPUs. */
    __asm__ volatile ("lock; addl $0, (%%esp)" : : : "memory", "cc");
}

static int svga_fail(void)
{
    svga_write(SV_CONFIG_DONE, 0);
    svga.enabled = 0;
    svga.failed = svga.repair = 1;
    frame_invalid = 1;
    damage_all();
    serial_puts("SVGA II FIFO stalled, using linear framebuffer\n");
    return 0;
}

static int svga_drain(void)
{
    svga_barrier();
    u32 last = svga.fifo[SV_STOP];
    svga_write(SV_SYNC, 1);
    u32 start = platform_ticks_ms();
    for (u32 i = 0; i < 50000 && platform_ticks_ms() - start < 50; i++) {
        if (svga_read(SV_BUSY)) continue;
        u32 stop = svga.fifo[SV_STOP];
        if (stop == svga.next) return 1;
        /* QEMU can end a bounded batch with BUSY clear and work left. */
        if (stop != last) {
            last = stop;
            svga_write(SV_SYNC, 1);
        }
    }
    return svga_fail();
}

/* Ring indices are byte offsets. Leave one word unused to distinguish empty
 * from full. Reserve whole packets on extended FIFOs. With a legacy device,
 * publish one word at a time so a VM snapshot can preserve partial packets. */
static int svga_packet(const u32 *packet, u32 words)
{
    volatile u32 *fifo = svga.fifo;
    u32 stop = fifo[SV_STOP], next = svga.next;
    if (stop < svga.min || stop >= svga.max || (stop & 3)) return svga_fail();
    u32 free = stop > next ? stop - next : (svga.max - next) + (stop - svga.min);
    if (words * 4 >= free && !svga_drain()) return 0;
    int reserve = svga.fifo_caps & SV_CAP_RESERVE;
    if (reserve) fifo[SV_RESERVED] = words * 4;
    for (u32 i = 0; i < words; i++) {
        fifo[next / 4] = packet[i];
        next += 4;
        if (next == svga.max) { next = svga.min; svga.wraps++; }
        if (!reserve) fifo[SV_NEXT] = next;
    }
    if (reserve) {
        svga_barrier();
        fifo[SV_NEXT] = next;
        fifo[SV_RESERVED] = 0;
    }
    svga.next = next;
    return 1;
}

static void svga_fifo_start(void)
{
    if (!svga.fifo || svga.failed) return;
    svga_write(SV_CONFIG_DONE, 0);
    svga.fifo[SV_MIN] = svga.min;
    svga.fifo[SV_MAX] = svga.max;
    svga.fifo[SV_NEXT] = svga.fifo[SV_STOP] = svga.next = svga.min;
    svga_barrier();
    svga_write(SV_CONFIG_DONE, 1);
    if (!(svga_read(SV_CONFIG_DONE) & 1)) return;
    svga.fifo_caps = (svga.caps & SV_CAP_EXTENDED) ? svga.fifo[SV_FIFO_CAPS] : 0;
    svga.fence = (svga.fifo_caps & SV_CAP_FENCE) ? svga.fifo[SV_FENCE] : 0;
    svga.damage_count = svga.tile_valid = 0;
    svga.copy_ready = svga.probed = 0;
    svga.enabled = 1;
    serial_puts("SVGA II FIFO: UPDATE");
    if (svga.caps & SV_CAP_COPY) serial_puts(" RECT_COPY");
    if (svga.fifo_caps & SV_CAP_FENCE) serial_puts(" FENCE");
    serial_puts("\n");
}

static int svga_program(u32 w, u32 h, u32 *pitch, u32 *offset)
{
    svga_write(SV_ENABLE, 0);
    svga_write(SV_WIDTH, w);
    svga_write(SV_HEIGHT, h);
    svga_write(SV_BPP, 32);
    svga_write(SV_ENABLE, 1);
    *pitch = svga_read(SV_PITCH);
    *offset = svga_read(SV_FB_OFFSET);
    u32 size = svga_read(SV_VRAM_SIZE);
    return svga_read(SV_WIDTH) == w && svga_read(SV_HEIGHT) == h &&
           svga_read(SV_BPP) == 32 && *pitch >= w * 4 && *pitch <= size / h &&
           *offset <= size - h * *pitch;
}

static int svga_mode(u32 w, u32 h, u32 *pitch, u32 *offset)
{
    svga.deferred = 0;
    if (w > svga_read(SV_MAX_WIDTH) || h > svga_read(SV_MAX_HEIGHT) ||
        w * h * 4 > svga_read(SV_VRAM_SIZE)) return 0;
    int was_enabled = svga_read(SV_ENABLE) & 1;
    if (svga.enabled) {
        if (!svga_drain()) return 0;
        svga_write(SV_CONFIG_DONE, 0);
        svga.enabled = 0;
    }
    if (!svga_program(w, h, pitch, offset)) {
        svga_write(SV_ENABLE, 0);
        if (was_enabled && svga_program(screen_w, screen_h, pitch, offset)) {
            screen_pitch = *pitch;
            framebuffer = (volatile u8 *)(display_base + *offset);
            svga_fifo_start();
        }
        frame_invalid = 1;
        return 0;
    }
    svga_fifo_start();
    return 1;
}

static void svga_detect(unsigned bdf)
{
    u32 io = pci_read32(bdf, 0x10), fb = pci_read32(bdf, 0x14);
    if (!(io & 1) || io < 5 || io > 0xffff || (fb & 7) || !(fb & ~15u)) return;
    svga_port = io & ~3u;
    display_base = fb & ~15u;
    pci_enable(bdf, 3);
    svga_write(SV_ID, 0x90000002u);
    if (svga_read(SV_ID) != 0x90000002u) return;
    display_device = DISPLAY_VMWARE;
    svga.caps = svga_read(SV_CAPS);
    u32 bar = pci_read32(bdf, 0x18), size = svga_read(SV_MEM_SIZE);
    if ((bar & 7) || !(bar & ~15u) || (size & 3) || size > 0x1000000 ||
        size > 0xffffffffu - (bar & ~15u)) return;
    u32 regs = svga.caps & SV_CAP_EXTENDED ? svga_read(SV_MEM_REGS) : 4;
    if (regs > size / 4 || (regs < 288 && (svga.caps & SV_CAP_EXTENDED)) ||
        size - regs * 4 < 10240) return;
    svga.fifo = (volatile u32 *)(bar & ~15u);
    svga.min = regs * 4; svga.max = size;
    /* QEMU's legacy adapter starts with a placeholder surface, which can
     * survive an unchanged 640x480 mode. Let the VBE desktop initialize
     * the console before enabling the FIFO in this particular case. */
    if (!(svga.caps & SV_CAP_EXTENDED) && !(svga_read(SV_ENABLE) & 1) &&
        svga_read(SV_WIDTH) == screen_w && svga_read(SV_HEIGHT) == screen_h) {
        svga.deferred = 1;
        return;
    }
    u32 pitch, offset;
    if (svga_mode(screen_w, screen_h, &pitch, &offset)) {
        screen_pitch = pitch;
        framebuffer = (volatile u8 *)(display_base + offset);
    }
}

static int svga_area(struct SvgaRect r)
{
    return (r.right - r.x) * (r.bottom - r.y);
}

/* Keep distant changes (especially old/new pointer locations) separate.
 * Combine tiles into runs and runs into rectangles if that saves pixels
 * or costs none. At capacity, expand the cheapest rectangle instead. */
static void svga_damage(int x, int y, int w, int h)
{
    struct SvgaRect r = {x < 0 ? 0 : x, y < 0 ? 0 : y, x + w, y + h};
    if (r.right > (int)screen_w) r.right = screen_w;
    if (r.bottom > (int)screen_h) r.bottom = screen_h;
    if (r.right <= r.x || r.bottom <= r.y) return;
    int best = 0, cost = MAX_SCREEN_W * MAX_SCREEN_H;
    struct SvgaRect expanded = r;
    for (int i = svga.damage_count - 1; i >= 0; --i) {
        struct SvgaRect a = svga.damage[i];
        struct SvgaRect both = {a.x < r.x ? a.x : r.x, a.y < r.y ? a.y : r.y,
            a.right > r.right ? a.right : r.right, a.bottom > r.bottom ? a.bottom : r.bottom};
        int extra = svga_area(both) - svga_area(a) - svga_area(r);
        if (extra <= 0) {
            r = both;
            svga.damage[i] = svga.damage[--svga.damage_count];
        } else if (extra < cost) {
            best = i; cost = extra; expanded = both;
        }
    }
    if (svga.damage_count < SV_MAX_DAMAGE) svga.damage[svga.damage_count++] = r;
    else svga.damage[best] = expanded;
}

static int svga_cursor_tile(int x, int y, int cx, int cy)
{
    return x + 32 > cx - 9 && x < cx + 13 && y + 32 > cy - 9 && y < cy + 17;
}

/* Some legacy devices (including QEMU's -vga vmware) report the new pitch
 * immediately, but continue blitting with the old console stride until the
 * next display refresh. Verify the last scanline reaches row zero before
 * letting the FIFO write into arbitrary rows. The probe's destination
 * cannot move with the stride and both touched pixels are restored. */
static int svga_copy_ready(void)
{
    if (svga.copy_ready) return 1;
    if (svga.probed) return 0;
    svga.probed = 1;
    volatile u32 *top = (volatile u32 *)framebuffer;
    volatile u32 *bottom = (volatile u32 *)(framebuffer + screen_pitch * (screen_h - 1));
    u32 old_top = *top, old_bottom = *bottom;
    *top = 0;
    *bottom = 0x001b2735;
    u32 probe[] = {SV_CMD_COPY, 0, screen_h - 1, 0, 0, 1, 1};
    svga_barrier();
    if (svga_packet(probe, 7) && svga_drain() && *top == 0x001b2735)
        svga.copy_ready = 1;
    *top = old_top;
    *bottom = old_bottom;
    svga_damage(0, 0, 1, screen_h);
    return svga.copy_ready;
}

/* Copy repeated tiles from an already uploaded tile in this batch. Never
 * source from an old frame or race the cursor's direct writes to VRAM. */
static int svga_blit(int x, int y, int w, int h)
{
    if (!svga.enabled) return 0;
    svga_damage(x, y, w, h);
    if (w != 32 || h != 32 || ((x | y) & 31) || !(svga.caps & SV_CAP_COPY) ||
        svga_cursor_tile(x, y, mouse_x, mouse_y) ||
        svga_cursor_tile(x, y, cursor_drawn_x, cursor_drawn_y) ||
        !svga_copy_ready()) return 0;
    /* The first pixel selects a candidate, including from other tile rows.
     * Verify every pixel before copying. Only CPU uploads seed the table. */
    const u32 *dst = backbuffer + y * screen_w + x;
    u32 slot = (*dst * 2654435761u) >> 27;
    if (svga.tile_valid & (1u << slot)) {
        int sx = svga.tiles[slot].x, sy = svga.tiles[slot].y;
        if (sy == y && sx == x) return 0;
        const u32 *src = backbuffer + sy * screen_w + sx;
        for (int row = 0; row < h; row++) {
            int offset = row * screen_w;
            for (int i = 0; i < w; i++) if (src[offset + i] != dst[offset + i]) goto upload;
        }
        u32 copy[] = {SV_CMD_COPY, sx, sy, x, y, w, h};
        if (!svga_packet(copy, 7)) return 0;
        svga.copies++;
        return 1;
    }
upload:
    svga.tile_valid |= 1u << slot;
    svga.tiles[slot].x = x; svga.tiles[slot].y = y;
    return 0;
}

static void svga_commit(void)
{
    svga.tile_valid = svga.probed = 0;
    svga_damage(cursor_drawn_x - 9, cursor_drawn_y - 9, 22, 26);
    if (!svga.damage_count) return;
    for (int i = 0; i < svga.damage_count; ++i) {
        struct SvgaRect r = svga.damage[i];
        u32 update[] = {SV_CMD_UPDATE, r.x, r.y, r.right - r.x, r.bottom - r.y};
        if (!svga_packet(update, 5)) return;
    }
    svga.damage_count = 0;
    if (svga.fifo_caps & SV_CAP_FENCE) {
        if (!++svga.fence) svga.fence = 1;
        u32 fence[] = {SV_CMD_FENCE, svga.fence};
        if (!svga_packet(fence, 2)) return;
    }
    if (!svga_drain()) return;
    if ((svga.fifo_caps & SV_CAP_FENCE) && svga.fifo[SV_FENCE] != svga.fence) {
        svga_fail();
        return;
    }
    svga.updates++;
}

static void draw_cursor(void);

static void svga_restore(void)
{
    present_rect(0, 0, screen_w, screen_h);
    if (!doom_is_running() || doom_windowed) draw_cursor();
}

static void svga_flush(void)
{
    if (svga.deferred && frame_count && platform_ticks_ms() >= 500) {
        u32 pitch, offset;
        if (svga_mode(screen_w, screen_h, &pitch, &offset)) {
            screen_pitch = pitch;
            framebuffer = (volatile u8 *)(display_base + offset);
            svga_restore();
        }
    }
    if (svga.enabled) svga_commit();
    if (svga.repair) {
        /* A stalled copy may have left both visible and shadow buffers
         * disagreeing. Restore the composed frame without the FIFO. */
        svga.repair = 0;
        svga_restore();
    }
}

static void svga_describe(void)
{
    if (!svga.enabled) {
        term_println("SVGA II linear framebuffer");
        return;
    }
    char line[96] = "SVGA II 2D FIFO updates: ";
    append_u32(line, sizeof(line), svga.updates);
    append_str(line, sizeof(line), ", tile copies: ");
    append_u32(line, sizeof(line), svga.copies);
    append_str(line, sizeof(line), ", wraps: ");
    append_u32(line, sizeof(line), svga.wraps);
    if (svga.fifo_caps & SV_CAP_FENCE) append_str(line, sizeof(line), ", fenced");
    term_println(line);
}
