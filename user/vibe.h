#ifndef VIBE_USER_H
#define VIBE_USER_H

#include "../kernel/x64/abi.h"

/* One application per ELF, entered at _start with an SVR4-style stack.
 * These wrappers return negative VIBE_E* values directly on error. */
#ifdef __cplusplus
extern "C" {
#endif

int main(int argc, char **argv);

static inline long vibe_call(long number, long first, long second, long third) {
    __asm__ volatile ("int $0x80" : "+a"(number)
                      : "D"(first), "S"(second), "d"(third) : "cc", "memory");
    return number;
}

static inline __attribute__((noreturn)) void vibe_exit(unsigned status) {
    vibe_call(VIBE_EXIT, status, 0, 0);
    __builtin_trap();
}

static inline long vibe_write(unsigned fd, const void *src, unsigned count) {
    return vibe_call(VIBE_WRITE, fd, (long)src, count);
}

static inline long vibe_print(const char *text) {
    unsigned bytes = 0;
    while (text[bytes]) ++bytes;
    return vibe_write(1, text, bytes);
}

static inline long vibe_print_uint(unsigned long value) {
    char buffer[20];
    char *p = buffer + sizeof(buffer);
    do {
        *--p = (char)('0' + value % 10);
        value /= 10;
    } while (value);
    return vibe_write(1, p, (unsigned)(buffer + sizeof(buffer) - p));
}

static inline long vibe_read_file(const char *path, void *dst, unsigned capacity) {
    return vibe_call(VIBE_READ_FILE, (long)path, (long)dst, capacity);
}

static inline long vibe_pread_file(const char *path, void *dst, unsigned capacity, unsigned offset) {
    long number = VIBE_PREAD_FILE;
    __asm__ volatile ("int $0x80" : "+a"(number)
                      : "D"(path), "S"(dst), "d"((long)capacity), "c"((long)offset)
                      : "cc", "memory");
    return number;
}

static inline long vibe_file_size(const char *path) {
    return vibe_call(VIBE_FILE_SIZE, (long)path, 0, 0);
}

static inline long vibe_save_file(const char *path, const void *src, unsigned count) {
    return vibe_call(VIBE_SAVE_FILE, (long)path, (long)src, count);
}

static inline long vibe_clock_ms(void) {
    return vibe_call(VIBE_CLOCK_MS, 0, 0, 0);
}

/* Suspend only the caller. Zero yields the rest of this dispatch. */
static inline long vibe_sleep(unsigned milliseconds) {
    return vibe_call(VIBE_SLEEP, milliseconds, 0, 0);
}

static inline long vibe_canvas_call(unsigned op, unsigned long a, unsigned long b, unsigned long c) {
    long number = VIBE_CANVAS;
    __asm__ volatile ("int $0x80" : "+a"(number)
                      : "D"((unsigned long)op), "S"(a), "d"(b), "c"(c)
                      : "cc", "memory");
    return number;
}

static inline long vibe_canvas(void) {
    return vibe_canvas_call(VIBE_CANVAS_OPEN, 0, 0, 0);
}

static inline long vibe_color(unsigned rgb) {
    return vibe_canvas_call(VIBE_CANVAS_COLOR, rgb, 0, 0);
}

static inline long vibe_rect(unsigned x, unsigned y, unsigned w, unsigned h) {
    if (w > 0xffffu || h > 0xffffu) return -VIBE_EINVAL;
    return vibe_canvas_call(VIBE_CANVAS_RECT, x, y, w | (h << 16));
}

static inline long vibe_circle(unsigned x, unsigned y, unsigned radius) {
    return vibe_canvas_call(VIBE_CANVAS_CIRCLE, x, y, radius);
}

static inline long vibe_text(unsigned x, unsigned y, const char *text) {
    return vibe_canvas_call(VIBE_CANVAS_TEXT, x, y, (unsigned long)text);
}

static inline long vibe_show(void) {
    return vibe_canvas_call(VIBE_CANVAS_SHOW, 0, 0, 0);
}

static inline long vibe_key(void) {
    return vibe_canvas_call(VIBE_CANVAS_KEY, 0, 0, 0);
}

static inline long vibe_click(void) {
    return vibe_canvas_call(VIBE_CANVAS_CLICK, 0, 0, 0);
}

static inline long vibe_mouse_x(void) {
    return vibe_canvas_call(VIBE_CANVAS_MOUSE_X, 0, 0, 0);
}

static inline long vibe_mouse_y(void) {
    return vibe_canvas_call(VIBE_CANVAS_MOUSE_Y, 0, 0, 0);
}

/* Build a frame between begin and end. The application retains the widget
 * values and controls its update rate with vibe_sleep(). */
static inline long vibe_ui_begin(const char *title) {
    return vibe_canvas_call(VIBE_UI_BEGIN, 0, 0, (unsigned long)title);
}

static inline long vibe_ui_label(const char *text) {
    return vibe_canvas_call(VIBE_UI_LABEL, 0, 0, (unsigned long)text);
}

static inline long vibe_ui_button(const char *text) {
    return vibe_canvas_call(VIBE_UI_BUTTON, 0, 0, (unsigned long)text);
}

static inline long vibe_ui_check(const char *text, int checked) {
    return vibe_canvas_call(VIBE_UI_CHECK, (unsigned)checked, 0, (unsigned long)text);
}

static inline long vibe_ui_slider(const char *text, int value) {
    return vibe_canvas_call(VIBE_UI_SLIDER, (unsigned)value, 0, (unsigned long)text);
}

static inline long vibe_ui_progress(int value) {
    return vibe_canvas_call(VIBE_UI_PROGRESS, (unsigned)value, 0, 0);
}

static inline long vibe_ui_row(int columns) {
    return vibe_canvas_call(VIBE_UI_ROW, (unsigned)columns, 0, 0);
}

static inline long vibe_ui_end(void) {
    return vibe_canvas_call(VIBE_UI_END, 0, 0, 0);
}

static inline long vibe_canvas_blit(unsigned x, unsigned y, unsigned w, unsigned h,
                                    const unsigned *pixels) {
    if (x > 0xffffu || y > 0xffffu || w > 0xffffu || h > 0xffffu) return -VIBE_EINVAL;
    return vibe_canvas_call(VIBE_CANVAS_BLIT, x | (y << 16), w | (h << 16),
                            (unsigned long)pixels);
}

static inline long vibe_audio_call(unsigned op, unsigned long a, unsigned long b, unsigned long c) {
    long number = VIBE_AUDIO;
    __asm__ volatile ("int $0x80" : "+a"(number)
                      : "D"((unsigned long)op), "S"(a), "d"(b), "c"(c)
                      : "cc", "memory");
    return number;
}

static inline long vibe_audio_info(void) {
    return vibe_audio_call(VIBE_AUDIO_INFO, 0, 0, 0);
}

static inline long vibe_audio_set_master(int vol, int muted) {
    return vibe_audio_call(VIBE_AUDIO_MASTER, (unsigned)vol, (unsigned)(muted ? 1 : 0), 0);
}

static inline long vibe_audio_bus_get(unsigned bus) {
    return vibe_audio_call(VIBE_AUDIO_BUS_GET, bus, 0, 0);
}

static inline long vibe_audio_bus_set(unsigned bus, int vol, int muted, int solo, int pan) {
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    if (pan < -100) pan = -100;
    if (pan > 100) pan = 100;
    unsigned packed = (unsigned)vol | (muted ? 256u : 0u) | (solo ? 512u : 0u);
    return vibe_audio_call(VIBE_AUDIO_BUS_SET, bus, packed, (unsigned)(pan + 100));
}

static inline long vibe_audio_bus_peak(unsigned bus) {
    return vibe_audio_call(VIBE_AUDIO_BUS_PEAK, bus, 0, 0);
}

static inline long vibe_audio_synth(unsigned voice, unsigned bus, unsigned wave,
                                    unsigned freq_hz, unsigned vol, unsigned ms) {
    unsigned a = (voice & 0xffu) | ((bus & 0xffu) << 8) | ((wave & 0xffu) << 16);
    unsigned b = (freq_hz & 0xffffu) | ((vol & 0xffffu) << 16);
    return vibe_audio_call(VIBE_AUDIO_SYNTH, a, b, ms);
}

static inline long vibe_audio_pcm_push(const short *samples, unsigned frames,
                                       unsigned rate, int stereo) {
    return vibe_audio_call(VIBE_AUDIO_PCM_PUSH, (unsigned long)samples, frames,
                           (rate & 0xffffffu) | (stereo ? (1u << 24) : 0u));
}

static inline long vibe_audio_stop(unsigned scope) {
    return vibe_audio_call(VIBE_AUDIO_STOP, scope, 0, 0);
}

/* Memory is reclaimed when the program exits. */
static inline void *vibe_alloc(unsigned count) {
    long ptr = vibe_call(VIBE_ALLOC, count, 0, 0);
    return ptr < 0 ? (void *)0 : (void *)ptr;
}

#ifdef __cplusplus
}
#endif
#endif
