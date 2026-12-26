/* Host unit test suite exercising VibeOS's REAL multi-channel audio mixer
 * (mix_period_into) directly on Linux.
 *
 * Build & run:
 *   gcc -O2 -Wall -Wextra -Werror -DAUDIO_HOST_TEST tests/test-audio-mixer.c \
 *       -o build/antigravity/test-audio-mixer && build/antigravity/test-audio-mixer
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../kernel/audio.c"

static int tests_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        exit(1); \
    } \
} while (0)

static void put_le16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)(v & 0xffu);
    p[1] = (unsigned char)((v >> 8) & 0xffu);
}

static void put_le32(unsigned char *p, unsigned v)
{
    put_le16(p, v & 0xffffu);
    put_le16(p + 2, (v >> 16) & 0xffffu);
}

static unsigned build_wav_s16_stereo(unsigned char *buf, unsigned cap,
                                     unsigned rate, unsigned frames,
                                     short l_val, short r_val)
{
    unsigned data_bytes = frames * 4u;
    CHECK(44u + data_bytes <= cap);
    memcpy(buf, "RIFF", 4);
    put_le32(buf + 4, 36u + data_bytes);
    memcpy(buf + 8, "WAVEfmt ", 8);
    put_le32(buf + 16, 16u);
    put_le16(buf + 20, 1u);          /* PCM */
    put_le16(buf + 22, 2u);          /* stereo */
    put_le32(buf + 24, rate);
    put_le32(buf + 28, rate * 4u);
    put_le16(buf + 32, 4u);          /* block align */
    put_le16(buf + 34, 16u);         /* bits per sample */
    memcpy(buf + 36, "data", 4);
    put_le32(buf + 40, data_bytes);
    for (unsigned i = 0; i < frames; i++) {
        put_le16(buf + 44u + i * 4u, (unsigned)(unsigned short)l_val);
        put_le16(buf + 44u + i * 4u + 2u, (unsigned)(unsigned short)r_val);
    }
    return 44u + data_bytes;
}

static unsigned build_wav_s16_mono(unsigned char *buf, unsigned cap,
                                   unsigned rate, unsigned frames, short val)
{
    unsigned data_bytes = frames * 2u;
    CHECK(44u + data_bytes <= cap);
    memcpy(buf, "RIFF", 4);
    put_le32(buf + 4, 36u + data_bytes);
    memcpy(buf + 8, "WAVEfmt ", 8);
    put_le32(buf + 16, 16u);
    put_le16(buf + 20, 1u);
    put_le16(buf + 22, 1u);          /* mono */
    put_le32(buf + 24, rate);
    put_le32(buf + 28, rate * 2u);
    put_le16(buf + 32, 2u);
    put_le16(buf + 34, 16u);
    memcpy(buf + 36, "data", 4);
    put_le32(buf + 40, data_bytes);
    for (unsigned i = 0; i < frames; i++) {
        put_le16(buf + 44u + i * 2u, (unsigned)(unsigned short)val);
    }
    return 44u + data_bytes;
}

static unsigned build_wav_u8_mono(unsigned char *buf, unsigned cap,
                                  unsigned rate, unsigned frames, unsigned char val)
{
    unsigned data_bytes = frames;
    CHECK(44u + data_bytes <= cap);
    memcpy(buf, "RIFF", 4);
    put_le32(buf + 4, 36u + data_bytes);
    memcpy(buf + 8, "WAVEfmt ", 8);
    put_le32(buf + 16, 16u);
    put_le16(buf + 20, 1u);
    put_le16(buf + 22, 1u);
    put_le32(buf + 24, rate);
    put_le32(buf + 28, rate);
    put_le16(buf + 32, 1u);
    put_le16(buf + 34, 8u);
    memcpy(buf + 36, "data", 4);
    put_le32(buf + 40, data_bytes);
    memset(buf + 44u, val, frames);
    return 44u + data_bytes;
}

static int peak_abs_channel(const short *stereo_256, int ch)
{
    int p = 0;
    for (int i = 0; i < 256; i++) {
        int v = stereo_256[2 * i + ch];
        if (v < 0) v = -v;
        if (v > p) p = v;
    }
    return p;
}

static int count_zero_crossings(const short *stereo_256, int ch)
{
    int zc = 0;
    int prev = stereo_256[ch];
    for (int i = 1; i < 256; i++) {
        int cur = stereo_256[2 * i + ch];
        if ((prev < 0 && cur >= 0) || (prev >= 0 && cur < 0)) zc++;
        prev = cur;
    }
    return zc;
}

static void dummy_music_cb(int *out, unsigned frames)
{
    for (unsigned i = 0; i < frames; i++) out[i] += 3500;
}

static void test_defaults_and_compat(void)
{
    audio_init();
    audio_test_reset();
    CHECK(audio_available() == 1);
    CHECK(audio_output() != NULL);

    CHECK(strcmp(audio_bus_name(AUDIO_BUS_MUSIC), "Music Player") == 0);
    CHECK(strcmp(audio_bus_name(AUDIO_BUS_DOOM_SFX), "DOOM SFX") == 0);
    CHECK(strcmp(audio_bus_name(AUDIO_BUS_DOOM_MUS), "DOOM Music") == 0);
    CHECK(strcmp(audio_bus_name(AUDIO_BUS_SYSTEM), "System Alerts") == 0);
    CHECK(strcmp(audio_bus_name(AUDIO_BUS_SYNTH), "Studio Synth") == 0);
    CHECK(strcmp(audio_bus_name(AUDIO_BUS_NATIVE), "Native Apps") == 0);
    CHECK(strcmp(audio_bus_name(-1), "Unknown") == 0);
    CHECK(strcmp(audio_bus_name(AUDIO_BUS_COUNT), "Unknown") == 0);

    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        int vol = -1, mut = -1, sol = -1, pan = 99;
        audio_bus_get(b, &vol, &mut, &sol, &pan);
        CHECK(vol == 100 && mut == 0 && sol == 0 && pan == 0);
    }

    /* Classic test-audio.py WAV vector: 8 kHz stereo +8000/-8000 L, -4000/+4000 R at master 40% */
    unsigned char wav[44 + 600 * 4];
    unsigned wav_len = build_wav_s16_stereo(wav, sizeof(wav), 8000, 600, 8000, -4000);
    audio_set_master(40, 0);
    CHECK(audio_volume() == 40 && audio_muted() == 0);
    CHECK(audio_wav_play(wav, wav_len) == 1);
    CHECK(audio_wav_active() == 1);
    CHECK(audio_track_bus(0) == AUDIO_BUS_MUSIC);
    short out[512];
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 3200);
        CHECK(out[2 * i + 1] == -1600);
    }
    audio_wav_stop();
    CHECK(audio_wav_active() == 0);

    /* Classic audio_test(): 24000 non-zero frames, scales with master, controlled by AUDIO_BUS_SYSTEM */
    audio_test_reset();
    audio_set_master(100, 0);
    audio_test();
    int nonzero = 0, full_peak = 0;
    for (int p = 0; p < 100; p++) {
        audio_test_mix_frame(out);
        for (int i = 0; i < 256; i++) {
            if (out[2 * i] != 0) nonzero++;
            int a = out[2 * i] < 0 ? -out[2 * i] : out[2 * i];
            if (a > full_peak) full_peak = a;
        }
    }
    CHECK(nonzero > 18000 && nonzero < 26000);
    CHECK(full_peak > 4500 && full_peak < 6500);

    audio_test_reset();
    audio_set_master(40, 0);
    audio_test();
    int low_peak = 0;
    for (int p = 0; p < 100; p++) {
        audio_test_mix_frame(out);
        int pk = peak_abs_channel(out, 0);
        if (pk > low_peak) low_peak = pk;
    }
    CHECK(low_peak * 100 >= full_peak * 39 && low_peak * 100 <= full_peak * 41);

    /* Muting AUDIO_BUS_SYSTEM silences audio_test() */
    audio_test_reset();
    audio_bus_set(AUDIO_BUS_SYSTEM, 100, 1, 0, 0);
    audio_test();
    audio_test_mix_frame(out);
    CHECK(peak_abs_channel(out, 0) == 0 && peak_abs_channel(out, 1) == 0);

    /* DOOM SFX (audio_start_sample -> AUDIO_BUS_DOOM_SFX) and DOOM Music (renderer -> AUDIO_BUS_DOOM_MUS) */
    audio_test_reset();
    unsigned char sfx[512];
    memset(sfx, 128 + 50, sizeof(sfx));
    CHECK(audio_start_sample(0, sfx, sizeof(sfx), 48000, 100, 127) == 0);
    CHECK(audio_sample_active(0) == 1);
    audio_music_renderer(dummy_music_cb);
    audio_test_mix_frame(out);
    /* SFX: 50 * (100 * 127 / 127) = 5000; Music: 3500 -> Sum = 8500 */
    CHECK(out[0] == 8500 && out[1] == 8500);

    /* Mute DOOM SFX only -> Music remains 3500 */
    audio_bus_set(AUDIO_BUS_DOOM_SFX, 100, 1, 0, 0);
    CHECK(audio_start_sample(0, sfx, sizeof(sfx), 48000, 100, 127) == 0);
    audio_test_mix_frame(out);
    CHECK(out[0] == 3500 && out[1] == 3500);

    /* Mute DOOM Music only -> SFX remains 5000 */
    audio_bus_set(AUDIO_BUS_DOOM_SFX, 100, 0, 0, 0);
    audio_bus_set(AUDIO_BUS_DOOM_MUS, 100, 1, 0, 0);
    CHECK(audio_start_sample(0, sfx, sizeof(sfx), 48000, 100, 127) == 0);
    audio_test_mix_frame(out);
    CHECK(out[0] == 5000 && out[1] == 5000);

    audio_music_renderer(NULL);
    audio_stop_effects();
    tests_passed++;
}

static void test_multitrack_wav_mixing(void)
{
    audio_test_reset();
    unsigned char w0[44 + 512 * 2];
    unsigned char w1[44 + 64 * 4];
    unsigned char w2[44 + 512];
    unsigned char w3[44 + 32 * 2];
    unsigned l0 = build_wav_s16_mono(w0, sizeof(w0), 48000, 512, 3000);
    unsigned l1 = build_wav_s16_stereo(w1, sizeof(w1), 48000, 64, 4000, -2000);
    unsigned l2 = build_wav_u8_mono(w2, sizeof(w2), 48000, 512, 128 + 10); /* +2560 */
    unsigned l3 = build_wav_s16_mono(w3, sizeof(w3), 48000, 32, -1500);

    CHECK(audio_track_play(0, AUDIO_BUS_MUSIC,    w0, l0, 0) == 1);
    CHECK(audio_track_play(1, AUDIO_BUS_DOOM_SFX, w1, l1, 1) == 1);
    CHECK(audio_track_play(2, AUDIO_BUS_SYNTH,    w2, l2, 0) == 1);
    CHECK(audio_track_play(3, AUDIO_BUS_NATIVE,   w3, l3, 1) == 1);

    CHECK(audio_active_tracks() == 4);
    CHECK(audio_track_bus(0) == AUDIO_BUS_MUSIC);
    CHECK(audio_track_bus(1) == AUDIO_BUS_DOOM_SFX);
    CHECK(audio_track_bus(2) == AUDIO_BUS_SYNTH);
    CHECK(audio_track_bus(3) == AUDIO_BUS_NATIVE);
    CHECK(audio_bus_active_mask() ==
          ((1u << AUDIO_BUS_MUSIC) | (1u << AUDIO_BUS_DOOM_SFX) |
           (1u << AUDIO_BUS_SYNTH) | (1u << AUDIO_BUS_NATIVE)));

    short out[512];
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 3000 + 4000 + 2560 - 1500);     /* 8060 */
        CHECK(out[2 * i + 1] == 3000 - 2000 + 2560 - 1500); /* 2060 */
    }

    /* Mix 2 more periods (total 768 frames): non-looping tracks 0 & 2 finish, looping 1 & 3 keep playing */
    audio_test_mix_frame(out);
    audio_test_mix_frame(out);
    CHECK(audio_track_active(0) == 0 && audio_track_bus(0) == -1);
    CHECK(audio_track_active(2) == 0 && audio_track_bus(2) == -1);
    CHECK(audio_track_active(1) == 1 && audio_track_active(3) == 1);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 4000 - 1500);      /* 2500 */
        CHECK(out[2 * i + 1] == -2000 - 1500); /* -3500 */
    }

    /* Test audio_track_play_copy survives source buffer overwrite */
    audio_track_stop_all();
    CHECK(audio_active_tracks() == 0);
    CHECK(audio_track_play_copy(2, AUDIO_BUS_MUSIC, w0, l0, 0) == 1);
    memset(w0, 0, sizeof(w0));
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 3000 && out[2 * i + 1] == 3000);
    }

    audio_track_stop(2);
    CHECK(audio_track_active(2) == 0);
    tests_passed++;
}

static void test_per_bus_volume_scaling(void)
{
    audio_test_reset();
    unsigned char w0[44 + 256 * 2], w1[44 + 256 * 2];
    unsigned l0 = build_wav_s16_mono(w0, sizeof(w0), 48000, 256, 10000);
    unsigned l1 = build_wav_s16_mono(w1, sizeof(w1), 48000, 256, 8000);

    CHECK(audio_track_play(0, AUDIO_BUS_MUSIC, w0, l0, 1) == 1);
    CHECK(audio_track_play(1, AUDIO_BUS_SYNTH, w1, l1, 1) == 1);
    audio_bus_set(AUDIO_BUS_MUSIC, 50, 0, 0, 0);
    audio_bus_set(AUDIO_BUS_SYNTH, 25, 0, 0, 0);

    short out[512];
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 7000 && out[2 * i + 1] == 7000);
    }

    audio_set_master(50, 0);
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 3500 && out[2 * i + 1] == 3500);
    }

    audio_bus_set(AUDIO_BUS_MUSIC, 0, 0, 0, 0);
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 1000 && out[2 * i + 1] == 1000);
    }
    tests_passed++;
}

static void test_mute_silencing(void)
{
    audio_test_reset();
    unsigned char w0[44 + 256 * 2], w1[44 + 256 * 2];
    unsigned l0 = build_wav_s16_mono(w0, sizeof(w0), 48000, 256, 6000);
    unsigned l1 = build_wav_s16_mono(w1, sizeof(w1), 48000, 256, 4000);

    CHECK(audio_track_play(0, AUDIO_BUS_MUSIC,  w0, l0, 1) == 1);
    CHECK(audio_track_play(1, AUDIO_BUS_SYSTEM, w1, l1, 1) == 1);

    short out[512];
    audio_test_mix_frame(out);
    CHECK(out[0] == 10000);

    /* Mute Bus 0 only */
    audio_bus_set(AUDIO_BUS_MUSIC, 100, 1, 0, 0);
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 4000 && out[2 * i + 1] == 4000);
    }
    int pl = -1, pr = -1;
    audio_bus_peak(AUDIO_BUS_MUSIC, &pl, &pr);
    CHECK(pl == 0 && pr == 0);
    audio_bus_peak(AUDIO_BUS_SYSTEM, &pl, &pr);
    CHECK(pl > 10 && pr > 10);

    /* Mute Master */
    audio_set_master(100, 1);
    audio_test_mix_frame(out);
    for (int i = 0; i < 512; i++) CHECK(out[i] == 0);
    audio_master_peak(&pl, &pr);
    CHECK(pl == 0 && pr == 0);

    /* Unmute both -> returns cleanly */
    audio_set_master(100, 0);
    audio_bus_set(AUDIO_BUS_MUSIC, 100, 0, 0, 0);
    audio_test_mix_frame(out);
    CHECK(out[0] == 10000 && out[1] == 10000);
    tests_passed++;
}

static void test_solo_isolation(void)
{
    audio_test_reset();
    unsigned char w0[44 + 256 * 2], w1[44 + 256 * 2], w2[44 + 256 * 2];
    unsigned l0 = build_wav_s16_mono(w0, sizeof(w0), 48000, 256, 5000);
    unsigned l1 = build_wav_s16_mono(w1, sizeof(w1), 48000, 256, 3000);
    unsigned l2 = build_wav_s16_mono(w2, sizeof(w2), 48000, 256, 2000);

    CHECK(audio_track_play(0, AUDIO_BUS_MUSIC,    w0, l0, 1) == 1);
    CHECK(audio_track_play(1, AUDIO_BUS_DOOM_SFX, w1, l1, 1) == 1);
    CHECK(audio_track_play(2, AUDIO_BUS_SYNTH,    w2, l2, 1) == 1);

    short out[512];
    audio_test_mix_frame(out);
    CHECK(out[0] == 10000);

    /* Solo Synth only -> only +2000 passes */
    audio_bus_set(AUDIO_BUS_SYNTH, 100, 0, 1, 0);
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 2000 && out[2 * i + 1] == 2000);
    }
    int pl, pr;
    audio_bus_peak(AUDIO_BUS_MUSIC, &pl, &pr);
    CHECK(pl == 0 && pr == 0);
    audio_bus_peak(AUDIO_BUS_DOOM_SFX, &pl, &pr);
    CHECK(pl == 0 && pr == 0);
    audio_bus_peak(AUDIO_BUS_SYNTH, &pl, &pr);
    CHECK(pl > 0 && pr > 0);

    /* Multi-solo: Music + Synth -> 5000 + 2000 = 7000 (DOOM SFX still isolated out) */
    audio_bus_set(AUDIO_BUS_MUSIC, 100, 0, 1, 0);
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 7000 && out[2 * i + 1] == 7000);
    }

    /* Solo + Mute on Synth -> Synth silenced, Music stays 5000 */
    audio_bus_set(AUDIO_BUS_SYNTH, 100, 1, 1, 0);
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 5000 && out[2 * i + 1] == 5000);
    }

    /* Clear all solos & unmute -> all 3 return */
    audio_bus_set(AUDIO_BUS_MUSIC, 100, 0, 0, 0);
    audio_bus_set(AUDIO_BUS_SYNTH, 100, 0, 0, 0);
    audio_test_mix_frame(out);
    CHECK(out[0] == 10000 && out[1] == 10000);
    tests_passed++;
}

static void test_stereo_pan_separation(void)
{
    audio_test_reset();
    unsigned char w[44 + 256 * 2];
    unsigned len = build_wav_s16_mono(w, sizeof(w), 48000, 256, 10000);
    CHECK(audio_track_play(0, AUDIO_BUS_MUSIC, w, len, 1) == 1);

    short out[512];
    int pl, pr;

    /* Center pan = 0 */
    audio_bus_set(AUDIO_BUS_MUSIC, 100, 0, 0, 0);
    audio_test_mix_frame(out);
    CHECK(out[0] == 10000 && out[1] == 10000);

    /* Hard Left pan = -100 (clamping -999 -> -100) */
    audio_test_reset();
    CHECK(audio_track_play(0, AUDIO_BUS_MUSIC, w, len, 1) == 1);
    audio_bus_set(AUDIO_BUS_MUSIC, 100, 0, 0, -999);
    int pan_read = 0;
    audio_bus_get(AUDIO_BUS_MUSIC, NULL, NULL, NULL, &pan_read);
    CHECK(pan_read == -100);
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 10000 && out[2 * i + 1] == 0);
    }
    audio_bus_peak(AUDIO_BUS_MUSIC, &pl, &pr);
    CHECK(pl >= 29 && pl <= 32 && pr == 0);

    /* Hard Right pan = +100 (clamping +999 -> +100) */
    audio_test_reset();
    CHECK(audio_track_play(0, AUDIO_BUS_MUSIC, w, len, 1) == 1);
    audio_bus_set(AUDIO_BUS_MUSIC, 100, 0, 0, 999);
    audio_bus_get(AUDIO_BUS_MUSIC, NULL, NULL, NULL, &pan_read);
    CHECK(pan_read == 100);
    audio_test_mix_frame(out);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 0 && out[2 * i + 1] == 10000);
    }
    audio_bus_peak(AUDIO_BUS_MUSIC, &pl, &pr);
    CHECK(pl == 0 && pr >= 29 && pr <= 32);

    /* Half Left (-50) and Half Right (+50) */
    audio_bus_set(AUDIO_BUS_MUSIC, 100, 0, 0, -50);
    audio_test_mix_frame(out);
    CHECK(out[0] == 10000 && out[1] == 5000);

    audio_bus_set(AUDIO_BUS_MUSIC, 100, 0, 0, 50);
    audio_test_mix_frame(out);
    CHECK(out[0] == 5000 && out[1] == 10000);
    tests_passed++;
}

static void test_polyphonic_synth_and_bus_test(void)
{
    audio_test_reset();
    CHECK(audio_synth_play(0, AUDIO_BUS_SYNTH,  262u, AUDIO_WAVE_SINE,   60, 200u) == 0);
    CHECK(audio_synth_play(1, AUDIO_BUS_MUSIC,  330u, AUDIO_WAVE_SQUARE, 60, 200u) == 1);
    CHECK(audio_synth_play(2, AUDIO_BUS_SYSTEM, 392u, AUDIO_WAVE_SAW,    60, 200u) == 2);
    CHECK(audio_synth_play(3, AUDIO_BUS_NATIVE, 494u, AUDIO_WAVE_CHIME,  60, 200u) == 3);
    CHECK(audio_synth_active() == 4);
    CHECK(audio_active_tracks() == 4);

    short out[512];
    /* Period 0: click-free attack starts at 0 and ramps up */
    audio_test_mix_frame(out);
    CHECK(out[0] == 0 && out[1] == 0);
    CHECK(peak_abs_channel(out, 0) > 5000);

    /* Period 1: all 4 target buses show non-zero live VU peaks */
    audio_test_mix_frame(out);
    const int chord_buses[4] = {
        AUDIO_BUS_SYNTH, AUDIO_BUS_MUSIC, AUDIO_BUS_SYSTEM, AUDIO_BUS_NATIVE
    };
    for (int i = 0; i < 4; i++) {
        int pl = 0, pr = 0;
        audio_bus_peak(chord_buses[i], &pl, &pr);
        CHECK(pl > 10 && pr > 10);
    }

    /* Solo each bus in turn to confirm independent polyphonic notes */
    for (int i = 0; i < 4; i++) {
        for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
            audio_bus_set(b, 100, 0, b == chord_buses[i], 0);
        }
        audio_test_mix_frame(out);
        CHECK(peak_abs_channel(out, 0) > 3000);
        CHECK(count_zero_crossings(out, 0) >= 2);
    }

    /* Clear solo and drain 200 ms (~38 periods); verify clean completion */
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) audio_bus_set(b, 100, 0, 0, 0);
    for (int p = 0; p < 40; p++) audio_test_mix_frame(out);
    CHECK(audio_synth_active() == 0);
    audio_test_mix_frame(out);
    CHECK(peak_abs_channel(out, 0) == 0);

    /* Auto-allocate voice (-1) */
    audio_test_reset();
    CHECK(audio_synth_play(-1, AUDIO_BUS_SYNTH, 440u, AUDIO_WAVE_SINE, 50, 100u) == 0);
    CHECK(audio_synth_play(-1, AUDIO_BUS_SYNTH, 554u, AUDIO_WAVE_SINE, 50, 200u) == 1);
    CHECK(audio_synth_play(-1, AUDIO_BUS_SYNTH, 659u, AUDIO_WAVE_SINE, 50, 300u) == 2);
    CHECK(audio_synth_play(-1, AUDIO_BUS_SYNTH, 880u, AUDIO_WAVE_SINE, 50, 400u) == 3);
    /* 5th auto-alloc steals voice 0 (shortest remaining) */
    CHECK(audio_synth_play(-1, AUDIO_BUS_SYNTH, 220u, AUDIO_WAVE_SAW,  50, 500u) == 0);
    audio_synth_stop_all();
    CHECK(audio_synth_active() == 0);

    /* Distinct bus audition tones (audio_test_bus) */
    int zc_by_bus[AUDIO_BUS_COUNT];
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        audio_test_reset();
        audio_test_bus(b);
        /* Skip first period attack ramp */
        audio_test_mix_frame(out);
        audio_test_mix_frame(out);
        int pl = 0, pr = 0;
        audio_bus_peak(b, &pl, &pr);
        CHECK(pl > 10 && pr > 10);
        for (int other = 0; other < AUDIO_BUS_COUNT; other++) {
            if (other == b) continue;
            audio_bus_peak(other, &pl, &pr);
            CHECK(pl == 0 && pr == 0);
        }
        zc_by_bus[b] = count_zero_crossings(out, 0);
        CHECK(zc_by_bus[b] >= 2);
    }
    /* Verify DOOM SFX (200 Hz) has strictly fewer crossings than Music Player (522 Hz) */
    CHECK(zc_by_bus[AUDIO_BUS_DOOM_SFX] < zc_by_bus[AUDIO_BUS_MUSIC]);
    tests_passed++;
}

static void test_native_pcm_ring_and_resampling(void)
{
    audio_test_reset();
    short src_stereo[512 * 2];
    for (int i = 0; i < 512; i++) {
        src_stereo[2 * i] = 12000;
        src_stereo[2 * i + 1] = -6000;
    }

    /* 48 kHz 1:1 stereo passthrough */
    CHECK(audio_native_push(src_stereo, 512, 48000, 1) == 512);
    CHECK(audio_native_queued() == 512u);
    short out[512];
    audio_test_mix_frame(out);
    CHECK(audio_native_queued() == 256u);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 12000 && out[2 * i + 1] == -6000);
    }
    audio_test_mix_frame(out);
    CHECK(audio_native_queued() == 0u);

    /* 24 kHz mono linear-interpolated 2x upsampling */
    short ramp[128];
    for (int i = 0; i < 128; i++) ramp[i] = (short)(i * 200);
    CHECK(audio_native_push(ramp, 128, 24000, 0) == 128);
    audio_test_mix_frame(out);
    CHECK(audio_native_queued() == 0u);
    CHECK(out[0] == 0 && out[1] == 0);
    CHECK(out[2] == 100 && out[3] == 100);   /* interpolated midpoint between 0 and 200 */
    CHECK(out[4] == 200 && out[5] == 200);
    CHECK(out[6] == 300 && out[7] == 300);   /* interpolated midpoint between 200 and 400 */

    /* 44.1 kHz stereo resampling */
    short s44[441 * 2];
    for (int i = 0; i < 441; i++) {
        s44[2 * i] = 7500;
        s44[2 * i + 1] = -7500;
    }
    CHECK(audio_native_push(s44, 441, 44100, 1) == 441);
    audio_test_mix_frame(out);
    CHECK(audio_native_queued() > 180u && audio_native_queued() < 230u);
    for (int i = 0; i < 256; i++) {
        CHECK(out[2 * i] == 7500 && out[2 * i + 1] == -7500);
    }
    audio_native_clear();
    CHECK(audio_native_queued() == 0u);

    /* Capacity bound check (AUDIO_NATIVE_RING_FRAMES = 4096) */
    short big[5000];
    for (int i = 0; i < 5000; i++) big[i] = 1000;
    CHECK(audio_native_push(big, 5000, 48000, 0) == AUDIO_NATIVE_RING_FRAMES);
    CHECK(audio_native_queued() == AUDIO_NATIVE_RING_FRAMES);
    CHECK(audio_native_push(big, 100, 48000, 0) == 0);

    /* Native bus pan & mute control */
    audio_bus_set(AUDIO_BUS_NATIVE, 100, 0, 0, -100);
    audio_test_mix_frame(out);
    CHECK(out[0] == 1000 && out[1] == 0);
    audio_bus_set(AUDIO_BUS_NATIVE, 100, 1, 0, 0);
    audio_test_mix_frame(out);
    CHECK(out[0] == 0 && out[1] == 0);
    audio_native_clear();
    CHECK(audio_native_queued() == 0u);
    tests_passed++;
}

static void test_live_peak_vu_metering(void)
{
    audio_test_reset();
    unsigned char w[44 + 256 * 4];
    unsigned len = build_wav_s16_stereo(w, sizeof(w), 48000, 256, 16384, 8192);
    CHECK(audio_track_play(0, AUDIO_BUS_MUSIC, w, len, 0) == 1);

    short out[512];
    audio_test_mix_frame(out);
    int bl = 0, br = 0, ml = 0, mr = 0;
    audio_bus_peak(AUDIO_BUS_MUSIC, &bl, &br);
    audio_master_peak(&ml, &mr);
    CHECK(bl >= 49 && bl <= 51);
    CHECK(br >= 24 && br <= 26);
    CHECK(ml >= 49 && ml <= 51);
    CHECK(mr >= 24 && mr <= 26);

    /* Silent decay back to 0 */
    for (int p = 0; p < 30; p++) audio_test_mix_frame(out);
    audio_bus_peak(AUDIO_BUS_MUSIC, &bl, &br);
    audio_master_peak(&ml, &mr);
    CHECK(bl == 0 && br == 0 && ml == 0 && mr == 0);
    tests_passed++;
}

static void test_saturation_and_clamping(void)
{
    audio_test_reset();
    unsigned char wp[44 + 256 * 2], wn[44 + 256 * 2];
    unsigned lp = build_wav_s16_mono(wp, sizeof(wp), 48000, 256, 24000);
    unsigned ln = build_wav_s16_mono(wn, sizeof(wn), 48000, 256, -24000);

    /* Positive overload: 4 * +24000 = +96000 -> clamps cleanly to +32767 */
    for (int t = 0; t < AUDIO_TRACKS; t++) {
        CHECK(audio_track_play(t, t, wp, lp, 1) == 1);
    }
    short out[512];
    audio_test_mix_frame(out);
    for (int i = 0; i < 512; i++) CHECK(out[i] == 32767);
    int ml = 0, mr = 0;
    audio_master_peak(&ml, &mr);
    CHECK(ml == 100 && mr == 100);

    /* Negative overload: 4 * -24000 = -96000 -> clamps cleanly to -32768 */
    audio_test_reset();
    for (int t = 0; t < AUDIO_TRACKS; t++) {
        CHECK(audio_track_play(t, t, wn, ln, 1) == 1);
    }
    audio_test_mix_frame(out);
    for (int i = 0; i < 512; i++) CHECK(out[i] == -32768);
    audio_master_peak(&ml, &mr);
    CHECK(ml == 100 && mr == 100);
    tests_passed++;
}

int main(void)
{
    test_defaults_and_compat();
    test_multitrack_wav_mixing();
    test_per_bus_volume_scaling();
    test_mute_silencing();
    test_solo_isolation();
    test_stereo_pan_separation();
    test_polyphonic_synth_and_bus_test();
    test_native_pcm_ring_and_resampling();
    test_live_peak_vu_metering();
    test_saturation_and_clamping();

    printf("PASS: test-audio-mixer (%d/%d suites passed)\n", tests_passed, 10);
    return 0;
}
