#ifndef VIBEOS_GPU_TRANSPORT_H
#define VIBEOS_GPU_TRANSPORT_H

/* Single CPU, polled queues. Call from the desktop thread only.
 * A successful init enables either 2D or VirGL (if offered). */
int vgpu_init(void);
int vgpu_virgl(void);
void vgpu_reset(void);
const char *vgpu_error(void);

/* Flat control command, including the 24-byte virtio_gpu_ctrl_hdr.
 * Returns response bytes including that header, or 0 on transport failure.
 * The caller checks the response type and any requested fence.
 * Resources referenced by the request must stay pinned independently. */
#define VGPU_REQUEST_MAX 65536u
#define VGPU_RESPONSE_MAX 4096u
unsigned vgpu_command(const void *req, unsigned bytes, void *resp, unsigned capacity);
/* All contexts use the same fence timeline without F_CONTEXT_INIT. */
unsigned vgpu_next_fence(void);

/* Optional hardware pointer on scanout 0. Supply 64x64 premultiplied
 * ARGB8888 pixels on first use after each init and on shape changes.
 * Pass NULL for movement and visibility changes. The hotspot is (9,9).
 * A zero return asks the caller to composite its own pointer. */
int vgpu_cursor(int x, int y, int visible, const unsigned *pixels);

#endif
