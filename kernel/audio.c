#include "audio.h"
#ifndef AUDIO_HOST_TEST
#include "pci.h"
#endif

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;

#ifndef AUDIO_HOST_TEST
extern unsigned int platform_ticks_ms(void);
#endif

#define PERIODS 8
#define FRAMES 256
#define FORMAT_STEREO_S16 0x11

#ifndef AUDIO_HOST_TEST
struct Descriptor { u32 lo, hi, length, flags; };
static struct Descriptor bdl[PERIODS] __attribute__((aligned(128)));
static short pcm[PERIODS][FRAMES * 2] __attribute__((aligned(128)));
static volatile u32 commands[256] __attribute__((aligned(128)));
static volatile struct { u32 value, info; } replies[256] __attribute__((aligned(128)));
static volatile u8 *mmio;
static unsigned stream, codec, group, command_mask, reply_mask, reply_head;
static int ready, running, command_error;
static const char *status = "No HD Audio controller";
static unsigned write_period, silent_periods;

#define R8(reg)  (*(volatile u8 *)(mmio + (reg)))
#define R16(reg) (*(volatile u16 *)(mmio + (reg)))
#define R32(reg) (*(volatile u32 *)(mmio + (reg)))
#else
static int ready = 1;
static const char *status = "Host test audio engine, 48 kHz";
#endif

/* Per-app audio bus state */
struct AudioBus {
    int vol;    /* 0..100 */
    int muted;  /* 0..1 */
    int solo;   /* 0..1 */
    int pan;    /* -100..+100 */
    int peak_l; /* 0..100 */
    int peak_r; /* 0..100 */
};

static const char *const bus_names[AUDIO_BUS_COUNT] = {
    "Music Player",
    "DOOM SFX",
    "DOOM Music",
    "System Alerts",
    "Studio Synth",
    "Native Apps"
};

/* Distinct musical two-tone chime periods (at 48 kHz) per bus.
 * Bus 3 (System Alerts) uses exact 96/64 (500 Hz -> 750 Hz) for audio_test(). */
static const unsigned bus_test_periods[AUDIO_BUS_COUNT][2] = {
    {  92u,  61u }, /* Music Player:  C5 -> G5 */
    { 240u, 180u }, /* DOOM SFX:      G3 -> C4 */
    { 160u, 108u }, /* DOOM Music:    D4 -> A4 */
    {  96u,  64u }, /* System Alerts: 500 Hz -> 750 Hz */
    { 136u,  92u }, /* Studio Synth:  F4 -> C5 */
    { 120u,  80u }  /* Native Apps:   G4 -> D5 */
};

/* Quarter-wave sine table (0..pi/2, scaled to 0..16384) */
static const short sine_q[65] = {
        0,   402,   804,  1205,  1606,  2006,  2404,  2801,
     3196,  3590,  3981,  4370,  4756,  5139,  5520,  5897,
     6270,  6639,  7005,  7366,  7723,  8076,  8423,  8765,
     9102,  9434,  9760, 10080, 10394, 10702, 11003, 11297,
    11585, 11866, 12140, 12406, 12665, 12916, 13160, 13395,
    13623, 13842, 14053, 14256, 14449, 14635, 14811, 14978,
    15137, 15286, 15426, 15557, 15679, 15791, 15893, 15986,
    16069, 16143, 16207, 16261, 16305, 16340, 16364, 16379,
    16384
};

static struct AudioBus buses[AUDIO_BUS_COUNT] = {
    {100, 0, 0, 0, 0, 0},
    {100, 0, 0, 0, 0, 0},
    {100, 0, 0, 0, 0, 0},
    {100, 0, 0, 0, 0, 0},
    {100, 0, 0, 0, 0, 0},
    {100, 0, 0, 0, 0, 0}
};

/* DOOM SFX 16-channel offset-PCM voices (routed to AUDIO_BUS_DOOM_SFX) */
struct Sample {
    const u8 *data;
    unsigned length, index, fraction, step;
    int left, right;
};
static struct Sample voices[AUDIO_CHANNELS];

/* 4 concurrent multi-track stereo WAV/PCM clips */
struct WaveTrack {
    const u8 *data;
    unsigned length, index, fraction, step, channels, bytes;
    int bus, loop;
};
static struct WaveTrack tracks[AUDIO_TRACKS];
static u8 track_pool[AUDIO_TRACKS][AUDIO_TRACK_POOL_MAX];

/* 4-voice polyphonic integer synthesizer */
struct SynthVoice {
    u32 phase, step;
    unsigned elapsed, remaining, total;
    int bus, wave, vol;
};
static struct SynthVoice synth[AUDIO_SYNTH_VOICES];

/* Ring-3 native streaming stereo PCM ring buffer (16 KiB BSS) */
static short native_ring[AUDIO_NATIVE_RING_FRAMES * 2];
static unsigned native_read, native_write, native_count, native_frac;
static unsigned native_step = 65536u;

/* Static mix scratch buffers (keeps IRQ stack usage minimal) */
static int mix_bus_l[FRAMES], mix_bus_r[FRAMES];
static int mix_sum_l[FRAMES], mix_sum_r[FRAMES];

/* Master controls, test tone state, live peaks, and MIDI music callback */
static int volume = 70, muted;
static int master_peak_l, master_peak_r;
static unsigned test_left;
static int test_bus = AUDIO_BUS_SYSTEM;
static void (*music_render)(int *, unsigned);

#ifndef AUDIO_HOST_TEST
static int matches_hda(unsigned id, unsigned class_subclass)
{
    (void)id;
    return class_subclass == 0x0403;
}

static int wait_mask(unsigned reg, int mask, int expected)
{
    unsigned began = platform_ticks_ms();
    do {
        if ((R8(reg) & mask) == expected) return 1;
        __asm__ volatile ("pause");
    } while (platform_ticks_ms() - began < 20);
    return 0;
}

static int setup_rings(void)
{
    /* Negotiate the largest implemented size, start only after programming
     * both bases. Unsolicited events and controller interrupts stay disabled. */
    u8 cs = R8(0x4e), rs = R8(0x5e);
    unsigned csize = cs & 0x40 ? 2 : cs & 0x20 ? 1 : 0;
    unsigned rsize = rs & 0x40 ? 2 : rs & 0x20 ? 1 : 0;
    command_mask = csize == 2 ? 255 : csize == 1 ? 15 : 1;
    reply_mask = rsize == 2 ? 255 : rsize == 1 ? 15 : 1;
    R8(0x4c) = 0; R8(0x5c) = 0;
    if (!wait_mask(0x4c, 2, 0) || !wait_mask(0x5c, 2, 0)) return 0;
    R8(0x4e) = csize; R8(0x5e) = rsize;
    R32(0x40) = (u32)commands; R32(0x44) = 0;
    R32(0x50) = (u32)replies;   R32(0x54) = 0;
    R16(0x48) = 0; R16(0x4a) = 0x8000; R16(0x4a) = 0;
    R16(0x58) = 0x8000; R16(0x5a) = 1;
    reply_head = R16(0x58) & reply_mask;
    R8(0x5c) = 3; R8(0x4c) = 2;
    return 1;
}

static u32 verb(unsigned node, unsigned code)
{
    if (command_error) return 0;
    unsigned tail = (R16(0x48) + 1) & command_mask;
    commands[tail] = (codec << 28) | (node << 20) | code;
    __asm__ volatile ("" ::: "memory");
    R16(0x48) = tail;
    unsigned start = platform_ticks_ms();
    do {
        if ((R16(0x58) & reply_mask) != reply_head) {
            reply_head = (reply_head + 1) & reply_mask;
            R8(0x5d) = 1; /* Acknowledge this solicited response. */
            if (!(replies[reply_head].info & 0x10) && (replies[reply_head].info & 15) == codec)
                return replies[reply_head].value;
        }
        __asm__ volatile ("pause");
    } while (platform_ticks_ms() - start < 20);
    command_error = 1;
    return 0;
}

static u32 param(unsigned node, unsigned parameter) { return verb(node, 0xf0000 | parameter); }

static void power_on(unsigned node, u32 caps)
{
    if (caps & (1u << 10)) verb(node, 0x70500);
}

static void unmute(unsigned node, u32 caps, int input_index)
{
    unsigned amp_source = (caps & 8) ? node : group;
    if (caps & 4) {
        unsigned gain = param(amp_source, 0x12) & 127;
        verb(node, 0x3b000 | gain);
    }
    if (input_index >= 0 && input_index < 16 && (caps & 2)) {
        unsigned gain = param(amp_source, 0x0d) & 127;
        verb(node, 0x37000 | (input_index << 8) | gain);
    }
}

/* Traverse from the analog output jack back to a DAC. HDA encodes
 * connection entries singly or as ranges; selector indices are expanded. */
static int connect_output(unsigned node, unsigned depth)
{
    if (!node || depth > 7 || command_error) return 0;
    u32 caps = param(node, 9);
    unsigned kind = (caps >> 20) & 15;
    if (kind == 0) {
        u32 rates = param((caps & 16) ? node : group, 0x0a);
        if (!(caps & 1) || !(rates & (1u << 6)) || !(rates & (1u << 17))) return 0;
        power_on(node, caps);
        verb(node, 0x20000 | FORMAT_STEREO_S16);
        verb(node, 0x70610);  /* Stream one, stereo channel zero. */
        unmute(node, caps, -1);
        return !command_error;
    }
    if (kind != 2 && kind != 3 && kind != 4) return 0;
    unsigned size = param(node, 0x0e), width = (size & 128) ? 16 : 8;
    unsigned per_word = 32 / width, mask = (1u << width) - 1;
    unsigned previous = 0, selected = 0;
    for (unsigned i = 0; i < (size & 127);) {
        u32 entries = verb(node, 0xf0200 | i);
        for (unsigned e = 0; e < per_word && i < (size & 127); e++, i++) {
            unsigned entry = entries & mask, endpoint = entry & (mask >> 1);
            entries >>= width;
            unsigned first = entry == endpoint ? endpoint : previous + 1;
            for (unsigned next = first; next <= endpoint && next < 128; next++, selected++) {
                if (!connect_output(next, depth + 1)) continue;
                power_on(node, caps);
                if (kind != 2) verb(node, 0x70100 | selected);
                unmute(node, caps, (int)selected);
                if (kind == 4) {
                    verb(node, 0x70740);  /* Pin output enable. */
                    if (param(node, 0x0c) & (1u << 16)) verb(node, 0x70c02);
                }
                return !command_error;
            }
            previous = endpoint;
        }
    }
    return 0;
}

static int configure_codec(void)
{
    u32 groups = param(0, 4);
    unsigned first = (groups >> 16) & 255, count = groups & 255;
    for (group = first; group < first + count && group < 128; group++) {
        if ((param(group, 5) & 255) != 1) continue;
        verb(group, 0x70500);
        u32 widgets = param(group, 4);
        unsigned start = (widgets >> 16) & 255, n = widgets & 255;
        for (unsigned node = start; node < start + n && node < 128; node++) {
            if (((param(node, 9) >> 20) & 15) != 4 || !(param(node, 0x0c) & 16)) continue;
            u32 config = verb(node, 0xf1c00);
            unsigned device = (config >> 20) & 15;
            if ((config >> 30) != 1 && device <= 2 && connect_output(node, 0)) return 1;
        }
    }
    return 0;
}

void audio_init(void)
{
    int bdf = pci_find_device(matches_hda);
    if (bdf < 0) return;
    status = "HD Audio controller unavailable";
    u32 bar = pci_read32(bdf, 16);
    if (!bar || (bar & 1) || ((bar & 6) == 4 && pci_read32(bdf, 20))) return;
    pci_enable(bdf, 6);
    mmio = (volatile u8 *)(bar & ~15u);
    R32(0x20) = 0; R32(8) &= ~1u;
    if (!wait_mask(8, 1, 0)) return;
    unsigned now = platform_ticks_ms();
    while (platform_ticks_ms() - now < 1) __asm__ volatile ("hlt");
    R32(8) |= 1;
    if (!wait_mask(8, 1, 1)) return;
    now = platform_ticks_ms();
    while (!R16(0x0e) && platform_ticks_ms() - now < 20) __asm__ volatile ("hlt");
    u16 gcap = R16(0), codecs = R16(0x0e);
    if (!((gcap >> 12) & 15) || !setup_rings()) return;
    status = "HD Audio output route unavailable";
    for (codec = 0; codec < 15; codec++)
        if ((codecs & (1u << codec)) && configure_codec()) break;
    if (codec == 15 || command_error) return;
    stream = 0x80 + 32 * ((gcap >> 8) & 15);
    R8(stream) = 0;
    if (!wait_mask(stream, 2, 0)) return;
    R8(stream) = 1;
    if (!wait_mask(stream, 1, 1)) return;
    R8(stream) = 0;
    if (!wait_mask(stream, 1, 0)) return;
    for (unsigned i = 0; i < PERIODS; i++)
        bdl[i] = (struct Descriptor){(u32)pcm[i], 0, sizeof(pcm[i]), 0};
    R32(stream + 0x18) = (u32)bdl; R32(stream + 0x1c) = 0;
    R32(stream + 8) = sizeof(pcm); R16(stream + 12) = PERIODS - 1;
    R16(stream + 18) = FORMAT_STEREO_S16;
    R8(stream + 2) = 0x10;
    status = "HD Audio stereo, 48 kHz";
    ready = 1;
}
#else
void audio_init(void)
{
    ready = 1;
    status = "Host test audio engine, 48 kHz";
}
#endif

static int valid_bus(int bus) { return (unsigned)bus < AUDIO_BUS_COUNT; }
static int valid_track(int track) { return (unsigned)track < AUDIO_TRACKS; }
static int valid_voice(int channel) { return (unsigned)channel < AUDIO_CHANNELS; }
static int valid_synth(int voice) { return (unsigned)voice < AUDIO_SYNTH_VOICES; }

int audio_available(void) { return ready; }
const char *audio_output(void) { return status; }
int audio_volume(void) { return volume; }
int audio_muted(void) { return muted; }

void audio_set_master(int level, int mute)
{
    unsigned flags = audio_lock();
    volume = level < 0 ? 0 : level > 100 ? 100 : level;
    muted = !!mute;
    if (muted || !volume) {
        master_peak_l = 0;
        master_peak_r = 0;
    }
    audio_unlock(flags);
}

const char *audio_bus_name(int bus)
{
    if (!valid_bus(bus)) return "Unknown";
    return bus_names[bus];
}

void audio_bus_get(int bus, int *vol, int *muted_out, int *solo, int *pan)
{
    if (!valid_bus(bus)) {
        if (vol) *vol = 0;
        if (muted_out) *muted_out = 0;
        if (solo) *solo = 0;
        if (pan) *pan = 0;
        return;
    }
    unsigned flags = audio_lock();
    if (vol) *vol = buses[bus].vol;
    if (muted_out) *muted_out = buses[bus].muted;
    if (solo) *solo = buses[bus].solo;
    if (pan) *pan = buses[bus].pan;
    audio_unlock(flags);
}

void audio_bus_set(int bus, int vol, int mute, int solo, int pan)
{
    if (!valid_bus(bus)) return;
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;
    if (pan < -100) pan = -100;
    if (pan > 100) pan = 100;
    unsigned flags = audio_lock();
    buses[bus].vol = vol;
    buses[bus].muted = !!mute;
    buses[bus].solo = !!solo;
    buses[bus].pan = pan;
    if (buses[bus].muted || !buses[bus].vol) {
        buses[bus].peak_l = 0;
        buses[bus].peak_r = 0;
    }
    audio_unlock(flags);
}

void audio_bus_peak(int bus, int *left, int *right)
{
    if (!valid_bus(bus)) {
        if (left) *left = 0;
        if (right) *right = 0;
        return;
    }
    unsigned flags = audio_lock();
    if (left) *left = buses[bus].peak_l;
    if (right) *right = buses[bus].peak_r;
    audio_unlock(flags);
}

void audio_master_peak(int *left, int *right)
{
    unsigned flags = audio_lock();
    if (left) *left = master_peak_l;
    if (right) *right = master_peak_r;
    audio_unlock(flags);
}

void audio_test_bus(int bus)
{
    if (!ready || !valid_bus(bus)) return;
    unsigned flags = audio_lock();
    test_bus = bus;
    test_left = AUDIO_RATE / 2u;
    audio_unlock(flags);
}

void audio_test(void)
{
    audio_test_bus(AUDIO_BUS_SYSTEM);
}

static unsigned little16(const u8 *p) { return p[0] | ((unsigned)p[1] << 8); }
static unsigned little32(const u8 *p) { return little16(p) | (little16(p + 2) << 16); }
static int fourcc(const u8 *p, const char *s)
{
    return p[0] == (u8)s[0] && p[1] == (u8)s[1] && p[2] == (u8)s[2] && p[3] == (u8)s[3];
}

static int parse_wav(const u8 *file, unsigned length, struct WaveTrack *out)
{
    if (!file || length < 12u || !fourcc(file, "RIFF") || !fourcc(file + 8, "WAVE"))
        return 0;
    unsigned riff_size = little32(file + 4);
    if (riff_size < 4u || riff_size > length - 8u) return 0;
    unsigned end = 8u + riff_size, channels = 0, rate = 0, bytes = 0;
    const u8 *samples = 0;
    unsigned sample_bytes = 0;
    for (unsigned i = 12u; end - i >= 8u;) {
        const u8 *chunk = file + i, *data = chunk + 8;
        unsigned size = little32(chunk + 4);
        i += 8u;
        if (size > end - i) return 0;
        if (fourcc(chunk, "fmt ") && size >= 16u) {
            if (little16(data) != 1u) return 0;
            channels = little16(data + 2);
            rate = little32(data + 4);
            unsigned bits = little16(data + 14);
            if ((channels != 1u && channels != 2u) || (bits != 8u && bits != 16u) ||
                rate < 1000u || rate > 96000u || little16(data + 12) != channels * bits / 8u)
                return 0;
            bytes = bits / 8u;
        } else if (fourcc(chunk, "data")) {
            samples = data;
            sample_bytes = size;
        }
        i += size;
        if ((size & 1u) && i < end) i++;
    }
    if (!channels || !samples || !sample_bytes || sample_bytes % (bytes * channels))
        return 0;
    out->data = samples;
    out->length = sample_bytes / (bytes * channels);
    out->index = 0;
    out->fraction = 0;
    out->step = (rate << 15) / (AUDIO_RATE / 2u);
    out->channels = channels;
    out->bytes = bytes;
    return 1;
}

int audio_track_play(int track, int bus, const u8 *wav, unsigned len, int loop)
{
    if (!ready || !valid_track(track) || !valid_bus(bus)) return 0;
    struct WaveTrack parsed;
    if (!parse_wav(wav, len, &parsed)) return 0;
    parsed.bus = bus;
    parsed.loop = !!loop;
    unsigned flags = audio_lock();
    tracks[track] = parsed;
    audio_unlock(flags);
    return 1;
}

int audio_track_play_copy(int track, int bus, const u8 *wav, unsigned len, int loop)
{
    if (!ready || !valid_track(track) || !valid_bus(bus) || !wav ||
        !len || len > AUDIO_TRACK_POOL_MAX)
        return 0;
    struct WaveTrack parsed;
    if (!parse_wav(wav, len, &parsed)) return 0;
    unsigned offset = (unsigned)(parsed.data - wav);
    parsed.bus = bus;
    parsed.loop = !!loop;
    unsigned flags = audio_lock();
    tracks[track].data = 0;
    for (unsigned i = 0; i < len; i++) {
        track_pool[track][i] = wav[i];
    }
    parsed.data = track_pool[track] + offset;
    tracks[track] = parsed;
    audio_unlock(flags);
    return 1;
}

void audio_track_stop(int track)
{
    if (!valid_track(track)) return;
    unsigned flags = audio_lock();
    tracks[track].data = 0;
    audio_unlock(flags);
}

int audio_track_active(int track)
{
    return valid_track(track) && tracks[track].data != 0;
}

int audio_track_bus(int track)
{
    if (!valid_track(track) || !tracks[track].data) return -1;
    return tracks[track].bus;
}

void audio_track_stop_all(void)
{
    unsigned flags = audio_lock();
    for (unsigned i = 0; i < AUDIO_TRACKS; i++) tracks[i].data = 0;
    audio_unlock(flags);
}

int audio_wav_active(void) { return audio_track_active(0); }
void audio_wav_stop(void) { audio_track_stop(0); }
int audio_wav_play(const u8 *file, unsigned length)
{
    return audio_track_play(0, AUDIO_BUS_MUSIC, file, length, 0);
}

/* Pure 32-bit phase step: 2^32 / 48000 = 89478 + 182/375. */
static u32 synth_phase_step(unsigned freq_hz)
{
    return freq_hz * 89478u + (freq_hz * 182u + 187u) / 375u;
}

int audio_synth_play(int voice, int bus, unsigned freq_hz, int wave,
                     int vol, unsigned ms)
{
    if (!ready || !valid_bus(bus) || freq_hz < 20u || freq_hz > 20000u || !ms)
        return -1;
    if (ms > 30000u) ms = 30000u;
    if (wave < 0) wave = 0;
    if (wave > 3) wave = 3;
    if (vol < 0) vol = 0;
    if (vol > 100) vol = 100;

    unsigned flags = audio_lock();
    if (voice < 0) {
        int chosen = 0;
        for (int i = 0; i < AUDIO_SYNTH_VOICES; i++) {
            if (!synth[i].remaining) { chosen = i; break; }
            if (synth[i].remaining < synth[chosen].remaining) chosen = i;
        }
        voice = chosen;
    } else if (!valid_synth(voice)) {
        audio_unlock(flags);
        return -1;
    }

    unsigned total = ms * (AUDIO_RATE / 1000u);
    struct SynthVoice *v = &synth[voice];
    v->phase = 0;
    v->step = synth_phase_step(freq_hz);
    v->elapsed = 0;
    v->remaining = total;
    v->total = total;
    v->bus = bus;
    v->wave = wave;
    v->vol = vol;
    audio_unlock(flags);
    return voice;
}

void audio_synth_stop(int voice)
{
    if (!valid_synth(voice)) return;
    unsigned flags = audio_lock();
    synth[voice].remaining = 0;
    audio_unlock(flags);
}

void audio_synth_stop_all(void)
{
    unsigned flags = audio_lock();
    for (int i = 0; i < AUDIO_SYNTH_VOICES; i++) synth[i].remaining = 0;
    audio_unlock(flags);
}

int audio_synth_active(void)
{
    int count = 0;
    for (int i = 0; i < AUDIO_SYNTH_VOICES; i++) {
        if (synth[i].remaining) count++;
    }
    return count;
}

int audio_native_push(const short *samples, unsigned frames,
                      unsigned rate, int stereo)
{
    if (!ready || !samples || !frames || rate < 1000u || rate > 96000u)
        return 0;
    unsigned flags = audio_lock();
    if (!native_count) native_frac = 0;
    native_step = (rate << 15) / (AUDIO_RATE / 2u);
    unsigned avail = AUDIO_NATIVE_RING_FRAMES - native_count;
    unsigned accept = frames < avail ? frames : avail;
    for (unsigned i = 0; i < accept; i++) {
        short l = stereo ? samples[i * 2u] : samples[i];
        short r = stereo ? samples[i * 2u + 1u] : l;
        native_ring[native_write * 2u] = l;
        native_ring[native_write * 2u + 1u] = r;
        native_write = (native_write + 1u) & (AUDIO_NATIVE_RING_FRAMES - 1u);
    }
    native_count += accept;
    audio_unlock(flags);
    return (int)accept;
}

unsigned audio_native_queued(void)
{
    return native_count;
}

void audio_native_clear(void)
{
    unsigned flags = audio_lock();
    native_read = 0;
    native_write = 0;
    native_count = 0;
    native_frac = 0;
    audio_unlock(flags);
}

void audio_sample_volume(int channel, int level, int separation)
{
    if (!valid_voice(channel)) return;
    unsigned flags = audio_lock();
    voices[channel].left = level * (254 - separation) / 127;
    voices[channel].right = level * separation / 127;
    audio_unlock(flags);
}

int audio_start_sample(int channel, const u8 *data, unsigned length,
                       unsigned rate, int level, int separation)
{
    if (!ready || !valid_voice(channel) || !data || !length || rate < 1000u || rate > 96000u)
        return -1;
    unsigned flags = audio_lock();
    struct Sample *v = &voices[channel];
    v->length = length; v->index = 0; v->fraction = 0;
    v->step = (rate << 15) / (AUDIO_RATE / 2u);
    v->left = level * (254 - separation) / 127;
    v->right = level * separation / 127;
    v->data = data;
    audio_unlock(flags);
    return channel;
}

int audio_sample_active(int channel) { return valid_voice(channel) && voices[channel].data != 0; }
void audio_stop_sample(int channel)
{
    if (!valid_voice(channel)) return;
    unsigned flags = audio_lock();
    voices[channel].data = 0;
    audio_unlock(flags);
}

void audio_stop_effects(void)
{
    unsigned flags = audio_lock();
    for (unsigned i = 0; i < AUDIO_CHANNELS; i++) voices[i].data = 0;
    audio_unlock(flags);
}

void audio_music_renderer(void (*render)(int *, unsigned))
{
    music_render = render;
}

int audio_active_tracks(void)
{
    int count = 0;
    for (unsigned i = 0; i < AUDIO_TRACKS; i++) {
        if (tracks[i].data) count++;
    }
    for (unsigned i = 0; i < AUDIO_SYNTH_VOICES; i++) {
        if (synth[i].remaining) count++;
    }
    for (unsigned i = 0; i < AUDIO_CHANNELS; i++) {
        if (voices[i].data) count++;
    }
    if (music_render) count++;
    if (test_left) count++;
    if (native_count) count++;
    return count;
}

unsigned audio_bus_active_mask(void)
{
    unsigned mask = 0;
    for (unsigned i = 0; i < AUDIO_TRACKS; i++) {
        if (tracks[i].data && valid_bus(tracks[i].bus))
            mask |= (1u << (unsigned)tracks[i].bus);
    }
    for (unsigned i = 0; i < AUDIO_SYNTH_VOICES; i++) {
        if (synth[i].remaining && valid_bus(synth[i].bus))
            mask |= (1u << (unsigned)synth[i].bus);
    }
    for (unsigned i = 0; i < AUDIO_CHANNELS; i++) {
        if (voices[i].data) {
            mask |= (1u << AUDIO_BUS_DOOM_SFX);
            break;
        }
    }
    if (music_render) mask |= (1u << AUDIO_BUS_DOOM_MUS);
    if (test_left && valid_bus(test_bus)) mask |= (1u << (unsigned)test_bus);
    if (native_count) mask |= (1u << AUDIO_BUS_NATIVE);
    return mask;
}

static int wave_sample(const u8 *p, unsigned bytes)
{
    return bytes == 1u ? ((int)*p - 128) * 256 : (short)little16(p);
}

static int synth_sine(u32 phase)
{
    u32 q = phase >> 30;
    u32 idx = (phase >> 24) & 63u;
    u32 frac = (phase >> 16) & 255u;
    if (q & 1u) {
        idx = 63u - idx;
        frac = 255u - frac;
    }
    int a = sine_q[idx];
    int b = sine_q[idx + 1u];
    int v = a + (((b - a) * (int)frac) >> 8);
    return (q & 2u) ? -v : v;
}

static int synth_sample(const struct SynthVoice *v)
{
    int s;
    if (v->wave == AUDIO_WAVE_SQUARE) {
        s = (v->phase & 0x80000000u) ? -12000 : 12000;
    } else if (v->wave == AUDIO_WAVE_SAW) {
        s = (((int)(v->phase >> 17) - 16384) * 3) / 4;
    } else if (v->wave == AUDIO_WAVE_CHIME) {
        s = (synth_sine(v->phase) * 8 +
             synth_sine(v->phase * 2u) * 4 +
             synth_sine(v->phase * 3u) * 2) / 14;
        unsigned denom = (v->total >> 8) + 1u;
        unsigned d = v->remaining / denom;
        if (d > 256u) d = 256u;
        unsigned env = (d * d + 128u) >> 8;
        env = 64u + ((env * 192u) >> 8);
        s = (s * (int)env) >> 8;
    } else {
        s = synth_sine(v->phase);
    }

    unsigned att = v->total < 480u ? v->total / 2u : 240u;
    if (!att) att = 1u;
    if (v->elapsed < att) {
        s = (s * (int)v->elapsed) / (int)att;
    } else if (v->remaining < att) {
        s = (s * (int)v->remaining) / (int)att;
    }
    return (s * v->vol) / 100;
}

static int peak_pct(int max_abs)
{
    if (max_abs <= 0) return 0;
    if (max_abs >= 32767) return 100;
    return (max_abs * 100 + 163) / 32767;
}

static int update_peak(int prev, int cur)
{
    if (cur >= prev) return cur;
    return prev > 4 ? prev - 4 : 0;
}

static short output_sample(int s)
{
    if (muted || !volume) return 0;
    if (s > 10000000) s = 10000000;
    if (s < -10000000) s = -10000000;
    s = (s * volume) / 100;
    return s < -32768 ? -32768 : s > 32767 ? 32767 : (short)s;
}

static void mix_period_into(short *dst)
{
    for (unsigned i = 0; i < FRAMES; i++) {
        mix_sum_l[i] = 0;
        mix_sum_r[i] = 0;
    }

    int any_solo = 0;
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        if (buses[b].solo) {
            any_solo = 1;
            break;
        }
    }

    unsigned active_mask = audio_bus_active_mask();

    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        int audible = !buses[b].muted && (!any_solo || buses[b].solo) && buses[b].vol > 0;
        if (!(active_mask & (1u << (unsigned)b))) {
            if (!audible) {
                buses[b].peak_l = 0;
                buses[b].peak_r = 0;
            } else {
                buses[b].peak_l = update_peak(buses[b].peak_l, 0);
                buses[b].peak_r = update_peak(buses[b].peak_r, 0);
            }
            continue;
        }

        for (unsigned i = 0; i < FRAMES; i++) {
            mix_bus_l[i] = 0;
            mix_bus_r[i] = 0;
        }

        /* 1. MIDI / DOOM music renderer (AUDIO_BUS_DOOM_MUS) */
        if (b == AUDIO_BUS_DOOM_MUS && music_render) {
            music_render(mix_bus_l, FRAMES);
            for (unsigned i = 0; i < FRAMES; i++) mix_bus_r[i] = mix_bus_l[i];
        }

        /* 2. DOOM SFX 16-channel voices (AUDIO_BUS_DOOM_SFX) */
        if (b == AUDIO_BUS_DOOM_SFX) {
            for (unsigned ch = 0; ch < AUDIO_CHANNELS; ch++) {
                struct Sample *v = &voices[ch];
                if (!v->data) continue;
                for (unsigned i = 0; i < FRAMES; i++) {
                    int sample = (int)v->data[v->index] - 128;
                    mix_bus_l[i] += sample * v->left;
                    mix_bus_r[i] += sample * v->right;
                    v->fraction += v->step;
                    v->index += v->fraction >> 16;
                    v->fraction &= 65535u;
                    if (v->index >= v->length) { v->data = 0; break; }
                }
            }
        }

        /* 3. Ring-3 Native streaming PCM ring (AUDIO_BUS_NATIVE) */
        if (b == AUDIO_BUS_NATIVE && native_count > 0) {
            for (unsigned i = 0; i < FRAMES && native_count > 0; i++) {
                unsigned idx0 = native_read;
                int l0 = native_ring[idx0 * 2u];
                int r0 = native_ring[idx0 * 2u + 1u];
                int l = l0, r = r0;
                if (native_step != 65536u && native_count >= 2u) {
                    unsigned idx1 = (idx0 + 1u) & (AUDIO_NATIVE_RING_FRAMES - 1u);
                    int l1 = native_ring[idx1 * 2u];
                    int r1 = native_ring[idx1 * 2u + 1u];
                    int f = (int)(native_frac >> 8);
                    l = l0 + (((l1 - l0) * f) >> 8);
                    r = r0 + (((r1 - r0) * f) >> 8);
                }
                mix_bus_l[i] += l;
                mix_bus_r[i] += r;
                native_frac += native_step;
                unsigned adv = native_frac >> 16;
                native_frac &= 65535u;
                if (adv >= native_count) {
                    native_read = (native_read + native_count) & (AUDIO_NATIVE_RING_FRAMES - 1u);
                    native_count = 0;
                    native_frac = 0;
                    break;
                }
                native_read = (native_read + adv) & (AUDIO_NATIVE_RING_FRAMES - 1u);
                native_count -= adv;
            }
        }

        /* 4. Multi-track stereo WAV/PCM clips assigned to this bus */
        for (unsigned ti = 0; ti < AUDIO_TRACKS; ti++) {
            struct WaveTrack *t = &tracks[ti];
            if (!t->data || t->bus != b) continue;
            for (unsigned i = 0; i < FRAMES; i++) {
                const u8 *sample = t->data + t->index * t->bytes * t->channels;
                int mono = wave_sample(sample, t->bytes);
                mix_bus_l[i] += mono;
                mix_bus_r[i] += t->channels == 1u ? mono : wave_sample(sample + t->bytes, t->bytes);
                t->fraction += t->step;
                t->index += t->fraction >> 16;
                t->fraction &= 65535u;
                if (t->index >= t->length) {
                    if (t->loop) {
                        while (t->index >= t->length) t->index -= t->length;
                    } else {
                        t->data = 0;
                        break;
                    }
                }
            }
        }

        /* 5. 4-voice polyphonic real-time synthesizer assigned to this bus */
        for (unsigned si = 0; si < AUDIO_SYNTH_VOICES; si++) {
            struct SynthVoice *sv = &synth[si];
            if (!sv->remaining || sv->bus != b) continue;
            for (unsigned i = 0; i < FRAMES && sv->remaining; i++) {
                int s = synth_sample(sv);
                mix_bus_l[i] += s;
                mix_bus_r[i] += s;
                sv->phase += sv->step;
                sv->elapsed++;
                sv->remaining--;
            }
        }

        /* 6. Per-bus test chime (audio_test() routes through AUDIO_BUS_SYSTEM) */
        if (test_left && test_bus == b) {
            unsigned p1 = bus_test_periods[b][0];
            unsigned p2 = bus_test_periods[b][1];
            for (unsigned i = 0; i < FRAMES && test_left; i++) {
                unsigned elapsed = AUDIO_RATE / 2u - test_left;
                unsigned period = elapsed < AUDIO_RATE / 4u ? p1 : p2;
                unsigned phase = elapsed % period;
                int tri = (int)(phase < period / 2u ? phase : period - phase) * 22000 / (int)period - 5500;
                unsigned gain = elapsed < 240u ? elapsed : test_left < 240u ? test_left : 240u;
                tri = tri * (int)gain / 240;
                mix_bus_l[i] += tri;
                mix_bus_r[i] += tri;
                test_left--;
            }
        }

        /* Apply bus mute/solo/volume/pan, track live peak VU, accumulate to master */
        if (!audible) {
            buses[b].peak_l = 0;
            buses[b].peak_r = 0;
            continue;
        }

        int vol = buses[b].vol;
        int pan = buses[b].pan;
        int pan_l = pan > 0 ? 100 - pan : 100;
        int pan_r = pan < 0 ? 100 + pan : 100;
        int max_l = 0, max_r = 0;

        for (unsigned i = 0; i < FRAMES; i++) {
            int sl = mix_bus_l[i];
            int sr = mix_bus_r[i];
            if (sl > 10000000) sl = 10000000;
            else if (sl < -10000000) sl = -10000000;
            if (sr > 10000000) sr = 10000000;
            else if (sr < -10000000) sr = -10000000;

            if (vol != 100) {
                sl = (sl * vol) / 100;
                sr = (sr * vol) / 100;
            }
            if (pan_l != 100) sl = (sl * pan_l) / 100;
            if (pan_r != 100) sr = (sr * pan_r) / 100;

            int al = sl < 0 ? -sl : sl;
            int ar = sr < 0 ? -sr : sr;
            if (al > max_l) max_l = al;
            if (ar > max_r) max_r = ar;

            mix_sum_l[i] += sl;
            mix_sum_r[i] += sr;
        }

        buses[b].peak_l = update_peak(buses[b].peak_l, peak_pct(max_l));
        buses[b].peak_r = update_peak(buses[b].peak_r, peak_pct(max_r));
    }

    int m_max_l = 0, m_max_r = 0;
    for (unsigned i = 0; i < FRAMES; i++) {
        short ol = output_sample(mix_sum_l[i]);
        short or_ = output_sample(mix_sum_r[i]);
        dst[2u * i] = ol;
        dst[2u * i + 1u] = or_;
        int al = ol < 0 ? -(int)ol : (int)ol;
        int ar = or_ < 0 ? -(int)or_ : (int)or_;
        if (al > m_max_l) m_max_l = al;
        if (ar > m_max_r) m_max_r = ar;
    }

    if (muted || !volume) {
        master_peak_l = 0;
        master_peak_r = 0;
    } else {
        master_peak_l = update_peak(master_peak_l, peak_pct(m_max_l));
        master_peak_r = update_peak(master_peak_r, peak_pct(m_max_r));
    }
}

#ifndef AUDIO_HOST_TEST
static void mix_period(unsigned p)
{
    mix_period_into(pcm[p]);
}

/* Fill only the next two whole periods. Last mixed frames drain before the
 * controller is stopped, so an idle guest doesn't keep the host mixer awake. */
void audio_tick(unsigned ms)
{
    if (!ready || (ms & 1u)) return;
    int sources = audio_bus_active_mask() != 0;
    if (!running && !sources) {
        for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
            if (buses[b].peak_l) buses[b].peak_l = update_peak(buses[b].peak_l, 0);
            if (buses[b].peak_r) buses[b].peak_r = update_peak(buses[b].peak_r, 0);
        }
        if (master_peak_l) master_peak_l = update_peak(master_peak_l, 0);
        if (master_peak_r) master_peak_r = update_peak(master_peak_r, 0);
        return;
    }
    unsigned pos = R32(stream + 4) / sizeof(pcm[0]) % PERIODS;
    if (!running) {
        write_period = pos;
        silent_periods = 0;
    }
    unsigned end = (pos + 3u) % PERIODS;
    /* A long host pause can advance DMA past the writer. Never write the
     * period currently playing when catching up. */
    if (running && (write_period + PERIODS - pos) % PERIODS > 3u)
        write_period = (pos + 1u) % PERIODS;
    if (running && write_period == pos) write_period = (pos + 1u) % PERIODS;
    while (write_period != end) {
        mix_period(write_period);
        write_period = (write_period + 1u) % PERIODS;
        silent_periods = sources ? 0 : silent_periods + 1u;
    }
    if (!running) {
        R8(stream) = 2; running = 1;
    } else if (silent_periods >= PERIODS + 3u) {
        R8(stream) = 0; running = 0;
    }
}
#else
void audio_tick(unsigned ms)
{
    (void)ms;
}

void audio_test_mix_frame(short *out_stereo_256)
{
    mix_period_into(out_stereo_256);
}

void audio_test_reset(void)
{
    ready = 1;
    volume = 100;
    muted = 0;
    master_peak_l = 0;
    master_peak_r = 0;
    test_left = 0;
    test_bus = AUDIO_BUS_SYSTEM;
    music_render = 0;
    audio_stop_effects();
    audio_track_stop_all();
    audio_synth_stop_all();
    audio_native_clear();
    native_step = 65536u;
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        buses[b].vol = 100;
        buses[b].muted = 0;
        buses[b].solo = 0;
        buses[b].pan = 0;
        buses[b].peak_l = 0;
        buses[b].peak_r = 0;
    }
}
#endif
