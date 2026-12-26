/* Optional host integration test. Exercise the guest command encoder against
 * a real VirGL context and inspect the rendered texture before scanout. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/uio.h>
#include <virgl/virglrenderer.h>
#include "constants.h"
#include "scanout.h"
#include "virgl.h"

#define CHECK(expr) do { \
    if (!(expr)) { \
        fprintf(stderr, "%s:%d: failed %s\n", __FILE__, __LINE__, #expr); \
        exit(1); \
    } \
} while (0)

/* libvirglrenderer exposes this transfer box as a forward declaration. */
struct virgl_box { int x, y, z; unsigned width, height, depth; };
enum { CTX = 1, SOURCE = 11, DEST = 12, SCENE = 13, LAYER = 14, W = 117, H = 63 };
static unsigned input[H][W], output[H][W];
static struct virgl_box full = {0, 0, 0, W, H, 1};

static void fence(void *cookie, uint32_t id) { (void)cookie; (void)id; }

int gpu_submit(const unsigned *words, unsigned count)
{
    CHECK(count && count <= GPU_SUBMIT_WORDS);
    return !virgl_renderer_submit_cmd((void *)words, CTX, count);
}

static void texture(unsigned id, unsigned bind)
{
    struct virgl_renderer_resource_create_args desc = {
        .handle = id, .target = 2, .format = 1, .bind = bind,
        .width = W, .height = H, .depth = 1, .array_size = 1, .flags = 1
    };
    CHECK(!virgl_renderer_resource_create(&desc, NULL, 0));
    virgl_renderer_ctx_attach_resource(CTX, id);
}

static void upload_to(unsigned target, struct virgl_box rect)
{
    struct iovec from = { input, sizeof input };
    unsigned offset = (rect.y * W + rect.x) * 4;
    CHECK(!virgl_renderer_transfer_write_iov(target, CTX, 0, W * 4, 0,
                                              &rect, offset, &from, 1));
}

static void upload(struct virgl_box rect)
{
    upload_to(SOURCE, rect);
}

static void read_pixels(unsigned id)
{
    struct iovec to = { output, sizeof output };
    CHECK(!virgl_renderer_transfer_read_iov(id, CTX, 0, W * 4, 0, &full, 0, &to, 1));
}

static void draw(float tilt)
{
    unsigned constants[VIRGL_CONSTANT_WORDS];
    unsigned n = virgl_constants(constants, VIRGL_CONSTANT_WORDS, W, H);
    CHECK(n == VIRGL_CONSTANT_WORDS);
    memcpy(constants + 4, &tilt, sizeof tilt);
    CHECK(virgl_draw(constants, n));
    read_pixels(DEST);
}

static void check_copy(void)
{
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++)
            CHECK(output[y][x] == (input[y][x] | 0xff000000u));
}

static void fill(unsigned pixel)
{
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++) input[y][x] = pixel;
}

/* Test the complete transparency encoding with all layer slots in use.
 * The gradient mimics varying glyph coverage over a solid blue backdrop.
 * The opaque marker 255 and the hole marker 254 need separate checks. */
static void check_layer_tags(const unsigned *constants, unsigned n)
{
    /* Place the gradient under the specular highlight. Coverage edges must
     * keep their original color even when the sheen would change the pane. */
    const unsigned x0 = (W / 2) & ~1u;
    struct gpu_layer layers[GPU_LAYER_COUNT];
    fill(0x000000ff);
    upload(full);
    for (unsigned i = 0; i < GPU_LAYER_COUNT; i++) {
        layers[i] = (struct gpu_layer){i, 0, 0, W, H, 0, 0};
        fill(0xfe000000);
        if (!i) {
            for (unsigned t = 0; t < 256; t++) {
                unsigned red = t == 255 ? 255 : 255 - t;
                input[t / 16][x0 + t % 16] = (t << 24) | (red << 16);
            }
        }
        if (i == GPU_LAYER_COUNT - 1) {
            /* A green impulse in a uniform pane, outside the sheen band. */
            for (unsigned y = 4; y <= 12; y++)
                for (unsigned x = W - 12; x <= W - 4; x++)
                    input[y][x] = 0x7f000000;
            input[8][W - 8] = 0x7f008000;
        }
        upload_to(LAYER + i, full);
    }
    CHECK(virgl_layers_draw(layers, GPU_LAYER_COUNT, constants, n));
    read_pixels(DEST);
    for (unsigned t = 0; t < 256; t++) {
        unsigned blue = t == 254 ? 255 : t == 255 ? 0 : t;
        CHECK(output[t / 16][x0 + t % 16] == (0xff000000u | ((255 - blue) << 16) | blue));
    }
    unsigned center = (output[8][W - 8] >> 8) & 255;
    unsigned neighbor = (output[8][W - 9] >> 8) & 255;
    CHECK(neighbor > 0 && neighbor < center && center < 128);
}

static void check_layers(void)
{
    unsigned constants[VIRGL_CONSTANT_WORDS];
    unsigned n = virgl_constants(constants, VIRGL_CONSTANT_WORDS, W, H);
    texture(SCENE, VIRGL_RES_BIND_SAMPLER_VIEW | VIRGL_RES_BIND_RENDER_TARGET);
    for (unsigned i = 0; i < GPU_LAYER_COUNT; i++)
        texture(LAYER + i, VIRGL_RES_BIND_SAMPLER_VIEW);
    CHECK(!virgl_layers_setup(LAYER + 1, LAYER, GPU_LAYER_COUNT));
    CHECK(virgl_layers_setup(SCENE, LAYER, GPU_LAYER_COUNT));
    CHECK(!virgl_layers_draw(NULL, 1, constants, n));
    struct gpu_layer bad = {0, 1, 0, W, H, 0, 0};
    CHECK(!virgl_layers_draw(&bad, 1, constants, n));
    bad = (struct gpu_layer){GPU_LAYER_COUNT, 0, 0, W, H, 0, 0};
    CHECK(!virgl_layers_draw(&bad, 1, constants, n));

    /* A red window over blue and a translucent green window with a hole.
     * Source pixels outside the crop are junk and must never reach the target. */
    fill(0x000000ff);
    input[0][W - 1] = 0x800000ff;
    upload(full);
    fill(0x00ffffff);
    for (unsigned y = 5; y < 25; y++)
        for (unsigned x = 7; x < 31; x++) input[y][x] = 0x00ff0000;
    input[6][8] = 0xff112233;
    upload_to(LAYER, full);
    fill(0x4000bf00);
    input[20][35] = 0xfeffffff;
    upload_to(LAYER + GPU_LAYER_COUNT - 1, full);
    struct gpu_layer layers[] = {
        {0, 7, 5, 24, 20, 6, 3},
        {GPU_LAYER_COUNT - 1, 30, 13, 40, 30, -10, -1}
    };
    CHECK(virgl_layers_draw(layers, 2, constants, n));
    read_pixels(SCENE);
    for (unsigned y = 0; y < H; y++) {
        for (unsigned x = 0; x < W; x++) {
            int red = x >= 13 && x < 37 && y >= 8 && y < 28;
            int green = x >= 20 && x < 60 && y >= 12 && y < 42 && !(x == 25 && y == 19);
            unsigned expected = red ? 0xffff0000 : 0xff0000ff;
            if (green) expected = red ? 0xbf40bf00 : 0xbf00bf40;
            if (x == 14 && y == 9) expected = 0xff112233;
            if (x == W - 1 && y == 0) expected = 0x800000ff;
            if (output[y][x] != expected)
                fprintf(stderr, "at %u,%u got %08x expected %08x\n", x, y, output[y][x], expected);
            CHECK(output[y][x] == expected);
        }
    }
    read_pixels(DEST);
    CHECK(output[19][25] == 0xffff0000);
    CHECK(output[9][14] == 0xff112233);

    /* Reorder or clip without uploading new pixels. */
    struct gpu_layer reversed[] = { layers[1], layers[0] };
    CHECK(virgl_layers_draw(reversed, 2, constants, n));
    read_pixels(DEST);
    CHECK(output[17][22] == 0xffff0000);
    layers[0].dx = -29;
    layers[0].dy = H - 6;
    CHECK(virgl_layers_draw(layers, 1, constants, n));
    read_pixels(DEST);
    CHECK(output[H - 1][0] == 0xffff0000 && output[H - 1][1] == 0xffff0000);
    CHECK(output[H - 1][2] == 0xff0000ff && output[H - 2][0] == 0xff0000ff);
    /* Direct fullscreen draws must use SOURCE even immediately after a
     * layered frame, and a fullscreen tilt must not affect the next crop. */
    draw(0);
    CHECK(output[H - 1][0] == 0xff0000ff);
    draw(1);
    CHECK(virgl_layers_draw(layers, 1, constants, n));
    read_pixels(DEST);
    CHECK(output[H - 1][0] == 0xffff0000);
    CHECK(virgl_layers_draw(NULL, 0, constants, n));
    read_pixels(DEST);
    CHECK(output[H - 1][0] == 0xff0000ff);
    check_layer_tags(constants, n);
}

int main(void)
{
    int flags = VIRGL_RENDERER_USE_EGL | VIRGL_RENDERER_USE_SURFACELESS;
    struct virgl_renderer_callbacks cb = { .version = 1, .write_fence = fence };
    CHECK(!virgl_renderer_init(&flags, flags, &cb));
    CHECK(!virgl_renderer_context_create(CTX, 4, "test"));
    texture(SOURCE, VIRGL_RES_BIND_SAMPLER_VIEW);
    texture(DEST, VIRGL_RES_BIND_RENDER_TARGET);
    CHECK(!virgl_setup(W, H, SOURCE, SOURCE));
    CHECK(virgl_setup(W, H, SOURCE, DEST));
    CHECK(!virgl_draw(NULL, VIRGL_CONSTANT_WORDS));
    CHECK(!virgl_draw(input[0], VIRGL_CONSTANT_WORDS - 1));

    /* An asymmetric pattern detects swapped channels, inverted origins,
     * half-texel offsets and clipping of the final row or column.
     * Values adjacent to the glass tag must also pass through unchanged. */
    static const unsigned tags[] = {0, 127, 129, 255};
    for (unsigned y = 0; y < H; y++)
        for (unsigned x = 0; x < W; x++)
            input[y][x] = (tags[x % 4] << 24) | (2 * x << 16) | (y << 8) | (x ^ y);
    upload(full);
    draw(0);
    check_copy();

    /* A marked, high-contrast impulse must soften. Neighbors without
     * the glass tag must remain sharp, including the outermost edge. */
    for (unsigned y = 0; y < 9; y++)
        for (unsigned x = W - 9; x < W; x++)
            input[y][x] = 0;
    for (unsigned y = 2; y <= 6; y++)
        for (unsigned x = W - 7; x <= W - 3; x++)
            input[y][x] = 0x80000000;
    input[4][W - 5] = 0x80ffffff;
    upload((struct virgl_box){W - 9, 0, 0, 9, 9, 1});
    draw(0);
    unsigned blurred = output[4][W - 5];
    CHECK((blurred >> 24) == 255 && (blurred & 255) > 0 && (blurred & 255) < 200);
    CHECK(output[4][W - 6] != 0xff000000 && output[4][W - 8] == 0xff000000);
    CHECK(output[0][W - 1] == 0xff000000);

    /* Updating constants without another upload changes the projection.
     * Identity must reproduce the unmodified texture on the next frame. */
    for (unsigned y = 2; y <= 6; y++)
        for (unsigned x = W - 7; x <= W - 3; x++)
            input[y][x] &= 0x00ffffff;
    upload((struct virgl_box){W - 7, 2, 0, 5, 5, 1});
    draw(1);
    CHECK(output[H/2][W/2] == (input[H/2][W/2] | 0xff000000u));
    CHECK(output[0][0] == output[H - 1][W - 1]);
    CHECK(output[0][0] != 0xff000000);
    /* Only even red values occur on this source row. Intermediate odd
     * values across the projected interior demonstrate bilinear filtering. */
    unsigned interpolated = 0;
    for (unsigned x = W/3; x < 2*W/3; x++)
        interpolated += (output[H/2][x] >> 16) & 1;
    CHECK(interpolated >= 4);
    unsigned projected = output[H/2][W/4];
    draw(-1);
    CHECK(projected != output[H/2][W/4]);
    draw(0);
    check_copy();

    check_layers();
    virgl_renderer_context_destroy(CTX);
    for (unsigned i = 0; i < GPU_LAYER_COUNT; i++)
        virgl_renderer_resource_unref(LAYER + i);
    virgl_renderer_resource_unref(SCENE);
    virgl_renderer_resource_unref(SOURCE);
    virgl_renderer_resource_unref(DEST);
    virgl_renderer_cleanup(&flags);
    puts("VirGL pixel checks passed (copy, partial upload, blur, perspective, filtering, layers)");
    return 0;
}
