#include "virgl.h"
#include "scanout.h"
#include "shaders.h"

/* Wire values from the VirGL protocol (virgl_protocol.h and virgl_hw.h).
 * A header holds opcode, object type and payload length in 32-bit words. */
enum {
    CREATE = 1, BIND = 2, VIEWPORT = 4, FRAMEBUFFER = 5, DRAW_VBO = 8,
    SAMPLER_VIEWS = 10, CONSTANT_BUFFER = 12, SCISSOR = 15, SAMPLER_STATES = 18,
    BIND_SHADER = 31
};
enum {
    BLEND = 1, RASTERIZER = 2, DSA = 3, SHADER = 4, VERTEX_ELEMENTS = 5,
    SAMPLER_VIEW = 6, SAMPLER_STATE = 7, SURFACE = 8
};
enum {
    VERTEX = 0, FRAGMENT = 1, BGRA8 = 1, TRIANGLES = 4,
    CLAMP_EDGE = 2, NO_MIPMAP = 2, LINEAR = (1u << 9) | (1u << 13),
    SAMPLE = CLAMP_EDGE | (CLAMP_EDGE << 3) | (CLAMP_EDGE << 6) | (NO_MIPMAP << 11)
};
/* Context-local object names, independent of virtio resource handles. */
enum {
    COLOR = 1, IMAGE, SAMPLER, OPAQUE, NO_DEPTH, FILL, LAYOUT, VS, FS, FILTERED,
    LAYER_FS, OVER, CLIPPED, SCENE, SCENE_VIEW, LAYER_VIEW
};

enum {
    RGBA = 15u << 27,
    RGBA_SWIZZLE = (1u << 3) | (2u << 6) | (3u << 9),
    RASTER = (1u << 29) | (1u << 1),
    ENABLE_SCISSOR = 1u << 14,
    ONE = 1, ZERO = 0x11, INV_SRC_ALPHA = 0x13
};
static unsigned target_w, target_h, layer_count;

#define HEADER(op, type, words) ((op) | ((type) << 8) | ((words) << 16))
#define WORDS(bytes) (((bytes) + 3) / 4)
#define ARRAY_SIZE(a) (sizeof(a) / sizeof((a)[0]))

/* The desktop submits synchronously on one CPU. Reuse the same aligned
 * command storage for setup and subsequent, much smaller frame draws. */
static unsigned commands[256 + WORDS(sizeof virgl_vs) + WORDS(sizeof virgl_fs)];
_Static_assert(ARRAY_SIZE(commands) <= GPU_SUBMIT_WORDS, "VirGL shaders exceed submit limit");

static unsigned f32(float x)
{
    union { float f; unsigned bits; } value = { .f = x };
    return value.bits;
}

/* The first shader packet gives the total NUL-terminated byte length.
 * The renderer parses the TGSI text into a bounded token array. */
static unsigned *shader(unsigned *out, unsigned handle, unsigned stage,
                        const char *text, unsigned bytes)
{
    unsigned n = WORDS(bytes);
    *out++ = HEADER(CREATE, SHADER, 5 + n);
    *out++ = handle;
    *out++ = stage;
    *out++ = bytes;
    *out++ = 2048;  /* TGSI token capacity */
    *out++ = 0;     /* no stream output */
    out[n - 1] = 0;
    for (unsigned i = 0; i < bytes; i++)
        ((unsigned char *)out)[i] = text[i];
    out += n;
    *out++ = HEADER(BIND_SHADER, 0, 2);
    *out++ = handle;
    *out++ = stage;
    return out;
}

int virgl_setup(unsigned width, unsigned height, unsigned src, unsigned dst)
{
    target_w = target_h = layer_count = 0;
    if (!width || !height || width > 65535 || height > 65535 ||
        !src || !dst || src == dst) return 0;
    unsigned x = f32(width * 0.5f), y = f32(height * 0.5f);
    const unsigned state[] = {
        HEADER(CREATE, SURFACE, 5), COLOR, dst, BGRA8, 0, 0,
        HEADER(FRAMEBUFFER, 0, 3), 1, 0, COLOR,
        HEADER(VIEWPORT, 0, 7), 0, x, y, f32(0.5f), x, y, f32(0.5f),

        /* Write all four channels of RT0. Depth, stencil, blending and
         * face culling are off. Rasterize at half-integer pixel centers. */
        HEADER(CREATE, BLEND, 11), OPAQUE, 0, 0, RGBA, 0, 0, 0, 0, 0, 0, 0,
        HEADER(BIND, BLEND, 1), OPAQUE,
        HEADER(CREATE, DSA, 5), NO_DEPTH, 0, 0, 0, 0,
        HEADER(BIND, DSA, 1), NO_DEPTH,
        HEADER(CREATE, RASTERIZER, 9), FILL, RASTER,
            f32(1), 0, 0, f32(1), 0, 0, 0,
        HEADER(BIND, RASTERIZER, 1), FILL,

        /* The vertex shader generates a single oversized triangle using
         * VERTEXID. No guest vertex or index buffer is needed. */
        HEADER(CREATE, VERTEX_ELEMENTS, 1), LAYOUT,
        HEADER(BIND, VERTEX_ELEMENTS, 1), LAYOUT,

        /* Identity RGBA swizzle. Clamp blur taps to the nearest edge. */
        HEADER(CREATE, SAMPLER_VIEW, 6), IMAGE, src, BGRA8, 0, 0, RGBA_SWIZZLE,
        HEADER(SAMPLER_VIEWS, 0, 4), FRAGMENT, 0, IMAGE, IMAGE,
        /* Exact texels preserve the glass tag. Use bilinear filtering
         * for color during projection to avoid shimmering text. */
        HEADER(CREATE, SAMPLER_STATE, 9), SAMPLER, SAMPLE, 0, 0, 0, 0, 0, 0, 0,
        HEADER(CREATE, SAMPLER_STATE, 9), FILTERED, SAMPLE | LINEAR, 0, 0, 0, 0, 0, 0, 0,
        HEADER(SAMPLER_STATES, 0, 4), FRAGMENT, 0, SAMPLER, FILTERED,
    };
    /* Two shader create/bind pairs each add nine words besides text. */
    _Static_assert(ARRAY_SIZE(state) + 18 <= 256, "VirGL setup packet overflow");
    for (unsigned i = 0; i < ARRAY_SIZE(state); i++) commands[i] = state[i];
    unsigned *out = commands + ARRAY_SIZE(state);
    out = shader(out, VS, VERTEX, virgl_vs, sizeof virgl_vs);
    out = shader(out, FS, FRAGMENT, virgl_fs, sizeof virgl_fs);
    if (!gpu_submit(commands, (unsigned)(out - commands))) return 0;
    target_w = width;
    target_h = height;
    return 1;
}

static unsigned *append(unsigned *out, const unsigned *words, unsigned count)
{
    for (unsigned i = 0; i < count; i++) *out++ = words[i];
    return out;
}

static unsigned *uniforms(unsigned *out, unsigned stage, const unsigned *values, unsigned count)
{
    *out++ = HEADER(CONSTANT_BUFFER, 0, count + 2);
    *out++ = stage;
    *out++ = 0;
    return append(out, values, count);
}

static unsigned *draw_triangle(unsigned *out)
{
    static const unsigned draw[] = {
        HEADER(DRAW_VBO, 0, 12), 0, 3, TRIANGLES, 0, 1, 0, 0, 0, 0, 0, 2, 0
    };
    return append(out, draw, ARRAY_SIZE(draw));
}

static unsigned *effects(unsigned *out, const unsigned *constants)
{
    out = uniforms(out, VERTEX, constants, VIRGL_CONSTANT_WORDS);
    out = uniforms(out, FRAGMENT, constants, VIRGL_CONSTANT_WORDS);
    return draw_triangle(out);
}

int virgl_draw(const unsigned *constants, unsigned count)
{
    if (!target_w || !constants || count != VIRGL_CONSTANT_WORDS) return 0;
    unsigned *out = effects(commands, constants);
    return gpu_submit(commands, (unsigned)(out - commands));
}

int virgl_layers_setup(unsigned intermediate, unsigned first_layer, unsigned n)
{
    if (!target_w || layer_count || !intermediate || !first_layer ||
        !n || n > GPU_LAYER_COUNT || n - 1 > ~first_layer ||
        intermediate - first_layer < n) return 0;

    /* Porter-Duff source over for premultiplied RGB. Replace alpha with
     * the uppermost fragment's opacity for the final glass shader. */
    const unsigned state[] = {
        HEADER(CREATE, BLEND, 11), OVER, 0, 0,
            RGBA | 1u | (ONE << 4) | (INV_SRC_ALPHA << 9) | (ONE << 17) | (ZERO << 22),
            0, 0, 0, 0, 0, 0, 0,
        HEADER(CREATE, RASTERIZER, 9), CLIPPED, RASTER | ENABLE_SCISSOR,
            f32(1), 0, 0, f32(1), 0, 0, 0,
        HEADER(CREATE, SURFACE, 5), SCENE, intermediate, BGRA8, 0, 0,
    };
    _Static_assert(ARRAY_SIZE(state) + 7 * (GPU_LAYER_COUNT + 1) +
                   WORDS(sizeof virgl_fs_layer) + 12 <= ARRAY_SIZE(commands),
                   "VirGL layer setup packet overflow");
    unsigned *out = append(commands, state, ARRAY_SIZE(state));
    for (unsigned i = 0; i <= n; i++) {
        unsigned id = i ? first_layer + (i - 1) : intermediate;
        unsigned handle = i ? LAYER_VIEW + (i - 1) : SCENE_VIEW;
        const unsigned view[] = {
            HEADER(CREATE, SAMPLER_VIEW, 6), handle, id, BGRA8, 0, 0, RGBA_SWIZZLE
        };
        out = append(out, view, ARRAY_SIZE(view));
    }
    out = shader(out, LAYER_FS, FRAGMENT, virgl_fs_layer, sizeof virgl_fs_layer);
    *out++ = HEADER(BIND_SHADER, 0, 2);
    *out++ = FS;
    *out++ = FRAGMENT;
    if (!gpu_submit(commands, (unsigned)(out - commands))) return 0;
    layer_count = n;
    return 1;
}

/* Sample the translated texture only inside its valid crop. The rest of the
 * shared upload buffer may still contain pixels from another application. */
static unsigned *window_draw(unsigned *out, const struct gpu_layer *layer)
{
    const int dx = layer->dx, dy = layer->dy;
    int w = (int)target_w, h = (int)target_h;
    if (dx <= -w || dy <= -h || dx >= w || dy >= h) return out;
    int left = (int)layer->x + dx, top = (int)layer->y + dy;
    int right = left + (int)layer->w, bottom = top + (int)layer->h;
    if (right <= 0 || bottom <= 0 || left >= w || top >= h) return out;
    if (left < 0) left = 0;
    if (top < 0) top = 0;
    if (right > w) right = w;
    if (bottom > h) bottom = h;
    /* Scissor is in GL window coordinates, bottom-up even for Y_0_TOP. */
    const unsigned state[] = {
        HEADER(SCISSOR, 0, 3), 0,
            (unsigned)left | ((unsigned)(h - bottom) << 16),
            (unsigned)right | ((unsigned)(h - top) << 16),
        HEADER(SAMPLER_VIEWS, 0, 3), FRAGMENT, 0, LAYER_VIEW + layer->index,
        HEADER(CONSTANT_BUFFER, 0, 6), FRAGMENT, 0,
            /* The same inverted Y axis applies to texture coordinates. */
            f32(-(float)dx / w), f32((float)dy / h), 0, 0
    };
    return draw_triangle(append(out, state, ARRAY_SIZE(state)));
}

int virgl_layers_draw(const struct gpu_layer *layers, unsigned n,
                      const unsigned *constants, unsigned count)
{
    if (!layer_count || n > layer_count || (n && !layers) ||
        !constants || count != VIRGL_CONSTANT_WORDS) return 0;
    /* Draw the background at identity in the first pass. Its alpha channel
     * encodes legacy glass tags, so the background bypasses blending. */
    static const unsigned background[] = {
        HEADER(FRAMEBUFFER, 0, 3), 1, 0, SCENE,
        HEADER(BIND_SHADER, 0, 2), LAYER_FS, FRAGMENT,
        HEADER(CONSTANT_BUFFER, 0, 10), VERTEX, 0, 0, 0, 0, 0, 0, 0, 0, 0,
        HEADER(CONSTANT_BUFFER, 0, 6), FRAGMENT, 0, 0, 0, 0x3f800000, 0
    };
    static const unsigned blend[] = {
        HEADER(BIND, BLEND, 1), OVER,
        HEADER(BIND, RASTERIZER, 1), CLIPPED
    };
    static const unsigned resolve[] = {
        HEADER(BIND, BLEND, 1), OPAQUE,
        HEADER(BIND, RASTERIZER, 1), FILL,
        HEADER(BIND_SHADER, 0, 2), FS, FRAGMENT,
        HEADER(FRAMEBUFFER, 0, 3), 1, 0, COLOR,
        HEADER(SAMPLER_VIEWS, 0, 4), FRAGMENT, 0, SCENE_VIEW, SCENE_VIEW
    };
    static const unsigned restore[] = {
        HEADER(SAMPLER_VIEWS, 0, 4), FRAGMENT, 0, IMAGE, IMAGE
    };
    /* Per-window scissor, sampler, constants and triangle. Two more triangles
     * paint the background and apply the effects with uniforms for both stages. */
    _Static_assert(ARRAY_SIZE(background) + ARRAY_SIZE(blend) + ARRAY_SIZE(resolve) +
                   ARRAY_SIZE(restore) + 2 * (13 + 3 + VIRGL_CONSTANT_WORDS) +
                   GPU_LAYER_COUNT * (4 + 4 + 7 + 13) <= ARRAY_SIZE(commands),
                   "VirGL layer draw packet overflow");
    unsigned *out = append(commands, background, ARRAY_SIZE(background));
    out = draw_triangle(out);
    out = append(out, blend, ARRAY_SIZE(blend));
    for (unsigned i = 0; i < n; i++) {
        const struct gpu_layer *l = &layers[i];
        if (l->index >= layer_count || !l->w || !l->h ||
            l->x >= target_w || l->y >= target_h ||
            l->w > target_w - l->x || l->h > target_h - l->y) return 0;
        out = window_draw(out, l);
    }
    unsigned final[VIRGL_CONSTANT_WORDS];
    append(final, constants, count);
    final[5] = f32(1);  /* interpret all fractional opacities as glass */
    out = append(out, resolve, ARRAY_SIZE(resolve));
    out = effects(out, final);
    out = append(out, restore, ARRAY_SIZE(restore));
    return gpu_submit(commands, (unsigned)(out - commands));
}
