#ifndef VIBEOS_GPU_CONSTANTS_H
#define VIBEOS_GPU_CONSTANTS_H
#define VIRGL_CONSTANT_WORDS 8

/* SET_CONSTANT_BUFFER takes raw IEEE 754 words. Both final shader stages
 * share these vectors. The desktop sets c[4] to a tilt in [-1,1] and the
 * layer encoder sets c[5] when the input texture holds per-layer opacity. */
static inline unsigned virgl_constants(unsigned *words, unsigned max_count,
                                       unsigned width, unsigned height)
{
    if (!words || max_count < VIRGL_CONSTANT_WORDS || !width || !height)
        return 0;
    const float c[] = {
        1.0f / width, 1.0f / height, 0.88f, 0.045f, /* texel step, blur mix, sheen */
        0.0f, 0.0f, 0.0f, 0.0f                    /* tilt, layered, reserved */
    };
    __builtin_memcpy(words, c, sizeof c);
    return VIRGL_CONSTANT_WORDS;
}

#endif
