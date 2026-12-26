/* VibePiano — 2-Octave Piano, Scale/Chord Explorer, Piano-Roll Visualizer
 * & Real PCM WAV Melody Studio for VibeOS (x86-64 ELF64, 640x360).
 *
 * Pure integer DSP synthesis via ag_sin256 (Grand Piano, Drawbar Organ,
 * Saw Lead, Chiptune 25%-Pulse Square) with ADSR envelopes, 8-voice live
 * oscilloscope, 24-lane falling-notes piano-roll, 64-note melody recorder,
 * 3 built-in musical demos, interactive scale/chord guide, and real 8-bit
 * 8000 Hz mono PCM WAV export to VibeFS (/home/user/piano.wav).
 *
 * Freestanding C99/GNU11, zero host libc, zero floating-point math. */

#include "vibe_util.h"
#include "art_gfx.h"

/* -------------------------------------------------------------------------
 * Core Constants & Layout Geometry (640 x 360)
 * ------------------------------------------------------------------------- */

#define VP_NUM_NOTES       24       /* C3..B4 (2 full octaves) */
#define VP_NUM_WHITE       14
#define VP_NUM_BLACK       10
#define VP_MAX_MELODY      64
#define VP_MAX_VOICES      8
#define VP_MAX_TRAILS      32
#define VP_SAMPLE_RATE     8000u
#define VP_MAX_WAV_SAMPLES 65492u   /* 65536 - 44-byte WAV header (~8.18s) */
#define VP_BPM_MIN         70
#define VP_BPM_MAX         160
#define VP_NUM_TIMBRES     4
#define VP_NUM_SCALES      6
#define VP_NUM_DEMOS       3

/* Top Workspace: Piano Roll (left) + Oscilloscope (right) */
#define ROLL_X       8
#define ROLL_Y       28
#define ROLL_W       420
#define ROLL_H       106
#define ROLL_GRID_X  14
#define ROLL_LANE_W  17             /* 24 * 17 = 408 px */
#define ROLL_GRID_W  (VP_NUM_NOTES * ROLL_LANE_W)
#define ROLL_TOP_Y   42
#define ROLL_STRIKE_Y 121
#define ROLL_FALL_H  (ROLL_STRIKE_Y - ROLL_TOP_Y) /* 79 px */

#define SCOPE_X      434
#define SCOPE_Y      28
#define SCOPE_W      198
#define SCOPE_H      106
#define SCOPE_VX     438
#define SCOPE_VY     42
#define SCOPE_VW     190
#define SCOPE_VH     64

/* Middle Control Deck (3 rows) */
#define CTRL_X       8
#define CTRL_Y       138
#define CTRL_W       624
#define CTRL_H       76
#define CTRL_R1_Y    142
#define CTRL_R2_Y    166
#define CTRL_R3_Y    190

/* Bottom 2-Octave Piano Keyboard (C3..B4) */
#define KB_PNL_X     8
#define KB_PNL_Y     218
#define KB_PNL_W     624
#define KB_PNL_H     120
#define KB_X0        12
#define KB_Y0        224
#define WHITE_STEP   44             /* 14 * 44 = 616 px */
#define WHITE_W      43
#define WHITE_H      110
#define BLACK_W      26
#define BLACK_H      64

enum {
    TIMBRE_PIANO = 0,
    TIMBRE_ORGAN = 1,
    TIMBRE_SAW   = 2,
    TIMBRE_CHIP  = 3
};

enum {
    SCALE_NONE  = 0,
    SCALE_MAJOR = 1,
    SCALE_MINOR = 2,
    SCALE_PENT  = 3,
    SCALE_BLUES = 4,
    SCALE_MAJ7  = 5
};

enum {
    SRC_MANUAL   = 0,
    SRC_PLAYBACK = 1,
    SRC_RECORD   = 2
};

/* -------------------------------------------------------------------------
 * Music Theory Tables (Equal Temperament, A4 = 440.00 Hz)
 * ------------------------------------------------------------------------- */

/* Exact note frequencies scaled by 16 (Hz * 16) for pure integer phase math */
static const unsigned vp_freq_x16[VP_NUM_NOTES] = {
    2093u, 2217u, 2349u, 2489u, 2637u, 2794u, 2960u, 3136u,
    3322u, 3520u, 3729u, 3951u,
    4186u, 4435u, 4699u, 4978u, 5274u, 5588u, 5920u, 6272u,
    6645u, 7040u, 7459u, 7902u
};

static const char *const vp_note_names[VP_NUM_NOTES] = {
    "C3", "C#3", "D3", "D#3", "E3", "F3", "F#3", "G3", "G#3", "A3", "A#3", "B3",
    "C4", "C#4", "D4", "D#4", "E4", "F4", "F#4", "G4", "G#4", "A4", "A#4", "B4"
};

static const char *const vp_pc_names[12] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
};

static const unsigned char vp_is_black[VP_NUM_NOTES] = {
    0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0,
    0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0
};

/* Note index for each of the 14 white keys */
static const unsigned char vp_white_note[VP_NUM_WHITE] = {
    0, 2, 4, 5, 7, 9, 11, 12, 14, 16, 17, 19, 21, 23
};

/* Note index and preceding white-key junction for each of the 10 black keys */
static const unsigned char vp_black_note[VP_NUM_BLACK] = {
    1, 3, 6, 8, 10, 13, 15, 18, 20, 22
};
static const unsigned char vp_black_after_white[VP_NUM_BLACK] = {
    0, 1, 3, 4, 5, 7, 8, 10, 11, 12
};

/* QWERTY piano layout: a w s e d f t g y h u j k -> semitones 0..12 */
static const char vp_qwerty_keys[13] = {
    'a', 'w', 's', 'e', 'd', 'f', 't', 'g', 'y', 'h', 'u', 'j', 'k'
};
static const char *const vp_qwerty_labels[13] = {
    "A", "W", "S", "E", "D", "F", "T", "G", "Y", "H", "U", "J", "K"
};

/* 12-bit scale/chord interval bitmasks relative to root */
static const unsigned short vp_scale_masks[VP_NUM_SCALES] = {
    0x000u, /* None */
    0xab5u, /* Major:      0 2 4 5 7 9 11 */
    0x5adu, /* Minor:      0 2 3 5 7 8 10 */
    0x295u, /* Pentatonic: 0 2 4 7 9 */
    0x4e9u, /* Blues:      0 3 5 6 7 10 */
    0x891u  /* Maj7 Chord: 0 4 7 11 */
};

static const char *const vp_scale_short[VP_NUM_SCALES] = {
    "NONE", "MAJ", "MIN", "PENT", "BLUES", "MAJ7"
};

static const char *const vp_scale_full[VP_NUM_SCALES] = {
    "None", "Major", "Minor", "Pentatonic", "Blues", "Maj7"
};

static const char *const vp_timbre_short[VP_NUM_TIMBRES] = {
    "PIANO", "ORGAN", "SAW", "CHIP"
};

static const char *const vp_timbre_full[VP_NUM_TIMBRES] = {
    "GRAND PIANO", "DRAWBAR ORGAN", "SAW LEAD", "CHIP SQUARE"
};

static const unsigned vp_timbre_color[VP_NUM_TIMBRES] = {
    0x38bdf8u, /* Grand Piano: Studio Cyan */
    0xf59e0bu, /* Organ:       Warm Amber */
    0xa855f7u, /* Saw Lead:    Neon Violet */
    0x22c55eu  /* Chiptune:    Retro Emerald */
};

typedef struct {
    unsigned atk_ms;
    unsigned dec_ms;
    int sus_lvl;     /* 0..256 */
    unsigned rel_ms;
} AdsrProfile;

static const AdsrProfile vp_adsr_profiles[VP_NUM_TIMBRES] = {
    { 10u, 220u,  96, 130u }, /* Grand Piano: percussive hammer + gentle sustain */
    {  8u,  30u, 228,  50u }, /* Organ:       instant onset + full hold */
    { 16u, 110u, 180,  95u }, /* Saw Lead:    snappy analog brassy contour */
    {  4u,  70u, 176,  40u }  /* Chiptune:    tight retro pulse gate */
};

/* -------------------------------------------------------------------------
 * Melody Data Structures & 3 Built-In Musical Demos
 * ------------------------------------------------------------------------- */

typedef struct {
    signed char note;    /* 0..23 (C3..B4), or -1 for rest */
    unsigned char dur;   /* duration in 16th-note ticks (2=8th, 4=quarter, 6=dotted, 8=half) */
    unsigned char vel;   /* 1..100 */
} NoteEvent;

typedef struct {
    const char *name;
    int bpm;
    int timbre;
    int root;
    int scale;
    int count;
    NoteEvent notes[36];
} DemoSong;

/* Demo 1: Beethoven's Ode to Joy (C Major, 15 notes, 64 ticks = ~7.3s @ 132 BPM)
 * Demo 2: Moonlight Arpeggio (A Minor across C3..F4, 24 notes, 52 ticks = ~7.6s @ 102 BPM)
 * Demo 3: Cyber Synth Riff (D Minor Synthwave Arp, 31 notes, 64 ticks = ~6.7s @ 144 BPM) */
static const DemoSong vp_demos[VP_NUM_DEMOS] = {
    {
        "ODE TO JOY", 132, TIMBRE_PIANO, 0, SCALE_MAJOR, 15,
        {
            {16, 4, 92}, {16, 4, 88}, {17, 4, 92}, {19, 4, 96},
            {19, 4, 94}, {17, 4, 88}, {16, 4, 86}, {14, 4, 84},
            {12, 4, 90}, {12, 4, 86}, {14, 4, 90}, {16, 4, 94},
            {14, 6, 92}, {12, 2, 84}, {12, 8, 96}
        }
    },
    {
        "MOONLIGHT ARP", 102, TIMBRE_PIANO, 9, SCALE_MINOR, 24,
        {
            /* Am: E3 A3 C4 E4 C4 A3 */
            { 4, 2, 82}, { 9, 2, 86}, {12, 2, 90}, {16, 2, 94}, {12, 2, 84}, { 9, 2, 80},
            /* F:  F3 A3 C4 F4 C4 A3 */
            { 5, 2, 84}, { 9, 2, 86}, {12, 2, 90}, {17, 2, 96}, {12, 2, 86}, { 9, 2, 82},
            /* Dm: D3 F3 A3 D4 A3 F3 */
            { 2, 2, 82}, { 5, 2, 86}, { 9, 2, 90}, {14, 2, 94}, { 9, 2, 84}, { 5, 2, 80},
            /* E7 -> Am resolve */
            { 4, 2, 86}, { 8, 2, 90}, {11, 2, 92}, {16, 2, 98}, {11, 2, 86}, { 9, 6, 94}
        }
    },
    {
        "CYBER SYNTH RIFF", 144, TIMBRE_SAW, 2, SCALE_MINOR, 31,
        {
            /* Dm pulse */
            { 2, 2, 96}, {14, 2, 90}, {17, 2, 94}, {21, 2, 98},
            {19, 2, 92}, {17, 2, 88}, {14, 2, 86}, {12, 2, 84},
            /* Bb pulse */
            {10, 2, 96}, {17, 2, 90}, {21, 2, 96}, {19, 2, 92},
            {17, 2, 88}, {14, 2, 86}, {10, 2, 84}, {12, 2, 86},
            /* C pulse */
            { 0, 2, 96}, {12, 2, 90}, {16, 2, 94}, {19, 2, 98},
            {17, 2, 92}, {16, 2, 88}, {12, 2, 86}, {14, 2, 88},
            /* A7 -> Dm hook */
            { 9, 2, 96}, {16, 2, 92}, {19, 2, 96}, {17, 2, 92},
            {16, 2, 90}, {13, 2, 94}, {14, 4, 100}
        }
    }
};

/* -------------------------------------------------------------------------
 * Live Engine State
 * ------------------------------------------------------------------------- */

typedef struct {
    int active;
    int note;            /* 0..23 */
    int timbre;          /* 0..3 */
    int vel;             /* 1..100 */
    int source;          /* SRC_MANUAL / SRC_PLAYBACK / SRC_RECORD */
    unsigned phase;      /* 32-bit phase accumulator */
    unsigned phase_inc;  /* increment per 8000 Hz sample */
    unsigned age_ms;
    unsigned hold_ms;
} LiveVoice;

typedef struct {
    int active;
    int note;
    int source;
    unsigned start_ms;
} RollTrail;

typedef struct {
    int timbre;
    int bpm;
    int root;               /* 0..11 (C..B) */
    int scale;              /* SCALE_NONE..SCALE_MAJ7 */
    int kb_oct;             /* 0 = C3..C4, 1 = C4..B4 */

    int playing;
    int recording;
    int demo_idx;           /* 0..2 or -1 for custom */

    NoteEvent melody[VP_MAX_MELODY];
    int melody_len;
    unsigned melody_starts[VP_MAX_MELODY + 1]; /* cumulative 16th-note ticks */
    unsigned total_ticks;

    /* Playback cursor in fixed-point 16th-note ticks (<< 8) */
    unsigned play_tick_fp;
    int play_note_idx;
    unsigned last_rec_ms;

    LiveVoice voices[VP_MAX_VOICES];
    int next_voice;
    RollTrail trails[VP_MAX_TRAILS];
    int next_trail;

    int last_note;          /* 0..23 for telemetry & idle scope */
    int live_vu;            /* 0..255 oscilloscope envelope VU */
    unsigned idle_phase;    /* slowly animates idle reference wave */

    char song_title[28];
    char status_msg[96];
    char top_badge[24];
    unsigned badge_until_ms;
    unsigned last_wav_samples;
} VibePiano;

static VibePiano g_vp;
static int *g_mix_buf = (int *)0;
static unsigned char *g_pcm_buf = (unsigned char *)0;

/* -------------------------------------------------------------------------
 * String Formatting Helpers (Freestanding, Zero Libc)
 * ------------------------------------------------------------------------- */

static void vp_str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void vp_str_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vp_str_append(dst, cap, tmp);
}

static void vp_set_badge(const char *msg, unsigned now_ms, unsigned dur_ms) {
    ag_scpy(g_vp.top_badge, msg, (int)sizeof(g_vp.top_badge));
    g_vp.badge_until_ms = now_ms + dur_ms;
}

/* -------------------------------------------------------------------------
 * Buffer Allocation
 * ------------------------------------------------------------------------- */

static int vp_alloc_audio(void) {
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!g_mix_buf) {
        g_mix_buf = (int *)vibe_alloc(VP_MAX_WAV_SAMPLES * (unsigned)sizeof(int));
        if (!g_mix_buf) return -VIBE_ENOMEM;
    }
    if (!g_pcm_buf) {
        g_pcm_buf = (unsigned char *)vibe_alloc(VP_MAX_WAV_SAMPLES);
        if (!g_pcm_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * Pure Integer DSP Synthesis (via ag_sin256)
 * ------------------------------------------------------------------------- */

static inline unsigned vp_phase_inc(int note) {
    unsigned fx16 = vp_freq_x16[ag_clamp(note, 0, VP_NUM_NOTES - 1)];
    /* (fx16 / 16) * (2^32 / 8000) = (fx16 << 28) / 8000 */
    unsigned long long num = ((unsigned long long)fx16) << 28;
    return (unsigned)(num / (unsigned long long)VP_SAMPLE_RATE);
}

/* Linearly interpolated sine wave from 32-bit phase, output in -256..+256 */
static inline int vp_sin_phase(unsigned phase) {
    unsigned long long scaled = ((unsigned long long)phase * 360ull) >> 24;
    int deg = (int)(scaled >> 8);
    int frac = (int)(scaled & 255u);
    int s0 = ag_sin256(deg);
    int s1 = ag_sin256(deg + 1);
    return s0 + (((s1 - s0) * frac) >> 8);
}

/* Timbre oscillator sample in -256..+256 using pure integer harmonics */
static int vp_osc_timbre(int timbre, unsigned phase, unsigned age_ms) {
    switch (timbre) {
    case TIMBRE_PIANO: {
        /* Grand Piano: warm fundamental + decaying upper hammer harmonics */
        int s1 = vp_sin_phase(phase);
        int s2 = vp_sin_phase(phase * 2u);
        int s3 = vp_sin_phase(phase * 3u);
        int s4 = vp_sin_phase(phase * 4u);
        /* Harmonics brighten hammer strike then mellow smoothly over time */
        int w2 = 72 - (int)ag_min((int)(age_ms / 8u), 44);
        int w3 = 40 - (int)ag_min((int)(age_ms / 4u), 34);
        int w4 = 20 - (int)ag_min((int)(age_ms / 2u), 20);
        int sum = s1 * 164 + s2 * w2 + s3 * w3 + s4 * w4;
        return ag_clamp(sum >> 8, -256, 256);
    }
    case TIMBRE_ORGAN: {
        /* Drawbar Organ: steady additive 8' + 4' + 2-2/3' + 2' + subtle 5Hz tremolo */
        int s1 = vp_sin_phase(phase);
        int s2 = vp_sin_phase(phase * 2u);
        int s3 = vp_sin_phase(phase * 3u);
        int s4 = vp_sin_phase(phase * 4u);
        int mix = (s1 * 124 + s2 * 70 + s3 * 42 + s4 * 22) >> 8;
        int lfo = ag_sin256((int)((age_ms * 18u) / 10u)); /* ~5 Hz */
        int mod = 240 + (lfo >> 4); /* 224..256 */
        return ag_clamp((mix * mod) >> 8, -256, 256);
    }
    case TIMBRE_SAW: {
        /* Saw Lead: fat dual-phase detuned saw (~1.5Hz chorus) softened with sine */
        unsigned detune = (unsigned)((unsigned long long)age_ms * 6400000ull);
        unsigned p0 = phase >> 16;
        unsigned p1 = (phase + detune) >> 16;
        int saw0 = ((int)p0 >> 7) - 256;
        int saw1 = ((int)p1 >> 7) - 256;
        int s1 = vp_sin_phase(phase);
        int mix = (saw0 * 116 + saw1 * 76 + s1 * 64) >> 8;
        return ag_clamp(mix, -256, 256);
    }
    case TIMBRE_CHIP:
    default: {
        /* Chiptune Square: DC-balanced 25% NES pulse (+225 / -75 -> zero mean) */
        unsigned p = phase >> 16;
        return (p < 16384u) ? 225 : -75;
    }
    }
}

/* Integer ADSR envelope (returns 0..256) in millisecond units */
static int vp_adsr_ms(int timbre, unsigned age_ms, unsigned hold_ms) {
    const AdsrProfile *p = &vp_adsr_profiles[ag_clamp(timbre, 0, VP_NUM_TIMBRES - 1)];
    int env;
    if (age_ms < hold_ms) {
        if (age_ms < p->atk_ms && p->atk_ms > 0u) {
            env = (int)((age_ms * 256u) / p->atk_ms);
        } else if (age_ms < p->atk_ms + p->dec_ms && p->dec_ms > 0u) {
            unsigned d = age_ms - p->atk_ms;
            env = 256 - (int)(((unsigned)(256 - p->sus_lvl) * d) / p->dec_ms);
        } else {
            /* Gentle extra piano string damping during long hold */
            env = p->sus_lvl;
            if (timbre == TIMBRE_PIANO && age_ms > p->atk_ms + p->dec_ms) {
                unsigned extra = age_ms - (p->atk_ms + p->dec_ms);
                int drop = (int)(extra / 12u);
                env = ag_max(env - drop, 24);
            }
        }
    } else {
        /* Release phase starting from held envelope level */
        unsigned r = age_ms - hold_ms;
        if (r >= p->rel_ms || p->rel_ms == 0u) return 0;
        int start_lvl;
        if (hold_ms < p->atk_ms && p->atk_ms > 0u) {
            start_lvl = (int)((hold_ms * 256u) / p->atk_ms);
        } else if (hold_ms < p->atk_ms + p->dec_ms && p->dec_ms > 0u) {
            unsigned d = hold_ms - p->atk_ms;
            start_lvl = 256 - (int)(((unsigned)(256 - p->sus_lvl) * d) / p->dec_ms);
        } else {
            start_lvl = p->sus_lvl;
        }
        env = (int)(((unsigned)start_lvl * (p->rel_ms - r)) / p->rel_ms);
    }
    return ag_clamp(env, 0, 256);
}

/* Smooth C1 integer soft clipper: linear up to +-10240, soft knee into +-15800 */
static int vp_softclip(int x) {
    int neg = 0;
    if (x < 0) {
        neg = 1;
        x = -x;
    }
    int y;
    if (x <= 10240) {
        y = x;
    } else {
        int over = x - 10240;
        y = 10240 + (int)(((long long)over * 5600ll) / (long long)(over + 5600));
    }
    if (y > 15800) y = 15800;
    return neg ? -y : y;
}

/* -------------------------------------------------------------------------
 * Melody Sequence & Timeline Management
 * ------------------------------------------------------------------------- */

static void vp_rebuild_melody_index(void) {
    unsigned acc = 0;
    for (int i = 0; i < g_vp.melody_len && i < VP_MAX_MELODY; ++i) {
        g_vp.melody_starts[i] = acc;
        unsigned d = g_vp.melody[i].dur;
        if (d < 1u) d = 2u;
        acc += d;
    }
    g_vp.melody_starts[g_vp.melody_len] = acc;
    g_vp.total_ticks = acc;
}

static unsigned vp_estimate_wav_samples(void) {
    unsigned bpm = (unsigned)ag_clamp(g_vp.bpm, VP_BPM_MIN, VP_BPM_MAX);
    unsigned spt = 120000u / bpm; /* 8000 Hz samples per 16th-note tick */
    unsigned ticks = g_vp.total_ticks;
    if (ticks == 0u) ticks = 16u; /* fallback 4-note chord arp */
    unsigned rel_s = (vp_adsr_profiles[g_vp.timbre].rel_ms * VP_SAMPLE_RATE) / 1000u + 800u;
    unsigned total = ticks * spt + rel_s;
    if (total > VP_MAX_WAV_SAMPLES) total = VP_MAX_WAV_SAMPLES;
    return total;
}

static void vp_clear_voices(void) {
    for (int i = 0; i < VP_MAX_VOICES; ++i) {
        g_vp.voices[i].active = 0;
    }
}

static void vp_load_demo(int idx) {
    idx = ag_clamp(idx, 0, VP_NUM_DEMOS - 1);
    const DemoSong *d = &vp_demos[idx];
    g_vp.demo_idx = idx;
    g_vp.bpm = d->bpm;
    g_vp.timbre = d->timbre;
    g_vp.root = d->root;
    g_vp.scale = d->scale;
    g_vp.recording = 0;
    g_vp.melody_len = ag_min(d->count, VP_MAX_MELODY);
    for (int i = 0; i < g_vp.melody_len; ++i) {
        g_vp.melody[i] = d->notes[i];
    }
    vp_rebuild_melody_index();
    g_vp.play_tick_fp = 0u;
    g_vp.play_note_idx = -1;
    vp_clear_voices();
    ag_scpy(g_vp.song_title, d->name, (int)sizeof(g_vp.song_title));
    if (g_vp.melody_len > 0 && g_vp.melody[0].note >= 0) {
        g_vp.last_note = g_vp.melody[0].note;
    }
}

static void vp_clear_melody(void) {
    g_vp.melody_len = 0;
    g_vp.demo_idx = -1;
    g_vp.playing = 0;
    g_vp.play_tick_fp = 0u;
    g_vp.play_note_idx = -1;
    vp_rebuild_melody_index();
    vp_clear_voices();
    ag_scpy(g_vp.song_title, "CUSTOM REC", (int)sizeof(g_vp.song_title));
}

/* -------------------------------------------------------------------------
 * Live Polyphonic Voice & Piano-Roll Trail Triggering
 * ------------------------------------------------------------------------- */

static void vp_trigger_voice(int note, int vel, unsigned hold_ms, int source, unsigned now_ms) {
    if (note < 0 || note >= VP_NUM_NOTES) return;
    /* Reuse existing voice on same note if active, else round-robin slot */
    int slot = -1;
    for (int i = 0; i < VP_MAX_VOICES; ++i) {
        if (g_vp.voices[i].active && g_vp.voices[i].note == note) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        for (int i = 0; i < VP_MAX_VOICES; ++i) {
            if (!g_vp.voices[i].active) {
                slot = i;
                break;
            }
        }
    }
    if (slot < 0) {
        slot = g_vp.next_voice;
        g_vp.next_voice = (g_vp.next_voice + 1) % VP_MAX_VOICES;
    }

    LiveVoice *v = &g_vp.voices[slot];
    v->active = 1;
    v->note = note;
    v->timbre = g_vp.timbre;
    v->vel = ag_clamp(vel, 10, 100);
    v->source = source;
    v->phase = 0u;
    v->phase_inc = vp_phase_inc(note);
    v->age_ms = 0u;
    v->hold_ms = hold_ms;

    g_vp.last_note = note;

    /* Spawn rising interactive trail on piano roll for manual/recorded plays */
    if (source != SRC_PLAYBACK) {
        RollTrail *tr = &g_vp.trails[g_vp.next_trail];
        g_vp.next_trail = (g_vp.next_trail + 1) % VP_MAX_TRAILS;
        tr->active = 1;
        tr->note = note;
        tr->source = source;
        tr->start_ms = now_ms;
    }
}

static void vp_record_note(int note, unsigned now_ms) {
    if (note < 0 || note >= VP_NUM_NOTES) return;
    /* Starting fresh when recording over a built-in demo */
    if (g_vp.demo_idx >= 0) {
        g_vp.melody_len = 0;
        g_vp.demo_idx = -1;
        g_vp.play_tick_fp = 0u;
        g_vp.play_note_idx = -1;
        ag_scpy(g_vp.song_title, "CUSTOM REC", (int)sizeof(g_vp.song_title));
    }
    if (g_vp.melody_len >= VP_MAX_MELODY) {
        ag_scpy(g_vp.status_msg, "Recorder full (64/64 notes) - Space:Play or Shift+S:Export WAV",
                (int)sizeof(g_vp.status_msg));
        vp_set_badge("SEQ FULL!", now_ms, 2000u);
        return;
    }

    /* Quantize previous recorded note's duration from live inter-note timing */
    if (g_vp.melody_len > 0 && g_vp.last_rec_ms > 0u) {
        unsigned dt = now_ms - g_vp.last_rec_ms;
        if (dt < 2200u) {
            unsigned ms_per_tick = 15000u / (unsigned)ag_clamp(g_vp.bpm, VP_BPM_MIN, VP_BPM_MAX);
            if (ms_per_tick < 1u) ms_per_tick = 1u;
            unsigned ticks = (dt + ms_per_tick / 2u) / ms_per_tick;
            unsigned char qdur;
            if (ticks <= 2u) qdur = 2u;
            else if (ticks <= 5u) qdur = 4u;
            else if (ticks <= 7u) qdur = 6u;
            else qdur = 8u;
            g_vp.melody[g_vp.melody_len - 1].dur = qdur;
        }
    }

    NoteEvent *ev = &g_vp.melody[g_vp.melody_len++];
    ev->note = (signed char)note;
    ev->dur = 4u; /* default quarter note */
    ev->vel = 94u;
    g_vp.last_rec_ms = now_ms;
    vp_rebuild_melody_index();

    ag_scpy(g_vp.status_msg, "Recorded ", (int)sizeof(g_vp.status_msg));
    vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_note_names[note]);
    vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " (");
    vp_str_append_int(g_vp.status_msg, (int)sizeof(g_vp.status_msg), g_vp.melody_len);
    vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), "/64 notes)");
}

static void vp_play_user_key(int note, unsigned now_ms) {
    if (note < 0 || note >= VP_NUM_NOTES) return;
    int src = g_vp.recording ? SRC_RECORD : SRC_MANUAL;
    vp_trigger_voice(note, 94, 280u, src, now_ms);
    if (g_vp.recording) {
        vp_record_note(note, now_ms);
    } else {
        ag_scpy(g_vp.status_msg, "Played ", (int)sizeof(g_vp.status_msg));
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_note_names[note]);
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " (");
        vp_str_append_int(g_vp.status_msg, (int)sizeof(g_vp.status_msg),
                          (long)((vp_freq_x16[note] + 8u) >> 4));
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " Hz)  Voice: ");
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_timbre_full[g_vp.timbre]);
    }
}

/* Strum the chord corresponding to current Root + Scale/Chord Guide */
static void vp_play_scale_chord(unsigned now_ms) {
    static const int chord_intervals[VP_NUM_SCALES][4] = {
        { 0, 4, 7, 12 }, /* None -> Major Triad + Octave */
        { 0, 4, 7, 12 }, /* Major */
        { 0, 3, 7, 12 }, /* Minor */
        { 0, 2, 4,  7 }, /* Pentatonic color chord */
        { 0, 3, 7, 10 }, /* Blues Dom/Min7 */
        { 0, 4, 7, 11 }  /* Maj7 */
    };
    int base = g_vp.root; /* Octave 3 root (0..11) */
    for (int i = 0; i < 4; ++i) {
        int n = base + chord_intervals[g_vp.scale][i];
        if (n >= 0 && n < VP_NUM_NOTES) {
            vp_trigger_voice(n, 88, 520u, g_vp.recording ? SRC_RECORD : SRC_MANUAL, now_ms);
            if (g_vp.recording) {
                vp_record_note(n, now_ms);
            }
        }
    }
    ag_scpy(g_vp.status_msg, "Chord: ", (int)sizeof(g_vp.status_msg));
    vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_pc_names[g_vp.root]);
    vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " ");
    vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_scale_full[g_vp.scale]);
    vp_set_badge("CHORD STRUM", now_ms, 1400u);
}

/* -------------------------------------------------------------------------
 * 8-Bit 8000 Hz PCM WAV Synthesizer & Exporter
 * ------------------------------------------------------------------------- */

static unsigned vp_render_wav(void) {
    NoteEvent fallback[4];
    const NoteEvent *seq = g_vp.melody;
    int seq_len = g_vp.melody_len;

    /* If sequence is empty, render a clean 4-note chord arpeggio of root/scale */
    if (seq_len <= 0) {
        static const int fb_int[VP_NUM_SCALES][4] = {
            { 0, 4, 7, 12 }, { 0, 4, 7, 12 }, { 0, 3, 7, 12 },
            { 0, 2, 4, 7  }, { 0, 3, 6, 7  }, { 0, 4, 7, 11 }
        };
        for (int i = 0; i < 4; ++i) {
            int n = ag_clamp(g_vp.root + fb_int[g_vp.scale][i], 0, VP_NUM_NOTES - 1);
            fallback[i].note = (signed char)n;
            fallback[i].dur = 4u;
            fallback[i].vel = 92u;
        }
        seq = fallback;
        seq_len = 4;
    }

    unsigned bpm = (unsigned)ag_clamp(g_vp.bpm, VP_BPM_MIN, VP_BPM_MAX);
    unsigned spt = 120000u / bpm; /* 8000 Hz samples per 16th-note tick */
    const AdsrProfile *adsr = &vp_adsr_profiles[g_vp.timbre];
    unsigned rel_samples = (adsr->rel_ms * VP_SAMPLE_RATE) / 1000u;

    /* Compute total sample span */
    unsigned total_ticks = 0u;
    for (int i = 0; i < seq_len; ++i) {
        unsigned d = seq[i].dur;
        total_ticks += (d > 0u) ? d : 2u;
    }
    unsigned total_samples = total_ticks * spt + rel_samples + 400u;
    if (total_samples > VP_MAX_WAV_SAMPLES) total_samples = VP_MAX_WAV_SAMPLES;
    if (total_samples < 800u) total_samples = 800u;

    for (unsigned i = 0; i < total_samples; ++i) {
        g_mix_buf[i] = 0;
    }

    /* Render each note with full ADSR + overlapping release tails */
    unsigned cur_sample = 0u;
    for (int i = 0; i < seq_len; ++i) {
        unsigned d = (seq[i].dur > 0u) ? (unsigned)seq[i].dur : 2u;
        unsigned note_samples = d * spt;
        int note = (int)seq[i].note;
        int vel = ag_clamp((int)seq[i].vel, 10, 100);

        if (note >= 0 && note < VP_NUM_NOTES && cur_sample < total_samples) {
            unsigned gate_samples = (note_samples * 86u) / 100u;
            if (gate_samples < 160u) gate_samples = note_samples;
            unsigned hold_ms = (gate_samples * 1000u) / VP_SAMPLE_RATE;
            unsigned span = gate_samples + rel_samples;
            unsigned inc = vp_phase_inc(note);
            unsigned phase = 0u;
            int lp = 0; /* 1-pole gentle warm filter for Saw Lead anti-aliasing */

            for (unsigned s = 0; s < span; ++s) {
                unsigned idx = cur_sample + s;
                if (idx >= total_samples) break;
                unsigned age_ms = (s * 1000u) / VP_SAMPLE_RATE;
                int env = vp_adsr_ms(g_vp.timbre, age_ms, hold_ms);
                if (env <= 0 && age_ms >= hold_ms) break;

                int osc = vp_osc_timbre(g_vp.timbre, phase, age_ms);
                if (g_vp.timbre == TIMBRE_SAW) {
                    /* Soft low-pass smoothing keeps 8 kHz sawtooth warm & crisp */
                    lp += ((osc - lp) * 170) >> 8;
                    osc = lp;
                }
                int sample = (osc * env) >> 8;     /* -256..+256 */
                sample = (sample * vel * 48) / 100; /* ~+-12288 headroom */
                g_mix_buf[idx] += sample;
                phase += inc;
            }
        }
        cur_sample += note_samples;
        if (cur_sample >= total_samples) break;
    }

    /* Gentle anti-click fade-in (8ms) and fade-out (40ms) + softclip -> u8 PCM */
    unsigned fade_in = 64u;
    unsigned fade_out = 320u;
    if (fade_out > total_samples / 4u) fade_out = total_samples / 4u;

    for (unsigned i = 0; i < total_samples; ++i) {
        int v = vp_softclip(g_mix_buf[i]);
        if (i < fade_in) {
            v = (int)(((long long)v * (long long)i) / (long long)fade_in);
        } else if (i >= total_samples - fade_out && fade_out > 0u) {
            unsigned rem = total_samples - 1u - i;
            v = (int)(((long long)v * (long long)rem) / (long long)fade_out);
        }
        int u = 128 + (v >> 7); /* +-15800 >> 7 ~= +-123 -> 5..251 */
        g_pcm_buf[i] = (unsigned char)ag_clamp(u, 1, 254);
    }

    g_vp.last_wav_samples = total_samples;
    return total_samples;
}

static long vp_export_wav_interactive(char *saved_path, int path_cap) {
    unsigned count = vp_render_wav();
    ag_scpy(saved_path, "/home/user/piano.wav", path_cap);
    long rc = ag_save_wav_u8(saved_path, g_pcm_buf, count, VP_SAMPLE_RATE);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(saved_path, "/home/user/piano-", path_cap);
            vp_str_append_int(saved_path, path_cap, n);
            vp_str_append(saved_path, path_cap, ".wav");
            rc = ag_save_wav_u8(saved_path, g_pcm_buf, count, VP_SAMPLE_RATE);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void vp_trigger_wav_export(unsigned now_ms) {
    char path[64];
    long rc = vp_export_wav_interactive(path, (int)sizeof(path));
    if (rc > 44) {
        ag_scpy(g_vp.status_msg, "Exported ", (int)sizeof(g_vp.status_msg));
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), path);
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " (");
        vp_str_append_int(g_vp.status_msg, (int)sizeof(g_vp.status_msg), rc);
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " B) - run: play ");
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), path);
        vp_set_badge("WAV EXPORTED!", now_ms, 2800u);
    } else {
        ag_scpy(g_vp.status_msg, "WAV export failed (err ", (int)sizeof(g_vp.status_msg));
        vp_str_append_int(g_vp.status_msg, (int)sizeof(g_vp.status_msg), rc);
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), ")");
        vp_set_badge("SAVE ERROR", now_ms, 2500u);
    }
}

/* -------------------------------------------------------------------------
 * Simulation Tick (Playback Clock, Voices, Trails)
 * ------------------------------------------------------------------------- */

static int vp_find_melody_index(unsigned tick) {
    for (int i = 0; i < g_vp.melody_len; ++i) {
        if (tick >= g_vp.melody_starts[i] && tick < g_vp.melody_starts[i + 1]) {
            return i;
        }
    }
    return -1;
}

static void vp_step_simulation(unsigned dt_ms, unsigned now_ms) {
    /* Advance active polyphonic voices */
    int max_env = 0;
    for (int i = 0; i < VP_MAX_VOICES; ++i) {
        LiveVoice *v = &g_vp.voices[i];
        if (!v->active) continue;
        v->age_ms += dt_ms;
        unsigned rel_ms = vp_adsr_profiles[v->timbre].rel_ms;
        if (v->age_ms >= v->hold_ms + rel_ms) {
            v->active = 0;
            continue;
        }
        /* Advance audio phase smoothly across frame time */
        unsigned smp_adv = (dt_ms * VP_SAMPLE_RATE) / 1000u;
        v->phase += v->phase_inc * smp_adv;
        int env = vp_adsr_ms(v->timbre, v->age_ms, v->hold_ms);
        if (env > max_env) max_env = env;
    }

    if (max_env >= g_vp.live_vu) g_vp.live_vu = max_env;
    else g_vp.live_vu = (g_vp.live_vu * 3 + max_env) >> 2;

    g_vp.idle_phase += dt_ms * 1800000u;

    /* Expire old manual piano-roll trails (> 1800 ms) */
    for (int i = 0; i < VP_MAX_TRAILS; ++i) {
        if (g_vp.trails[i].active && (now_ms - g_vp.trails[i].start_ms) > 1800u) {
            g_vp.trails[i].active = 0;
        }
    }

    /* Advance melody playback cursor */
    if (g_vp.playing && g_vp.melody_len > 0 && g_vp.total_ticks > 0u) {
        unsigned bpm = (unsigned)ag_clamp(g_vp.bpm, VP_BPM_MIN, VP_BPM_MAX);
        /* 16th-note ticks per second = bpm / 15 -> fixed-point (<<8) per dt_ms */
        unsigned adv_fp = (unsigned)(((unsigned long long)dt_ms * (unsigned long long)bpm * 256ull) / 15000ull);
        if (adv_fp == 0u && dt_ms > 0u) adv_fp = 1u;

        unsigned loop_fp = g_vp.total_ticks << 8;
        unsigned next_fp = g_vp.play_tick_fp + adv_fp;
        int wrapped = 0;
        if (next_fp >= loop_fp) {
            next_fp %= loop_fp;
            wrapped = 1;
        }
        g_vp.play_tick_fp = next_fp;

        int idx = vp_find_melody_index(g_vp.play_tick_fp >> 8);
        if (idx >= 0 && (idx != g_vp.play_note_idx || wrapped)) {
            g_vp.play_note_idx = idx;
            const NoteEvent *ev = &g_vp.melody[idx];
            if (ev->note >= 0 && ev->note < VP_NUM_NOTES) {
                unsigned ms_per_tick = 15000u / bpm;
                unsigned hold_ms = ((unsigned)ev->dur * ms_per_tick * 86u) / 100u;
                if (hold_ms < 80u) hold_ms = 80u;
                vp_trigger_voice(ev->note, ev->vel, hold_ms, SRC_PLAYBACK, now_ms);
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * Scale & Key Helpers
 * ------------------------------------------------------------------------- */

static int vp_note_scale_role(int note) {
    /* 0 = out of scale, 1 = in-scale/chord, 2 = root */
    if (g_vp.scale == SCALE_NONE) return 0;
    int rel = (note - g_vp.root + 24) % 12;
    if (rel == 0) return 2;
    return (vp_scale_masks[g_vp.scale] & (1u << rel)) ? 1 : 0;
}

static int vp_note_active_source(int note) {
    /* Returns -1 if inactive, else active voice source */
    int found = -1;
    for (int i = 0; i < VP_MAX_VOICES; ++i) {
        const LiveVoice *v = &g_vp.voices[i];
        if (v->active && v->note == note && v->age_ms <= v->hold_ms + 40u) {
            found = v->source;
            if (found == SRC_MANUAL || found == SRC_RECORD) return found;
        }
    }
    return found;
}

static int vp_black_key_x(int bi) {
    int wi = (int)vp_black_after_white[bi];
    int center = KB_X0 + (wi + 1) * WHITE_STEP;
    return center - BLACK_W / 2;
}

/* -------------------------------------------------------------------------
 * Rendering: Top Bar, Piano Roll, Oscilloscope, Controls, 2-Octave Piano
 * ------------------------------------------------------------------------- */

static void vp_draw_topbar(unsigned now_ms) {
    char pill[32];
    if (g_vp.top_badge[0] && (int)(g_vp.badge_until_ms - now_ms) > 0) {
        ag_scpy(pill, g_vp.top_badge, (int)sizeof(pill));
    } else if (g_vp.recording) {
        ag_scpy(pill, "REC ", (int)sizeof(pill));
        vp_str_append_int(pill, (int)sizeof(pill), g_vp.melody_len);
        vp_str_append(pill, (int)sizeof(pill), "/64");
    } else {
        ag_scpy(pill, g_vp.playing ? "PLAY " : "READY ", (int)sizeof(pill));
        vp_str_append_int(pill, (int)sizeof(pill), g_vp.bpm);
        vp_str_append(pill, (int)sizeof(pill), " BPM");
    }
    ag_topbar("VIBEPIANO", "2-Octave Synth & Melody Studio", pill);
}

static void vp_draw_piano_roll(unsigned now_ms) {
    ag_panel(ROLL_X, ROLL_Y, ROLL_W, ROLL_H, AG_WELL, AG_BORDER);

    /* Header row */
    ag_text(ROLL_X + 6, ROLL_Y + 4, "PIANO ROLL", AG_MUTED);
    ag_text(ROLL_X + 74, ROLL_Y + 4, g_vp.song_title, vp_timbre_color[g_vp.timbre]);

    char info[28];
    if (g_vp.melody_len > 0) {
        int cur = (g_vp.play_note_idx >= 0) ? (g_vp.play_note_idx + 1) : 1;
        ag_scpy(info, g_vp.playing ? "PLAY " : "STEP ", (int)sizeof(info));
        vp_str_append_int(info, (int)sizeof(info), cur);
        vp_str_append(info, (int)sizeof(info), "/");
        vp_str_append_int(info, (int)sizeof(info), g_vp.melody_len);
    } else {
        ag_scpy(info, g_vp.recording ? "REC READY" : "FREE PLAY", (int)sizeof(info));
    }
    int iw = ag_slen(info) * 6;
    ag_text(ROLL_X + ROLL_W - iw - 6, ROLL_Y + 4, info,
            g_vp.recording ? AG_DANGER : (g_vp.playing ? AG_OK : AG_MUTED));

    /* 24 Chromatic vertical lanes (C3..B4) */
    for (int n = 0; n < VP_NUM_NOTES; ++n) {
        int lx = ROLL_GRID_X + n * ROLL_LANE_W;
        unsigned bg = vp_is_black[n] ? 0x080c14u : 0x0e1422u;
        int role = vp_note_scale_role(n);
        if (role == 2) bg = ag_blend(bg, AG_WARN, 26);
        else if (role == 1) bg = ag_blend(bg, AG_ACCENT, 14);
        ag_rect(lx, ROLL_TOP_Y, ROLL_LANE_W - 1, ROLL_FALL_H, bg);

        /* Subtle lane divider; stronger divider at Octave 4 (C4) */
        unsigned div_col = (n == 12) ? 0x334668u : 0x141d2eu;
        ag_rect(lx, ROLL_TOP_Y, 1, ROLL_FALL_H, div_col);
    }
    ag_rect(ROLL_GRID_X + ROLL_GRID_W, ROLL_TOP_Y, 1, ROLL_FALL_H, 0x1a2538u);

    /* Smooth scrolling horizontal beat lines (every 4 16th-note ticks = 1 beat) */
    const unsigned window_fp = 24u << 8; /* 6 beats visible above strike bar */
    unsigned beat_phase_fp = g_vp.play_tick_fp & ((4u << 8) - 1u);
    for (unsigned b = 0; b <= 6u; ++b) {
        unsigned dt_fp = (b << 10) - beat_phase_fp;
        if (b == 0u && beat_phase_fp > 0u) continue;
        if (dt_fp > window_fp) continue;
        int y = ROLL_STRIKE_Y - (int)((dt_fp * (unsigned)ROLL_FALL_H) / window_fp);
        if (y >= ROLL_TOP_Y && y < ROLL_STRIKE_Y) {
            ag_rect(ROLL_GRID_X, y, ROLL_GRID_W, 1, 0x1a2438u);
        }
    }

    /* Falling melody notes from timeline (with seamless wraparound lookahead) */
    if (g_vp.melody_len > 0 && g_vp.total_ticks > 0u) {
        unsigned loop_fp = g_vp.total_ticks << 8;
        unsigned tcol = vp_timbre_color[g_vp.timbre];

        unsigned offset_fp = 0u;
        for (int pass = 0; pass < 6; ++pass) {
            if (offset_fp > g_vp.play_tick_fp + window_fp) break;
            for (int i = 0; i < g_vp.melody_len; ++i) {
                int note = (int)g_vp.melody[i].note;
                if (note < 0 || note >= VP_NUM_NOTES) continue;

                unsigned ns_fp = (g_vp.melody_starts[i] << 8) + offset_fp;
                unsigned ne_fp = (g_vp.melody_starts[i + 1] << 8) + offset_fp;
                /* Slight visual separation between consecutive notes */
                if (ne_fp > ns_fp + 48u) ne_fp -= 48u;

                if (ne_fp <= g_vp.play_tick_fp) continue;
                if (ns_fp >= g_vp.play_tick_fp + window_fp) continue;

                int rel_s = (int)ns_fp - (int)g_vp.play_tick_fp;
                int rel_e = (int)ne_fp - (int)g_vp.play_tick_fp;

                int y_bot = ROLL_STRIKE_Y - (rel_s * ROLL_FALL_H) / (int)window_fp;
                int y_top = ROLL_STRIKE_Y - (rel_e * ROLL_FALL_H) / (int)window_fp;

                if (y_bot > ROLL_STRIKE_Y) y_bot = ROLL_STRIKE_Y;
                if (y_top < ROLL_TOP_Y) y_top = ROLL_TOP_Y;
                int bh = y_bot - y_top;
                if (bh < 3) {
                    y_top = ag_max(ROLL_TOP_Y, y_bot - 3);
                    bh = y_bot - y_top;
                }
                if (bh <= 0) continue;

                int lx = ROLL_GRID_X + note * ROLL_LANE_W + 2;
                int lw = ROLL_LANE_W - 4;
                int hitting = (rel_s <= 0 && rel_e > 0 && g_vp.playing);

                unsigned fill = vp_is_black[note] ? ag_blend(tcol, AG_ACCENT2, 130) : tcol;
                if (hitting) fill = ag_blend(fill, 0xffffffu, 110);
                unsigned edge = hitting ? 0xffffffu : ag_blend(fill, 0xffffffu, 65);

                ag_rect(lx, y_top, lw, bh, fill);
                ag_frame(lx, y_top, lw, bh, edge);
                if (bh >= 5) {
                    ag_rect(lx + 1, y_bot - 2, lw - 2, 1, 0xffffffu);
                }
            }
            offset_fp += loop_fp;
        }
    }

    /* Interactive live-played rising note trails */
    for (int i = 0; i < VP_MAX_TRAILS; ++i) {
        const RollTrail *tr = &g_vp.trails[i];
        if (!tr->active) continue;
        unsigned age = now_ms - tr->start_ms;
        if (age > 1600u) continue;
        int y_bot = ROLL_STRIKE_Y - (int)((age * (unsigned)ROLL_FALL_H) / 1600u);
        int h = 11;
        int y_top = ag_max(ROLL_TOP_Y, y_bot - h);
        if (y_bot <= ROLL_TOP_Y) continue;

        int lx = ROLL_GRID_X + tr->note * ROLL_LANE_W + 2;
        int lw = ROLL_LANE_W - 4;
        int fade = 255 - (int)((age * 210u) / 1600u);
        unsigned col = (tr->source == SRC_RECORD) ? AG_DANGER : AG_OK;
        ag_rect_a(lx, y_top, lw, y_bot - y_top, col, fade);
        ag_frame(lx, y_top, lw, y_bot - y_top, ag_blend(AG_WELL, 0xffffffu, fade));
    }

    /* Glowing strike bar & live lane impact LEDs */
    ag_rect(ROLL_GRID_X, ROLL_STRIKE_Y, ROLL_GRID_W, 2, 0x263954u);
    for (int n = 0; n < VP_NUM_NOTES; ++n) {
        int src = vp_note_active_source(n);
        if (src >= 0) {
            int lx = ROLL_GRID_X + n * ROLL_LANE_W + 1;
            unsigned glow = (src == SRC_RECORD) ? AG_DANGER
                          : (src == SRC_PLAYBACK ? AG_OK : AG_ACCENT);
            ag_rect(lx, ROLL_STRIKE_Y - 2, ROLL_LANE_W - 2, 4, glow);
            ag_rect(lx + 2, ROLL_STRIKE_Y - 1, ROLL_LANE_W - 6, 2, 0xffffffu);
        }
    }

    /* Lane pitch reference labels along bottom edge */
    static const int ref_lanes[5] = { 0, 5, 12, 17, 23 };
    static const char *const ref_lbl[5] = { "C3", "F3", "C4", "F4", "B4" };
    for (int i = 0; i < 5; ++i) {
        int lx = ROLL_GRID_X + ref_lanes[i] * ROLL_LANE_W + 2;
        ag_text(lx, ROLL_STRIKE_Y + 5, ref_lbl[i],
                (ref_lanes[i] == 12) ? AG_ACCENT : AG_MUTED);
    }
}

static void vp_draw_oscilloscope(void) {
    ag_panel(SCOPE_X, SCOPE_Y, SCOPE_W, SCOPE_H, AG_WELL, AG_BORDER);

    unsigned tcol = vp_timbre_color[g_vp.timbre];
    ag_text(SCOPE_X + 6, SCOPE_Y + 4, "SCOPE", AG_MUTED);
    const char *tn = vp_timbre_full[g_vp.timbre];
    int tnw = ag_slen(tn) * 6;
    ag_text(SCOPE_X + SCOPE_W - tnw - 6, SCOPE_Y + 4, tn, tcol);

    /* Graticule grid */
    int cy = SCOPE_VY + SCOPE_VH / 2;
    for (int gx = SCOPE_VX + 38; gx < SCOPE_VX + SCOPE_VW; gx += 38) {
        ag_rect(gx, SCOPE_VY, 1, SCOPE_VH, 0x151d2du);
    }
    ag_rect(SCOPE_VX, SCOPE_VY + SCOPE_VH / 4, SCOPE_VW, 1, 0x151d2du);
    ag_rect(SCOPE_VX, SCOPE_VY + (SCOPE_VH * 3) / 4, SCOPE_VW, 1, 0x151d2du);
    ag_rect(SCOPE_VX, cy, SCOPE_VW, 1, 0x22304au);

    /* Synthesize 256 live samples from active polyphonic voices (or idle reference) */
    int buf[256];
    int active_count = 0;
    for (int i = 0; i < VP_MAX_VOICES; ++i) {
        if (g_vp.voices[i].active) ++active_count;
    }

    if (active_count > 0) {
        unsigned vphase[VP_MAX_VOICES];
        int venv[VP_MAX_VOICES];
        for (int i = 0; i < VP_MAX_VOICES; ++i) {
            vphase[i] = g_vp.voices[i].phase;
            venv[i] = g_vp.voices[i].active
                    ? vp_adsr_ms(g_vp.voices[i].timbre, g_vp.voices[i].age_ms,
                                 g_vp.voices[i].hold_ms)
                    : 0;
        }
        for (int s = 0; s < 256; ++s) {
            int sum = 0;
            for (int i = 0; i < VP_MAX_VOICES; ++i) {
                if (!g_vp.voices[i].active || venv[i] <= 0) continue;
                int o = vp_osc_timbre(g_vp.voices[i].timbre, vphase[i], g_vp.voices[i].age_ms);
                sum += (o * venv[i]) >> 8;
                vphase[i] += g_vp.voices[i].phase_inc;
            }
            if (active_count > 1) sum = (sum * 3) / (active_count + 2);
            buf[s] = ag_clamp(sum, -256, 256);
        }
    } else {
        /* Idle preview: calm reference waveform showing selected timbre shape */
        unsigned inc = vp_phase_inc(g_vp.last_note);
        unsigned ph = g_vp.idle_phase;
        for (int s = 0; s < 256; ++s) {
            int o = vp_osc_timbre(g_vp.timbre, ph, 40u);
            buf[s] = (o * 110) >> 8;
            ph += inc;
        }
    }

    /* Rising zero-crossing trigger stabilization within first 64 samples */
    int trig = 0;
    for (int s = 0; s < 64; ++s) {
        if (buf[s] <= 0 && buf[s + 1] > 0) {
            trig = s + 1;
            break;
        }
    }

    unsigned wave_col = (active_count > 0) ? tcol : ag_blend(AG_WELL, tcol, 130);
    unsigned fill_col = ag_blend(AG_WELL, wave_col, 52);
    int prev_y = cy;

    for (int x = 0; x < SCOPE_VW; ++x) {
        int val = buf[trig + x]; /* -256..+256 */
        int y = cy - (val * (SCOPE_VH / 2 - 3)) / 256;
        y = ag_clamp(y, SCOPE_VY + 1, SCOPE_VY + SCOPE_VH - 2);

        if (y < cy) ag_rect(SCOPE_VX + x, y, 1, cy - y, fill_col);
        else if (y > cy) ag_rect(SCOPE_VX + x, cy + 1, 1, y - cy, fill_col);

        if (x > 0) ag_line(SCOPE_VX + x - 1, prev_y, SCOPE_VX + x, y, wave_col);
        ag_px(SCOPE_VX + x, y, (active_count > 0) ? 0xe0f7ffu : wave_col);
        prev_y = y;
    }

    /* Telemetry footer below scope: Note/Hz + VU bar (left) & ADSR curve (right) */
    int fy = SCOPE_VY + SCOPE_VH + 3; /* 109 */
    ag_rect(SCOPE_VX, fy - 1, SCOPE_VW, 1, AG_BORDER);

    char nbuf[24];
    int ln = ag_clamp(g_vp.last_note, 0, VP_NUM_NOTES - 1);
    ag_scpy(nbuf, vp_note_names[ln], (int)sizeof(nbuf));
    vp_str_append(nbuf, (int)sizeof(nbuf), "  ");
    vp_str_append_int(nbuf, (int)sizeof(nbuf), (long)((vp_freq_x16[ln] + 8u) >> 4));
    vp_str_append(nbuf, (int)sizeof(nbuf), " Hz");
    ag_text(SCOPE_VX + 2, fy + 2, nbuf, (active_count > 0) ? 0xffffffu : AG_TEXT);

    /* Live amplitude VU bar */
    int vu_x = SCOPE_VX + 2;
    int vu_y = fy + 13;
    int vu_w = 120;
    ag_panel(vu_x, vu_y, vu_w, 7, 0x070a10u, AG_BORDER);
    int vfill = (g_vp.live_vu * (vu_w - 2)) / 256;
    if (vfill > 0) {
        ag_grad_h(vu_x + 1, vu_y + 1, vfill, 5, tcol, AG_OK);
    }

    /* Mini ADSR envelope shape preview (56x19 box on right) */
    int ax = SCOPE_VX + 130;
    int ay = fy + 2;
    int aw = 58;
    int ah = 18;
    ag_panel(ax, ay, aw, ah, 0x070a10u, AG_BORDER);
    const AdsrProfile *ap = &vp_adsr_profiles[g_vp.timbre];
    int x0 = ax + 2;
    int y_bot = ay + ah - 2;
    int y_top = ay + 2;
    int x_atk = x0 + ag_clamp((int)(ap->atk_ms / 2u), 2, 12);
    int x_dec = x_atk + ag_clamp((int)(ap->dec_ms / 14u), 4, 18);
    int y_sus = y_bot - ((ap->sus_lvl * (ah - 4)) >> 8);
    int x_rel0 = ax + aw - 2 - ag_clamp((int)(ap->rel_ms / 10u), 4, 15);
    if (x_rel0 < x_dec + 4) x_rel0 = x_dec + 4;
    int x_end = ax + aw - 3;

    ag_line(x0, y_bot, x_atk, y_top, tcol);
    ag_line(x_atk, y_top, x_dec, y_sus, tcol);
    ag_line(x_dec, y_sus, x_rel0, y_sus, tcol);
    ag_line(x_rel0, y_sus, x_end, y_bot, tcol);
    ag_px(x_atk, y_top, 0xffffffu);
    ag_px(x_dec, y_sus, 0xffffffu);
    ag_px(x_rel0, y_sus, 0xffffffu);
}

static int vp_draw_controls(int clicked, int mx, int my, unsigned now_ms) {
    int want_quit = 0;
    ag_panel(CTRL_X, CTRL_Y, CTRL_W, CTRL_H, AG_PANEL, AG_BORDER);

    /* --- Row 1: Transport, Recorder, BPM Slider, 3 Demos, Chord, WAV, Quit --- */
    if (ag_button(12, CTRL_R1_Y, 44, 20, g_vp.playing ? "STOP" : "PLAY",
                  g_vp.playing, AG_OK, clicked, mx, my)) {
        if (g_vp.melody_len > 0) {
            g_vp.playing = !g_vp.playing;
            if (g_vp.playing) {
                g_vp.recording = 0;
                g_vp.play_note_idx = -1;
            }
        } else {
            ag_scpy(g_vp.status_msg, "Sequence empty - click REC or load Demo 1-3",
                    (int)sizeof(g_vp.status_msg));
        }
    }

    int rec_blink = g_vp.recording && (((now_ms / 320u) & 1u) == 0u);
    if (ag_button(59, CTRL_R1_Y, 38, 20, "REC", g_vp.recording,
                  rec_blink ? 0xf87171u : AG_DANGER, clicked, mx, my)) {
        g_vp.recording = !g_vp.recording;
        if (g_vp.recording) {
            g_vp.playing = 0;
            g_vp.last_rec_ms = 0u;
            ag_scpy(g_vp.status_msg, "REC ON: Play piano keys to record (up to 64 notes)",
                    (int)sizeof(g_vp.status_msg));
            vp_set_badge("RECORDING", now_ms, 1800u);
        } else {
            ag_scpy(g_vp.status_msg, "Recording paused - Space:Play or Shift+S:Export WAV",
                    (int)sizeof(g_vp.status_msg));
        }
    }

    if (ag_button(100, CTRL_R1_Y, 30, 20, "CLR", 0, AG_DANGER, clicked, mx, my)) {
        vp_clear_melody();
        ag_scpy(g_vp.status_msg, "Cleared melody timeline", (int)sizeof(g_vp.status_msg));
    }

    if (ag_slider(134, CTRL_R1_Y, 112, 20, "BPM", &g_vp.bpm, VP_BPM_MIN, VP_BPM_MAX,
                  clicked, mx, my)) {
        ag_scpy(g_vp.status_msg, "Tempo set to ", (int)sizeof(g_vp.status_msg));
        vp_str_append_int(g_vp.status_msg, (int)sizeof(g_vp.status_msg), g_vp.bpm);
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " BPM");
    }

    ag_rect(250, CTRL_R1_Y + 2, 1, 16, AG_BORDER);

    static const char *const demo_lbl[VP_NUM_DEMOS] = { "1:ODE", "2:MOON", "3:CYBER" };
    static const int demo_x[VP_NUM_DEMOS] = { 254, 309, 370 };
    static const int demo_w[VP_NUM_DEMOS] = { 52, 58, 64 };
    for (int d = 0; d < VP_NUM_DEMOS; ++d) {
        if (ag_button(demo_x[d], CTRL_R1_Y, demo_w[d], 20, demo_lbl[d],
                      g_vp.demo_idx == d, AG_ACCENT2, clicked, mx, my)) {
            vp_load_demo(d);
            g_vp.playing = 1;
            ag_scpy(g_vp.status_msg, "Loaded demo: ", (int)sizeof(g_vp.status_msg));
            vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_demos[d].name);
            vp_set_badge(vp_demos[d].name, now_ms, 2000u);
        }
    }

    ag_rect(438, CTRL_R1_Y + 2, 1, 16, AG_BORDER);

    if (ag_button(442, CTRL_R1_Y, 54, 20, "CHORD", 0, AG_ACCENT2, clicked, mx, my)) {
        vp_play_scale_chord(now_ms);
    }

    if (ag_button(500, CTRL_R1_Y, 78, 20, "SAVE WAV", 0, AG_OK, clicked, mx, my)) {
        vp_trigger_wav_export(now_ms);
    }

    if (ag_button(582, CTRL_R1_Y, 46, 20, "QUIT", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
    }

    /* --- Row 2: Timbre Selector, QWERTY Octave Toggle, Undo, 64-Note Timeline --- */
    ag_text(12, CTRL_R2_Y + 6, "VOICE:", AG_MUTED);
    static const int tm_x[VP_NUM_TIMBRES] = { 50, 99, 148, 189 };
    static const int tm_w[VP_NUM_TIMBRES] = { 46, 46, 38, 40 };
    for (int t = 0; t < VP_NUM_TIMBRES; ++t) {
        if (ag_button(tm_x[t], CTRL_R2_Y, tm_w[t], 20, vp_timbre_short[t],
                      g_vp.timbre == t, vp_timbre_color[t], clicked, mx, my)) {
            g_vp.timbre = t;
            ag_scpy(g_vp.status_msg, "Timbre: ", (int)sizeof(g_vp.status_msg));
            vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_timbre_full[t]);
        }
    }

    ag_rect(233, CTRL_R2_Y + 2, 1, 16, AG_BORDER);

    if (ag_button(237, CTRL_R2_Y, 46, 20, g_vp.kb_oct ? "KB:C4" : "KB:C3",
                  g_vp.kb_oct, AG_ACCENT, clicked, mx, my)) {
        g_vp.kb_oct ^= 1;
        ag_scpy(g_vp.status_msg,
                g_vp.kb_oct ? "QWERTY keyboard mapped to Upper Octave (C4..B4)"
                            : "QWERTY keyboard mapped to Lower Octave (C3..C4)",
                (int)sizeof(g_vp.status_msg));
    }

    if (ag_button(286, CTRL_R2_Y, 38, 20, "UNDO", 0, AG_WARN, clicked, mx, my)) {
        if (g_vp.melody_len > 0) {
            --g_vp.melody_len;
            g_vp.demo_idx = -1;
            vp_rebuild_melody_index();
            if (g_vp.melody_len == 0) g_vp.playing = 0;
            ag_scpy(g_vp.status_msg, "Removed last note from timeline",
                    (int)sizeof(g_vp.status_msg));
        }
    }

    ag_rect(328, CTRL_R2_Y + 2, 1, 16, AG_BORDER);

    /* 64-Note Clickable Melody Timeline Strip (x=332..628, w=296) */
    ag_panel(332, CTRL_R2_Y, 296, 20, AG_WELL, g_vp.recording ? AG_DANGER : AG_BORDER);
    char cnt[12];
    ag_scpy(cnt, "", (int)sizeof(cnt));
    if (g_vp.melody_len < 10) vp_str_append(cnt, (int)sizeof(cnt), "0");
    vp_str_append_int(cnt, (int)sizeof(cnt), g_vp.melody_len);
    vp_str_append(cnt, (int)sizeof(cnt), "/64");
    ag_text(335, CTRL_R2_Y + 6, cnt, g_vp.recording ? AG_DANGER : AG_MUTED);

    int tx0 = 368; /* 368..624 = 256 px = 64 slots * 4 px */
    for (int s = 0; s < VP_MAX_MELODY; ++s) {
        int sx = tx0 + s * 4;
        if ((s & 3) == 0) {
            ag_rect(sx, CTRL_R2_Y + 2, 1, 16, 0x161f30u);
        }
        if (s < g_vp.melody_len) {
            int n = (int)g_vp.melody[s].note;
            int bh = (n >= 0) ? (3 + (n * 13) / (VP_NUM_NOTES - 1)) : 2;
            int active_slot = (g_vp.playing && s == g_vp.play_note_idx);
            unsigned scol = active_slot ? 0xffffffu : vp_timbre_color[g_vp.timbre];
            if (!active_slot && n >= 0 && vp_is_black[n]) {
                scol = ag_blend(scol, AG_ACCENT2, 140);
            }
            ag_rect(sx + 1, CTRL_R2_Y + 18 - bh, 3, bh, scol);
        } else if (g_vp.recording && s == g_vp.melody_len) {
            ag_rect(sx + 1, CTRL_R2_Y + 4, 2, 12, rec_blink ? AG_DANGER : 0x7f1d1du);
        }
    }

    if (clicked && ag_hit(mx, my, tx0, CTRL_R2_Y, 256, 20) && g_vp.melody_len > 0) {
        int slot = (mx - tx0) / 4;
        if (slot >= 0 && slot < g_vp.melody_len) {
            g_vp.play_tick_fp = g_vp.melody_starts[slot] << 8;
            g_vp.play_note_idx = slot;
            if (g_vp.melody[slot].note >= 0) {
                vp_trigger_voice(g_vp.melody[slot].note, 90, 260u, SRC_MANUAL, now_ms);
            }
        }
    }

    /* --- Row 3: Scale & Chord Guide (12 Roots + 6 Scales) --- */
    ag_text(12, CTRL_R3_Y + 6, "ROOT:", AG_MUTED);
    for (int r = 0; r < 12; ++r) {
        int rx = 44 + r * 22;
        if (ag_button(rx, CTRL_R3_Y, 21, 20, vp_pc_names[r],
                      g_vp.root == r, AG_WARN, clicked, mx, my)) {
            g_vp.root = r;
            if (g_vp.scale == SCALE_NONE) g_vp.scale = SCALE_MAJOR;
            ag_scpy(g_vp.status_msg, "Scale guide: ", (int)sizeof(g_vp.status_msg));
            vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_pc_names[g_vp.root]);
            vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " ");
            vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_scale_full[g_vp.scale]);
        }
    }

    ag_rect(312, CTRL_R3_Y + 2, 1, 16, AG_BORDER);
    ag_text(316, CTRL_R3_Y + 6, "SCALE:", AG_MUTED);

    static const int sc_x[VP_NUM_SCALES] = { 354, 399, 440, 481, 528, 581 };
    static const int sc_w[VP_NUM_SCALES] = {  42,  38,  38,  44,  50,  47 };
    for (int s = 0; s < VP_NUM_SCALES; ++s) {
        if (ag_button(sc_x[s], CTRL_R3_Y, sc_w[s], 20, vp_scale_short[s],
                      g_vp.scale == s, AG_ACCENT2, clicked, mx, my)) {
            g_vp.scale = s;
            ag_scpy(g_vp.status_msg, "Scale guide: ", (int)sizeof(g_vp.status_msg));
            if (s == SCALE_NONE) {
                vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), "Off");
            } else {
                vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_pc_names[g_vp.root]);
                vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " ");
                vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_scale_full[s]);
            }
        }
    }

    return want_quit;
}

static void vp_handle_keyboard_click(int mx, int my, unsigned now_ms) {
    /* Hit-test raised black keys FIRST since they overlap white keys */
    for (int bi = 0; bi < VP_NUM_BLACK; ++bi) {
        int bx = vp_black_key_x(bi);
        if (ag_hit(mx, my, bx, KB_Y0, BLACK_W, BLACK_H)) {
            vp_play_user_key((int)vp_black_note[bi], now_ms);
            return;
        }
    }
    /* Hit-test 14 white keys */
    for (int wi = 0; wi < VP_NUM_WHITE; ++wi) {
        int wx = KB_X0 + wi * WHITE_STEP;
        if (ag_hit(mx, my, wx, KB_Y0, WHITE_W, WHITE_H)) {
            vp_play_user_key((int)vp_white_note[wi], now_ms);
            return;
        }
    }
}

static const char *vp_qwerty_label_for_note(int note) {
    int base = g_vp.kb_oct ? 12 : 0;
    int max_keys = g_vp.kb_oct ? 12 : 13;
    int rel = note - base;
    if (rel >= 0 && rel < max_keys) return vp_qwerty_labels[rel];
    return (const char *)0;
}

static void vp_draw_piano_keyboard(void) {
    /* Studio ebony keybed bezel + grand-piano crimson felt strip */
    ag_panel(KB_PNL_X, KB_PNL_Y, KB_PNL_W, KB_PNL_H, 0x0e131eu, AG_BORDER2);
    ag_rect(KB_X0, KB_PNL_Y + 3, VP_NUM_WHITE * WHITE_STEP, 2, 0x991b1bu);
    ag_rect(KB_X0, KB_PNL_Y + 5, VP_NUM_WHITE * WHITE_STEP, 1, 0xdc2626u);

    /* 14 Ivory White Keys (C3..B4) */
    for (int wi = 0; wi < VP_NUM_WHITE; ++wi) {
        int note = (int)vp_white_note[wi];
        int x = KB_X0 + wi * WHITE_STEP;
        int y = KB_Y0;
        int src = vp_note_active_source(note);
        int pressed = (src >= 0);
        int role = vp_note_scale_role(note);

        unsigned top_c = 0xf5f7fcu;
        unsigned bot_c = 0xdbe3f0u;
        unsigned lip_c = 0x9fb0c8u;

        if (pressed) {
            unsigned glow = (src == SRC_RECORD) ? AG_DANGER
                          : (src == SRC_PLAYBACK ? AG_OK : AG_ACCENT);
            top_c = ag_blend(0xffffffu, glow, 140);
            bot_c = glow;
            lip_c = ag_blend(glow, 0x0b0f17u, 110);
        } else if (role == 2) {
            top_c = ag_blend(top_c, AG_WARN, 38);
            bot_c = ag_blend(bot_c, AG_WARN, 72);
        } else if (role == 1) {
            top_c = ag_blend(top_c, AG_ACCENT, 24);
            bot_c = ag_blend(bot_c, AG_ACCENT, 50);
        }

        int py = pressed ? (y + 1) : y;
        int ph = pressed ? (WHITE_H - 1) : WHITE_H;

        ag_grad_v(x, py, WHITE_W, ph - 4, top_c, bot_c);
        ag_rect(x, py + ph - 4, WHITE_W, 4, lip_c);
        ag_rect(x, py, 1, ph, pressed ? ag_blend(bot_c, 0x000000u, 80) : 0xffffffu);
        ag_rect(x + WHITE_W - 1, py, 1, ph, 0x8ea0b8u);
        if (pressed) {
            ag_rect(x, py, WHITE_W, 2, ag_blend(top_c, 0x000000u, 70));
        }

        /* Scale / Chord guide dot cleanly below black keys */
        if (role > 0) {
            unsigned dcol = (role == 2) ? AG_WARN : AG_ACCENT;
            int dcx = x + WHITE_W / 2;
            int dcy = py + WHITE_H - 37;
            ag_fill_circle(dcx, dcy, 4, 0x0f172au);
            ag_fill_circle(dcx, dcy, 3, dcol);
            ag_px(dcx - 1, dcy - 1, 0xffffffu);
        }

        /* QWERTY keycap badge (when in active keyboard octave) */
        const char *ql = vp_qwerty_label_for_note(note);
        if (ql) {
            int bx = x + WHITE_W / 2 - 7;
            int by = py + WHITE_H - 29;
            ag_panel(bx, by, 14, 11,
                     pressed ? 0x0f172au : 0x26334au,
                     pressed ? 0xffffffu : 0x47597eu);
            ag_text(bx + 4, by + 2, ql, pressed ? 0xffffffu : 0xcbd5e1u);
        }

        /* Note label (C3..B4) */
        const char *nl = vp_note_names[note];
        int nw = ag_slen(nl) * 6;
        unsigned fg = pressed ? 0x06101du : (note == 12 ? 0x0369a1u : 0x334155u);
        ag_text(x + (WHITE_W - nw) / 2, py + WHITE_H - 14, nl, fg);
    }

    /* 10 Raised Ebony Black Keys (C#3..A#4) */
    for (int bi = 0; bi < VP_NUM_BLACK; ++bi) {
        int note = (int)vp_black_note[bi];
        int x = vp_black_key_x(bi);
        int y = KB_Y0;
        int src = vp_note_active_source(note);
        int pressed = (src >= 0);
        int role = vp_note_scale_role(note);

        /* Soft drop shadow cast onto ivory keys beneath */
        ag_rect_a(x + 2, y + 2, BLACK_W + 1, BLACK_H + 2, 0x000000u, 115);

        int py = pressed ? (y + 1) : y;
        int ph = pressed ? (BLACK_H - 1) : BLACK_H;

        unsigned body_top = 0x242c3eu;
        unsigned body_bot = 0x101520u;
        unsigned face_top = 0x333f58u;
        unsigned face_bot = 0x1c2434u;
        unsigned edge_c   = 0x090d14u;

        if (pressed) {
            unsigned glow = (src == SRC_RECORD) ? AG_DANGER
                          : (src == SRC_PLAYBACK ? AG_OK : AG_ACCENT2);
            body_top = ag_blend(glow, 0x0f172au, 90);
            body_bot = glow;
            face_top = ag_blend(glow, 0xffffffu, 90);
            face_bot = glow;
            edge_c = 0xffffffu;
        } else if (role == 2) {
            face_bot = ag_blend(face_bot, AG_WARN, 55);
        } else if (role == 1) {
            face_bot = ag_blend(face_bot, AG_ACCENT, 45);
        }

        ag_grad_v(x, py, BLACK_W, ph, body_top, body_bot);
        ag_grad_v(x + 3, py + 2, BLACK_W - 6, ph - 9, face_top, face_bot);
        ag_frame(x, py, BLACK_W, ph, edge_c);
        ag_rect(x + 3, py + 2, BLACK_W - 6, 1, pressed ? 0xffffffu : 0x526488u);

        /* Sharp note label near top of black key */
        const char *pc = vp_pc_names[note % 12];
        int pcw = ag_slen(pc) * 6;
        ag_text(x + (BLACK_W - pcw) / 2, py + 6, pc, pressed ? 0xffffffu : 0x94a3b8u);

        /* QWERTY keycap badge */
        const char *ql = vp_qwerty_label_for_note(note);
        if (ql) {
            int bx = x + BLACK_W / 2 - 6;
            int by = py + 20;
            ag_panel(bx, by, 12, 11,
                     pressed ? 0x0b0f17u : 0x161e2eu,
                     pressed ? 0xffffffu : 0x47597eu);
            ag_text(bx + 3, by + 2, ql, pressed ? 0xffffffu : 0xe2e8f0u);
        }

        /* Scale / Chord guide dot near bottom tip of black key */
        if (role > 0) {
            unsigned dcol = (role == 2) ? AG_WARN : AG_ACCENT;
            int dcx = x + BLACK_W / 2;
            int dcy = py + ph - 14;
            ag_fill_circle(dcx, dcy, 3, dcol);
            ag_px(dcx - 1, dcy - 1, 0xffffffu);
        }
    }
}

static int vp_draw_frame(int clicked, int mx, int my, unsigned now_ms) {
    ag_clear(AG_BG);
    vp_draw_topbar(now_ms);
    vp_draw_piano_roll(now_ms);
    vp_draw_oscilloscope();

    int want_quit = vp_draw_controls(clicked, mx, my, now_ms);

    if (clicked && ag_hit(mx, my, KB_X0, KB_Y0, VP_NUM_WHITE * WHITE_STEP, WHITE_H)) {
        vp_handle_keyboard_click(mx, my, now_ms);
    }
    vp_draw_piano_keyboard();

    /* Right status bar metrics: WAV duration + rate + active timbre */
    unsigned est = vp_estimate_wav_samples();
    unsigned tenths = (est * 10u + VP_SAMPLE_RATE / 2u) / VP_SAMPLE_RATE;
    char right[40];
    ag_scpy(right, "8kHz 8B  ", (int)sizeof(right));
    vp_str_append_int(right, (int)sizeof(right), (long)(tenths / 10u));
    vp_str_append(right, (int)sizeof(right), ".");
    vp_str_append_int(right, (int)sizeof(right), (long)(tenths % 10u));
    vp_str_append(right, (int)sizeof(right), "s  ");
    vp_str_append(right, (int)sizeof(right), vp_timbre_short[g_vp.timbre]);

    ag_statusbar(g_vp.status_msg, right);
    return want_quit;
}

/* -------------------------------------------------------------------------
 * Keyboard Input Handler
 * ------------------------------------------------------------------------- */

static int vp_handle_key(int key, unsigned now_ms) {
    /* Clean exit on q, Q, or Esc (q is never bound to a piano key) */
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1;
    }

    /* Lowercase QWERTY 1-octave piano row: a w s e d f t g y h u j k */
    int base = g_vp.kb_oct ? 12 : 0;
    int max_keys = g_vp.kb_oct ? 12 : 13;
    for (int i = 0; i < max_keys; ++i) {
        if (key == (int)vp_qwerty_keys[i]) {
            vp_play_user_key(base + i, now_ms);
            return 0;
        }
    }

    if (key == ' ') {
        if (g_vp.melody_len > 0) {
            g_vp.playing = !g_vp.playing;
            if (g_vp.playing) {
                g_vp.recording = 0;
                g_vp.play_note_idx = -1;
            }
        }
    } else if (key == 'S' || key == 19 || key == 'v' || key == 'V') {
        /* Shift+S, Ctrl+S, or V exports /home/user/piano.wav (lowercase s = D note) */
        vp_trigger_wav_export(now_ms);
    } else if (key == 'r' || key == 'R') {
        g_vp.recording = !g_vp.recording;
        if (g_vp.recording) {
            g_vp.playing = 0;
            g_vp.last_rec_ms = 0u;
            ag_scpy(g_vp.status_msg, "REC ON: Type a-k or click keys to record",
                    (int)sizeof(g_vp.status_msg));
            vp_set_badge("RECORDING", now_ms, 1800u);
        } else {
            ag_scpy(g_vp.status_msg, "Recording paused", (int)sizeof(g_vp.status_msg));
        }
    } else if (key == 'c' || key == 'C') {
        vp_clear_melody();
        ag_scpy(g_vp.status_msg, "Cleared melody timeline", (int)sizeof(g_vp.status_msg));
    } else if (key == 8 || key == 127) {
        if (g_vp.melody_len > 0) {
            --g_vp.melody_len;
            g_vp.demo_idx = -1;
            vp_rebuild_melody_index();
            if (g_vp.melody_len == 0) g_vp.playing = 0;
            ag_scpy(g_vp.status_msg, "Undid last note", (int)sizeof(g_vp.status_msg));
        }
    } else if (key == '1' || key == '2' || key == '3') {
        int d = key - '1';
        vp_load_demo(d);
        g_vp.playing = 1;
        ag_scpy(g_vp.status_msg, "Demo: ", (int)sizeof(g_vp.status_msg));
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_demos[d].name);
        vp_set_badge(vp_demos[d].name, now_ms, 2000u);
    } else if (key == '\t' || key == 'i' || key == 'I') {
        g_vp.timbre = (g_vp.timbre + 1) % VP_NUM_TIMBRES;
        ag_scpy(g_vp.status_msg, "Timbre: ", (int)sizeof(g_vp.status_msg));
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_timbre_full[g_vp.timbre]);
    } else if (key == 'm' || key == 'M') {
        g_vp.scale = (g_vp.scale + 1) % VP_NUM_SCALES;
        ag_scpy(g_vp.status_msg, "Scale: ", (int)sizeof(g_vp.status_msg));
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_pc_names[g_vp.root]);
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), " ");
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_scale_full[g_vp.scale]);
    } else if (key == 'n' || key == 'N') {
        g_vp.root = (g_vp.root + 1) % 12;
        if (g_vp.scale == SCALE_NONE) g_vp.scale = SCALE_MAJOR;
        ag_scpy(g_vp.status_msg, "Root: ", (int)sizeof(g_vp.status_msg));
        vp_str_append(g_vp.status_msg, (int)sizeof(g_vp.status_msg), vp_pc_names[g_vp.root]);
    } else if (key == 'p' || key == 'P') {
        vp_play_scale_chord(now_ms);
    } else if (key == 'z' || key == 'Z') {
        g_vp.kb_oct = 0;
        ag_scpy(g_vp.status_msg, "QWERTY octave: C3..C4", (int)sizeof(g_vp.status_msg));
    } else if (key == 'x' || key == 'X') {
        g_vp.kb_oct = 1;
        ag_scpy(g_vp.status_msg, "QWERTY octave: C4..B4", (int)sizeof(g_vp.status_msg));
    } else if (key == '[' || key == '-') {
        g_vp.bpm = ag_clamp(g_vp.bpm - 5, VP_BPM_MIN, VP_BPM_MAX);
    } else if (key == ']' || key == '=' || key == '+') {
        g_vp.bpm = ag_clamp(g_vp.bpm + 5, VP_BPM_MIN, VP_BPM_MAX);
    }

    return 0;
}

/* -------------------------------------------------------------------------
 * CLI Modes: --help and --self-test
 * ------------------------------------------------------------------------- */

static void vp_print_help(void) {
    vibe_print(
        "VibePiano - 2-Octave Piano, Scale/Chord Explorer & WAV Melody Studio\n"
        "Usage: run vibepiano [options]\n"
        "  (no args)     Launch 640x360 interactive piano studio\n"
        "  --self-test   Render Demo #1 to /home/user/vibepiano-test.wav & .bmp\n"
        "  --help        Show this usage message\n"
        "Studio keys:\n"
        "  a w s e d f t g y h u j k : Play piano keys (z/x shifts octave C3/C4)\n"
        "  Space: Play/Pause   R: Record   C: Clear   Bksp: Undo   1-3: Demos\n"
        "  Tab/I: Timbre   M: Scale   N: Root   P: Strum Chord   [/]: BPM\n"
        "  Shift+S / V: Export /home/user/piano.wav   Q / Esc: Quit\n"
    );
}

static int vp_run_self_test(void) {
    /* Offscreen allocation only — never opens a GUI canvas in --self-test */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibepiano: fb alloc failed\n");
            return 1;
        }
    }
    if (vp_alloc_audio() < 0) {
        vibe_print("vibepiano: audio alloc failed\n");
        return 1;
    }

    /* Load Demo Melody #1 (Ode to Joy) and synthesize 8-bit 8000 Hz PCM WAV */
    vp_load_demo(0);
    unsigned samples = vp_render_wav();
    if (samples < 4000u || samples > VP_MAX_WAV_SAMPLES) {
        vibe_print("vibepiano: invalid wav sample count\n");
        return 1;
    }

    /* Verify non-silent audio waveform energy */
    int lo = 255, hi = 0;
    for (unsigned i = 0; i < samples; ++i) {
        int v = (int)g_pcm_buf[i];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    if (hi - lo < 40) {
        vibe_print("vibepiano: silent wav output\n");
        return 1;
    }

    const char *wav_path = "/home/user/vibepiano-test.wav";
    long wrc = ag_save_wav_u8(wav_path, g_pcm_buf, samples, VP_SAMPLE_RATE);
    if (wrc == -VIBE_EEXIST) {
        wrc = vibe_file_size(wav_path);
    }
    if (wrc <= 44) {
        vibe_print("vibepiano: wav save failed\n");
        return 1;
    }

    /* Render lively mid-song studio frame offscreen and export 24-bit BMP */
    g_vp.playing = 1;
    g_vp.play_tick_fp = (12u << 8) + 64u; /* mid-phrase of Ode to Joy */
    g_vp.play_note_idx = 3;               /* G4 active */
    vp_trigger_voice(19, 96, 320u, SRC_PLAYBACK, 1000u);
    vp_trigger_voice(16, 84, 240u, SRC_MANUAL, 1000u);
    vp_step_simulation(25u, 1025u);
    ag_scpy(g_vp.status_msg, "Ode to Joy - C Major | 8kHz 8-Bit PCM Ready",
            (int)sizeof(g_vp.status_msg));
    vp_draw_frame(0, -1, -1, 1025u);

    const char *bmp_path = "/home/user/vibepiano-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        brc = vibe_file_size(bmp_path);
    }
    if (brc <= 54) {
        vibe_print("vibepiano: bmp save failed\n");
        return 1;
    }

    vibe_print("vibepiano: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point
 * ------------------------------------------------------------------------- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vp_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vp_run_self_test();
        }
        vibe_print("vibepiano: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vp_print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibepiano: canvas unavailable\n");
        return 1;
    }
    if (vp_alloc_audio() < 0) {
        vibe_print("vibepiano: out of memory\n");
        return 1;
    }

    vp_load_demo(0); /* Start with Demo #1 (Ode to Joy) ready & playing */
    g_vp.playing = 1;
    g_vp.kb_oct = 0;
    ag_scpy(g_vp.status_msg,
            "Keys a-k:Play  Space:Play/Pause  R:Rec  1-3:Demos  Shift+S:WAV  Q/Esc:Quit",
            (int)sizeof(g_vp.status_msg));

    unsigned last_ms = (unsigned)vibe_clock_ms();

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 200u) dt_ms = 200u;
        last_ms = now_ms;

        vp_step_simulation(dt_ms, now_ms);

        /* Drain queued keyboard events */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (vp_handle_key((int)k, now_ms)) { quit = 1; break; }
        }
        if (quit) break;

        /* Poll next queued mouse click */
        int clicked = 0, mx = 0, my = 0;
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

        if (vp_draw_frame(clicked, mx, my, now_ms)) break;

        /* If click altered piano/control visual state, redraw immediately once */
        if (clicked) {
            vp_draw_frame(0, -1, -1, now_ms);
        }

        if (ag_present() < 0) break;
        vibe_sleep(25);
    }

    return 0;
}
