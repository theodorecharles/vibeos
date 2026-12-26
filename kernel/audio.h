#ifndef VIBEOS_AUDIO_H
#define VIBEOS_AUDIO_H

#define AUDIO_RATE 48000
#define AUDIO_CHANNELS 16

/* Per-app audio mixer buses */
#define AUDIO_BUS_COUNT    6
#define AUDIO_BUS_MUSIC    0
#define AUDIO_BUS_DOOM_SFX 1
#define AUDIO_BUS_DOOM_MUS 2
#define AUDIO_BUS_SYSTEM   3
#define AUDIO_BUS_SYNTH    4
#define AUDIO_BUS_NATIVE   5

/* Multi-track concurrent WAV/PCM playback */
#define AUDIO_TRACKS 4
#define AUDIO_TRACK_POOL_MAX 16384

/* Polyphonic real-time integer synthesizer */
#define AUDIO_SYNTH_VOICES 4
#define AUDIO_WAVE_SINE    0
#define AUDIO_WAVE_SQUARE  1
#define AUDIO_WAVE_SAW     2
#define AUDIO_WAVE_CHIME   3

/* Ring-3 native streaming PCM ring buffer (4096 stereo S16 frames = 16 KiB) */
#define AUDIO_NATIVE_RING_FRAMES 4096

/* Native stereo output. DMA buffers and mixer are serviced by the PIT so
 * filesystem writes and framebuffer redraws cannot starve active playback. */
void audio_init(void);
void audio_tick(unsigned ms);
int audio_available(void);
const char *audio_output(void);
int audio_volume(void);
int audio_muted(void);
void audio_set_master(int volume, int muted);
void audio_test(void);
void audio_test_bus(int bus);

/* Classic Track-0 WAV playback (routed to AUDIO_BUS_MUSIC) */
int audio_wav_play(const unsigned char *data, unsigned length);
void audio_wav_stop(void);
int audio_wav_active(void);

/* 4-track concurrent stereo WAV/PCM playback */
int audio_track_play(int track, int bus, const unsigned char *wav,
                     unsigned len, int loop);
int audio_track_play_copy(int track, int bus, const unsigned char *wav,
                          unsigned len, int loop);
void audio_track_stop(int track);
int audio_track_active(int track);
int audio_track_bus(int track);
void audio_track_stop_all(void);

/* 4-voice polyphonic real-time synthesizer */
int audio_synth_play(int voice, int bus, unsigned freq_hz, int wave,
                     int vol, unsigned ms);
void audio_synth_stop(int voice);
void audio_synth_stop_all(void);
int audio_synth_active(void);

/* Ring-3 native streaming PCM ring (routed to AUDIO_BUS_NATIVE) */
int audio_native_push(const short *samples, unsigned frames,
                      unsigned rate, int stereo);
unsigned audio_native_queued(void);
void audio_native_clear(void);

/* Per-bus mixer controls, solo isolation, stereo pan & live peak VU metering */
const char *audio_bus_name(int bus);
void audio_bus_get(int bus, int *vol, int *muted, int *solo, int *pan);
void audio_bus_set(int bus, int vol, int muted, int solo, int pan);
void audio_bus_peak(int bus, int *left, int *right);
void audio_master_peak(int *left, int *right);
int audio_active_tracks(void);
unsigned audio_bus_active_mask(void);

/* DOOM SFX sample voices (routed to AUDIO_BUS_DOOM_SFX) */
int audio_start_sample(int channel, const unsigned char *pcm, unsigned length,
                       unsigned rate, int volume, int separation);
void audio_stop_sample(int channel);
int audio_sample_active(int channel);
void audio_sample_volume(int channel, int volume, int separation);
void audio_stop_effects(void);

/* Renderer writes mono signed samples, or silence, on the timer IRQ.
 * Routed to AUDIO_BUS_DOOM_MUS. Install/remove while editing score/data. */
void audio_music_renderer(void (*render)(int *, unsigned));

#ifdef AUDIO_HOST_TEST
static inline unsigned audio_lock(void) { return 0; }
static inline void audio_unlock(unsigned flags) { (void)flags; }
void audio_test_mix_frame(short *out_stereo_256);
void audio_test_reset(void);
#else
static inline unsigned audio_lock(void)
{
    unsigned flags;
    __asm__ volatile ("pushfl; popl %0; cli" : "=r"(flags) : : "memory");
    return flags;
}
static inline void audio_unlock(unsigned flags)
{
    __asm__ volatile ("pushl %0; popfl" : : "r"(flags) : "memory", "cc");
}
#endif

#endif
