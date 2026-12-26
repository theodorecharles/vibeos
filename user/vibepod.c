/* VibePod - Graphical Audio Player, Procedural Synth Music Jukebox &
 * Real-Time 24-Band Spectrum Visualizer for VibeOS (640x360 ArtCraft UI).
 *
 * Streams live 16000 Hz stereo 16-bit PCM music via VIBE_AUDIO syscalls
 * (vibe_audio_pcm_push on AUDIO_BUS_NATIVE, optional vibe_audio_synth
 * harmonic shimmer on AUDIO_BUS_SYNTH, live volume/mute via
 * vibe_audio_bus_set, and stereo peak metering via vibe_audio_bus_peak),
 * with graceful fallback when VIBE_AUDIO returns -VIBE_ENOSYS.
 *
 * Features:
 *  - 5 built-in real-time procedural synth tracks (chords, bass, arp/lead,
 *    drums, stereo ping-pong delay) + external PCM .wav playback via argv[1]
 *  - Unique 116x116 animated geometric generative album art per track
 *  - Real-time 24-band DFT spectrum analyzer + Stereo Oscilloscope / X-Y scope
 *  - Live 3-Band Tone EQ (Bass / Mid / Treble), Volume, Mute, Loop, Seek
 *  - 16-bit Stereo WAV loop export & 24-bit BMP snapshot export
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Audio & DSP Constants --- */

#define VP_RATE           16000u
#define VP_BUS_SYNTH      4u
#define VP_BUS_NATIVE     5u
#define VP_WAVE_SINE      0u
#define VP_WAVE_CHIME     3u

#define VP_BUILTIN_TRACKS 5
#define VP_MAX_TRACKS     6       /* 0..4 built-in synth, 5 optional WAV */
#define VP_WAV_TRACK      5

#define VP_SPEC_BANDS     24
#define VP_ANALYZE_N      256     /* Rolling stereo oscilloscope & DFT window */
#define VP_DELAY_N        4096    /* 256 ms stereo ping-pong delay at 16 kHz */
#define VP_PCM_CHUNK_MAX  1024u   /* Max stereo frames pushed per syscall */
#define VP_EXPORT_FRAMES  16000u  /* 1.00 s 16-bit stereo = 64044 B <= 65536 */
#define VP_STEPS          64      /* 4-bar 16th-note musical loop */

/* --- 640x360 Workspace Layout Constants --- */

#define ART_BOX_X    8
#define ART_BOX_Y    28
#define ART_BOX_W    126
#define ART_BOX_H    126
#define ART_X        13
#define ART_Y        33
#define ART_SZ       116

#define STAGE_X      140
#define STAGE_Y      28
#define STAGE_W      492
#define STAGE_H      126
#define SPEC_X       148
#define SPEC_Y       58
#define SPEC_W       450
#define SPEC_H       90
#define VU_X         602
#define VU_Y         58
#define VU_W         24
#define VU_H         90

#define SCOPE_BOX_X  8
#define SCOPE_BOX_Y  160
#define SCOPE_BOX_W  348
#define SCOPE_BOX_H  88
#define SCOPE_X      14
#define SCOPE_Y      177
#define SCOPE_W      336
#define SCOPE_H      65

#define LIST_BOX_X   362
#define LIST_BOX_Y   160
#define LIST_BOX_W   270
#define LIST_BOX_H   88

#define TRANS_BOX_X  8
#define TRANS_BOX_Y  254
#define TRANS_BOX_W  348
#define TRANS_BOX_H  84

#define EQ_BOX_X     362
#define EQ_BOX_Y     254
#define EQ_BOX_W     270
#define EQ_BOX_H     84

/* Dark Audiophile Glass Palette */
#define VP_BG        0x0b0f18u
#define VP_PANEL     0x131a28u
#define VP_PANEL_HI  0x1a2336u
#define VP_WELL      0x070b12u
#define VP_BORDER    0x27344du
#define VP_BORDER_HI 0x3b4d70u

/* --- Lookup Tables --- */

/* Octave 7 frequencies in Hz*100 (C7..B7); lower octaves divide by powers of 2 */
static const unsigned vp_oct7_hz100[12] = {
    209300u, 221746u, 234932u, 248902u, 263702u, 279383u,
    295996u, 313596u, 332244u, 352000u, 372931u, 395107u
};

/* 24 logarithmically-spaced spectrum band frequencies (Hz, within 8 kHz Nyquist) */
static const unsigned short vp_band_hz[VP_SPEC_BANDS] = {
      55,   68,   84,  104,  128,  158,  195,  240,
     296,  365,  450,  555,  684,  844, 1040, 1283,
    1582, 1951, 2406, 2967, 3658, 4510, 5562, 6858
};

/* Gentle pink-spectrum perceptual weighting per band (Q8, 256 = 1.0x) */
static const unsigned short vp_band_gain[VP_SPEC_BANDS] = {
    170, 178, 186, 196, 206, 218, 230, 244,
    260, 276, 296, 316, 340, 366, 396, 430,
    466, 504, 548, 594, 646, 704, 768, 840
};

/* 3-Band EQ gain table for -12..+12 dB (index 0..24; index 12 = 0 dB = 256) */
static const unsigned short vp_eq_gain_q8[25] = {
     64,  72,  81,  91, 102, 114, 128, 144,
    161, 181, 203, 228, 256, 287, 322, 362,
    406, 456, 512, 575, 645, 724, 813, 912, 1024
};

typedef struct {
    const char *name;
    signed char bass;
    signed char mid;
    signed char treb;
} VpEqPreset;

static const VpEqPreset vp_eq_presets[5] = {
    { "FLAT",   0,  0,  0 },
    { "BASS+",  7, -1,  2 },
    { "CLUB",   6, -3,  5 },
    { "WARM",   4,  2, -3 },
    { "CRISP", -1,  2,  7 }
};

/* --- Built-In Track Definitions & Musical Scores --- */

typedef struct {
    const char *title;
    const char *subtitle;
    const char *genre_tag;
    const char *key_name;
    unsigned bpm;
    unsigned accent1;
    unsigned accent2;
    unsigned accent3;
    int delay_mix;        /* 0..200 Q8 wet level */
    int delay_fb;         /* 0..170 Q8 feedback */
    int pad_wave;         /* 0=sine, 1=tri, 2=saw, 3=pulse25, 4=bell */
    int bass_wave;
    int arp_wave;
    unsigned char chords[4][4];  /* 4 bars x 4 MIDI notes */
    unsigned char bass[16];      /* 1-bar bass offset/root pattern (0=rest, else MIDI or 1..127) */
    unsigned char arp_notes[16]; /* 16th-note melody/arp MIDI notes (0=rest) */
    unsigned char arp_var[16];   /* Alternate melody bar (bars 2 & 4) */
    unsigned char kick[16];      /* 0..3 velocity */
    unsigned char snare[16];     /* 0..3 velocity */
    unsigned char hat[16];       /* 0=off, 1=closed, 2=open, 3=chime/rim */
} VpTrackSpec;

static const VpTrackSpec vp_tracks[VP_BUILTIN_TRACKS] = {
    /* 0: Glacier Horizon (Ambient Synth - 84 BPM, D Major / B Minor) */
    {
        "GLACIER HORIZON",
        "Ambient Synth",
        "Ambient",
        "D Maj9",
        84u,
        0x38bdf8u, 0x2dd4bfu, 0x818cf8u,
        145, 130,
        0, 0, 4,
        {
            { 50, 57, 61, 66 }, /* Dmaj9 (D3 A3 C#4 F#4) */
            { 47, 54, 57, 62 }, /* Bm7   (B2 F#3 A3 D4) */
            { 43, 50, 54, 59 }, /* Gmaj7 (G2 D3 F#3 B3) */
            { 45, 52, 57, 61 }  /* A6    (A2 E3 A3 C#4) */
        },
        { 38,  0,  0,  0,  0,  0,  0,  0, 38,  0,  0,  0, 45,  0,  0,  0 },
        { 74,  0,  0, 78,  0,  0, 81,  0,  0, 76,  0,  0, 73,  0, 69,  0 },
        { 78,  0, 81,  0,  0, 86,  0,  0, 81,  0,  0, 76,  0,  0, 74,  0 },
        {  2,  0,  0,  0,  0,  0,  0,  0,  1,  0,  0,  0,  0,  0,  0,  0 },
        {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  1,  0,  0,  0 },
        {  0,  0,  3,  0,  1,  0,  0,  0,  0,  0,  3,  0,  1,  0,  0,  1 }
    },
    /* 1: Midnight Pulse (Synthwave 118 BPM, A Minor) */
    {
        "MIDNIGHT PULSE",
        "Synthwave 118 BPM",
        "118 BPM",
        "A Min",
        118u,
        0xec4899u, 0xf59e0bu, 0x38bdf8u,
        110, 105,
        2, 2, 2,
        {
            { 57, 60, 64, 69 }, /* Am (A3 C4 E4 A4) */
            { 53, 57, 60, 65 }, /* F  (F3 A3 C4 F4) */
            { 48, 52, 55, 60 }, /* C  (C3 E3 G3 C4) */
            { 55, 59, 62, 67 }  /* G  (G3 B3 D4 G4) */
        },
        { 33, 45, 33, 45, 33, 45, 33, 45, 33, 45, 33, 45, 33, 45, 36, 43 },
        { 69, 72, 76, 72, 81, 76, 72, 76, 69, 72, 76, 79, 76, 72, 74, 76 },
        { 81, 79, 76, 72, 74, 76, 79, 81, 84, 81, 79, 76, 74, 72, 71, 69 },
        {  3,  0,  0,  0,  3,  0,  0,  0,  3,  0,  0,  0,  3,  0,  0,  1 },
        {  0,  0,  0,  0,  3,  0,  0,  0,  0,  0,  0,  0,  3,  0,  0,  0 },
        {  1,  1,  2,  1,  1,  1,  2,  1,  1,  1,  2,  1,  1,  1,  2,  1 }
    },
    /* 2: Sakura Breeze (Pentatonic Chimes - 96 BPM, D Pentatonic) */
    {
        "SAKURA BREEZE",
        "Pentatonic Chimes",
        "Chimes",
        "D Pent",
        96u,
        0xf472b6u, 0xfde68au, 0xfb7185u,
        165, 138,
        1, 0, 4,
        {
            { 50, 57, 62, 66 }, /* D5/add9 */
            { 47, 54, 59, 62 }, /* Bm */
            { 43, 50, 55, 62 }, /* G5 */
            { 45, 52, 57, 64 }  /* Asus */
        },
        { 38,  0,  0,  0,  0,  0, 45,  0, 38,  0,  0,  0, 43,  0,  0,  0 },
        { 74,  0, 76, 78,  0, 81,  0, 78, 76,  0, 74,  0, 69,  0, 74,  0 },
        { 81,  0, 83, 86,  0, 81, 78,  0, 76,  0, 78, 81, 74,  0,  0,  0 },
        {  2,  0,  0,  0,  0,  0,  1,  0,  0,  0,  2,  0,  0,  0,  0,  0 },
        {  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0,  0 },
        {  3,  0,  0,  3,  0,  0,  1,  0,  3,  0,  0,  0,  3,  0,  1,  0 }
    },
    /* 3: Cyberpunk Drive (Electro Bass - 128 BPM, E Phrygian / Minor) */
    {
        "CYBERPUNK DRIVE",
        "Electro Bass",
        "Electro",
        "E Phryg",
        128u,
        0x06b6d4u, 0xf43f5eu, 0x84cc16u,
        85, 92,
        3, 2, 3,
        {
            { 52, 55, 59, 64 }, /* Em */
            { 52, 55, 60, 64 }, /* C/E */
            { 50, 54, 57, 62 }, /* D */
            { 47, 51, 54, 59 }  /* B */
        },
        { 28, 28, 40, 28, 31, 28, 33, 28, 28, 28, 40, 35, 33, 31, 29, 28 },
        { 64,  0, 67, 64, 76,  0, 71, 67, 64,  0, 65, 64, 71, 67, 65, 64 },
        { 76, 76, 79, 76, 83,  0, 79, 76, 77, 76, 71, 67, 64, 67, 71, 76 },
        {  3,  0,  0,  2,  3,  0,  0,  0,  3,  0,  2,  0,  3,  0,  1,  0 },
        {  0,  0,  0,  0,  3,  0,  0,  1,  0,  0,  0,  0,  3,  0,  0,  2 },
        {  1,  1,  2,  1,  1,  1,  2,  1,  1,  1,  2,  1,  1,  2,  1,  2 }
    },
    /* 4: Retro 8-Bit Quest (Chiptune - 140 BPM, C Major) */
    {
        "RETRO 8-BIT QUEST",
        "Chiptune Adventure",
        "Chiptune",
        "C Maj",
        140u,
        0xfacc15u, 0x22c55eu, 0x38bdf8u,
        40, 50,
        3, 1, 3,
        {
            { 60, 64, 67, 72 }, /* C */
            { 55, 59, 62, 67 }, /* G */
            { 57, 60, 64, 69 }, /* Am */
            { 53, 57, 60, 65 }  /* F */
        },
        { 36, 48, 43, 48, 36, 48, 43, 48, 36, 48, 43, 48, 43, 41, 40, 38 },
        { 72, 76, 79, 84, 79, 76, 72, 74, 76, 79, 81, 84, 83, 79, 76, 74 },
        { 84, 83, 81, 79, 76, 79, 81, 84, 86, 84, 81, 79, 76, 74, 72,  0 },
        {  3,  0,  0,  0,  0,  0,  2,  0,  3,  0,  0,  0,  0,  0,  2,  0 },
        {  0,  0,  0,  0,  3,  0,  0,  0,  0,  0,  0,  0,  3,  0,  1,  0 },
        {  1,  0,  1,  0,  1,  0,  1,  1,  1,  0,  1,  0,  1,  1,  2,  0 }
    }
};

/* --- Synthesizer & Playback Engine State --- */

typedef struct {
    int track_idx;
    unsigned sample_pos;     /* Current sample within loop/song */
    unsigned loop_samples;   /* Total samples in 64-step loop */
    unsigned step_samples;   /* Samples per 16th-note step */
    unsigned step_rem;       /* Samples left in current 16th step */
    int cur_step;            /* 0..63 */
    int loop_on;
    int finished;

    /* Pad voices (4 stereo-detuned voices) */
    unsigned pad_ph_l[4];
    unsigned pad_ph_r[4];
    unsigned pad_inc[4];
    int pad_env;             /* 0..256 */

    /* Bass voice with warm 1-pole low-pass filter */
    unsigned bass_ph;
    unsigned bass_inc;
    int bass_env;            /* 0..256 */
    int bass_lp;             /* Filter state */

    /* Lead / Arp voice */
    unsigned arp_ph;
    unsigned arp_mod_ph;
    unsigned arp_inc;
    int arp_env;             /* 0..256 */
    int arp_pan;             /* -100..+100 */

    /* Percussion voices */
    unsigned kick_ph;
    unsigned kick_freq_q8;
    int kick_env;            /* 0..256 */
    int snare_env;           /* 0..256 */
    unsigned snare_ph;
    int hat_env;             /* 0..256 */
    int hat_type;            /* 1=closed, 2=open, 3=chime */
    unsigned hat_ph;
    unsigned rng;

    /* Vibrato / Chorus LFO */
    unsigned lfo_ph;

    /* Stereo ping-pong delay */
    unsigned delay_idx;
    short delay_l[VP_DELAY_N];
    short delay_r[VP_DELAY_N];

    /* 3-Band stereo crossover EQ filter states (Q8 fixed-point) */
    int eq_lp1_l, eq_lp1_r;
    int eq_lp2_l, eq_lp2_r;
} VpSynth;

typedef struct {
    int loaded;
    char path[256];
    char name[48];
    const unsigned char *data;
    unsigned data_frames;
    unsigned rate;
    unsigned channels;
    unsigned bits;
    unsigned duration_ms;
    unsigned long long pos_fp; /* 48.16 fixed-point frame cursor */
    unsigned step_fp;          /* 16.16 fixed-point advance per 16kHz output frame */
} VpWavFile;

typedef struct {
    VpSynth synth;
    VpWavFile wav;
    int track_count;
    int track_idx;
    int playing;
    int loop_on;
    int volume;              /* 0..100 (syncs AUDIO_BUS_NATIVE) */
    int muted;               /* 0..1 */
    int synth_shimmer;       /* 0..1 optional vibe_audio_synth layer */
    int scope_xy;            /* 0=dual stereo wave, 1=X-Y vectorscope */

    int eq_bass;             /* -12..+12 dB */
    int eq_mid;              /* -12..+12 dB */
    int eq_treb;             /* -12..+12 dB */
    int eq_preset;

    /* VIBE_AUDIO hardware status */
    int api_ok;
    int hw_avail;
    int synth_used;
    int bus_peak_l;          /* 0..100 from vibe_audio_bus_peak */
    int bus_peak_r;          /* 0..100 */
    int bus_peak_scale;

    /* Live stereo visualization & 24-band DFT spectrum */
    short osc_l[VP_ANALYZE_N];
    short osc_r[VP_ANALYZE_N];
    unsigned osc_wr;
    int local_peak_l;        /* 0..1000 */
    int local_peak_r;        /* 0..1000 */
    int vu_l;                /* 0..1000 smoothed */
    int vu_r;                /* 0..1000 smoothed */
    int vu_hold_l;
    int vu_hold_r;
    int vu_hold_ms_l;
    int vu_hold_ms_r;

    int spec[VP_SPEC_BANDS];      /* 0..1000 smoothed bar heights */
    int spec_cap[VP_SPEC_BANDS];  /* 0..1000 falling peak caps */
    int spec_hold[VP_SPEC_BANDS]; /* Hold timer ms */

    /* Animation state */
    unsigned anim_ms;
    int beat_pulse;          /* 0..255 decays smoothly each beat */
    int bass_energy;         /* 0..255 */
    int high_energy;         /* 0..255 */
    int last_beat_step;

    /* Toast / notification banner */
    char toast[96];
    int toast_ms;
    char badge[32];
    int badge_ms;
} VpApp;

static VpApp g_vp;
static short g_sin_lut[256];
static unsigned short g_hann_lut[VP_ANALYZE_N];
static unsigned g_band_step[VP_SPEC_BANDS];
static short g_pcm_buf[VP_PCM_CHUNK_MAX * 2u];
static VpSynth g_export_synth; /* Isolated synth instance for glitch-free WAV export */

/* --- String & Formatting Helpers --- */

static void vp_sappend(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void vp_sappend_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vp_sappend(dst, cap, tmp);
}

static void vp_format_time(char *out, int cap, unsigned ms) {
    unsigned total_s = ms / 1000u;
    unsigned mins = total_s / 60u;
    unsigned secs = total_s % 60u;
    if (mins > 99u) mins = 99u;
    char tmp[8];
    tmp[0] = (char)('0' + (mins / 10u));
    tmp[1] = (char)('0' + (mins % 10u));
    tmp[2] = ':';
    tmp[3] = (char)('0' + (secs / 10u));
    tmp[4] = (char)('0' + (secs % 10u));
    tmp[5] = 0;
    ag_scpy(out, tmp, cap);
}

static void vp_format_db(char *out, int cap, int db) {
    ag_scpy(out, "", cap);
    if (db > 0) vp_sappend(out, cap, "+");
    vp_sappend_int(out, cap, db);
    vp_sappend(out, cap, "dB");
}

static void vp_set_toast(const char *msg, int dur_ms) {
    ag_scpy(g_vp.toast, msg, (int)sizeof(g_vp.toast));
    g_vp.toast_ms = dur_ms;
}

static void vp_set_badge(const char *msg, int dur_ms) {
    ag_scpy(g_vp.badge, msg, (int)sizeof(g_vp.badge));
    g_vp.badge_ms = dur_ms;
}

static void vp_extract_basename(char *dst, int cap, const char *path) {
    const char *base = path;
    for (const char *p = path; p && *p; ++p) {
        if (*p == '/' || *p == '\\') base = p + 1;
    }
    ag_scpy(dst, base && *base ? base : "AUDIO.WAV", cap);
}

/* --- Pure-Integer Math & DSP Table Initialization --- */

static void vp_init_tables(void) {
    /* 256-entry interpolated sine table (-16384..+16384) */
    for (int i = 0; i < 256; ++i) {
        int deg_x16 = (i * 360 * 16) / 256;
        int d0 = deg_x16 >> 4;
        int frac = deg_x16 & 15;
        int s0 = ag_sin256(d0);
        int s1 = ag_sin256(d0 + 1);
        int interp = s0 * (16 - frac) + s1 * frac; /* -4096..+4096 */
        g_sin_lut[i] = (short)(interp * 4);        /* -16384..+16384 */
    }

    /* 256-entry Hann window (0..256) for clean 24-band DFT sidelobe suppression */
    for (int i = 0; i < VP_ANALYZE_N; ++i) {
        int deg = (i * 360) / VP_ANALYZE_N;
        int c = ag_cos256(deg); /* -256..+256 */
        g_hann_lut[i] = (unsigned short)((256 - c) >> 1); /* 0..256 */
    }

    /* Exact 32-bit DFT phase steps for each of the 24 frequency bands */
    for (int k = 0; k < VP_SPEC_BANDS; ++k) {
        unsigned long long num = ((unsigned long long)vp_band_hz[k]) << 32;
        g_band_step[k] = (unsigned)(num / (unsigned long long)VP_RATE);
    }
}

static inline int vp_sin_ph(unsigned ph) {
    unsigned idx = (ph >> 24) & 255u;
    unsigned frac = (ph >> 16) & 255u;
    int s0 = (int)g_sin_lut[idx];
    int s1 = (int)g_sin_lut[(idx + 1u) & 255u];
    return s0 + (((s1 - s0) * (int)frac) >> 8);
}

static inline int vp_osc(unsigned ph, int wave, unsigned mod_ph) {
    switch (wave) {
    case 0: /* Pure Sine */
        return vp_sin_ph(ph);
    case 1: { /* Triangle (-16384..+16384) */
        unsigned p = ph >> 16; /* 0..65535 */
        if (p < 32768u) return (int)p - 16384;
        return 49152 - (int)p;
    }
    case 2: { /* Warm Sawtooth (softened slightly with triangle blend) */
        int saw = (int)(ph >> 17) - 16384; /* -16384..+16383 */
        int tri = (ph < 0x80000000u) ? ((int)(ph >> 16) - 16384)
                                     : (49152 - (int)(ph >> 16));
        return (saw * 3 + tri) >> 2;
    }
    case 3: /* 25% Pulse Wave (Classic Chiptune / Electro) */
        return (ph < 0x40000000u) ? 13000 : -13000;
    default: { /* FM Crystalline Bell / Chime */
        int mod = vp_sin_ph(mod_ph);
        unsigned fm_ph = ph + (unsigned)((long long)mod * 42000LL);
        int base = vp_sin_ph(fm_ph);
        int over = vp_sin_ph(ph * 2u) >> 2;
        return (base * 3 + over) >> 2;
    }
    }
}

static unsigned vp_midi_to_inc(int midi) {
    if (midi <= 0) return 0u;
    if (midi < 12) midi = 12;
    if (midi > 107) midi = 107;
    int semi = midi % 12;
    int oct = midi / 12; /* C7 = 96 -> oct 8 */
    int shift = 8 - oct;
    unsigned hz100 = vp_oct7_hz100[semi];
    if (shift > 0) hz100 >>= (unsigned)shift;
    unsigned long long num = ((unsigned long long)hz100) << 32;
    return (unsigned)(num / ((unsigned long long)VP_RATE * 100ULL));
}

static unsigned vp_midi_to_hz(int midi) {
    if (midi < 12) midi = 12;
    if (midi > 107) midi = 107;
    int semi = midi % 12;
    int shift = 8 - (midi / 12);
    unsigned hz100 = vp_oct7_hz100[semi];
    if (shift > 0) hz100 >>= (unsigned)shift;
    return (hz100 + 50u) / 100u;
}

static unsigned vp_hz_to_inc(unsigned hz) {
    unsigned long long num = ((unsigned long long)hz) << 32;
    return (unsigned)(num / (unsigned long long)VP_RATE);
}

static inline int vp_soft_clip(int x) {
    if (x > 28000) {
        int over = x - 28000;
        x = 28000 + (over * 4000) / (over + 4000);
    } else if (x < -28000) {
        int over = -28000 - x;
        x = -28000 - (over * 4000) / (over + 4000);
    }
    return ag_clamp(x, -32000, 32000);
}

static inline unsigned vp_rng_next(unsigned *s) {
    unsigned x = *s;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *s = x ? x : 0x9e3779b9u;
    return *s;
}

/* --- 3-Band Stereo Tone EQ (Bass ~250Hz / Mid / Treble ~2000Hz) --- */

static void vp_apply_eq_sample(VpSynth *sy, int in_l, int in_r,
                               int bass_db, int mid_db, int treb_db,
                               int *out_l, int *out_r) {
    /* 1-pole crossover pair with Q8 filter state (unconditionally stable) */
    sy->eq_lp1_l += (((in_l << 8) - sy->eq_lp1_l) * 26) >> 8;
    sy->eq_lp1_r += (((in_r << 8) - sy->eq_lp1_r) * 26) >> 8;
    sy->eq_lp2_l += (((in_l << 8) - sy->eq_lp2_l) * 140) >> 8;
    sy->eq_lp2_r += (((in_r << 8) - sy->eq_lp2_r) * 140) >> 8;

    int bl = sy->eq_lp1_l >> 8;
    int ml = (sy->eq_lp2_l - sy->eq_lp1_l) >> 8;
    int tl = in_l - (sy->eq_lp2_l >> 8);

    int br = sy->eq_lp1_r >> 8;
    int mr = (sy->eq_lp2_r - sy->eq_lp1_r) >> 8;
    int tr = in_r - (sy->eq_lp2_r >> 8);

    int gb = (int)vp_eq_gain_q8[ag_clamp(bass_db + 12, 0, 24)];
    int gm = (int)vp_eq_gain_q8[ag_clamp(mid_db + 12, 0, 24)];
    int gt = (int)vp_eq_gain_q8[ag_clamp(treb_db + 12, 0, 24)];

    int sl = (bl * gb + ml * gm + tl * gt) >> 8;
    int sr = (br * gb + mr * gm + tr * gt) >> 8;

    *out_l = vp_soft_clip(sl);
    *out_r = vp_soft_clip(sr);
}

/* --- Real-Time Procedural Music Synthesizer --- */

static void vp_synth_trigger_step(VpSynth *sy, int step, int emit_hw_synth) {
    const VpTrackSpec *tr = &vp_tracks[sy->track_idx];
    int bar = (step >> 4) & 3;
    int s16 = step & 15;

    /* Chord change on downbeat of every bar */
    if (s16 == 0) {
        for (int v = 0; v < 4; ++v) {
            sy->pad_inc[v] = vp_midi_to_inc((int)tr->chords[bar][v]);
        }
        sy->pad_env = (tr->pad_wave == 0) ? 140 : 225;

        /* Optional live kernel polyphonic synth shimmer layer on AUDIO_BUS_SYNTH */
        if (emit_hw_synth && g_vp.synth_shimmer && g_vp.api_ok && !g_vp.muted) {
            unsigned dur_ms = (tr->bpm > 0u) ? (220000u / tr->bpm) : 1600u;
            unsigned sv = (unsigned)ag_clamp((g_vp.volume * 35) / 100, 8, 40);
            unsigned f0 = vp_midi_to_hz((int)tr->chords[bar][0] + 12);
            unsigned f1 = vp_midi_to_hz((int)tr->chords[bar][2] + 12);
            unsigned wv = (sy->track_idx == 0 || sy->track_idx == 2)
                          ? VP_WAVE_CHIME : VP_WAVE_SINE;
            (void)vibe_audio_synth(0u, VP_BUS_SYNTH, wv, f0, sv, dur_ms);
            (void)vibe_audio_synth(1u, VP_BUS_SYNTH, VP_WAVE_SINE, f1, sv, dur_ms);
            g_vp.synth_used = 1;
        }
    }

    /* Bassline transposed subtly with chord root motion */
    int bnote = (int)tr->bass[s16];
    if (bnote > 0) {
        int root_shift = (int)tr->chords[bar][0] - (int)tr->chords[0][0];
        int midi_b = ag_clamp(bnote + root_shift, 24, 60);
        sy->bass_inc = vp_midi_to_inc(midi_b);
        sy->bass_env = 255;
    }

    /* Arpeggio / Melody voice (bars 0,2 main pattern; bars 1,3 variation) */
    int anote = (bar & 1) ? (int)tr->arp_var[s16] : (int)tr->arp_notes[s16];
    if (anote > 0) {
        sy->arp_inc = vp_midi_to_inc(anote);
        sy->arp_env = 255;
        sy->arp_pan = ((step & 3) == 0) ? -55 : (((step & 3) == 2) ? 55 : 0);
    }

    /* Percussion triggers */
    int kv = (int)tr->kick[s16];
    if (kv > 0) {
        sy->kick_ph = 0u;
        sy->kick_freq_q8 = 165u << 8;
        sy->kick_env = kv * 85;
    }

    int sv = (int)tr->snare[s16];
    if (sv > 0) {
        sy->snare_env = sv * 84;
    }

    int hv = (int)tr->hat[s16];
    if (hv > 0) {
        sy->hat_type = hv;
        sy->hat_env = (hv == 3) ? 240 : ((hv == 2) ? 210 : 165);
    }
}

static void vp_synth_init(VpSynth *sy, int track_idx, int loop_on) {
    vu_memset(sy, 0, sizeof(*sy));
    if (track_idx < 0 || track_idx >= VP_BUILTIN_TRACKS) track_idx = 0;
    sy->track_idx = track_idx;
    sy->loop_on = loop_on ? 1 : 0;
    sy->rng = 0x51a7c321u ^ ((unsigned)(track_idx + 1) * 0x13579bdfu);

    const VpTrackSpec *tr = &vp_tracks[track_idx];
    /* 16th-note duration = 60 / (bpm * 4) sec = (15 * 16000) / bpm samples */
    sy->step_samples = (15u * VP_RATE) / tr->bpm;
    if (sy->step_samples < 800u) sy->step_samples = 800u;
    sy->loop_samples = sy->step_samples * VP_STEPS;
    sy->step_rem = sy->step_samples;
    sy->cur_step = 0;
    sy->sample_pos = 0u;
    sy->finished = 0;
}

static void vp_synth_render(VpSynth *sy, short *dst, unsigned frames,
                            int bass_db, int mid_db, int treb_db,
                            int emit_hw_synth) {
    const VpTrackSpec *tr = &vp_tracks[sy->track_idx];
    unsigned lfo_inc = vp_hz_to_inc(2u);
    unsigned snare_inc = vp_hz_to_inc(195u);
    unsigned chime_inc = vp_hz_to_inc(1320u);

    for (unsigned i = 0; i < frames; ++i) {
        if (sy->finished) {
            dst[i * 2u + 0u] = 0;
            dst[i * 2u + 1u] = 0;
            continue;
        }

        /* Trigger step 0 on very first sample */
        if (sy->sample_pos == 0u && sy->cur_step == 0 && sy->step_rem == sy->step_samples) {
            vp_synth_trigger_step(sy, 0, emit_hw_synth);
        }

        /* Step sequencer advance */
        if (sy->step_rem == 0u) {
            sy->cur_step++;
            if (sy->cur_step >= VP_STEPS) {
                if (sy->loop_on) {
                    sy->cur_step = 0;
                    sy->sample_pos = 0u;
                } else {
                    sy->finished = 1;
                    dst[i * 2u + 0u] = 0;
                    dst[i * 2u + 1u] = 0;
                    continue;
                }
            }
            sy->step_rem = sy->step_samples;
            vp_synth_trigger_step(sy, sy->cur_step, emit_hw_synth);
        }
        sy->step_rem--;
        sy->sample_pos++;

        /* Gentle LFO for stereo pad warmth & arp vibrato */
        sy->lfo_ph += lfo_inc;
        int lfo = vp_sin_ph(sy->lfo_ph) >> 10; /* -16..+16 */

        /* 1. Stereo-Detuned 4-Voice Chord Pad */
        int pad_l = 0, pad_r = 0;
        for (int v = 0; v < 4; ++v) {
            unsigned det = (unsigned)(12000 + v * 4500);
            sy->pad_ph_l[v] += sy->pad_inc[v] + det;
            sy->pad_ph_r[v] += sy->pad_inc[v] - det;
            int sl = vp_osc(sy->pad_ph_l[v], tr->pad_wave, sy->pad_ph_l[v] * 2u);
            int sr = vp_osc(sy->pad_ph_r[v], tr->pad_wave, sy->pad_ph_r[v] * 2u);
            if (v & 1) {
                pad_l += (sl * 3 + sr) >> 2;
                pad_r += (sr * 3 + sl) >> 2;
            } else {
                pad_l += sl;
                pad_r += sr;
            }
        }
        pad_l = (pad_l * sy->pad_env) >> 11;
        pad_r = (pad_r * sy->pad_env) >> 11;

        /* Slow breath/decay on pad envelope (chunk-size invariant) */
        if ((sy->sample_pos & 63u) == 0u) {
            if (tr->pad_wave == 0) {
                if (sy->pad_env < 224) sy->pad_env += 2;
            } else if (sy->pad_env > 98) {
                sy->pad_env -= 1;
            }
        }

        /* 2. Warm Filtered Bassline */
        int bass_s = 0;
        if (sy->bass_env > 1) {
            sy->bass_ph += sy->bass_inc;
            int raw_b = vp_osc(sy->bass_ph, tr->bass_wave, sy->bass_ph * 2u);
            /* Sub octave sine reinforcement */
            int sub_b = vp_sin_ph(sy->bass_ph >> 1) >> 1;
            int bmix = (raw_b + sub_b) >> 1;
            /* Dynamic 1-pole resonant low-pass following bass envelope */
            int cutoff = 35 + ((sy->bass_env * 125) >> 8);
            sy->bass_lp += ((bmix - sy->bass_lp) * cutoff) >> 8;
            bass_s = (sy->bass_lp * sy->bass_env) >> 9;
            if ((sy->sample_pos & 31u) == 0u) {
                sy->bass_env = (sy->bass_env * 248) >> 8;
            }
        }

        /* 3. Expressive Arpeggio / Melody / FM Chimes */
        int arp_l = 0, arp_r = 0;
        if (sy->arp_env > 1) {
            unsigned vib = (unsigned)(lfo * 18000);
            sy->arp_ph += sy->arp_inc + vib;
            sy->arp_mod_ph += sy->arp_inc * 3u;
            int araw = vp_osc(sy->arp_ph, tr->arp_wave, sy->arp_mod_ph);
            int asig = (araw * sy->arp_env) >> 9;
            int pl = 128 - ((sy->arp_pan * 90) / 100);
            int pr = 128 + ((sy->arp_pan * 90) / 100);
            arp_l = (asig * pl) >> 7;
            arp_r = (asig * pr) >> 7;
            if ((sy->sample_pos & 31u) == 0u) {
                int dec = (tr->arp_wave == 4) ? 252 : 242;
                sy->arp_env = (sy->arp_env * dec) >> 8;
            }
        }

        /* 4. Drum & Percussion Synthesizer */
        int perc_l = 0, perc_r = 0;
        if (sy->kick_env > 1) {
            unsigned khz = sy->kick_freq_q8 >> 8;
            if (khz < 42u) khz = 42u;
            sy->kick_ph += vp_hz_to_inc(khz);
            int ks = (vp_sin_ph(sy->kick_ph) * sy->kick_env) >> 9;
            perc_l += ks;
            perc_r += ks;
            if ((sy->sample_pos & 15u) == 0u) {
                if (sy->kick_freq_q8 > (44u << 8)) {
                    sy->kick_freq_q8 = (sy->kick_freq_q8 * 238u) >> 8;
                }
                sy->kick_env = (sy->kick_env * 248) >> 8;
            }
        }

        if (sy->snare_env > 1) {
            int noise = (int)(vp_rng_next(&sy->rng) & 0x7fffu) - 16384;
            sy->snare_ph += snare_inc;
            int body = vp_sin_ph(sy->snare_ph) >> 1;
            int sn = ((noise + body) * sy->snare_env) >> 10;
            perc_l += sn;
            perc_r += (sn * 235) >> 8;
            if ((sy->sample_pos & 15u) == 0u) {
                sy->snare_env = (sy->snare_env * 240) >> 8;
            }
        }

        if (sy->hat_env > 1) {
            int noise = (int)(vp_rng_next(&sy->rng) & 0x7fffu) - 16384;
            int hs;
            if (sy->hat_type == 3) {
                /* Delicate harmonic rim / bell chime */
                sy->hat_ph += chime_inc;
                hs = (vp_sin_ph(sy->hat_ph) * sy->hat_env) >> 10;
            } else {
                /* Crisp metallic hi-hat */
                hs = (noise * sy->hat_env) >> 11;
            }
            perc_l += (hs * 210) >> 8;
            perc_r += hs;
            if ((sy->sample_pos & 7u) == 0u) {
                int hdec = (sy->hat_type == 2) ? 248 : ((sy->hat_type == 3) ? 250 : 220);
                sy->hat_env = (sy->hat_env * hdec) >> 8;
            }
        }

        /* 5. Stereo Ping-Pong Delay for lush ambient & synthwave depth */
        unsigned d_read = (sy->delay_idx + 1u) & (VP_DELAY_N - 1u);
        int dl = (int)sy->delay_l[d_read];
        int dr = (int)sy->delay_r[d_read];
        int wet_in_l = arp_l + (pad_l >> 1);
        int wet_in_r = arp_r + (pad_r >> 1);
        int fb = tr->delay_fb;
        sy->delay_l[sy->delay_idx] = (short)ag_clamp(wet_in_l + ((dr * fb) >> 8), -28000, 28000);
        sy->delay_r[sy->delay_idx] = (short)ag_clamp(wet_in_r + ((dl * fb) >> 8), -28000, 28000);
        sy->delay_idx = d_read;

        int mix_l = pad_l + bass_s + arp_l + perc_l + ((dl * tr->delay_mix) >> 8);
        int mix_r = pad_r + bass_s + arp_r + perc_r + ((dr * tr->delay_mix) >> 8);

        /* Master gain trim before 3-Band EQ */
        mix_l = (mix_l * 215) >> 8;
        mix_r = (mix_r * 215) >> 8;

        int out_l, out_r;
        vp_apply_eq_sample(sy, mix_l, mix_r, bass_db, mid_db, treb_db, &out_l, &out_r);

        dst[i * 2u + 0u] = (short)out_l;
        dst[i * 2u + 1u] = (short)out_r;
    }
}

/* --- External PCM WAV Loader & Live Resampler --- */

static int vp_fourcc(const unsigned char *p, const char *s) {
    return p[0] == (unsigned char)s[0] && p[1] == (unsigned char)s[1] &&
           p[2] == (unsigned char)s[2] && p[3] == (unsigned char)s[3];
}

static int vp_load_wav_file(const char *path, VpWavFile *out) {
    unsigned long sz = 0;
    char *raw = vu_read_all(path, &sz);
    if (!raw || sz < 44ul) return 0;

    const unsigned char *b = (const unsigned char *)raw;
    if (!vp_fourcc(b, "RIFF") || !vp_fourcc(b + 8, "WAVE")) return 0;

    unsigned riff_sz = ag_rd32(b + 4);
    unsigned end = 8u + riff_sz;
    if (end > (unsigned)sz) end = (unsigned)sz;

    unsigned channels = 0, rate = 0, bits = 0, fmt_tag = 0;
    const unsigned char *pcm = (const unsigned char *)0;
    unsigned pcm_bytes = 0;

    for (unsigned pos = 12u; pos + 8u <= end;) {
        const unsigned char *ch = b + pos;
        unsigned csz = ag_rd32(ch + 4);
        pos += 8u;
        if (csz > end - pos) csz = end - pos;

        if (vp_fourcc(ch, "fmt ") && csz >= 16u) {
            fmt_tag = ag_rd16(b + pos + 0);
            channels = ag_rd16(b + pos + 2);
            rate = ag_rd32(b + pos + 4);
            bits = ag_rd16(b + pos + 14);
        } else if (vp_fourcc(ch, "data")) {
            pcm = b + pos;
            pcm_bytes = csz;
        }
        pos += csz;
        if (csz & 1u) pos++;
    }

    if (fmt_tag != 1u || (channels != 1u && channels != 2u) ||
        (bits != 8u && bits != 16u) || rate < 4000u || rate > 96000u ||
        !pcm || pcm_bytes < (channels * (bits / 8u))) {
        return 0;
    }

    unsigned frame_bytes = channels * (bits / 8u);
    unsigned frames = pcm_bytes / frame_bytes;
    if (frames == 0u) return 0;

    vu_memset(out, 0, sizeof(*out));
    out->loaded = 1;
    ag_scpy(out->path, path, (int)sizeof(out->path));
    vp_extract_basename(out->name, (int)sizeof(out->name), path);
    out->data = pcm;
    out->data_frames = frames;
    out->rate = rate;
    out->channels = channels;
    out->bits = bits;
    out->duration_ms = (unsigned)(((unsigned long long)frames * 1000ULL) / (unsigned long long)rate);
    out->pos_fp = 0ULL;
    out->step_fp = (unsigned)(((unsigned long long)rate << 16) / (unsigned long long)VP_RATE);
    return 1;
}

static void vp_wav_sample_at(const VpWavFile *w, unsigned idx, int *l, int *r) {
    if (idx >= w->data_frames) idx = w->data_frames - 1u;
    unsigned bytes = w->bits >> 3;
    const unsigned char *p = w->data + idx * w->channels * bytes;
    int sl, sr;
    if (bytes == 1u) {
        sl = ((int)p[0] - 128) << 8;
        sr = (w->channels == 2u) ? (((int)p[1] - 128) << 8) : sl;
    } else {
        sl = (int)(short)(p[0] | ((unsigned)p[1] << 8));
        sr = (w->channels == 2u)
             ? (int)(short)(p[2] | ((unsigned)p[3] << 8))
             : sl;
    }
    *l = sl;
    *r = sr;
}

static void vp_wav_render(VpWavFile *w, VpSynth *eq_state, short *dst,
                          unsigned frames, int loop_on,
                          int bass_db, int mid_db, int treb_db,
                          int *finished_out) {
    unsigned long long max_fp = ((unsigned long long)w->data_frames) << 16;
    for (unsigned i = 0; i < frames; ++i) {
        if (w->pos_fp >= max_fp) {
            if (loop_on && max_fp > 0ULL) {
                w->pos_fp %= max_fp;
            } else {
                if (finished_out) *finished_out = 1;
                dst[i * 2u + 0u] = 0;
                dst[i * 2u + 1u] = 0;
                continue;
            }
        }
        unsigned idx0 = (unsigned)(w->pos_fp >> 16);
        unsigned idx1 = (idx0 + 1u < w->data_frames) ? (idx0 + 1u) : (loop_on ? 0u : idx0);
        int frac = (int)((w->pos_fp >> 8) & 255u);
        int l0, r0, l1, r1;
        vp_wav_sample_at(w, idx0, &l0, &r0);
        vp_wav_sample_at(w, idx1, &l1, &r1);
        int sl = l0 + (((l1 - l0) * frac) >> 8);
        int sr = r0 + (((r1 - r0) * frac) >> 8);

        int out_l, out_r;
        vp_apply_eq_sample(eq_state, sl, sr, bass_db, mid_db, treb_db, &out_l, &out_r);
        dst[i * 2u + 0u] = (short)out_l;
        dst[i * 2u + 1u] = (short)out_r;
        w->pos_fp += (unsigned long long)w->step_fp;
    }
}

/* --- 24-Band Real-Time DFT Spectrum Analyzer & Meter Ballistics --- */

static void vp_feed_analysis(const short *stereo_pcm, unsigned frames) {
    int pk_l = 0, pk_r = 0;
    for (unsigned i = 0; i < frames; ++i) {
        short l = stereo_pcm[i * 2u + 0u];
        short r = stereo_pcm[i * 2u + 1u];
        g_vp.osc_l[g_vp.osc_wr] = l;
        g_vp.osc_r[g_vp.osc_wr] = r;
        g_vp.osc_wr = (g_vp.osc_wr + 1u) & (VP_ANALYZE_N - 1u);
        int al = ag_abs((int)l);
        int ar = ag_abs((int)r);
        if (al > pk_l) pk_l = al;
        if (ar > pk_r) pk_r = ar;
    }
    int nl = ag_clamp((pk_l * 1000) / 28000, 0, 1000);
    int nr = ag_clamp((pk_r * 1000) / 28000, 0, 1000);
    if (nl > g_vp.local_peak_l) g_vp.local_peak_l = nl;
    if (nr > g_vp.local_peak_r) g_vp.local_peak_r = nr;
}

static void vp_update_spectrum(int dt_ms) {
    /* Extract ordered 256-sample Hann-windowed mono frame for DFT */
    int xw[VP_ANALYZE_N];
    unsigned rd = g_vp.osc_wr;
    int vol_scale = g_vp.muted ? 0 : g_vp.volume;

    for (int n = 0; n < VP_ANALYZE_N; ++n) {
        int m = ((int)g_vp.osc_l[rd] + (int)g_vp.osc_r[rd]) >> 1;
        if (!g_vp.playing) m = 0;
        else m = (m * vol_scale) / 100;
        xw[n] = (m * (int)g_hann_lut[n]) >> 12; /* Scaled cleanly to ~ -2048..+2048 */
        rd = (rd + 1u) & (VP_ANALYZE_N - 1u);
    }

    int bass_sum = 0, high_sum = 0;
    int fall = ag_max(dt_ms * 2, 14);
    int cap_fall = ag_max(dt_ms, 8);

    for (int k = 0; k < VP_SPEC_BANDS; ++k) {
        unsigned step = g_band_step[k];
        unsigned ph = 0u;
        long long re = 0, im = 0;
        for (int n = 0; n < VP_ANALYZE_N; ++n) {
            unsigned idx = (ph >> 24) & 255u;
            int s = xw[n];
            re += (long long)s * (long long)g_sin_lut[(idx + 64u) & 255u];
            im += (long long)s * (long long)g_sin_lut[idx];
            ph += step;
        }
        long long rr = re >> 16;
        long long ii = im >> 16;
        unsigned long long mag2 = (unsigned long long)(rr * rr + ii * ii);
        if (mag2 > 0xffffffffULL) mag2 = 0xffffffffULL;
        unsigned mag = ag_isqrt((unsigned)mag2);

        /* Perceptual weighting + soft compression so all 24 bands breathe dynamically */
        unsigned weighted = (mag * (unsigned)vp_band_gain[k]) >> 8;
        int tgt = (int)((weighted * 1150u) / (weighted + 220u));
        tgt = ag_clamp(tgt, 0, 1000);

        /* Fast attack, smooth studio decay */
        if (tgt >= g_vp.spec[k]) {
            g_vp.spec[k] = (g_vp.spec[k] + tgt * 3) >> 2;
        } else {
            g_vp.spec[k] = ag_max(tgt, g_vp.spec[k] - fall);
        }

        /* Floating peak-hold caps */
        if (g_vp.spec[k] >= g_vp.spec_cap[k]) {
            g_vp.spec_cap[k] = g_vp.spec[k];
            g_vp.spec_hold[k] = 420;
        } else if (g_vp.spec_hold[k] > dt_ms) {
            g_vp.spec_hold[k] -= dt_ms;
        } else {
            g_vp.spec_hold[k] = 0;
            g_vp.spec_cap[k] = ag_max(g_vp.spec[k], g_vp.spec_cap[k] - cap_fall);
        }

        if (k < 6) bass_sum += g_vp.spec[k];
        if (k >= 14) high_sum += g_vp.spec[k];
    }

    g_vp.bass_energy = ag_clamp((bass_sum / 6) * 255 / 1000, 0, 255);
    g_vp.high_energy = ag_clamp((high_sum / 10) * 255 / 1000, 0, 255);
}

/* --- Kernel VIBE_AUDIO Bridge (Graceful -VIBE_ENOSYS Handling) --- */

static void vp_audio_sync_bus(void) {
    g_vp.volume = ag_clamp(g_vp.volume, 0, 100);
    g_vp.muted = g_vp.muted ? 1 : 0;
    long rc = vibe_audio_bus_set(VP_BUS_NATIVE, g_vp.volume, g_vp.muted, 0, 0);
    if (rc >= 0) g_vp.api_ok = 1;
}

static void vp_audio_stop_clean(int stop_synth) {
    (void)vibe_audio_stop(3u); /* Stop AUDIO_BUS_NATIVE ring cleanly */
    if (stop_synth && g_vp.synth_used) {
        (void)vibe_audio_stop(2u); /* Stop synth voices we triggered */
        g_vp.synth_used = 0;
    }
}

static void vp_audio_probe(void) {
    long info_rc = vibe_audio_info();
    if (info_rc < 0) {
        g_vp.api_ok = 0;
        g_vp.hw_avail = 0;
        return;
    }
    g_vp.api_ok = 1;
    g_vp.hw_avail = (int)((unsigned)info_rc & 1u);

    long bus_rc = vibe_audio_bus_get(VP_BUS_NATIVE);
    if (bus_rc >= 0) {
        unsigned v = (unsigned)bus_rc;
        int kv = ag_clamp((int)(v & 0xffu), 0, 100);
        int km = (int)((v >> 8) & 1u);
        if (kv > 0) g_vp.volume = kv;
        g_vp.muted = km;
    }
}

static void vp_audio_poll_peaks(int dt_ms) {
    int raw_l = 0, raw_r = 0;
    long prc = vibe_audio_bus_peak(VP_BUS_NATIVE);
    if (prc >= 0) {
        g_vp.api_ok = 1;
        raw_l = (int)((unsigned)prc & 0xffu);
        raw_r = (int)(((unsigned)prc >> 8) & 0xffu);
        if (raw_l > 100 || raw_r > 100) g_vp.bus_peak_scale = 255;
        g_vp.bus_peak_l = ag_clamp((raw_l * 100) / g_vp.bus_peak_scale, 0, 100);
        g_vp.bus_peak_r = ag_clamp((raw_r * 100) / g_vp.bus_peak_scale, 0, 100);
    } else {
        g_vp.bus_peak_l = 0;
        g_vp.bus_peak_r = 0;
    }

    int hw_l = (g_vp.bus_peak_l * 10);
    int hw_r = (g_vp.bus_peak_r * 10);
    int loc_l = g_vp.playing && !g_vp.muted ? (g_vp.local_peak_l * g_vp.volume) / 100 : 0;
    int loc_r = g_vp.playing && !g_vp.muted ? (g_vp.local_peak_r * g_vp.volume) / 100 : 0;

    /* Use kernel bus peak directly when active, blended seamlessly with live PCM peak */
    int tgt_l = (hw_l > 0) ? ag_max(hw_l, (loc_l * 3) >> 2) : loc_l;
    int tgt_r = (hw_r > 0) ? ag_max(hw_r, (loc_r * 3) >> 2) : loc_r;
    tgt_l = ag_clamp(tgt_l, 0, 1000);
    tgt_r = ag_clamp(tgt_r, 0, 1000);

    int fall = ag_max(dt_ms * 2, 12);
    g_vp.vu_l = (tgt_l >= g_vp.vu_l) ? tgt_l : ag_max(tgt_l, g_vp.vu_l - fall);
    g_vp.vu_r = (tgt_r >= g_vp.vu_r) ? tgt_r : ag_max(tgt_r, g_vp.vu_r - fall);

    if (tgt_l >= g_vp.vu_hold_l) { g_vp.vu_hold_l = tgt_l; g_vp.vu_hold_ms_l = 480; }
    else if (g_vp.vu_hold_ms_l > dt_ms) g_vp.vu_hold_ms_l -= dt_ms;
    else { g_vp.vu_hold_ms_l = 0; g_vp.vu_hold_l = ag_max(g_vp.vu_l, g_vp.vu_hold_l - ag_max(dt_ms, 8)); }

    if (tgt_r >= g_vp.vu_hold_r) { g_vp.vu_hold_r = tgt_r; g_vp.vu_hold_ms_r = 480; }
    else if (g_vp.vu_hold_ms_r > dt_ms) g_vp.vu_hold_ms_r -= dt_ms;
    else { g_vp.vu_hold_ms_r = 0; g_vp.vu_hold_r = ag_max(g_vp.vu_r, g_vp.vu_hold_r - ag_max(dt_ms, 8)); }

    /* Decay local peak latch for next frame */
    g_vp.local_peak_l = ag_max(0, g_vp.local_peak_l - fall * 2);
    g_vp.local_peak_r = ag_max(0, g_vp.local_peak_r - fall * 2);
}

/* --- Track Selection, Transport & Audio Pumping --- */

static void vp_pump_audio(unsigned frames, int push_to_kernel) {
    if (frames == 0u) return;
    if (frames > VP_PCM_CHUNK_MAX) frames = VP_PCM_CHUNK_MAX;

    if (g_vp.track_idx == VP_WAV_TRACK && g_vp.wav.loaded) {
        int fin = 0;
        vp_wav_render(&g_vp.wav, &g_vp.synth, g_pcm_buf, frames,
                      g_vp.loop_on, g_vp.eq_bass, g_vp.eq_mid, g_vp.eq_treb, &fin);
        if (fin && !g_vp.loop_on) g_vp.playing = 0;
    } else {
        g_vp.synth.loop_on = g_vp.loop_on;
        vp_synth_render(&g_vp.synth, g_pcm_buf, frames,
                        g_vp.eq_bass, g_vp.eq_mid, g_vp.eq_treb, push_to_kernel);
        if (g_vp.synth.finished && !g_vp.loop_on) g_vp.playing = 0;
    }

    vp_feed_analysis(g_pcm_buf, frames);

    if (push_to_kernel) {
        (void)vibe_audio_pcm_push(g_pcm_buf, frames, VP_RATE, 1);
    }
}

static void vp_select_track(int idx, int auto_play, int push_prime) {
    if (g_vp.track_count <= 0) g_vp.track_count = VP_BUILTIN_TRACKS;
    idx %= g_vp.track_count;
    if (idx < 0) idx += g_vp.track_count;

    vp_audio_stop_clean(1);
    g_vp.track_idx = idx;
    g_vp.last_beat_step = -1;
    g_vp.beat_pulse = 220;

    if (idx == VP_WAV_TRACK && g_vp.wav.loaded) {
        g_vp.wav.pos_fp = 0ULL;
        g_vp.synth.eq_lp1_l = g_vp.synth.eq_lp1_r = 0;
        g_vp.synth.eq_lp2_l = g_vp.synth.eq_lp2_r = 0;
    } else {
        vp_synth_init(&g_vp.synth, idx, g_vp.loop_on);
    }

    g_vp.playing = auto_play ? 1 : 0;

    /* Subtle track-change confirmation chime via vibe_audio_synth when API is live */
    if (push_prime && g_vp.api_ok && !g_vp.muted && idx < VP_BUILTIN_TRACKS) {
        unsigned chime_hz = vp_midi_to_hz((int)vp_tracks[idx].chords[0][3]);
        unsigned sv = (unsigned)ag_clamp((g_vp.volume * 24) / 100, 6, 26);
        (void)vibe_audio_synth(3u, VP_BUS_SYNTH, VP_WAVE_CHIME, chime_hz, sv, 180u);
        g_vp.synth_used = 1;
    }

    /* Prime ~40 ms cushion into AUDIO_BUS_NATIVE for immediate glitch-free start */
    if (g_vp.playing && push_prime) {
        vp_pump_audio(640u, 1);
    }
}

static void vp_seek_percent(int pct) {
    pct = ag_clamp(pct, 0, 100);
    vp_audio_stop_clean(0);
    if (g_vp.track_idx == VP_WAV_TRACK && g_vp.wav.loaded) {
        unsigned long long target = ((unsigned long long)g_vp.wav.data_frames * (unsigned long long)pct) / 100ULL;
        g_vp.wav.pos_fp = target << 16;
    } else {
        int step = (pct * (VP_STEPS - 1)) / 100;
        g_vp.synth.cur_step = step;
        g_vp.synth.sample_pos = (unsigned)step * g_vp.synth.step_samples;
        g_vp.synth.step_rem = g_vp.synth.step_samples;
        g_vp.synth.finished = 0;
        vp_synth_trigger_step(&g_vp.synth, step, 0);
    }
    if (g_vp.playing) {
        vp_pump_audio(480u, 1);
    }
}

static void vp_get_track_times(unsigned *cur_ms, unsigned *tot_ms, int *pct_out) {
    if (g_vp.track_idx == VP_WAV_TRACK && g_vp.wav.loaded) {
        unsigned f = (unsigned)(g_vp.wav.pos_fp >> 16);
        if (f > g_vp.wav.data_frames) f = g_vp.wav.data_frames;
        *tot_ms = g_vp.wav.duration_ms;
        *cur_ms = (unsigned)(((unsigned long long)f * 1000ULL) / (unsigned long long)g_vp.wav.rate);
        *pct_out = (g_vp.wav.data_frames > 0u)
                   ? (int)(((unsigned long long)f * 100ULL) / (unsigned long long)g_vp.wav.data_frames)
                   : 0;
    } else {
        unsigned tot = g_vp.synth.loop_samples;
        unsigned pos = g_vp.synth.sample_pos;
        if (pos > tot) pos = tot;
        *tot_ms = (tot * 1000u) / VP_RATE;
        *cur_ms = (pos * 1000u) / VP_RATE;
        *pct_out = (tot > 0u) ? (int)((pos * 100u) / tot) : 0;
    }
}

/* --- 16-Bit Stereo WAV Export & 24-Bit BMP Snapshot Export --- */

static long vp_write_wav_16s(const char *path, int track_idx,
                             int bass_db, int mid_db, int treb_db,
                             int *nonzero_out) {
    if (!ag_io_scratch) return -VIBE_ENOMEM;

    const unsigned frames = VP_EXPORT_FRAMES; /* 16000 stereo frames = 64000 bytes */
    const unsigned data_bytes = frames * 4u;
    const unsigned total = 44u + data_bytes;  /* 64044 bytes <= 65536 = VIBE_IO_MAX */

    unsigned char *h = ag_io_scratch;
    h[0] = 'R'; h[1] = 'I'; h[2] = 'F'; h[3] = 'F';
    ag_wr32(h + 4, total - 8u);
    h[8] = 'W'; h[9] = 'A'; h[10] = 'V'; h[11] = 'E';
    h[12] = 'f'; h[13] = 'm'; h[14] = 't'; h[15] = ' ';
    ag_wr32(h + 16, 16u);
    ag_wr16(h + 20, 1u);               /* PCM */
    ag_wr16(h + 22, 2u);               /* Stereo */
    ag_wr32(h + 24, VP_RATE);          /* 16000 Hz */
    ag_wr32(h + 28, VP_RATE * 4u);     /* Byte rate = 64000 B/s */
    ag_wr16(h + 32, 4u);               /* Block align */
    ag_wr16(h + 34, 16u);              /* 16-bit signed */
    h[36] = 'd'; h[37] = 'a'; h[38] = 't'; h[39] = 'a';
    ag_wr32(h + 40, data_bytes);

    short *out_pcm = (short *)(ag_io_scratch + 44u);

    if (track_idx == VP_WAV_TRACK && g_vp.wav.loaded) {
        VpWavFile tmp_w = g_vp.wav;
        tmp_w.pos_fp = 0ULL;
        vu_memset(&g_export_synth, 0, sizeof(g_export_synth));
        int dummy_fin = 0;
        vp_wav_render(&tmp_w, &g_export_synth, out_pcm, frames, 1,
                      bass_db, mid_db, treb_db, &dummy_fin);
    } else {
        int ti = (track_idx >= 0 && track_idx < VP_BUILTIN_TRACKS) ? track_idx : 0;
        vp_synth_init(&g_export_synth, ti, 1);
        vp_synth_render(&g_export_synth, out_pcm, frames,
                        bass_db, mid_db, treb_db, 0);
    }

    /* Micro fade-in/out (64 frames = 4 ms) for click-free loop boundaries */
    int nz = 0;
    for (unsigned i = 0; i < frames; ++i) {
        int env = 256;
        if (i < 64u) env = (int)(i * 4u);
        else if (i + 64u > frames) env = (int)((frames - i) * 4u);
        if (env < 256) {
            out_pcm[i * 2u + 0u] = (short)(((int)out_pcm[i * 2u + 0u] * env) >> 8);
            out_pcm[i * 2u + 1u] = (short)(((int)out_pcm[i * 2u + 1u] * env) >> 8);
        }
        if (out_pcm[i * 2u + 0u] != 0 || out_pcm[i * 2u + 1u] != 0) nz++;
    }
    if (nonzero_out) *nonzero_out = nz;

    return vibe_save_file(path, ag_io_scratch, total);
}

static void vp_export_wav_interactive(void) {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int slot = 0; slot < 10; ++slot) {
        ag_scpy(path, "/home/user/vibepod", (int)sizeof(path));
        if (slot > 0) vp_sappend_int(path, (int)sizeof(path), slot + 1);
        vp_sappend(path, (int)sizeof(path), ".wav");
        rc = vp_write_wav_16s(path, g_vp.track_idx,
                              g_vp.eq_bass, g_vp.eq_mid, g_vp.eq_treb,
                              (int *)0);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc > 0) {
        char msg[96];
        ag_scpy(msg, "Exported 16-bit Stereo WAV: ", (int)sizeof(msg));
        vp_sappend(msg, (int)sizeof(msg), path);
        vp_set_toast(msg, 3000);
        vp_set_badge("WAV SAVED", 2000);
    } else {
        vp_set_toast("WAV export failed (check /home/user free space)", 2600);
        vp_set_badge("WAV ERR", 1800);
    }
}

static void vp_export_bmp_interactive(void) {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int slot = 0; slot < 10; ++slot) {
        ag_scpy(path, "/home/user/vibepod", (int)sizeof(path));
        if (slot > 0) vp_sappend_int(path, (int)sizeof(path), slot + 1);
        vp_sappend(path, (int)sizeof(path), ".bmp");
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc >= 54) {
        char msg[96];
        ag_scpy(msg, "Saved BMP snapshot: ", (int)sizeof(msg));
        vp_sappend(msg, (int)sizeof(msg), path);
        vp_set_toast(msg, 3000);
        vp_set_badge("BMP SAVED", 2000);
    } else {
        vp_set_toast("BMP export failed (check /home/user free space)", 2600);
        vp_set_badge("BMP ERR", 1800);
    }
}

/* --- Clipped Drawing Primitives for 116x116 Procedural Album Art --- */

static inline void vp_art_px(int lx, int ly, unsigned rgb) {
    if ((unsigned)lx < (unsigned)ART_SZ && (unsigned)ly < (unsigned)ART_SZ) {
        ag_fb[(ART_Y + ly) * AG_W + (ART_X + lx)] = rgb & 0xffffffu;
    }
}

static inline void vp_art_px_a(int lx, int ly, unsigned rgb, int a) {
    if ((unsigned)lx < (unsigned)ART_SZ && (unsigned)ly < (unsigned)ART_SZ && a > 0) {
        unsigned *p = &ag_fb[(ART_Y + ly) * AG_W + (ART_X + lx)];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vp_art_rect_a(int lx, int ly, int w, int h, unsigned rgb, int a) {
    int x0 = ag_max(lx, 0), y0 = ag_max(ly, 0);
    int x1 = ag_min(lx + w, ART_SZ), y1 = ag_min(ly + h, ART_SZ);
    for (int y = y0; y < y1; ++y) {
        for (int x = x0; x < x1; ++x) vp_art_px_a(x, y, rgb, a);
    }
}

static void vp_art_line(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        if (a >= 255) vp_art_px(x0, y0, rgb);
        else vp_art_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_art_fill_circle(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) { vp_art_px_a(cx, cy, rgb, a); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if (y < 0 || y >= ART_SZ) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0), x1 = ag_min(cx + dx, ART_SZ - 1);
        for (int x = x0; x <= x1; ++x) vp_art_px_a(x, y, rgb, a);
    }
}

static void vp_art_ring(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        vp_art_px_a(cx + x, cy + y, rgb, a); vp_art_px_a(cx + y, cy + x, rgb, a);
        vp_art_px_a(cx - y, cy + x, rgb, a); vp_art_px_a(cx - x, cy + y, rgb, a);
        vp_art_px_a(cx - x, cy - y, rgb, a); vp_art_px_a(cx - y, cy - x, rgb, a);
        vp_art_px_a(cx + y, cy - x, rgb, a); vp_art_px_a(cx + x, cy - y, rgb, a);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void vp_art_tri(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb) {
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2) return;
    int total_h = y2 - y0;
    for (int y = ag_max(y0, 0); y <= ag_min(y2, ART_SZ - 1); ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = x0 + ((x2 - x0) * (y - y0)) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * (y - y1)) / seg_h)
                        : (x0 + ((x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        int xa = ag_max(ax, 0), xb = ag_min(bx, ART_SZ - 1);
        for (int x = xa; x <= xb; ++x) vp_art_px(x, y, rgb);
    }
}

/* --- 6 Unique Procedural Generative Album Covers (116x116) --- */

static void vp_draw_art_glacier(int t, int beat, int bass, int high) {
    /* Arctic sky gradient */
    for (int y = 0; y < 78; ++y) {
        unsigned c = (y < 40)
            ? ag_blend(0x050c1cu, 0x0b2545u, (y * 255) / 40)
            : ag_blend(0x0b2545u, 0x164e63u, ((y - 40) * 255) / 38);
        for (int x = 0; x < ART_SZ; ++x) vp_art_px(x, y, c);
    }

    /* Twinkling polar stars */
    for (int i = 0; i < 18; ++i) {
        int sx = (i * 47 + 11) % (ART_SZ - 4) + 2;
        int sy = (i * 23 + 5) % 44 + 2;
        int tw = 110 + (((ag_sin256(t * 2 + i * 53) + 256) * (70 + high / 4)) >> 9);
        vp_art_px_a(sx, sy, 0xe0f2feu, ag_clamp(tw, 60, 255));
    }

    /* Luminous arctic moon & beat halo */
    vp_art_fill_circle(88, 22, 16 + (beat >> 5), 0x38bdf8u, 32);
    vp_art_fill_circle(88, 22, 9, 0xbae6fdu, 180);
    vp_art_fill_circle(88, 22, 7, 0xf0f9ffu, 255);

    /* Animated Aurora Borealis ribbons */
    for (int x = 0; x < ART_SZ; ++x) {
        int w1 = 28 + ((ag_sin256(x * 3 + t) * 10) >> 8)
                    + ((ag_cos256(x * 2 - t / 2) * 6) >> 8);
        int w2 = 38 + ((ag_sin256(x * 4 - t + 90) * 8) >> 8);
        int h1 = 16 + (bass >> 4);
        for (int dy = 0; dy < h1; ++dy) {
            int a = ((h1 - dy) * (105 + (beat >> 2))) / h1;
            vp_art_px_a(x, w1 - dy, 0x2dd4bfu, ag_clamp(a, 0, 175));
        }
        for (int dy = 0; dy < 12; ++dy) {
            int a = ((12 - dy) * 90) / 12;
            vp_art_px_a(x, w2 - dy, 0x818cf8u, a);
        }
    }

    /* Faceted geometric glacier peaks (lit cyan left face, shadow cobalt right face) */
    vp_art_tri(-6, 78, 30, 36, 30, 78, 0x1e6091u);
    vp_art_tri(30, 36, 68, 78, 30, 78, 0x0c2440u);

    vp_art_tri(42, 78, 76, 42, 76, 78, 0x2a9d8fu);
    vp_art_tri(76, 42, 120, 78, 76, 78, 0x0d2b45u);

    vp_art_tri(14, 78, 54, 48, 54, 78, 0x38bdf8u);
    vp_art_tri(54, 48, 96, 78, 54, 78, 0x123859u);

    /* Crisp snow ridge highlights */
    vp_art_line(30, 36, 12, 57, 0xbae6fdu, 200);
    vp_art_line(54, 48, 34, 63, 0xe0f2feu, 220);
    vp_art_line(76, 42, 60, 59, 0x99f6e4u, 190);

    /* Mirrored frozen glacial lake with animated shimmer */
    for (int y = 78; y < ART_SZ; ++y) {
        int ry = 77 - ((y - 78) * 3) / 4;
        if (ry < 0) ry = 0;
        int wave = (ag_sin256((y - 78) * 18 + t * 3) * 2) >> 8;
        for (int x = 0; x < ART_SZ; ++x) {
            int sx = ag_clamp(x + wave, 0, ART_SZ - 1);
            unsigned ref = ag_fb[(ART_Y + ry) * AG_W + (ART_X + sx)];
            unsigned ice = ag_blend(0x061326u, ref, 145);
            vp_art_px(x, y, ice);
        }
        if (((y + (t >> 3)) & 7) == 0) {
            int rx = 18 + ((y * 19 + t) % 72);
            vp_art_line(rx, y, rx + 16, y, 0x7dd3fcu, 90);
        }
    }
    vp_art_line(0, 78, ART_SZ - 1, 78, 0x38bdf8u, 180);
}

static void vp_draw_art_synthwave(int t, int beat, int bass, int high) {
    (void)high;
    /* Outrun twilight sky */
    for (int y = 0; y < 70; ++y) {
        unsigned c = (y < 36)
            ? ag_blend(0x0d0521u, 0x3b0764u, (y * 255) / 36)
            : ag_blend(0x3b0764u, 0x9d174du, ((y - 36) * 255) / 34);
        for (int x = 0; x < ART_SZ; ++x) vp_art_px(x, y, c);
    }

    /* Pulsing outer sunset glow */
    vp_art_fill_circle(58, 52, 34 + (beat >> 4), 0xec4899u, 36);

    /* Classic Outrun segmented sun disc */
    int sr = 26 + (bass >> 6);
    int r2 = sr * sr;
    for (int dy = -sr; dy <= sr; ++dy) {
        int y = 52 + dy;
        if (y < 0 || y >= 70) continue;
        /* Horizontal retro scanline cutouts in lower half of sun */
        if (dy > 4 && (((dy + (t >> 4)) & 5) == 0 || (dy > 14 && ((dy + (t >> 4)) & 5) == 1))) {
            continue;
        }
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        unsigned sun_c = ag_blend(0xfef08au, 0xec4899u, ((dy + sr) * 255) / (2 * sr + 1));
        for (int x = ag_max(58 - dx, 0); x <= ag_min(58 + dx, ART_SZ - 1); ++x) {
            vp_art_px(x, y, sun_c);
        }
    }

    /* Dark neon-rimmed horizon silhouettes */
    vp_art_tri(0, 70, 22, 54, 46, 70, 0x16082bu);
    vp_art_tri(74, 70, 96, 52, 116, 70, 0x16082bu);
    vp_art_line(0, 70, 22, 54, 0xf472b6u, 180);
    vp_art_line(22, 54, 46, 70, 0x38bdf8u, 150);
    vp_art_line(74, 70, 96, 52, 0x38bdf8u, 150);
    vp_art_line(96, 52, 115, 70, 0xf472b6u, 180);

    /* Cyber floor & scrolling 3D perspective neon grid */
    for (int y = 70; y < ART_SZ; ++y) {
        unsigned c = ag_blend(0x1e0738u, 0x070414u, ((y - 70) * 255) / (ART_SZ - 70));
        for (int x = 0; x < ART_SZ; ++x) vp_art_px(x, y, c);
    }

    /* Converging perspective rays */
    for (int i = -6; i <= 6; ++i) {
        int bx = 58 + i * 24;
        int tx = 58 + i * 5;
        vp_art_line(tx, 70, bx, ART_SZ - 1, 0xec4899u, 175);
    }

    /* Depth-accelerated scrolling horizontal lines */
    int phase = (t * 2) % 32;
    for (int k = 0; k < 8; ++k) {
        int z = k * 32 + phase;
        int gy = 70 + (z * z) / 1400;
        if (gy >= 70 && gy < ART_SZ) {
            unsigned gc = (k & 1) ? 0x38bdf8u : 0xf43f5eu;
            vp_art_line(0, gy, ART_SZ - 1, gy, gc, 170 + (beat >> 2));
        }
    }

    /* Hot horizon laser line */
    vp_art_line(0, 70, ART_SZ - 1, 70, 0xf9a8d4u, 240);
    vp_art_line(0, 71, ART_SZ - 1, 71, 0x38bdf8u, 120);
}

static void vp_draw_art_sakura(int t, int beat, int bass, int high) {
    /* Dusk blossom gradient sky */
    for (int y = 0; y < ART_SZ; ++y) {
        unsigned c;
        if (y < 52) c = ag_blend(0x1a102eu, 0x581c52u, (y * 255) / 52);
        else if (y < 88) c = ag_blend(0x581c52u, 0xbe4b78u, ((y - 52) * 255) / 36);
        else c = ag_blend(0x28132eu, 0x12091au, ((y - 88) * 255) / (ART_SZ - 88));
        for (int x = 0; x < ART_SZ; ++x) vp_art_px(x, y, c);
    }

    /* Luminous warm harvest moon */
    vp_art_fill_circle(76, 36, 26 + (beat >> 5), 0xf472b6u, 36);
    vp_art_fill_circle(76, 36, 17, 0xfef3c7u, 240);
    vp_art_fill_circle(74, 34, 15, 0xfffbebu, 180);

    /* Expanding pentatonic chime rings */
    int r1 = ((t / 2) % 44) + 6;
    int r2 = (((t / 2) + 22) % 44) + 6;
    vp_art_ring(76, 36, r1, 0xfde68au, ag_clamp(190 - r1 * 4, 20, 180));
    vp_art_ring(76, 36, r2, 0xf9a8d4u, ag_clamp(190 - r2 * 4, 20, 180));

    /* Minimalist Japanese Torii gate silhouette */
    unsigned sil = 0x160b20u;
    vp_art_rect_a(30, 62, 56, 4, sil, 255);
    vp_art_rect_a(26, 60, 64, 3, sil, 255);
    vp_art_rect_a(34, 70, 48, 3, sil, 255);
    vp_art_rect_a(40, 64, 5, 28, sil, 255);
    vp_art_rect_a(71, 64, 5, 28, sil, 255);
    vp_art_rect_a(56, 64, 4, 7, sil, 255);

    /* Sweeping cherry branch from top-left */
    vp_art_line(0, 16, 44, 28, sil, 255);
    vp_art_line(0, 17, 44, 29, sil, 255);
    vp_art_line(22, 22, 36, 10, sil, 255);
    vp_art_line(34, 26, 52, 22, sil, 255);
    vp_art_fill_circle(36, 10, 4, 0xf9a8d4u, 220);
    vp_art_fill_circle(44, 28, 4, 0xf472b6u, 230);
    vp_art_fill_circle(52, 22, 3, 0xfce7f3u, 230);

    /* Calm lake ripple lines at bottom */
    for (int i = 0; i < 5; ++i) {
        int ry = 92 + i * 5;
        int rw = 16 + (i * 9) + (bass >> 4);
        int cx = 76 + ((ag_sin256(t + i * 40) * 4) >> 8);
        vp_art_line(cx - rw / 2, ry, cx + rw / 2, ry, 0xfde68au, 95 - i * 12);
    }

    /* 14 Animated Drifting Sakura Petals */
    for (int i = 0; i < 14; ++i) {
        int px = (i * 29 + (t * (1 + (i & 1))) / 2) % (ART_SZ + 16) - 8;
        int py = (i * 19 + (t / 3) + ((ag_sin256(t * 2 + i * 47) * 8) >> 8)) % ART_SZ;
        if (py < 0) py += ART_SZ;
        unsigned pc = (i & 1) ? 0xfce7f3u : 0xf472b6u;
        vp_art_px(px, py, pc);
        vp_art_px(px + 1, py, pc);
        vp_art_px(px, py + 1, 0xf9a8d4u);
        if (high > 80 && (i & 3) == 0) {
            vp_art_px_a(px + 1, py + 1, 0xffffffu, 180);
        }
    }
}

static void vp_draw_art_cyberpunk(int t, int beat, int bass, int high) {
    /* Obsidian matrix background with subtle scanlines */
    for (int y = 0; y < ART_SZ; ++y) {
        unsigned c = (y & 3) == 0 ? 0x0a1020u : 0x050812u;
        for (int x = 0; x < ART_SZ; ++x) vp_art_px(x, y, c);
    }

    int cx = 58, cy = 58;

    /* Radial neon tunnel corner beams */
    for (int v = 0; v < 6; ++v) {
        int ang = v * 60 + (t / 2);
        int ex = cx + ((ag_cos256(ang) * 78) >> 8);
        int ey = cy + ((ag_sin256(ang) * 78) >> 8);
        vp_art_line(cx, cy, ex, ey, (v & 1) ? 0x0e7490u : 0x881337u, 110);
    }

    /* 7 Zooming & rotating concentric neon hexagons */
    for (int k = 0; k < 7; ++k) {
        int prog = (k * 16 + (t / 2)) % 112;
        int rad = 6 + (prog * prog) / 170 + ((bass * prog) >> 11);
        int ang0 = (t / 2) + k * 7;
        unsigned col = (k & 1) ? 0xf43f5eu : 0x06b6d4u;
        int alpha = ag_clamp(60 + prog * 2, 70, 255);

        int px[6], py[6];
        for (int v = 0; v < 6; ++v) {
            int a = ang0 + v * 60;
            px[v] = cx + ((ag_cos256(a) * rad) >> 8);
            py[v] = cy + ((ag_sin256(a) * rad) >> 8);
        }
        for (int v = 0; v < 6; ++v) {
            int nv = (v + 1) % 6;
            vp_art_line(px[v], py[v], px[nv], py[nv], col, alpha);
        }
    }

    /* Pulsing reactor core */
    int cr = 8 + (beat >> 5) + (bass >> 6);
    vp_art_fill_circle(cx, cy, cr + 5, 0x06b6d4u, 45);
    vp_art_fill_circle(cx, cy, cr, 0xf43f5eu, 180);
    vp_art_fill_circle(cx, cy, ag_max(3, cr - 4), 0xe0f2feu, 255);

    /* Cyber HUD corner reticles */
    unsigned hud = (high > 100) ? 0x84cc16u : 0x22d3eeu;
    vp_art_line(6, 6, 18, 6, hud, 220);
    vp_art_line(6, 6, 6, 18, hud, 220);
    vp_art_line(ART_SZ - 7, 6, ART_SZ - 19, 6, hud, 220);
    vp_art_line(ART_SZ - 7, 6, ART_SZ - 7, 18, hud, 220);
    vp_art_line(6, ART_SZ - 7, 18, ART_SZ - 7, hud, 220);
    vp_art_line(6, ART_SZ - 7, 6, ART_SZ - 19, hud, 220);
    vp_art_line(ART_SZ - 7, ART_SZ - 7, ART_SZ - 19, ART_SZ - 7, hud, 220);
    vp_art_line(ART_SZ - 7, ART_SZ - 7, ART_SZ - 7, ART_SZ - 19, hud, 220);
}

static void vp_draw_art_chiptune(int t, int beat, int bass, int high) {
    /* 4x4 crisp quantized 8-bit sky */
    for (int y = 0; y < ART_SZ; y += 4) {
        unsigned c;
        if (y < 36) c = 0x0f172au;
        else if (y < 64) c = 0x1e3a8au;
        else c = 0x2563ebu;
        vp_art_rect_a(0, y, ART_SZ, 4, c, 255);
    }

    /* Blinking 8-bit pixel stars */
    for (int i = 0; i < 12; ++i) {
        int sx = ((i * 37 + 8) % 27) * 4;
        int sy = ((i * 19 + 4) % 14) * 4;
        int blink = ((t >> 4) + i) & 3;
        if (blink != 0) {
            vp_art_rect_a(sx, sy, 2, 2, (i & 1) ? 0xfef08au : 0xbae6fdu, 255);
        }
    }

    /* Floating Golden 8-Bit Quest Emblem (Triforce / Crystal) bobbing on beat */
    int bob = ((ag_sin256(t * 3) * 4) >> 8) - (beat >> 6);
    int cy = 40 + bob;
    /* Glow behind emblem */
    vp_art_fill_circle(58, cy + 4, 20 + (bass >> 5), 0xfacc15u, 42);
    /* Top golden triangle */
    vp_art_tri(58, cy - 16, 46, cy + 2, 70, cy + 2, 0xfacc15u);
    /* Bottom-left & bottom-right golden triangles */
    vp_art_tri(46, cy + 2, 34, cy + 20, 58, cy + 20, 0xeab308u);
    vp_art_tri(70, cy + 2, 58, cy + 20, 82, cy + 20, 0xfde047u);
    /* Crisp pixel glint cross */
    if (high > 50 || (beat > 120)) {
        vp_art_rect_a(56, cy - 18, 4, 2, 0xffffffu, 255);
        vp_art_rect_a(57, cy - 20, 2, 6, 0xffffffu, 255);
    }

    /* Scrolling retro pixel hills & ground blocks */
    int scr = (t / 3) % 16;
    for (int bx = -16; bx < ART_SZ + 16; bx += 8) {
        int x = bx - (scr & 7);
        int hill_h = 20 + ((ag_sin256((bx + (t / 3)) * 5) * 10) >> 8);
        vp_art_rect_a(x, ART_SZ - 20 - hill_h, 8, hill_h, 0x15803du, 255);
        vp_art_rect_a(x, ART_SZ - 20 - hill_h, 8, 4, 0x22c55eu, 255);
    }

    /* Checkerboard 8-bit ground */
    for (int gx = 0; gx < ART_SZ; gx += 8) {
        int odd = ((gx + scr) / 8) & 1;
        vp_art_rect_a(gx, ART_SZ - 20, 8, 4, odd ? 0x4ade80u : 0x22c55eu, 255);
        vp_art_rect_a(gx, ART_SZ - 16, 8, 8, odd ? 0x92400eu : 0x78350fu, 255);
        vp_art_rect_a(gx, ART_SZ - 8, 8, 8, odd ? 0x78350fu : 0x5c260au, 255);
    }

    /* Bouncing pixel coins on left & right */
    int c1y = 74 - ag_abs((ag_sin256(t * 4) * 10) >> 8);
    int c2y = 74 - ag_abs((ag_cos256(t * 4) * 10) >> 8);
    vp_art_rect_a(18, c1y, 6, 8, 0xfacc15u, 255);
    vp_art_rect_a(20, c1y + 2, 2, 4, 0xfef9c3u, 255);
    vp_art_rect_a(92, c2y, 6, 8, 0x38bdf8u, 255);
    vp_art_rect_a(94, c2y + 2, 2, 4, 0xe0f2feu, 255);
}

static void vp_draw_art_vinyl(int t, int beat, int bass, int high) {
    (void)high;
    /* Brushed audiophile charcoal platter base */
    for (int y = 0; y < ART_SZ; ++y) {
        unsigned c = ag_blend(0x0b101du, 0x141d30u, (y * 255) / ART_SZ);
        for (int x = 0; x < ART_SZ; ++x) vp_art_px(x, y, c);
    }

    int cx = 54, cy = 58;
    /* Pulsing outer audio halo */
    vp_art_ring(cx, cy, 48 + (beat >> 6), 0x38bdf8u, 110 + (bass >> 2));
    /* Vinyl disc */
    vp_art_fill_circle(cx, cy, 45, 0x10141eu, 255);
    vp_art_ring(cx, cy, 45, 0x334155u, 220);

    /* Concentric microgrooves */
    for (int r = 22; r <= 42; r += 4) {
        vp_art_ring(cx, cy, r, (r & 4) ? 0x1e293bu : 0x172030u, 200);
    }

    /* Rotating specular light sheen on vinyl */
    int ang = (t * 2) % 360;
    for (int da = -14; da <= 14; da += 7) {
        int a = ang + da;
        int x0 = cx + ((ag_cos256(a) * 18) >> 8);
        int y0 = cy + ((ag_sin256(a) * 18) >> 8);
        int x1 = cx + ((ag_cos256(a) * 43) >> 8);
        int y1 = cy + ((ag_sin256(a) * 43) >> 8);
        vp_art_line(x0, y0, x1, y1, 0x94a3b8u, 55);
        vp_art_line(cx - (x0 - cx), cy - (y0 - cy),
                    cx - (x1 - cx), cy - (y1 - cy), 0x94a3b8u, 55);
    }

    /* Center golden-amber vinyl label & spinning strobe dot */
    vp_art_fill_circle(cx, cy, 17, 0xf59e0bu, 255);
    vp_art_ring(cx, cy, 17, 0xfde68au, 220);
    vp_art_fill_circle(cx, cy, 11, 0xb45309u, 255);
    int dx = cx + ((ag_cos256(ang) * 11) >> 8);
    int dy = cy + ((ag_sin256(ang) * 11) >> 8);
    vp_art_fill_circle(dx, dy, 2, 0xfef3c7u, 255);
    vp_art_fill_circle(cx, cy, 3, 0x0b0f18u, 255);

    /* Sleek metallic tonearm on right */
    vp_art_fill_circle(103, 18, 6, 0x475569u, 255);
    vp_art_fill_circle(103, 18, 3, 0xcbd5e1u, 255);
    int arm_x = g_vp.playing ? 86 : 99;
    int arm_y = g_vp.playing ? 76 : 74;
    vp_art_line(103, 18, arm_x, arm_y, 0xcbd5e1u, 255);
    vp_art_line(104, 18, arm_x + 1, arm_y, 0x64748bu, 255);
    vp_art_rect_a(arm_x - 3, arm_y - 2, 6, 7, 0x38bdf8u, 255);
}

static void vp_draw_album_art(unsigned accent1, unsigned accent2) {
    /* Outer card container with subtle beat-reactive accent trim */
    unsigned bd = ag_blend(VP_BORDER, accent1, 70 + (g_vp.beat_pulse >> 2));
    ag_panel(ART_BOX_X, ART_BOX_Y, ART_BOX_W, ART_BOX_H, VP_PANEL, bd);

    int t = (int)(g_vp.anim_ms / 18u);
    int beat = g_vp.beat_pulse;
    int bass = g_vp.bass_energy;
    int high = g_vp.high_energy;

    switch (g_vp.track_idx) {
    case 0: vp_draw_art_glacier(t, beat, bass, high); break;
    case 1: vp_draw_art_synthwave(t, beat, bass, high); break;
    case 2: vp_draw_art_sakura(t, beat, bass, high); break;
    case 3: vp_draw_art_cyberpunk(t, beat, bass, high); break;
    case 4: vp_draw_art_chiptune(t, beat, bass, high); break;
    default: vp_draw_art_vinyl(t, beat, bass, high); break;
    }

    /* Subtle top glass specular reflection bar across album cover */
    vp_art_rect_a(0, 0, ART_SZ, 12, 0xffffffu, 14);
    ag_frame(ART_X, ART_Y, ART_SZ, ART_SZ, ag_blend(VP_BORDER, accent2, 95));

    /* Crisp corner track badge */
    char tag[8];
    if (g_vp.track_idx == VP_WAV_TRACK) {
        ag_scpy(tag, "WAV", (int)sizeof(tag));
    } else {
        tag[0] = '0';
        tag[1] = (char)('1' + g_vp.track_idx);
        tag[2] = 0;
    }
    int bw = ag_slen(tag) * 6 + 6;
    ag_rect_a(ART_X + 3, ART_Y + 3, bw, 11, 0x050810u, 190);
    ag_frame(ART_X + 3, ART_Y + 3, bw, 11, accent1);
    ag_text(ART_X + 6, ART_Y + 5, tag, 0xffffffu);
}

/* --- Main Stage: Track Header, 24-Band Spectrum Analyzer & Stereo VU --- */

static void vp_draw_stage(unsigned accent1, unsigned accent2) {
    ag_panel(STAGE_X, STAGE_Y, STAGE_W, STAGE_H, VP_PANEL, VP_BORDER);
    ag_rect(STAGE_X + 1, STAGE_Y + 1, STAGE_W - 2, 2, accent1);

    /* Track Title & Metadata */
    char title[48];
    char meta[80];
    if (g_vp.track_idx == VP_WAV_TRACK && g_vp.wav.loaded) {
        ag_scpy(title, g_vp.wav.name, (int)sizeof(title));
        ag_scpy(meta, "PCM WAV  ", (int)sizeof(meta));
        vp_sappend_int(meta, (int)sizeof(meta), (long)g_vp.wav.rate);
        vp_sappend(meta, (int)sizeof(meta), "Hz  ");
        vp_sappend_int(meta, (int)sizeof(meta), (long)g_vp.wav.bits);
        vp_sappend(meta, (int)sizeof(meta), "-bit ");
        vp_sappend(meta, (int)sizeof(meta), g_vp.wav.channels == 2u ? "Stereo" : "Mono");
    } else {
        const VpTrackSpec *tr = &vp_tracks[g_vp.track_idx];
        ag_scpy(title, tr->title, (int)sizeof(title));
        ag_scpy(meta, tr->subtitle, (int)sizeof(meta));
        vp_sappend(meta, (int)sizeof(meta), "  |  ");
        vp_sappend_int(meta, (int)sizeof(meta), (long)tr->bpm);
        vp_sappend(meta, (int)sizeof(meta), " BPM  |  ");
        vp_sappend(meta, (int)sizeof(meta), tr->key_name);
    }

    /* Crisp 2x bold Track Title (clipped cleanly) & metadata subtitle */
    int tx = STAGE_X + 10;
    int max_tx = STAGE_X + 382;
    for (int ci = 0; title[ci] && tx + 10 <= max_tx; ++ci) {
        ag_char(tx, STAGE_Y + 5, title[ci], 0xffffffu, 2);
        tx += 12;
    }
    ag_text_clip(STAGE_X + 10, STAGE_Y + 21, 380, meta, AG_MUTED);

    /* Right-aligned live state pill (PLAYING / PAUSED / MUTED) */
    const char *pill = g_vp.muted ? "MUTED" : (g_vp.playing ? "PLAYING" : "PAUSED");
    unsigned pill_c = g_vp.muted ? AG_DANGER : (g_vp.playing ? accent1 : AG_WARN);
    int pw = ag_slen(pill) * 6 + 12;
    int px = STAGE_X + STAGE_W - pw - 8;
    ag_panel(px, STAGE_Y + 8, pw, 16, ag_blend(VP_WELL, pill_c, 45), pill_c);
    ag_fill_circle(px + 6, STAGE_Y + 16, 2, pill_c);
    ag_text(px + 12, STAGE_Y + 12, pill, 0xffffffu);

    /* 24-Band Real-Time Spectrum Analyzer Well */
    ag_panel(SPEC_X, SPEC_Y, SPEC_W, SPEC_H, VP_WELL, VP_BORDER);

    int base_y = SPEC_Y + SPEC_H - 14; /* Baseline above mirror & freq labels */
    int max_bar_h = base_y - (SPEC_Y + 6); /* 70 px active bar height */

    /* Subtle horizontal dB gridlines */
    for (int g = 1; g <= 3; ++g) {
        int gy = base_y - (max_bar_h * g) / 4;
        ag_rect(SPEC_X + 2, gy, SPEC_W - 4, 1, 0x111a2au);
    }
    ag_rect(SPEC_X + 2, base_y, SPEC_W - 4, 1, 0x22304au);

    /* 24 crisp segmented LED gradient bars (pitch 18px, width 14px, 432px span) */
    int bx0 = SPEC_X + 11;
    for (int k = 0; k < VP_SPEC_BANDS; ++k) {
        int x = bx0 + k * 18;
        int val = g_vp.spec[k];
        int cap = g_vp.spec_cap[k];
        int bh = (val * max_bar_h) / 1000;
        int ch = (cap * max_bar_h) / 1000;

        /* Horizontal color sweep across frequency spectrum using track palette */
        int t_band = (k * 255) / (VP_SPEC_BANDS - 1);
        unsigned bar_bot = ag_blend(accent1, accent2, t_band);
        unsigned bar_top = ag_blend(accent2, 0xffffffu, 90);

        /* Draw segmented glowing LED bricks (3px tall + 1px dark gap) */
        for (int dy = 0; dy < bh; dy += 4) {
            int seg_h = ag_min(3, bh - dy);
            int y = base_y - dy - seg_h;
            int vf = (dy * 255) / ag_max(max_bar_h, 1);
            unsigned col = ag_blend(bar_bot, bar_top, vf);
            if (vf > 210) col = ag_blend(col, 0xfef08au, 120);
            ag_rect(x, y, 14, seg_h, col);
        }

        /* Subtle glossy mirror reflection below baseline */
        int rh = ag_min(bh / 6, 8);
        if (rh > 0) {
            ag_rect_a(x, base_y + 1, 14, rh, bar_bot, 55);
        }

        /* Floating peak-hold cap */
        if (ch >= 2) {
            int cy = base_y - ch - 2;
            if (cy >= SPEC_Y + 3) {
                ag_rect(x, cy, 14, 2, 0xffffffu);
            }
        }
    }

    /* Frequency ruler ticks */
    ag_text(SPEC_X + 10,  SPEC_Y + SPEC_H - 9, "55Hz",  0x5e7090u);
    ag_text(SPEC_X + 102, SPEC_Y + SPEC_H - 9, "240Hz", 0x5e7090u);
    ag_text(SPEC_X + 204, SPEC_Y + SPEC_H - 9, "1.0k",  0x5e7090u);
    ag_text(SPEC_X + 306, SPEC_Y + SPEC_H - 9, "3.0k",  0x5e7090u);
    ag_text(SPEC_X + 408, SPEC_Y + SPEC_H - 9, "6.9k",  0x5e7090u);

    /* Dual Stereo Bus Peak VU Meter (L & R) driven by vibe_audio_bus_peak */
    ag_panel(VU_X, VU_Y, VU_W, VU_H, VP_WELL, VP_BORDER);
    int vu_top = VU_Y + 5;
    int vu_segs = 18;
    for (int ch = 0; ch < 2; ++ch) {
        int vx = VU_X + 4 + ch * 9;
        int lv = (ch == 0) ? g_vp.vu_l : g_vp.vu_r;
        int hv = (ch == 0) ? g_vp.vu_hold_l : g_vp.vu_hold_r;
        int lit = (lv * vu_segs) / 1000;
        int hseg = (hv * vu_segs) / 1000;
        for (int s = 0; s < vu_segs; ++s) {
            int sy = vu_top + (vu_segs - 1 - s) * 4;
            unsigned sc;
            if (s >= 15) sc = AG_DANGER;
            else if (s >= 11) sc = AG_WARN;
            else sc = (ch == 0) ? accent1 : accent2;
            if (s < lit) {
                ag_rect(vx, sy, 7, 3, sc);
            } else if (s == hseg && hseg > 0) {
                ag_rect(vx, sy, 7, 2, 0xffffffu);
            } else {
                ag_rect(vx, sy, 7, 3, 0x121928u);
            }
        }
    }
    ag_text(VU_X + 5,  VU_Y + VU_H - 9, "L", accent1);
    ag_text(VU_X + 14, VU_Y + VU_H - 9, "R", accent2);
}

/* --- Middle Left: Stereo Oscilloscope / X-Y Vectorscope --- */

static int vp_draw_oscilloscope(unsigned accent1, unsigned accent2,
                                int clicked, int mx, int my) {
    int consumed = 0;
    ag_panel(SCOPE_BOX_X, SCOPE_BOX_Y, SCOPE_BOX_W, SCOPE_BOX_H, VP_PANEL, VP_BORDER);
    ag_text(SCOPE_BOX_X + 8, SCOPE_BOX_Y + 5,
            g_vp.scope_xy ? "STEREO VECTORSCOPE" : "STEREO OSCILLOSCOPE", AG_TEXT);

    /* Mode toggle button [WAVE / XY] */
    if (ag_button(SCOPE_BOX_X + 206, SCOPE_BOX_Y + 2, 46, 13,
                  g_vp.scope_xy ? "XY" : "WAVE", 1, accent1, clicked, mx, my)) {
        g_vp.scope_xy = !g_vp.scope_xy;
        vp_set_toast(g_vp.scope_xy ? "Oscilloscope: Lissajous X-Y Stereo Vectorscope"
                                   : "Oscilloscope: Dual Stereo Triggered Waveform", 1800);
        consumed = 1;
    }

    /* Live Bus Peak % indicator */
    char pk_txt[24];
    ag_scpy(pk_txt, "PK ", (int)sizeof(pk_txt));
    int dl = g_vp.vu_l / 10;
    int dr = g_vp.vu_r / 10;
    vp_sappend_int(pk_txt, (int)sizeof(pk_txt), dl);
    vp_sappend(pk_txt, (int)sizeof(pk_txt), "/");
    vp_sappend_int(pk_txt, (int)sizeof(pk_txt), dr);
    ag_text(SCOPE_BOX_X + 260, SCOPE_BOX_Y + 5, pk_txt, AG_MUTED);

    /* Display well */
    ag_panel(SCOPE_X, SCOPE_Y, SCOPE_W, SCOPE_H, VP_WELL, VP_BORDER);
    int mid_y = SCOPE_Y + SCOPE_H / 2;

    /* Graticule grid */
    for (int gx = SCOPE_X + 42; gx < SCOPE_X + SCOPE_W; gx += 42) {
        ag_rect(gx, SCOPE_Y + 2, 1, SCOPE_H - 4, 0x101828u);
    }
    ag_rect(SCOPE_X + 2, mid_y - 16, SCOPE_W - 4, 1, 0x0f1726u);
    ag_rect(SCOPE_X + 2, mid_y + 16, SCOPE_W - 4, 1, 0x0f1726u);
    ag_rect(SCOPE_X + 2, mid_y, SCOPE_W - 4, 1, 0x1d2b44u);

    int vol_scale = (g_vp.playing && !g_vp.muted) ? g_vp.volume : 0;

    if (g_vp.scope_xy) {
        /* Lissajous X-Y Stereo Phase Vectorscope */
        int cx = SCOPE_X + SCOPE_W / 2;
        int cy = mid_y;
        ag_circle(cx, cy, 27, 0x18243au);
        ag_line(cx - 28, cy - 28, cx + 28, cy + 28, 0x121c2eu);
        ag_line(cx - 28, cy + 28, cx + 28, cy - 28, 0x121c2eu);

        int prev_x = cx, prev_y = cy;
        for (int i = 0; i < VP_ANALYZE_N; ++i) {
            unsigned idx = (g_vp.osc_wr + (unsigned)i) & (VP_ANALYZE_N - 1u);
            int l = ((int)g_vp.osc_l[idx] * vol_scale) / 100;
            int r = ((int)g_vp.osc_r[idx] * vol_scale) / 100;
            /* M/S rotation so mono sits vertical and stereo widens horizontally */
            int sx = cx + ag_clamp(((l - r) * 32) / 30000, -140, 140);
            int sy = cy - ag_clamp(((l + r) * 28) / 36000, -29, 29);
            if (i > 0) {
                unsigned col = ag_blend(accent1, accent2, (i * 255) / VP_ANALYZE_N);
                ag_line(prev_x, prev_y, sx, sy, col);
            }
            prev_x = sx;
            prev_y = sy;
        }
        ag_text(SCOPE_X + 6, SCOPE_Y + 4, "L-R", accent2);
        ag_text(SCOPE_X + SCOPE_W - 24, SCOPE_Y + 4, "L+R", accent1);
    } else {
        /* Rising-edge zero-crossing trigger for rock-steady stereo waveform */
        unsigned start = g_vp.osc_wr;
        for (int i = 0; i < 120; ++i) {
            unsigned i0 = (g_vp.osc_wr + (unsigned)i) & (VP_ANALYZE_N - 1u);
            unsigned i1 = (i0 + 1u) & (VP_ANALYZE_N - 1u);
            if (g_vp.osc_l[i0] <= 0 && g_vp.osc_l[i1] > 0) {
                start = i1;
                break;
            }
        }

        int draw_n = 128;
        int prev_lx = SCOPE_X + 3, prev_ly = mid_y;
        int prev_rx = SCOPE_X + 3, prev_ry = mid_y;
        int amp = (SCOPE_H / 2) - 4;

        for (int i = 0; i < draw_n; ++i) {
            unsigned idx = (start + (unsigned)i) & (VP_ANALYZE_N - 1u);
            int x = SCOPE_X + 3 + (i * (SCOPE_W - 6)) / (draw_n - 1);
            int sl = ((int)g_vp.osc_l[idx] * vol_scale) / 100;
            int sr = ((int)g_vp.osc_r[idx] * vol_scale) / 100;
            int ly = mid_y - ag_clamp((sl * amp) / 26000, -amp, amp);
            int ry = mid_y - ag_clamp((sr * amp) / 26000, -amp, amp);
            if (i > 0) {
                ag_line(prev_rx, prev_ry, x, ry, accent2);
                ag_line(prev_lx, prev_ly, x, ly, accent1);
            }
            prev_lx = x; prev_ly = ly;
            prev_rx = x; prev_ry = ry;
        }
        ag_text(SCOPE_X + 6, SCOPE_Y + 4, "L", accent1);
        ag_text(SCOPE_X + 14, SCOPE_Y + 4, "R", accent2);
    }

    return consumed;
}

/* --- Middle Right: Interactive Track Jukebox Playlist --- */

static int vp_draw_playlist(unsigned accent1, int clicked, int mx, int my) {
    int consumed = 0;
    ag_panel(LIST_BOX_X, LIST_BOX_Y, LIST_BOX_W, LIST_BOX_H, VP_PANEL, VP_BORDER);
    ag_text(LIST_BOX_X + 8, LIST_BOX_Y + 5, "PLAYLIST", AG_TEXT);

    char cnt[20];
    if (g_vp.wav.loaded) ag_scpy(cnt, "5 SYNTH + WAV", (int)sizeof(cnt));
    else ag_scpy(cnt, "5 SYNTH TRACKS", (int)sizeof(cnt));
    int cw = ag_slen(cnt) * 6;
    ag_text(LIST_BOX_X + LIST_BOX_W - cw - 8, LIST_BOX_Y + 5, cnt, AG_MUTED);

    int rows = g_vp.track_count;
    int row_h = (rows > 5) ? 11 : 13;
    int ry0 = LIST_BOX_Y + 17;

    for (int i = 0; i < rows; ++i) {
        int ry = ry0 + i * row_h;
        int sel = (i == g_vp.track_idx);
        unsigned row_acc = (i < VP_BUILTIN_TRACKS) ? vp_tracks[i].accent1 : 0xf59e0bu;

        if (sel) {
            ag_rect(LIST_BOX_X + 4, ry, LIST_BOX_W - 8, row_h - 1,
                    ag_blend(VP_PANEL_HI, row_acc, 48));
            ag_rect(LIST_BOX_X + 4, ry, 3, row_h - 1, row_acc);
        } else if (i & 1) {
            ag_rect(LIST_BOX_X + 4, ry, LIST_BOX_W - 8, row_h - 1, 0x101624u);
        }

        /* Animated 3-bar mini equalizer on active playing row */
        if (sel && g_vp.playing) {
            for (int b = 0; b < 3; ++b) {
                int bh = 2 + (g_vp.spec[b * 5 + 2] * (row_h - 4)) / 1000;
                if (bh > row_h - 3) bh = row_h - 3;
                ag_rect(LIST_BOX_X + 10 + b * 3, ry + row_h - 2 - bh, 2, bh, row_acc);
            }
        } else {
            char num[4];
            num[0] = '0';
            num[1] = (char)('1' + i);
            num[2] = 0;
            ag_text(LIST_BOX_X + 10, ry + (row_h - 7) / 2, num, sel ? row_acc : AG_MUTED);
        }

        const char *name = (i < VP_BUILTIN_TRACKS) ? vp_tracks[i].title : g_vp.wav.name;
        const char *tag = (i < VP_BUILTIN_TRACKS) ? vp_tracks[i].genre_tag : "WAV";
        ag_text_clip(LIST_BOX_X + 26, ry + (row_h - 7) / 2, 172, name,
                     sel ? 0xffffffu : AG_TEXT);
        int tw = ag_slen(tag) * 6;
        ag_text(LIST_BOX_X + LIST_BOX_W - tw - 10, ry + (row_h - 7) / 2, tag,
                sel ? accent1 : AG_MUTED);

        if (clicked && !consumed && ag_hit(mx, my, LIST_BOX_X + 4, ry, LIST_BOX_W - 8, row_h)) {
            vp_select_track(i, 1, 1);
            consumed = 1;
        }
    }

    return consumed;
}

/* --- Bottom Left: Scrubber, Transport Deck, Volume & Export --- */

static int vp_draw_transport(unsigned accent1, unsigned accent2,
                             int clicked, int mx, int my,
                             int *want_wav, int *want_bmp) {
    int consumed = 0;
    ag_panel(TRANS_BOX_X, TRANS_BOX_Y, TRANS_BOX_W, TRANS_BOX_H, VP_PANEL, VP_BORDER);

    /* 1. Progress / Scrubber Bar */
    unsigned cur_ms = 0, tot_ms = 0;
    int pct = 0;
    vp_get_track_times(&cur_ms, &tot_ms, &pct);

    char t_cur[10], t_tot[10];
    vp_format_time(t_cur, (int)sizeof(t_cur), cur_ms);
    vp_format_time(t_tot, (int)sizeof(t_tot), tot_ms);

    int bx = TRANS_BOX_X + 8;
    int by = TRANS_BOX_Y + 7;
    int bar_x = bx + 36;
    int bar_w = 260;
    int bar_h = 12;

    ag_text(bx, by + 2, t_cur, AG_TEXT);
    ag_text(bar_x + bar_w + 6, by + 2, t_tot, AG_MUTED);

    if (clicked && ag_hit(mx, my, bar_x, by, bar_w, bar_h)) {
        int new_pct = ((mx - bar_x) * 100) / ag_max(bar_w - 1, 1);
        vp_seek_percent(new_pct);
        vp_get_track_times(&cur_ms, &tot_ms, &pct);
        consumed = 1;
    }

    ag_panel(bar_x, by, bar_w, bar_h, VP_WELL, VP_BORDER);
    int fill_w = (pct * (bar_w - 4)) / 100;
    if (fill_w > 0) {
        ag_grad_h(bar_x + 2, by + 2, fill_w, bar_h - 4, accent1, accent2);
    }
    int knob_x = bar_x + 2 + ag_clamp(fill_w - 2, 0, bar_w - 8);
    ag_rect(knob_x, by + 1, 4, bar_h - 2, 0xffffffu);

    /* 2. Transport Controls Row */
    int ty = TRANS_BOX_Y + 25;
    int th = 24;
    int x = TRANS_BOX_X + 8;

    if (ag_button(x, ty, 52, th, "|< PRV", 0, accent1, clicked && !consumed, mx, my)) {
        vp_select_track(g_vp.track_idx - 1, 1, 1);
        consumed = 1;
    }
    x += 56;

    if (ag_button(x, ty, 76, th, g_vp.playing ? "|| PAUSE" : "> PLAY",
                  g_vp.playing, accent1, clicked && !consumed, mx, my)) {
        g_vp.playing = !g_vp.playing;
        if (!g_vp.playing) {
            vp_audio_stop_clean(1);
            vp_set_toast("Playback paused", 1400);
        } else {
            if (g_vp.synth.finished) vp_select_track(g_vp.track_idx, 1, 1);
            else vp_pump_audio(640u, 1);
            vp_set_toast("Playback resumed", 1400);
        }
        consumed = 1;
    }
    x += 80;

    if (ag_button(x, ty, 52, th, "NXT >|", 0, accent1, clicked && !consumed, mx, my)) {
        vp_select_track(g_vp.track_idx + 1, 1, 1);
        consumed = 1;
    }
    x += 56;

    if (ag_button(x, ty, 44, th, "LOOP", g_vp.loop_on, AG_OK, clicked && !consumed, mx, my)) {
        g_vp.loop_on = !g_vp.loop_on;
        g_vp.synth.loop_on = g_vp.loop_on;
        vp_set_toast(g_vp.loop_on ? "Track loop: ON" : "Track loop: OFF", 1500);
        consumed = 1;
    }
    x += 48;

    if (ag_button(x, ty, 48, th, "SYNTH", g_vp.synth_shimmer, accent2,
                  clicked && !consumed, mx, my)) {
        g_vp.synth_shimmer = !g_vp.synth_shimmer;
        if (!g_vp.synth_shimmer && g_vp.synth_used) {
            (void)vibe_audio_stop(2u);
            g_vp.synth_used = 0;
        }
        vp_set_toast(g_vp.synth_shimmer
                     ? "Kernel Poly-Synth shimmer pad: ON (AUDIO_BUS_SYNTH)"
                     : "Kernel Poly-Synth shimmer pad: OFF", 1800);
        consumed = 1;
    }
    x += 52;

    if (ag_button(x, ty, 40, th, "MUTE", g_vp.muted, AG_DANGER,
                  clicked && !consumed, mx, my)) {
        g_vp.muted = !g_vp.muted;
        vp_audio_sync_bus();
        vp_set_toast(g_vp.muted ? "AUDIO_BUS_NATIVE muted" : "AUDIO_BUS_NATIVE unmuted", 1500);
        consumed = 1;
    }

    /* 3. Native Volume Slider + WAV/BMP Export Buttons */
    int vy = TRANS_BOX_Y + 56;
    int vh = 20;
    if (ag_slider(TRANS_BOX_X + 8, vy, 192, vh, "VOL", &g_vp.volume, 0, 100,
                  clicked && !consumed, mx, my)) {
        if (g_vp.volume > 0 && g_vp.muted) g_vp.muted = 0;
        vp_audio_sync_bus();
        consumed = 1;
    }

    if (ag_button(TRANS_BOX_X + 206, vy, 66, vh, "EXP WAV", 0, accent1,
                  clicked && !consumed, mx, my)) {
        *want_wav = 1;
        consumed = 1;
    }

    if (ag_button(TRANS_BOX_X + 278, vy, 62, vh, "BMP IMG", 0, accent2,
                  clicked && !consumed, mx, my)) {
        *want_bmp = 1;
        consumed = 1;
    }

    return consumed;
}

/* --- Bottom Right: 3-Band Tone EQ Console (Bass / Mid / Treble) --- */

static int vp_draw_eq_slider(int x, int y, int w, int h, const char *label,
                             int *val_db, unsigned accent,
                             int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h)) {
        int rel = ag_clamp(mx - (x + 36), 0, ag_max(w - 76, 1));
        int nv = -12 + (rel * 24 + ag_max(w - 76, 1) / 2) / ag_max(w - 76, 1);
        nv = ag_clamp(nv, -12, 12);
        if (nv != *val_db) { *val_db = nv; changed = 1; }
    }

    ag_text(x, y + (h - 7) / 2, label, AG_TEXT);

    int tx = x + 36;
    int tw = w - 76;
    ag_panel(tx, y + 1, tw, h - 2, VP_WELL, VP_BORDER);

    int mid_x = tx + tw / 2;
    ag_rect(mid_x, y + 2, 1, h - 4, VP_BORDER_HI); /* 0 dB center detent */

    int v = ag_clamp(*val_db, -12, 12);
    int kx = tx + 2 + ((v + 12) * (tw - 6)) / 24;
    if (v > 0) {
        ag_rect(mid_x + 1, y + 3, ag_max(1, kx - mid_x), h - 6,
                ag_blend(VP_PANEL_HI, accent, 175));
    } else if (v < 0) {
        ag_rect(kx + 2, y + 3, ag_max(1, mid_x - kx - 2), h - 6,
                ag_blend(VP_PANEL_HI, accent, 140));
    }
    ag_rect(kx, y + 2, 4, h - 4, 0xffffffu);

    char db_txt[12];
    vp_format_db(db_txt, (int)sizeof(db_txt), v);
    int nw = ag_slen(db_txt) * 6;
    ag_text(x + w - nw, y + (h - 7) / 2, db_txt, v == 0 ? AG_MUTED : accent);
    return changed;
}

static int vp_draw_eq_panel(unsigned accent1, unsigned accent2,
                            int clicked, int mx, int my) {
    int consumed = 0;
    ag_panel(EQ_BOX_X, EQ_BOX_Y, EQ_BOX_W, EQ_BOX_H, VP_PANEL, VP_BORDER);
    ag_text(EQ_BOX_X + 8, EQ_BOX_Y + 5, "3-BAND TONE EQ", AG_TEXT);

    /* Preset cycle button */
    if (ag_button(EQ_BOX_X + 158, EQ_BOX_Y + 2, 54, 14,
                  vp_eq_presets[g_vp.eq_preset].name,
                  g_vp.eq_preset != 0, accent2, clicked && !consumed, mx, my)) {
        g_vp.eq_preset = (g_vp.eq_preset + 1) % 5;
        g_vp.eq_bass = vp_eq_presets[g_vp.eq_preset].bass;
        g_vp.eq_mid  = vp_eq_presets[g_vp.eq_preset].mid;
        g_vp.eq_treb = vp_eq_presets[g_vp.eq_preset].treb;
        char msg[64];
        ag_scpy(msg, "EQ preset: ", (int)sizeof(msg));
        vp_sappend(msg, (int)sizeof(msg), vp_eq_presets[g_vp.eq_preset].name);
        vp_set_toast(msg, 1600);
        consumed = 1;
    }

    if (ag_button(EQ_BOX_X + 216, EQ_BOX_Y + 2, 46, 14, "FLAT", 0, accent1,
                  clicked && !consumed, mx, my)) {
        g_vp.eq_preset = 0;
        g_vp.eq_bass = 0;
        g_vp.eq_mid = 0;
        g_vp.eq_treb = 0;
        vp_set_toast("EQ reset to Flat (0 dB)", 1500);
        consumed = 1;
    }

    int sx = EQ_BOX_X + 8;
    int sw = EQ_BOX_W - 16;
    if (vp_draw_eq_slider(sx, EQ_BOX_Y + 20, sw, 16, "BASS", &g_vp.eq_bass,
                          accent1, clicked && !consumed, mx, my)) {
        consumed = 1;
    }
    if (vp_draw_eq_slider(sx, EQ_BOX_Y + 41, sw, 16, "MID ", &g_vp.eq_mid,
                          accent2, clicked && !consumed, mx, my)) {
        consumed = 1;
    }
    if (vp_draw_eq_slider(sx, EQ_BOX_Y + 62, sw, 16, "TREB", &g_vp.eq_treb,
                          AG_WARN, clicked && !consumed, mx, my)) {
        consumed = 1;
    }

    return consumed;
}

/* --- Full 640x360 Frame Composition --- */

static void vp_draw_frame(int clicked, int mx, int my, int *want_wav, int *want_bmp) {
    unsigned accent1 = (g_vp.track_idx < VP_BUILTIN_TRACKS)
                       ? vp_tracks[g_vp.track_idx].accent1 : 0x38bdf8u;
    unsigned accent2 = (g_vp.track_idx < VP_BUILTIN_TRACKS)
                       ? vp_tracks[g_vp.track_idx].accent2 : 0xf59e0bu;

    ag_clear(VP_BG);

    /* Top Studio Chrome Bar */
    char top_stat[32];
    if (g_vp.badge_ms > 0 && g_vp.badge[0]) {
        ag_scpy(top_stat, g_vp.badge, (int)sizeof(top_stat));
    } else if (g_vp.api_ok && g_vp.hw_avail) {
        ag_scpy(top_stat, "HDA BUS5 16kHz", (int)sizeof(top_stat));
    } else if (g_vp.api_ok) {
        ag_scpy(top_stat, "MIXER BUS5", (int)sizeof(top_stat));
    } else {
        ag_scpy(top_stat, "VISUAL MODE", (int)sizeof(top_stat));
    }
    ag_topbar("VIBEPOD", "AUDIO DECK & 24-BAND SPECTRUM", top_stat);
    /* Tint topbar accent strip with active track signature */
    ag_rect(6, 5, 4, 14, accent1);

    /* Panels */
    vp_draw_album_art(accent1, accent2);
    vp_draw_stage(accent1, accent2);

    int consumed = 0;
    if (vp_draw_oscilloscope(accent1, accent2, clicked && !consumed, mx, my)) consumed = 1;
    if (vp_draw_playlist(accent1, clicked && !consumed, mx, my)) consumed = 1;
    if (vp_draw_transport(accent1, accent2, clicked && !consumed, mx, my, want_wav, want_bmp)) consumed = 1;
    if (vp_draw_eq_panel(accent1, accent2, clicked && !consumed, mx, my)) consumed = 1;

    /* Bottom Status Bar */
    const char *left = (g_vp.toast_ms > 0 && g_vp.toast[0])
        ? g_vp.toast
        : "Spc:Play [/]:Trk 1-5:Pick +/-:Vol L:Loop M:Mute P:EQ S:WAV E:BMP Q:Quit";

    char right[28];
    ag_scpy(right, "VOL:", (int)sizeof(right));
    vp_sappend_int(right, (int)sizeof(right), g_vp.muted ? 0 : g_vp.volume);
    vp_sappend(right, (int)sizeof(right), "%  16kHz ST");
    ag_statusbar(left, right);
}

/* --- Keyboard Handler --- */

static int vp_handle_key(int key, int *want_wav, int *want_bmp) {
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1;
    }

    if (key == ' ') {
        g_vp.playing = !g_vp.playing;
        if (!g_vp.playing) {
            vp_audio_stop_clean(1);
            vp_set_toast("Playback paused", 1400);
        } else {
            if (g_vp.synth.finished) vp_select_track(g_vp.track_idx, 1, 1);
            else vp_pump_audio(640u, 1);
            vp_set_toast("Playback resumed", 1400);
        }
    } else if (key == '[' || key == '{' || key == ',') {
        vp_select_track(g_vp.track_idx - 1, 1, 1);
    } else if (key == ']' || key == '}' || key == '.') {
        vp_select_track(g_vp.track_idx + 1, 1, 1);
    } else if (key >= '1' && key <= '6') {
        int idx = key - '1';
        if (idx < g_vp.track_count) {
            vp_select_track(idx, 1, 1);
        }
    } else if (key == '+' || key == '=' || key == 'w' || key == 'W') {
        g_vp.volume = ag_clamp(g_vp.volume + 5, 0, 100);
        if (g_vp.volume > 0) g_vp.muted = 0;
        vp_audio_sync_bus();
    } else if (key == '-' || key == '_') {
        g_vp.volume = ag_clamp(g_vp.volume - 5, 0, 100);
        vp_audio_sync_bus();
    } else if (key == 'm' || key == 'M') {
        g_vp.muted = !g_vp.muted;
        vp_audio_sync_bus();
        vp_set_toast(g_vp.muted ? "AUDIO_BUS_NATIVE muted" : "AUDIO_BUS_NATIVE unmuted", 1500);
    } else if (key == 'l' || key == 'L') {
        g_vp.loop_on = !g_vp.loop_on;
        g_vp.synth.loop_on = g_vp.loop_on;
        vp_set_toast(g_vp.loop_on ? "Track loop: ON" : "Track loop: OFF", 1500);
    } else if (key == 'v' || key == 'V') {
        g_vp.scope_xy = !g_vp.scope_xy;
        vp_set_toast(g_vp.scope_xy ? "Scope: X-Y Stereo Vectorscope" : "Scope: Dual Stereo Wave", 1600);
    } else if (key == 'h' || key == 'H') {
        g_vp.synth_shimmer = !g_vp.synth_shimmer;
        if (!g_vp.synth_shimmer && g_vp.synth_used) {
            (void)vibe_audio_stop(2u);
            g_vp.synth_used = 0;
        }
        vp_set_toast(g_vp.synth_shimmer ? "Kernel Synth shimmer: ON" : "Kernel Synth shimmer: OFF", 1600);
    } else if (key == 'p' || key == 'P') {
        g_vp.eq_preset = (g_vp.eq_preset + 1) % 5;
        g_vp.eq_bass = vp_eq_presets[g_vp.eq_preset].bass;
        g_vp.eq_mid  = vp_eq_presets[g_vp.eq_preset].mid;
        g_vp.eq_treb = vp_eq_presets[g_vp.eq_preset].treb;
        char msg[64];
        ag_scpy(msg, "EQ preset: ", (int)sizeof(msg));
        vp_sappend(msg, (int)sizeof(msg), vp_eq_presets[g_vp.eq_preset].name);
        vp_set_toast(msg, 1600);
    } else if (key == 'f' || key == 'F' || key == 'r' || key == 'R') {
        g_vp.eq_preset = 0;
        g_vp.eq_bass = g_vp.eq_mid = g_vp.eq_treb = 0;
        vp_set_toast("EQ reset to Flat (0 dB)", 1500);
    } else if (key == 's' || key == 'S') {
        *want_wav = 1;
    } else if (key == 'e' || key == 'E') {
        *want_bmp = 1;
    }

    return 0;
}

/* --- CLI Help & Headless Self-Test --- */

static void vp_print_help(void) {
    vibe_print(
        "VibePod - Graphical Audio Player, Synth Jukebox & 24-Band Visualizer\n"
        "Usage: run vibepod [options | file.wav]\n"
        "  (no args)     Launch 640x360 VibePod with 5 built-in synth tracks\n"
        "  <file.wav>    Load & play PCM .wav file (8/16-bit, mono/stereo)\n"
        "  --self-test   Synthesize Track 1, export /home/user/vibepod-test.wav & .bmp\n"
        "  --help        Show this usage message\n"
        "Controls:\n"
        "  Space         Play / Pause\n"
        "  [ / ] or 1-6  Previous / Next / Select track\n"
        "  + / - or M    Adjust AUDIO_BUS_NATIVE Volume / Mute\n"
        "  L / H / V     Toggle Loop / Kernel Synth Shimmer / X-Y Vectorscope\n"
        "  P / F         Cycle EQ Presets / Reset Flat EQ\n"
        "  S / E         Export /home/user/vibepod.wav / /home/user/vibepod.bmp\n"
        "  Q / Esc       Stop native audio & exit cleanly\n"
    );
}

static int vp_verify_frame_nonblank(void) {
    unsigned first = ag_fb[0];
    int diff = 0;
    for (int i = 1; i < AG_W * AG_H; i += 19) {
        if (ag_fb[i] != first) ++diff;
    }
    return diff > 1000;
}

static void vp_init_defaults(void) {
    vu_memset(&g_vp, 0, sizeof(g_vp));
    g_vp.track_count = VP_BUILTIN_TRACKS;
    g_vp.track_idx = 0;
    g_vp.playing = 1;
    g_vp.loop_on = 1;
    g_vp.volume = 85;
    g_vp.muted = 0;
    g_vp.bus_peak_scale = 100;
    g_vp.last_beat_step = -1;
}

static int vp_run_self_test(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibepod: alloc framebuffer failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vibepod: alloc scratch failed\n");
            return 1;
        }
    }

    vp_init_tables();
    vp_init_defaults();

    /* Probe kernel VIBE_AUDIO gracefully (must tolerate -VIBE_ENOSYS) */
    long info_rc = vibe_audio_info();
    if (info_rc < 0 && info_rc != -VIBE_ENOSYS) {
        vibe_print("vibepod: unexpected audio_info error\n");
        return 1;
    }
    if (info_rc >= 0) {
        g_vp.api_ok = 1;
        g_vp.hw_avail = (int)((unsigned)info_rc & 1u);
    }

    /* Synthesize Track 1 (Glacier Horizon) stereo 16000 Hz PCM frames */
    vp_synth_init(&g_vp.synth, 0, 1);
    int sample_energy = 0;
    for (int b = 0; b < 8; ++b) {
        vp_pump_audio(512u, 0);
        for (int i = 0; i < 512 * 2; ++i) {
            int a = ag_abs((int)g_pcm_buf[i]);
            if (a > sample_energy) sample_energy = a;
        }
        g_vp.anim_ms += 32u;
        vp_update_spectrum(32);
        vp_audio_poll_peaks(32);
    }
    if (sample_energy < 200) {
        vibe_print("vibepod: synthesized audio too quiet\n");
        return 1;
    }

    int spec_sum = 0;
    for (int k = 0; k < VP_SPEC_BANDS; ++k) spec_sum += g_vp.spec[k];
    if (spec_sum <= 0) {
        vibe_print("vibepod: spectrum analyzer empty\n");
        return 1;
    }

    /* Export /home/user/vibepod-test.wav (16-bit Stereo 16000 Hz PCM) */
    const char *test_wav = "/home/user/vibepod-test.wav";
    int nz_samples = 0;
    long wrc = vp_write_wav_16s(test_wav, 0, 0, 0, 0, &nz_samples);
    if (nz_samples < 1000) {
        vibe_print("vibepod: wav pcm verification failed\n");
        return 1;
    }
    if (wrc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_wav, ag_io_scratch, 65536u);
        if (rd < 44 || !vp_fourcc(ag_io_scratch, "RIFF") || !vp_fourcc(ag_io_scratch + 8, "WAVE")) {
            vibe_print("vibepod: existing test wav invalid\n");
            return 1;
        }
    } else if (wrc < 44) {
        vibe_print("vibepod: wav export failed\n");
        return 1;
    }

    /* Render full 640x360 VibePod GUI & export /home/user/vibepod-test.bmp */
    g_vp.beat_pulse = 180;
    int dw = 0, db = 0;
    vp_draw_frame(0, -1, -1, &dw, &db);
    if (!vp_verify_frame_nonblank()) {
        vibe_print("vibepod: framebuffer verification failed\n");
        return 1;
    }

    const char *test_bmp = "/home/user/vibepod-test.bmp";
    long brc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibepod: existing test bmp invalid\n");
            return 1;
        }
    } else if (brc < 54) {
        vibe_print("vibepod: bmp export failed\n");
        return 1;
    }

    vibe_print("vibepod: OK\n");
    return 0;
}

/* --- Main Entry Point --- */

int main(int argc, char **argv) {
    const char *wav_arg = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            vp_print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return vp_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibepod: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            vp_print_help();
            return 1;
        }
        wav_arg = argv[i];
    }

    vp_init_tables();
    vp_init_defaults();

    if (wav_arg) {
        if (!vp_load_wav_file(wav_arg, &g_vp.wav)) {
            vibe_print("vibepod: failed to load PCM WAV file: ");
            vibe_print(wav_arg);
            vibe_print("\n");
            return 1;
        }
        g_vp.track_count = VP_MAX_TRACKS;
    }

    if (ag_init() < 0) {
        vibe_print("vibepod: failed to initialize 640x360 canvas\n");
        return 1;
    }

    vp_audio_probe();
    vp_audio_sync_bus();

    if (g_vp.wav.loaded) {
        vp_select_track(VP_WAV_TRACK, 1, 1);
        char msg[96];
        ag_scpy(msg, "Loaded WAV: ", (int)sizeof(msg));
        vp_sappend(msg, (int)sizeof(msg), g_vp.wav.name);
        vp_set_toast(msg, 3000);
    } else {
        vp_select_track(0, 1, 1);
        vp_set_toast("VibePod ready - 5 live synth tracks | Space:Play [/]:Track S:WAV E:BMP", 3200);
    }

    unsigned last_ms = (unsigned)vibe_clock_ms();
    int running = 1;

    while (running) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 80u) dt_ms = 80u;
        if (dt_ms == 0u) dt_ms = 16u;
        last_ms = now_ms;

        int want_wav = 0;
        int want_bmp = 0;

        if (g_vp.toast_ms > 0) g_vp.toast_ms = ag_max(0, g_vp.toast_ms - (int)dt_ms);
        if (g_vp.badge_ms > 0) g_vp.badge_ms = ag_max(0, g_vp.badge_ms - (int)dt_ms);
        if (g_vp.beat_pulse > 0) g_vp.beat_pulse = ag_max(0, g_vp.beat_pulse - (int)dt_ms);

        /* Drain queued keyboard input */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (vp_handle_key((int)k, &want_wav, &want_bmp)) { running = 0; break; }
        }
        if (!running) break;

        /* Poll mouse click */
        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            clicked = 1;
            mx = (int)rx;
            my = (int)ry;
        }

        /* Synthesize / decode & push live 16000 Hz stereo PCM frames */
        if (g_vp.playing) {
            g_vp.anim_ms += dt_ms;
            /* Exact 16 frames/ms = 16000 Hz stereo rate */
            unsigned want_frames = dt_ms * (VP_RATE / 1000u);
            while (want_frames > 0u) {
                unsigned chunk = want_frames > VP_PCM_CHUNK_MAX ? VP_PCM_CHUNK_MAX : want_frames;
                vp_pump_audio(chunk, 1);
                want_frames -= chunk;
            }

            /* Detect musical quarter-note beat pulse for album art animation */
            if (g_vp.track_idx < VP_BUILTIN_TRACKS) {
                int beat_idx = g_vp.synth.cur_step >> 2;
                if (beat_idx != g_vp.last_beat_step) {
                    g_vp.last_beat_step = beat_idx;
                    g_vp.beat_pulse = 255;
                }
            } else if (g_vp.bass_energy > 145) {
                g_vp.beat_pulse = ag_max(g_vp.beat_pulse, g_vp.bass_energy);
            }
        }

        /* Update 24-band DFT spectrum & stereo hardware bus peak meters */
        vp_update_spectrum((int)dt_ms);
        vp_audio_poll_peaks((int)dt_ms);

        /* Render VibePod 640x360 studio workspace */
        vp_draw_frame(clicked, mx, my, &want_wav, &want_bmp);
        if (clicked) {
            int dw = 0, db = 0;
            vp_draw_frame(0, -1, -1, &dw, &db);
        }

        if (want_wav) {
            vp_export_wav_interactive();
            int dw = 0, db = 0;
            vp_draw_frame(0, -1, -1, &dw, &db);
        }
        if (want_bmp) {
            vp_export_bmp_interactive();
            int dw = 0, db = 0;
            vp_draw_frame(0, -1, -1, &dw, &db);
        }

        if (ag_present() < 0) break;

        unsigned elapsed = (unsigned)vibe_clock_ms() - now_ms;
        unsigned target_ms = 24u; /* ~41 FPS smooth visual & audio pacing */
        if (elapsed < target_ms) {
            vibe_sleep(target_ms - elapsed);
        } else {
            vibe_sleep(0u);
        }
    }

    /* Stop native audio cleanly on exit */
    vp_audio_stop_clean(1);
    return 0;
}
