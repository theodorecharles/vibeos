#ifndef VIBEOS_DOOM_PLATFORM_H
#define VIBEOS_DOOM_PLATFORM_H

/* Kernel callbacks. Disk functions return 1 on success, 0 on failure. */
unsigned doom_platform_ticks_ms(void);
void doom_platform_pump(void);
void doom_platform_log(const char *message);
int doom_platform_read_sectors(unsigned lba, unsigned count, void *out);
int doom_platform_read_sector(unsigned lba, void *sector);
int doom_platform_write_sector(unsigned lba, const void *sector);

/* Capture the original initialized data once at boot, before first use. */
void doom_prepare(void);
/* A zero start result means no usable WAD or an engine initialization error. */
int doom_start(void);
void doom_tick(void);
void doom_audio_suspend(int suspended);
int desktop_midi_play(const unsigned char *data, unsigned length);
void desktop_midi_stop(void);
int desktop_midi_active(void);
void doom_stop(void);                  /* Suspend; doom_start resumes. */
void doom_key(unsigned char scancode); /* PS/2 set 1, including releases. */
int doom_is_running(void);
int doom_has_session(void);
void doom_request_quit(void);
int doom_has_wad(void);
const unsigned *doom_framebuffer(void); /* 320 x 200 packed 0x00RRGGBB. */
unsigned doom_frame_number(void);
const char *doom_status(void);
unsigned doom_heap_used(void);

#define DOOM_WIDTH 320
#define DOOM_HEIGHT 200
#define DOOM_HEAP_START 0x02000000u
#define DOOM_HEAP_SIZE 0x04000000u
#define DOOM_WAD_HEADER_LBA 8191u
#define DOOM_WAD_DATA_LBA 8192u
#define DOOM_SAVE_LBA 196608u
#endif
