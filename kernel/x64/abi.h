#ifndef VIBEOS_X64_ABI_H
#define VIBEOS_X64_ABI_H

/* VibeOS ELF64 ABI. Issue int $0x80 with the call number in RAX and
 * arguments, in order, in RDI, RSI, RDX, RCX. RAX receives either a
 * nonnegative result or a negative error code. No host libc is needed. */
#define VIBE_EXIT       0  /* (status) terminate, low 32 bits of status */
#define VIBE_WRITE      1  /* (fd, src, length) fd 1 and 2 go to the terminal */
#define VIBE_READ_FILE  2  /* (path, dst, capacity) entire file or -VIBE_ENOSPC */
#define VIBE_CLOCK_MS   3  /* () unsigned uptime, wraps every 2^32 ms */
#define VIBE_SAVE_FILE  4  /* (path, src, length) create under /home/user */
#define VIBE_ALLOC      5  /* (bytes) zeroed page-aligned RW memory until exit */
#define VIBE_PREAD_FILE 6  /* (path, dst, capacity, offset) short read at EOF */
#define VIBE_FILE_SIZE  7  /* (path) file length in bytes */
#define VIBE_SLEEP      8  /* (milliseconds) suspend this task, zero yields */
#define VIBE_CANVAS     9  /* (op, a, b, c) drawing and input */
#define VIBE_AUDIO      10 /* (op, a, b, c) multi-track audio & per-app mixer */
#define VIBE_SLEEP_MAX_MS 10000u

/* Multi-track audio & per-app mixer operations (syscall VIBE_AUDIO). */
#define VIBE_AUDIO_INFO     0 /* () -> avail|(muted<<1)|(vol<<8)|(tracks<<16) */
#define VIBE_AUDIO_MASTER   1 /* (vol 0..100, muted 0..1) */
#define VIBE_AUDIO_BUS_GET  2 /* (bus) -> vol|(muted<<8)|(solo<<9)|((pan+100)<<16) */
#define VIBE_AUDIO_BUS_SET  3 /* (bus, vol|(muted<<8)|(solo<<9), pan+100) */
#define VIBE_AUDIO_BUS_PEAK 4 /* (bus; 255=master) -> peak_l|(peak_r<<8) */
#define VIBE_AUDIO_SYNTH    5 /* (voice|(bus<<8)|(wave<<16), freq|(vol<<16), ms) */
#define VIBE_AUDIO_PCM_PUSH 6 /* (ptr_s16, frames, rate|(stereo<<24)) */
#define VIBE_AUDIO_STOP     7 /* (scope: 0=all, 1=tracks, 2=synth, 3=native) */
#define VIBE_AUDIO_BUSES    6u

/* Arguments for each canvas operation follow the opcode. All coordinates
 * and sizes are unsigned 16-bit integers. */
#define VIBE_CANVAS_OPEN     0
#define VIBE_CANVAS_COLOR    1  /* (0xRRGGBB) */
#define VIBE_CANVAS_RECT     2  /* (x, y, width | (height << 16)) */
#define VIBE_CANVAS_CIRCLE   3  /* (x, y, radius) */
#define VIBE_CANVAS_TEXT     4  /* (x, y, text) printable ASCII, NUL terminated */
#define VIBE_CANVAS_SHOW     5
#define VIBE_CANVAS_KEY      6
#define VIBE_CANVAS_CLICK    7
#define VIBE_CANVAS_MOUSE_X  8
#define VIBE_CANVAS_MOUSE_Y  9
#define VIBE_CANVAS_TEXT_MAX 80u /* Excludes the terminating NUL. */

/* VibeUI uses VIBE_CANVAS with the same bounded ASCII text in RCX.
 * Scalar inputs in RSI are zero-extended i32 bit patterns. */
#define VIBE_UI_BEGIN      10  /* (0, 0, title) */
#define VIBE_UI_LABEL      11  /* (0, 0, label) */
#define VIBE_UI_BUTTON     12  /* (0, 0, label) returns activation */
#define VIBE_UI_CHECK      13  /* (checked, 0, label) returns new state */
#define VIBE_UI_SLIDER     14  /* (value, 0, label) returns new value in 0..100 */
#define VIBE_UI_PROGRESS   15  /* (value) */
#define VIBE_UI_ROW        16  /* (columns) */
#define VIBE_UI_END        17  /* present this frame */
#define VIBE_CANVAS_BLIT   18  /* (x | (y<<16), w | (h<<16), u32 rgb pixels) */

#define VIBE_PATH_MAX  256u   /* Includes the terminating NUL. */
#define VIBE_IO_MAX    65536u /* Per-call limit for file and terminal I/O. */

#define VIBE_ENOENT       2
#define VIBE_EIO          5
#define VIBE_EBADF        9
#define VIBE_ENOMEM      12
#define VIBE_EACCES      13
#define VIBE_EFAULT      14
#define VIBE_EEXIST      17
#define VIBE_EISDIR      21
#define VIBE_EINVAL      22
#define VIBE_ENOSPC      28
#define VIBE_ENAMETOOLONG 36
#define VIBE_ENOSYS      38

#endif
