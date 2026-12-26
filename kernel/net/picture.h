#ifndef VIBEOS_PICTURE_H
#define VIBEOS_PICTURE_H
struct picture {
    unsigned *pixels;
    int w, h;
};
/* Two independent frames, one for the browser and one for the Files viewer.
 * Storage is enabled only if the 96-104 MiB physical range is backed by RAM. */
void picture_enable(void);
const char *picture_decode(const unsigned char *data, unsigned size, struct picture *out);
void picture_release(struct picture *frame);
#endif
