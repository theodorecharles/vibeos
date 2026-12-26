#ifndef VIBEOS_GPU_SCANOUT_H
#define VIBEOS_GPU_SCANOUT_H

/* Call from the desktop thread. Keep pixels pinned and physically contiguous
 * until shutdown. The B8G8R8A8 source has exactly width * 4 bytes per row. */
int gpu_init(unsigned width, unsigned height, const unsigned *pixels);
int gpu_active(void);
const char *gpu_error(void);
void gpu_shutdown(void);

/* Upload a dirty rectangle, composite and present. The first present always
 * uploads the whole image. A 0x0 rectangle reuses the previous texture.
 * Pass NULL, 0 for default shader constants. On failure revert to VBE. */
int gpu_present(unsigned x, unsigned y, unsigned w, unsigned h,
                const unsigned *constants, unsigned count);

/* Ordered, screen-sized textures. Each layer selects a source crop and
 * translates its upper-left corner to (x + dx, y + dy) for composition. */
#define GPU_LAYER_COUNT 9u
struct gpu_layer {
    unsigned index, x, y, w, h;
    int dx, dy;
};

/* One pinned buffer serves every layer. It has the same size and pitch as
 * the desktop and is safe to reuse after each successful upload. */
int gpu_layers_init(const unsigned *staging);
int gpu_layer_upload(unsigned index, unsigned x, unsigned y, unsigned w, unsigned h);
int gpu_layers_present(unsigned x, unsigned y, unsigned w, unsigned h,
                       const struct gpu_layer *layers, unsigned n,
                       const unsigned *constants, unsigned count);

/* Copy the most recent composited frame synchronously into a physically
 * contiguous BGRA8 buffer distinct from the desktop's source texture. */
int gpu_readback(unsigned *pixels, unsigned capacity_in_words);

/* Internal interface for the VirGL encoder. Count is in 32-bit words. */
#define GPU_SUBMIT_WORDS 4096u
int gpu_submit(const unsigned *words, unsigned count);

#endif
