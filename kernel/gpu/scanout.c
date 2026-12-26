/* Virtio 1.3, section 5.7. One VirGL context owns the desktop, optional
 * window textures, a compositing surface and the target feeding scanout 0.
 * All control traffic goes through one queue in desktop-thread order. */
#include "scanout.h"
#include "transport.h"
#include "virgl.h"
#include "constants.h"

enum {
    RESOURCE_UNREF = 0x102,
    SET_SCANOUT = 0x103,
    RESOURCE_FLUSH = 0x104,
    RESOURCE_ATTACH_BACKING = 0x106,
    RESOURCE_DETACH_BACKING = 0x107,
    CTX_CREATE = 0x200,
    CTX_DESTROY = 0x201,
    CTX_ATTACH_RESOURCE = 0x202,
    RESOURCE_CREATE_3D = 0x204,
    TRANSFER_TO_HOST_3D = 0x205,
    TRANSFER_FROM_HOST_3D = 0x206,
    SUBMIT_3D = 0x207,
    OK_NODATA = 0x1100,
    FLAG_FENCE = 1,
    CONTEXT = 1, SOURCE = 1, TARGET = 2, COMPOSITE = 3, FIRST_LAYER = 4,
    TEXTURE_2D = 2, BGRA8_UNORM = 1, Y_0_TOP = 1,
    BIND_RENDER_TARGET = 1u << 1,
    BIND_SAMPLER_VIEW = 1u << 3,
    BIND_SCANOUT = 1u << 18
};

/* Little-endian x86. Using word pairs for 64-bit fields keeps the wire
 * alignment explicit, including in requests carrying trailing arrays. */
struct header {
    unsigned type, flags, fence_lo, fence_hi, context, ring;
};

struct rectangle { unsigned x, y, w, h; };

static unsigned width, height;
static unsigned long source_address, staging_address;
static unsigned uploaded;
static int initialized, visible;
static const char *error;

int gpu_active(void) { return initialized; }
const char *gpu_error(void) { return error ? error : "ok"; }

void gpu_shutdown(void)
{
    /* Reset also drops any partially initialized renderer, detaches backing
     * and returns virtio-vga to VGA output. */
    if (initialized) vgpu_reset();
    initialized = visible = 0;
    staging_address = uploaded = 0;
}

static int fail(const char *reason)
{
    error = reason;
    gpu_shutdown();
    return 0;
}

static int command(void *data, unsigned size, const char *operation)
{
    struct header *request = data;
    struct header response;
    if (request->flags & FLAG_FENCE) request->fence_lo = vgpu_next_fence();
    unsigned used = vgpu_command(data, size, &response, sizeof(response));
    if (!used) return fail(vgpu_error());
    if (used != sizeof(response)) return fail("GPU truncated response");
    if (response.type != OK_NODATA) return fail(operation);
    if ((request->flags & FLAG_FENCE) &&
        (!(response.flags & FLAG_FENCE) || response.fence_lo != request->fence_lo ||
         response.fence_hi != request->fence_hi))
        return fail("GPU fence mismatch");
    return 1;
}

static int make_texture(unsigned id, unsigned bind)
{
    struct {
        struct header hdr;
        unsigned resource, target, format, bind, w, h, depth, layers;
        unsigned last_level, samples, flags, pad;
    } create = {
        .hdr.type = RESOURCE_CREATE_3D, .resource = id, .target = TEXTURE_2D,
        .format = BGRA8_UNORM, .bind = bind, .w = width, .h = height,
        .depth = 1, .layers = 1, .flags = Y_0_TOP
    };
    struct {
        struct header hdr;
        unsigned resource, pad;
    } attach = {
        .hdr = { .type = CTX_ATTACH_RESOURCE, .context = CONTEXT }, .resource = id
    };
    return command(&create, sizeof(create), "GPU texture creation") &&
           command(&attach, sizeof(attach), "GPU texture attachment");
}

static int backing(unsigned id, const unsigned *pixels)
{
    struct {
        struct header hdr;
        unsigned resource, entries;
        unsigned address_lo, address_hi, length, pad;
    } attach = {
        .hdr.type = RESOURCE_ATTACH_BACKING, .resource = id, .entries = 1,
        .address_lo = (unsigned)(unsigned long)pixels, .length = width * height * 4u
    };
    return command(&attach, sizeof(attach), "GPU resource backing");
}

static int select_scanout(unsigned id)
{
    struct {
        struct header hdr;
        struct rectangle rect;
        unsigned scanout, resource;
    } request = {
        .hdr = { .type = SET_SCANOUT, .flags = FLAG_FENCE }, .resource = id
    };
    if (id) request.rect = (struct rectangle){0, 0, width, height};
    return command(&request, sizeof(request), "GPU set scanout");
}

/* A mode change replaces the surfaces without resetting the PCI function,
 * disrupting cursorq, or forcing the host to recreate the entire renderer. */
static int release_surfaces(void)
{
    unsigned last = staging_address ? FIRST_LAYER + GPU_LAYER_COUNT - 1 : TARGET;
    struct header destroy = { .type = CTX_DESTROY, .context = CONTEXT };
    if (visible && !select_scanout(0)) return 0;
    if (!command(&destroy, sizeof(destroy), "GPU destroy context")) return 0;
    for (unsigned id = SOURCE; id <= last; id++) {
        struct {
            struct header hdr;
            unsigned resource, pad;
        } drop = {
            .hdr = { .type = RESOURCE_UNREF, .flags = FLAG_FENCE }, .resource = id
        };
        if (!command(&drop, sizeof(drop), "GPU release texture")) return 0;
    }
    visible = 0;
    staging_address = uploaded = 0;
    return 1;
}

int gpu_init(unsigned w, unsigned h, const unsigned *pixels)
{
    if (initialized && !release_surfaces()) return 0;
    error = 0;
    if (!pixels || !w || !h || w > 1920 || h > 1080 ||
        (unsigned long)pixels > 0xffffffffu - w * h * 4u + 1u)
        return fail("GPU invalid framebuffer");
    if (!vgpu_init()) return fail(vgpu_error());
    initialized = 1;
    if (!vgpu_virgl()) return fail("GPU lacks VirGL");
    width = w;
    height = h;
    source_address = (unsigned long)pixels;

    struct {
        struct header hdr;
        unsigned length, init;
        char name[64];
    } context = {
        .hdr = { .type = CTX_CREATE, .context = CONTEXT },
        .length = sizeof("VibeOS") - 1, .name = "VibeOS"
    };
    if (!command(&context, sizeof(context), "GPU context creation") ||
        !make_texture(SOURCE, BIND_SAMPLER_VIEW) ||
        !backing(SOURCE, pixels) ||
        !make_texture(TARGET, BIND_RENDER_TARGET | BIND_SCANOUT))
        return 0;
    if (!virgl_setup(w, h, SOURCE, TARGET))
        return fail(error ? error : "GPU pipeline setup");
    return 1;
}

static int buffer_available(const unsigned *pixels)
{
    unsigned long address = (unsigned long)pixels;
    unsigned bytes = width * height * 4u;
    if (!pixels || address > 0xffffffffu - bytes + 1u) return 0;
    unsigned long distance = address >= source_address ?
                             address - source_address : source_address - address;
    if (distance < bytes) return 0;
    if (!staging_address) return 1;
    distance = address >= staging_address ?
               address - staging_address : staging_address - address;
    return distance >= bytes;
}

int gpu_layers_init(const unsigned *staging)
{
    if (!initialized) return 0;
    if (staging_address || !buffer_available(staging))
        return fail("GPU invalid layer backing");
    if (!make_texture(COMPOSITE, BIND_RENDER_TARGET | BIND_SAMPLER_VIEW)) return 0;
    for (unsigned i = 0; i < GPU_LAYER_COUNT; i++) {
        if (!make_texture(FIRST_LAYER + i, BIND_SAMPLER_VIEW) ||
            !backing(FIRST_LAYER + i, staging)) return 0;
    }
    if (!virgl_layers_setup(COMPOSITE, FIRST_LAYER, GPU_LAYER_COUNT))
        return fail(error ? error : "GPU layer setup");
    staging_address = (unsigned long)staging;
    return 1;
}

int gpu_submit(const unsigned *words, unsigned count)
{
    static struct {
        struct header hdr;
        unsigned bytes, pad;
        unsigned data[GPU_SUBMIT_WORDS];
    } packet;
    if (!initialized) return 0;
    if (!words || !count || count > sizeof(packet.data) / sizeof(packet.data[0]))
        return fail("GPU invalid command stream");
    packet.hdr.type = SUBMIT_3D;
    packet.hdr.context = CONTEXT;
    packet.bytes = count * 4;
    for (unsigned i = 0; i < count; i++) packet.data[i] = words[i];
    return command(&packet, sizeof(packet) - sizeof(packet.data) + packet.bytes,
                   "GPU submit");
}

static int transfer(unsigned id, unsigned x, unsigned y, unsigned w, unsigned h)
{
    /* offset addresses the first changed texel. Rows still have the pitch
     * of the entire desktop, even when only a cursor-sized area changed. */
    struct {
        struct header hdr;
        unsigned x, y, z, w, h, d;
        unsigned offset_lo, offset_hi, resource, level, stride, layer_stride;
    } request = {
        .hdr = { .type = id == TARGET ? TRANSFER_FROM_HOST_3D : TRANSFER_TO_HOST_3D,
                 .context = CONTEXT },
        .x = x, .y = y, .w = w, .h = h, .d = 1,
        .offset_lo = (y * width + x) * 4, .resource = id,
        .stride = width * 4
    };
    /* A window's staging area may immediately be repainted for the next
     * window. The desktop source stays pinned through the frame fence. */
    if (id != SOURCE) request.hdr.flags = FLAG_FENCE;
    return command(&request, sizeof(request),
                   id == TARGET ? "GPU readback" : "GPU texture upload");
}

static int in_bounds(unsigned x, unsigned y, unsigned w, unsigned h)
{
    return x <= width && y <= height && w <= width - x && h <= height - y;
}

int gpu_layer_upload(unsigned index, unsigned x, unsigned y, unsigned w, unsigned h)
{
    if (!initialized) return 0;
    if (!staging_address || index >= GPU_LAYER_COUNT || !w || !h || !in_bounds(x, y, w, h))
        return fail("GPU invalid layer upload");
    if (!transfer(FIRST_LAYER + index, x, y, w, h)) return 0;
    uploaded |= 1u << index;
    return 1;
}

static int present(unsigned x, unsigned y, unsigned w, unsigned h,
                   int layered, const struct gpu_layer *layers, unsigned n,
                   const unsigned *constants, unsigned count)
{
    unsigned defaults[VIRGL_CONSTANT_WORDS];
    if (!initialized) return 0;
    if (!in_bounds(x, y, w, h) || (!w != !h) || (!constants && count))
        return fail("GPU invalid presentation");
    if (!visible) {
        if (!transfer(SOURCE, 0, 0, width, height)) return 0;
    } else if (w && !transfer(SOURCE, x, y, w, h)) return 0;
    if (!constants) {
        constants = defaults;
        count = virgl_constants(defaults, VIRGL_CONSTANT_WORDS, width, height);
    }
    /* Prime the new texture before binding it. On some GL display backends
     * binding the initial scanout can invalidate that first draw. Repaint
     * once after the switch, then use exactly one submission per frame. */
    for (;;) {
        int ok = layered ? virgl_layers_draw(layers, n, constants, count) :
                           virgl_draw(constants, count);
        if (!ok) return fail(error ? error : "GPU draw");
        if (visible) break;
        if (!select_scanout(TARGET)) return 0;
        visible = 1;
    }
    /* Effects can sample outside the dirty area. Flush the complete target
     * and wait for one fence per frame before reusing the source backing. */
    struct {
        struct header hdr;
        struct rectangle rect;
        unsigned resource, pad;
    } flush = {
        .hdr = { .type = RESOURCE_FLUSH, .flags = FLAG_FENCE },
        .rect = {0, 0, width, height}, .resource = TARGET
    };
    return command(&flush, sizeof(flush), "GPU flush");
}

int gpu_present(unsigned x, unsigned y, unsigned w, unsigned h,
                const unsigned *constants, unsigned count)
{
    return present(x, y, w, h, 0, 0, 0, constants, count);
}

int gpu_layers_present(unsigned x, unsigned y, unsigned w, unsigned h,
                       const struct gpu_layer *layers, unsigned n,
                       const unsigned *constants, unsigned count)
{
    if (!initialized) return 0;
    if (!staging_address || n > GPU_LAYER_COUNT || (!layers && n))
        return fail("GPU invalid layer list");
    for (unsigned i = 0; i < n; i++) {
        const struct gpu_layer *l = &layers[i];
        if (l->index >= GPU_LAYER_COUNT || !(uploaded & (1u << l->index)) ||
            !l->w || !l->h || !in_bounds(l->x, l->y, l->w, l->h))
            return fail("GPU invalid layer crop");
    }
    return present(x, y, w, h, 1, layers, n, constants, count);
}

int gpu_readback(unsigned *pixels, unsigned capacity_in_words)
{
    /* Only attach guest memory to the scanout texture when a screenshot is
     * requested. Normal presentation never reads host GPU memory back. */
    if (!visible || capacity_in_words < width * height || !buffer_available(pixels))
        return 0;
    struct {
        struct header hdr;
        unsigned resource, pad;
    } detach = {
        .hdr = { .type = RESOURCE_DETACH_BACKING, .flags = FLAG_FENCE },
        .resource = TARGET
    };
    if (!backing(TARGET, pixels) || !transfer(TARGET, 0, 0, width, height))
        return 0;
    return command(&detach, sizeof(detach), "GPU readback detach");
}
