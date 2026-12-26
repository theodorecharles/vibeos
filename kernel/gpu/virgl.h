#ifndef VIBEOS_VIRGL_H
#define VIBEOS_VIRGL_H

/* One fresh VirGL context owning two same-sized BGRA8 2D resources.
 * The source must be sampleable and the destination renderable. */
int virgl_setup(unsigned width, unsigned height, unsigned src, unsigned dst);
int virgl_draw(const unsigned *constants, unsigned count);

/* Optional layered path. The intermediate texture must also be renderable.
 * The original source texture remains the background or fullscreen image. */
struct gpu_layer;
int virgl_layers_setup(unsigned intermediate, unsigned first_layer, unsigned n);
int virgl_layers_draw(const struct gpu_layer *layers, unsigned n,
                      const unsigned *constants, unsigned count);

#endif
