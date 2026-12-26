/* Virtio 1.3 sections 2.7, 3.1, 4.1 and 5.7. Modern PCI MMIO only.
 * Guest kernel pointers below 4 GiB are identity-mapped physical addresses. */
#include "transport.h"
#include "../pci.h"

extern unsigned platform_ticks_ms(void);

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned u32;

enum { ACKNOWLEDGE = 1, DRIVER = 2, DRIVER_OK = 4, FEATURES_OK = 8,
       NEEDS_RESET = 64, FAILED = 128 };
enum { CAP_COMMON = 1, CAP_NOTIFY = 2, CTRL_HDR_SIZE = 24 };

/* Access each register at its specified width, including 64-bit DMA
 * addresses which are pairs of 32-bit registers. */
struct common_cfg {
    u32 device_select, device_features, driver_select, driver_features;
    u16 msix, queues;
    u8 status, generation;
    u16 select, size, vector, enable, notify_offset;
    u32 desc_lo, desc_hi, avail_lo, avail_hi, used_lo, used_hi;
};
_Static_assert(sizeof(struct common_cfg) == 56, "virtio common registers");

struct notify_cap {
    u32 base, length, multiplier;
};

/* One in-flight command, two chained descriptors. The queue indices are
 * free-running u16 counters, independent of the two physical ring slots. */
struct descriptor { u32 lo, hi, length; u16 flags, next; };
struct used_entry { u32 id, length; };
struct queue {
    struct descriptor desc[2] __attribute__((aligned(16)));
    struct { u16 flags, index, ring[2], used_event; } avail;
    volatile struct {
        u16 flags, index;
        struct used_entry ring[2];
        u16 avail_event;
    } used;
    volatile u16 *doorbell;
};
static struct queue control, cursor;
static int cursor_ready, cursor_visible;

/* Even if a device stalls past the timeout, it has no DMA pointers into
 * a caller's stack. Keep these buffers reserved until reset completes. */
static u8 request[VGPU_REQUEST_MAX] __attribute__((aligned(16)));
static u8 response[VGPU_RESPONSE_MAX] __attribute__((aligned(16)));
static volatile struct common_cfg *cfg;
static int virgl;
static const char *error = "virtio-gpu not initialized";

static inline void dma_barrier(void)
{
    /* Full CPU + compiler barrier without requiring SSE2. */
    __asm__ volatile ("lock; orl $0,(%%esp)" ::: "cc", "memory");
}

static inline void copy(void *to, const void *from, unsigned bytes)
{
    __asm__ volatile ("rep movsb" : "+D"(to), "+S"(from), "+c"(bytes) :: "memory");
}

static int is_gpu(unsigned id, unsigned class_subclass)
{
    (void)class_subclass;
    return id == 0x10501af4;  /* 0x1040 + virtio device id 16 */
}

static u32 bar_address(unsigned bdf, unsigned bar)
{
    if (bar >= 6) return 0;
    unsigned reg = 0x10 + 4 * bar;
    u32 value = pci_read32(bdf, reg);
    if (value & 3) return 0;  /* I/O or reserved BAR type */
    if ((value & 4) && (bar == 5 || pci_read32(bdf, reg + 4))) return 0;
    return value & ~15u;
}

static int capabilities(unsigned bdf, struct notify_cap *notify)
{
    if (!(pci_read32(bdf, 4) & (1u << 20))) return 0;
    unsigned next = pci_read32(bdf, 0x34) & 0xfc;
    for (unsigned limit = 48; next >= 0x40 && limit; --limit) {
        unsigned cap = next;
        u32 hdr = pci_read32(bdf, cap);
        next = (hdr >> 8) & 0xfc;
        unsigned type = hdr >> 24, size = (hdr >> 16) & 255;
        if ((hdr & 255) != 9 || size < 16 || cap + size > 256) continue;
        if (type != CAP_COMMON && type != CAP_NOTIFY) continue;
        u32 base = bar_address(bdf, pci_read32(bdf, cap + 4) & 255);
        u32 offset = pci_read32(bdf, cap + 8);
        u32 length = pci_read32(bdf, cap + 12);
        if (!base || !length || offset > ~base || length - 1 > ~(base + offset)) continue;
        base += offset;
        if (type == CAP_COMMON && !cfg && length >= sizeof(*cfg) && !(base & 3))
            cfg = (volatile struct common_cfg *)base;
        if (type == CAP_NOTIFY && !notify->base && size >= 20 && length >= 2 && !(base & 1)) {
            notify->base = base;
            notify->length = length;
            notify->multiplier = pci_read32(bdf, cap + 16);
        }
    }
    return cfg && notify->base;
}

static int reset_device(void)
{
    cfg->status = 0;
    unsigned start = platform_ticks_ms();
    for (unsigned i = 0; i < 100000; ++i) {
        if (!cfg->status) return 1;
        if (platform_ticks_ms() - start >= 500) break;
        __asm__ volatile ("pause");
    }
    error = "virtio-gpu reset timed out";
    return 0;
}

void vgpu_reset(void)
{
    control.doorbell = cursor.doorbell = 0;
    cursor_ready = cursor_visible = 0;
    virgl = 0;
    if (cfg) reset_device();
    cfg = 0;
}

static int fail(const char *reason)
{
    error = reason;
    if (cfg) cfg->status |= FAILED;
    vgpu_reset();
    return 0;
}

static int setup_queue(struct queue *q, unsigned index, const struct notify_cap *notify)
{
    if (cfg->queues <= index) return 0;
    cfg->select = index;
    if (cfg->enable || cfg->size < 2) return 0;
    cfg->size = 2;
    if (cfg->size != 2) return 0;
    u32 off = cfg->notify_offset;
    if ((notify->multiplier & 1) || (off && notify->multiplier > (notify->length - 2) / off))
        return 0;

    q->avail.flags = 1;  /* VIRTQ_AVAIL_F_NO_INTERRUPT */
    q->avail.index = 0;
    q->avail.ring[0] = q->avail.ring[1] = 0;
    q->used.index = 0;
    q->used.flags = 0;
    cfg->desc_lo = (u32)q->desc;
    cfg->desc_hi = 0;
    cfg->avail_lo = (u32)&q->avail;
    cfg->avail_hi = 0;
    cfg->used_lo = (u32)&q->used;
    cfg->used_hi = 0;
    dma_barrier();
    cfg->enable = 1;
    if (!cfg->enable) return 0;
    q->doorbell = (volatile u16 *)(notify->base + off * notify->multiplier);
    return 1;
}

int vgpu_init(void)
{
    if (control.doorbell) return 1;
    int bdf = pci_find_device(is_gpu);
    if (bdf < 0) return fail("no virtio-gpu PCI device");
    struct notify_cap notify = {0};
    if (!capabilities(bdf, &notify)) {
        cfg = 0;  /* Memory decoding isn't enabled yet. */
        return fail("virtio-gpu requires 32-bit addressable PCI MMIO");
    }

    pci_enable(bdf, 0x406);  /* memory, bus mastering, INTx disabled */
    if (!reset_device()) {
        cfg = 0;
        return 0;
    }
    cfg->status = ACKNOWLEDGE;
    cfg->status = ACKNOWLEDGE | DRIVER;
    cfg->device_select = 1;
    if (!(cfg->device_features & 1)) return fail("virtio-gpu lacks VERSION_1");
    cfg->device_select = 0;
    u32 low = cfg->device_features & 1;  /* VIRTIO_GPU_F_VIRGL */
    cfg->driver_select = 0;
    cfg->driver_features = low;
    cfg->driver_select = 1;
    cfg->driver_features = 1;  /* VIRTIO_F_VERSION_1 */
    cfg->status |= FEATURES_OK;
    if (!(cfg->status & FEATURES_OK)) return fail("virtio-gpu rejected features");

    if (!setup_queue(&control, 0, &notify)) return fail("virtio-gpu controlq unavailable");
    setup_queue(&cursor, 1, &notify);  /* optional hardware pointer */
    cfg->status |= DRIVER_OK;
    if ((cfg->status & (DRIVER_OK | NEEDS_RESET | FAILED)) != DRIVER_OK)
        return fail("virtio-gpu failed to start");

    virgl = low;
    error = "none";
    return 1;
}

int vgpu_virgl(void) { return virgl; }
const char *vgpu_error(void) { return error; }

static int submit(struct queue *q, const void *req, unsigned bytes,
                  void *resp, unsigned capacity, unsigned *received)
{
    if (!q->doorbell) return 0;
    if (!req || !resp || bytes < CTRL_HDR_SIZE || bytes > sizeof(request) ||
        capacity < CTRL_HDR_SIZE || capacity > sizeof(response)) {
        error = "virtio-gpu invalid command buffers";
        return 0;
    }
    copy(request, req, bytes);
    q->desc[0] = (struct descriptor){(u32)request, 0, bytes, 1, 1};       /* NEXT */
    q->desc[1] = (struct descriptor){(u32)response, 0, capacity, 2, 0};  /* WRITE */
    u16 before = q->avail.index;
    dma_barrier();
    q->avail.index = (u16)(before + 1);
    dma_barrier();
    *q->doorbell = (q == &cursor);

    /* Timer deadline during normal operation. Also bound early-boot waits
     * if a probe runs with the PIT or interrupts still disabled. */
    unsigned start = platform_ticks_ms();
    for (unsigned spin = 0; q->used.index == before; ++spin) {
        if ((spin & 1023) == 0 &&
            (platform_ticks_ms() - start >= 2000 || spin >= 100000000))
            return fail("virtio-gpu queue timeout");
        __asm__ volatile ("pause");
    }
    dma_barrier();
    unsigned slot = before & 1;
    u32 length = q->used.ring[slot].length;
    /* QEMU cursorq returns a used descriptor with no payload. Other
     * implementations can return the normal OK_NODATA header. */
    if (q->used.index != q->avail.index || q->used.ring[slot].id != 0 ||
        (length < CTRL_HDR_SIZE && !(q == &cursor && !length)) || length > capacity)
        return fail("virtio-gpu invalid completion");
    copy(resp, response, length);
    *received = length;
    error = "none";
    return 1;
}

unsigned vgpu_command(const void *req, unsigned bytes, void *resp, unsigned capacity)
{
    unsigned used;
    return submit(&control, req, bytes, resp, capacity, &used) ? used : 0;
}

unsigned vgpu_next_fence(void)
{
    static unsigned sequence;
    if (!++sequence) sequence = 1;
    return sequence;
}

/* The 64x64 pointer lives outside the desktop texture and moves on queue
 * 1, without resubmitting any part of the desktop. Resource 0 hides it. */
enum { CURSOR_ID = 0x56494245, UPDATE_CURSOR = 0x300, MOVE_CURSOR = 0x301,
       CREATE_2D = 0x101, ATTACH_BACKING = 0x106, TRANSFER_TO_HOST_2D = 0x105,
       FLAG_FENCE = 1, OK_NODATA = 0x1100, BGRA8 = 1 };
struct header { u32 type, flags, fence_lo, fence_hi, context, ring; };
static u32 image[64 * 64] __attribute__((aligned(16)));

static int fenced(void *cmd, unsigned bytes)
{
    struct header *hdr = cmd, reply;
    hdr->flags = FLAG_FENCE;
    hdr->fence_lo = vgpu_next_fence();
    if (!vgpu_command(cmd, bytes, &reply, sizeof(reply))) return 0;
    if (reply.type != OK_NODATA || !(reply.flags & FLAG_FENCE) ||
        reply.fence_lo != hdr->fence_lo || reply.fence_hi) {
        error = "virtio-gpu cursor upload rejected";
        cursor.doorbell = 0;
        return 0;
    }
    return 1;
}

static int upload_cursor(const u32 *pixels)
{
    if (!cursor_ready) {
        struct {
            struct header hdr;
            u32 id, format, w, h;
        } create = { { .type = CREATE_2D }, CURSOR_ID, BGRA8, 64, 64 };
        struct {
            struct header hdr;
            u32 id, count, address_lo, address_hi, bytes, pad;
        } attach = { { .type = ATTACH_BACKING }, CURSOR_ID, 1, (u32)image, 0, sizeof(image), 0 };
        if (!fenced(&create, sizeof(create)) || !fenced(&attach, sizeof(attach))) return 0;
    }
    struct {
        struct header hdr;
        u32 x, y, w, h, offset_lo, offset_hi, id, pad;
    } transfer = { .hdr.type = TRANSFER_TO_HOST_2D, .w = 64, .h = 64, .id = CURSOR_ID };
    copy(image, pixels, sizeof(image));
    if (!fenced(&transfer, sizeof(transfer))) return 0;
    cursor_ready = 1;
    return 1;
}

int vgpu_cursor(int x, int y, int visible, const unsigned *pixels)
{
    if (!cursor.doorbell) return 0;
    if (pixels && !upload_cursor(pixels)) return 0;
    if (!visible && !cursor_visible) return 1;
    if (!cursor_ready) return 0;
    struct {
        struct header hdr;
        u32 scanout, x, y, pad, id, hot_x, hot_y, reserved;
    } cmd = {
        .hdr.type = (pixels || !!visible != cursor_visible) ? UPDATE_CURSOR : MOVE_CURSOR,
        .x = x < 0 ? 0 : (u32)x, .y = y < 0 ? 0 : (u32)y,
        .id = visible ? CURSOR_ID : 0, .hot_x = 9, .hot_y = 9
    };
    struct header reply;
    unsigned used;
    if (!submit(&cursor, &cmd, sizeof(cmd), &reply, sizeof(reply), &used)) return 0;
    if (used && reply.type != OK_NODATA) {
        error = "virtio-gpu cursor rejected";
        cursor.doorbell = 0;
        return 0;
    }
    cursor_visible = !!visible;
    return 1;
}
