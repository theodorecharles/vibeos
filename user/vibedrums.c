/* VibeDrums — Tactile 16-Pad MPC Drum Machine, 808/909 Procedural Drum Kit
 * Synthesizer & 16-Step Pattern Sequencer for VibeOS (x86-64 ELF64, 640x360).
 *
 * Pure integer fixed-point DSP at 16000 Hz (zero libc, zero floating-point):
 *   - 8 Iconic 808/909 Voices: KICK 808, SNARE 909, CLAP, CL HAT, OP HAT,
 *     LO TOM, COWBELL, RIM/ZAP (with automatic Open->Closed Hi-Hat choke,
 *     per-voice Tune/Decay/Level/Pan, and 8 tuned/ghost/FX Pad-B variations)
 *   - 16-Pad (4x4) Backlit Velocity-Sensitive MPC Pad Matrix with hit flash
 *   - 8x16 Step Sequencer Matrix with Ghost/Normal/Accent velocity, TR-808
 *     beat ruler, Swing (50..70%), BPM (70..180), Mute/Solo, and Live Rec
 *   - 4 Classic Beat Presets: Hip-Hop 808, House 909, Breakbeat, Electro Funk
 *   - Live Stereo Oscilloscope & Peak VU Meters
 *   - Real-time VIBE_AUDIO playback via vibe_audio_pcm_push() & optional
 *     vibe_audio_synth() fallback (gracefully ignoring -VIBE_ENOSYS)
 *   - Seamless 16-step PCM WAV export (/home/user/drums.wav) & BMP snapshot */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Core Constants & Layout Geometry (640 x 360)
 * ========================================================================= */

#define VD_INSTS            8
#define VD_PADS             16
#define VD_STEPS            16
#define VD_PRESETS          4
#define VD_MAX_VOICES       16

#define VD_SAMPLE_RATE      16000u
#define VD_MAX_WAV_SAMPLES  65492u  /* 65536 - 44-byte WAV header (<= 70 BPM) */
#define VD_LIVE_CHUNK_MAX   1024u   /* Max stereo frames pushed per UI tick */
#define VD_SCOPE_LEN        256     /* Stereo oscilloscope circular buffer */

#define VD_BPM_MIN          70
#define VD_BPM_MAX          180
#define VD_SWING_MIN        50
#define VD_SWING_MAX        70

/* Header Deck: Transport + Presets + Sliders (left) & Stereo Scope (right) */
#define HDR_Y               27
#define HDR_H               68
#define CTRL_X              6
#define CTRL_W              408

#define SCOPE_X             418
#define SCOPE_W             216
#define SCOPE_VX            422
#define SCOPE_VY            40
#define SCOPE_VW            186
#define SCOPE_VH            51

/* Left Body: 16-Pad (4x4) Backlit MPC Velocity Pad Bank */
#define BODY_Y              99
#define BODY_H              241
#define MPC_X               6
#define MPC_W               226
#define PAD_X0              11
#define PAD_Y0              118
#define PAD_SZ              51
#define PAD_GAP             4

/* Right Body: 8x16 Step Sequencer Matrix + Selected Voice DSP Strip */
#define SEQ_X               236
#define SEQ_W               398
#define TRK_HDR_X           240
#define TRK_HDR_W           88
#define STEP_X0             332
#define STEP_W              17
#define STEP_GAP            1
#define BEAT_EXTRA          3       /* Extra gap after steps 4, 8, 12 */
#define RULER_Y             102
#define ROW_Y0              118
#define ROW_H               20
#define ROW_STEP            22

#define VOICE_X             240
#define VOICE_Y             297
#define VOICE_W             390
#define VOICE_H             39

enum {
    INST_KICK    = 0,
    INST_SNARE   = 1,
    INST_CLAP    = 2,
    INST_CL_HAT  = 3,
    INST_OP_HAT  = 4,
    INST_LO_TOM  = 5,
    INST_COWBELL = 6,
    INST_RIM_ZAP = 7
};

enum {
    AUDIO_UNKNOWN  = 0,
    AUDIO_LIVE_PCM = 1,
    AUDIO_UNAVAIL  = 2
};

/* =========================================================================
 * Instrument Metadata, Pad Bank Definitions & Static LUTs
 * ========================================================================= */

static const char *const vd_inst_names[VD_INSTS] = {
    "KICK 808",
    "SNARE 909",
    "CLAP",
    "CL HAT",
    "OP HAT",
    "LO TOM",
    "COWBELL",
    "RIM/ZAP"
};

static const unsigned vd_inst_colors[VD_INSTS] = {
    0xef4444u, /* KICK 808  : TR-808 Crimson */
    0xf97316u, /* SNARE 909 : Electric Orange */
    0xf59e0bu, /* CLAP      : Warm Gold */
    0x22c55eu, /* CL HAT    : Acid Lime */
    0x14b8a6u, /* OP HAT    : Bright Teal */
    0x38bdf8u, /* LO TOM    : Sky Cyan */
    0xa855f7u, /* COWBELL   : Vivid Violet */
    0xec4899u  /* RIM/ZAP   : Hot Magenta */
};

static const unsigned vd_beat_colors[4] = {
    0xef4444u, /* Beat 1: Red */
    0xf97316u, /* Beat 2: Orange */
    0xeab308u, /* Beat 3: Yellow */
    0xe2e8f0u  /* Beat 4: White */
};

static const char *const vd_preset_names[VD_PRESETS] = {
    "HIP-HOP 808",
    "HOUSE 909",
    "BREAKBEAT",
    "ELECTRO FUNK"
};

static const char *const vd_preset_btn[VD_PRESETS] = {
    "1 HIP-HOP 808",
    "2 HOUSE 909",
    "3 BREAKBEAT",
    "4 ELECTRO"
};

typedef struct {
    unsigned char inst;      /* 0..7 parent drum instrument */
    unsigned char variant;   /* 0=main 808/909 voice, 1=tuned/ghost/FX variant */
    signed char pitch_off;   /* Semitone shift added to track tune */
    unsigned char base_vel;  /* Default trigger velocity (1..127) */
    const char *line1;       /* Pad label line 1 */
    const char *line2;       /* Pad label line 2 */
    const char *key_hint;    /* Keyboard legend */
} PadDef;

static const PadDef vd_pads[VD_PADS] = {
    /* Row 0 & Row 1: Main 808/909 Kit (Pads 01..08, Keys 1..8) */
    { INST_KICK,    0,  0, 122, "KICK",  "808",   "1"  },
    { INST_SNARE,   0,  0, 120, "SNARE", "909",   "2"  },
    { INST_CLAP,    0,  0, 118, "HAND",  "CLAP",  "3"  },
    { INST_CL_HAT,  0,  0, 112, "CL",    "HAT",   "4"  },
    { INST_OP_HAT,  0,  0, 114, "OP",    "HAT",   "5"  },
    { INST_LO_TOM,  0,  0, 118, "LO",    "TOM",   "6"  },
    { INST_COWBELL, 0,  0, 114, "808",   "COWBL", "7"  },
    { INST_RIM_ZAP, 0,  0, 116, "RIM/",  "ZAP",   "8"  },
    /* Row 2 & Row 3: Ghost / Tuned / FX MPC Bank (Pads 09..16, Shift+1..8) */
    { INST_KICK,    1, -4, 126, "SUB",   "BOOM",  "S1" },
    { INST_SNARE,   1,  2,  70, "GHOST", "SNARE", "S2" },
    { INST_CLAP,    1,  3,  94, "TIGHT", "CLAP",  "S3" },
    { INST_CL_HAT,  1,  2,  66, "SOFT",  "HAT",   "S4" },
    { INST_OP_HAT,  1,  1,  96, "HALF",  "OHAT",  "S5" },
    { INST_LO_TOM,  0,  7, 118, "HI",    "TOM",   "S6" },
    { INST_COWBELL, 0,  5, 112, "HI",    "COWBL", "S7" },
    { INST_RIM_ZAP, 1,  0, 124, "LASER", "ZAP",   "S8" }
};

/* Kernel vibe_audio_synth() fallback tone mapping per drum instrument */
typedef struct {
    unsigned char wave; /* 0=sine, 1=square, 2=saw, 3=chime */
    unsigned short freq_hz;
    unsigned short ms;
} SynthDrumPatch;

static const SynthDrumPatch vd_hw_synth[VD_INSTS] = {
    { 0u,   62u,  95u }, /* KICK 808  */
    { 1u,  215u,  58u }, /* SNARE 909 */
    { 3u,  940u,  50u }, /* CLAP      */
    { 1u, 3800u,  22u }, /* CL HAT    */
    { 3u, 3200u, 115u }, /* OP HAT    */
    { 0u,  112u, 110u }, /* LO TOM    */
    { 1u,  540u,  75u }, /* COWBELL   */
    { 2u,  880u,  48u }  /* RIM/ZAP   */
};

/* Q10 semitone pitch multipliers: round(1024 * 2^(s/12)) for s = -12..+12 */
static const unsigned short vd_semi_q10[25] = {
     512u,  542u,  575u,  609u,  645u,  683u,  724u,  767u,
     813u,  861u,  912u,  967u, 1024u, 1085u, 1149u, 1218u,
    1290u, 1367u, 1448u, 1534u, 1625u, 1722u, 1825u, 1933u,
    2048u
};

/* 4 Classic Beat Presets: cell values 0=off, 1=ghost, 2=normal, 3=accent */
typedef struct {
    int bpm;
    int swing;
    signed char tune[VD_INSTS];
    unsigned char decay[VD_INSTS];
    unsigned char level[VD_INSTS];
    signed char pan[VD_INSTS];
    unsigned char steps[VD_INSTS][VD_STEPS];
} BeatPreset;

static const BeatPreset vd_presets[VD_PRESETS] = {
    /* 0: HIP-HOP 808 (92 BPM, 58% Swing) */
    {
        92, 58,
        {  0,  0,  0,  0,  0, -2,  0,  0 },
        { 115, 95, 100, 85, 105, 100, 95, 90 },
        { 100, 92,  76, 72,  76,  86, 68, 74 },
        {   0, -4,  14, -22, 22, -16, 26, -12 },
        {
            { 3,0,0,0, 0,0,2,0, 0,2,3,0, 0,0,1,0 }, /* KICK 808  */
            { 0,0,0,0, 3,0,0,1, 0,0,0,0, 3,0,0,0 }, /* SNARE 909 */
            { 0,0,0,0, 2,0,0,0, 0,0,0,0, 2,0,0,1 }, /* CLAP      */
            { 2,1,2,1, 2,1,2,2, 2,1,2,1, 2,1,2,1 }, /* CL HAT    */
            { 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,2,0 }, /* OP HAT    */
            { 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,0,0,2 }, /* LO TOM    */
            { 0,0,1,0, 0,0,0,0, 0,0,1,0, 0,0,0,0 }, /* COWBELL   */
            { 0,0,0,1, 0,0,0,0, 0,0,0,1, 0,0,0,0 }  /* RIM/ZAP   */
        }
    },
    /* 1: HOUSE 909 (124 BPM, 54% Swing) */
    {
        124, 54,
        {  2,  1,  1,  2,  1,  0,  0,  2 },
        {  88, 92, 108, 75, 115, 95, 88, 85 },
        { 100, 82,  92, 74,  84, 80, 62, 72 },
        {   0,  4,  18, -24, 24, -18, 22, -15 },
        {
            { 3,0,0,0, 3,0,0,0, 3,0,0,0, 3,0,0,0 }, /* KICK 808  */
            { 0,0,0,0, 2,0,0,0, 0,0,0,0, 2,0,0,1 }, /* SNARE 909 */
            { 0,0,0,0, 3,0,0,0, 0,0,0,0, 3,0,0,0 }, /* CLAP      */
            { 1,0,2,1, 1,0,2,1, 1,0,2,1, 1,0,2,1 }, /* CL HAT    */
            { 0,0,3,0, 0,0,3,0, 0,0,3,0, 0,0,3,0 }, /* OP HAT    */
            { 0,0,0,2, 0,0,0,0, 0,0,0,0, 0,0,2,0 }, /* LO TOM    */
            { 0,0,0,0, 0,0,0,1, 0,0,0,0, 0,1,0,0 }, /* COWBELL   */
            { 0,1,0,0, 0,0,0,0, 0,1,0,0, 0,0,0,2 }  /* RIM/ZAP   */
        }
    },
    /* 2: BREAKBEAT (132 BPM, 56% Swing) */
    {
        132, 56,
        {  1,  2,  0,  1,  0, -1,  1,  0 },
        {  82, 102, 85, 78, 96, 92, 85, 82 },
        {  98, 96,  72, 78, 76, 86, 74, 78 },
        {   0, -3,  15, -20, 20, -18, 25, -14 },
        {
            { 3,0,2,0, 0,0,0,0, 0,0,3,2, 0,0,0,0 }, /* KICK 808  */
            { 0,0,0,0, 3,0,0,1, 0,1,0,0, 3,0,0,1 }, /* SNARE 909 */
            { 0,0,0,0, 2,0,0,0, 0,0,0,0, 2,0,0,0 }, /* CLAP      */
            { 2,0,2,0, 2,0,2,0, 2,0,2,0, 2,0,2,0 }, /* CL HAT    */
            { 0,0,0,0, 0,0,2,0, 0,0,0,0, 0,0,2,0 }, /* OP HAT    */
            { 0,0,0,0, 0,0,0,0, 0,0,0,0, 0,2,0,2 }, /* LO TOM    */
            { 2,0,0,1, 0,0,2,0, 0,0,0,1, 0,0,0,0 }, /* COWBELL   */
            { 0,0,0,2, 0,0,0,0, 0,2,0,0, 0,0,0,0 }  /* RIM/ZAP   */
        }
    },
    /* 3: ELECTRO FUNK (116 BPM, 52% Swing) */
    {
        116, 52,
        { -1,  0,  2,  0,  1,  2,  0, -2 },
        { 122, 95, 110, 72, 95, 108, 105, 115 },
        { 100, 90,  88, 76, 72,  88,  86,  84 },
        {   0,  0,  16, -26, 26, -22, 24, -18 },
        {
            { 3,0,0,0, 0,0,3,0, 0,0,2,0, 0,0,2,0 }, /* KICK 808  */
            { 0,0,0,0, 3,0,0,0, 0,0,0,0, 3,0,0,0 }, /* SNARE 909 */
            { 0,0,0,0, 3,0,0,0, 0,0,0,0, 3,0,1,0 }, /* CLAP      */
            { 2,2,1,2, 2,2,1,2, 2,2,1,2, 2,2,2,2 }, /* CL HAT    */
            { 0,0,2,0, 0,0,0,0, 0,0,2,0, 0,0,0,0 }, /* OP HAT    */
            { 0,0,0,0, 0,0,0,2, 0,0,0,0, 0,0,2,3 }, /* LO TOM    */
            { 3,0,2,0, 0,2,0,2, 3,0,2,0, 0,2,0,0 }, /* COWBELL   */
            { 0,0,0,2, 0,0,0,0, 0,0,0,3, 0,0,0,2 }  /* RIM/ZAP   */
        }
    }
};

/* =========================================================================
 * Runtime DSP & Studio State
 * ========================================================================= */

typedef struct {
    int tune;    /* -12..+12 semitones */
    int decay;   /*  20..150 percent */
    int level;   /*   0..100 percent */
    int pan;     /* -50..+50 (L..R) */
    int muted;   /*   0 or 1 */
    int solo;    /*   0 or 1 */
} DrumTrack;

typedef struct {
    int active;
    int inst;
    int variant;
    int choked;
    unsigned sample_idx;
    unsigned max_len;
    int pitch_q10;
    int decay_pct;
    int gain_l;  /* 0..256 */
    int gain_r;  /* 0..256 */
    unsigned ph0, ph1, ph2, ph3, ph4, ph5;
    unsigned rng;
    int env_amp;   /* Q16: 0..65536 */
    int env_pitch; /* Q16: 0..65536 */
    int env_sub;   /* Q16: 0..65536 */
    int lp1, lp2, lp3;
} DrumVoice;

typedef struct {
    DrumTrack track[VD_INSTS];
    unsigned char pattern[VD_INSTS][VD_STEPS]; /* 0=off, 1=ghost, 2=normal, 3=accent */
    DrumVoice voices[VD_MAX_VOICES];

    int bpm;            /* 70..180 */
    int swing;          /* 50..70 (%) */
    int master_vol;     /* 0..100 */
    int preset_idx;     /* 0..3 */
    int sel_inst;       /* 0..7 */
    int playing;        /* 0 or 1 */
    int recording;      /* 0 or 1: live MPC pad overdub into step matrix */
    int cur_step;       /* 0..15 */
    int last_vel;       /* 1..127 last triggered pad velocity */
    int last_pad;       /* 0..15 last triggered pad */

    unsigned play_sample;
    unsigned play_frac;
    unsigned loop_samples;
    unsigned step_start[VD_STEPS];
    unsigned rng_state;

    /* Live VIBE_AUDIO bridge state */
    int audio_mode;     /* AUDIO_UNKNOWN / AUDIO_LIVE_PCM / AUDIO_UNAVAIL */
    int audio_muted;    /* Local live audio output toggle */
    int hw_synth_layer; /* Optional vibe_audio_synth() accent reinforcement */
    unsigned synth_rr;  /* Round-robin synth voice 0..3 */
    unsigned pcm_pushed;

    /* Visual animations & metering */
    int pad_flash[VD_PADS];   /* 0..255 decaying hit glow */
    int pad_vel[VD_PADS];     /* 0..127 last hit velocity per pad */
    int row_flash[VD_INSTS];  /* 0..255 decaying track LED */
    int step_flash[VD_STEPS]; /* 0..255 */

    short scope_l[VD_SCOPE_LEN];
    short scope_r[VD_SCOPE_LEN];
    unsigned scope_wr;
    int vu_l, vu_r;           /* 0..1000 smooth level */
    int hold_l, hold_r;       /* 0..1000 peak hold */
    int hold_ms_l, hold_ms_r;

    /* Status toast & top-right badge */
    char toast[96];
    int toast_ms;
    char badge[24];
    int badge_ms;
} VibeDrumsState;

static VibeDrumsState g_vd;
static short g_sin_lut[256];
static short g_live_pcm[VD_LIVE_CHUNK_MAX * 2u];
static unsigned char *g_wav_u8 = (unsigned char *)0;
static int *g_mix_acc = (int *)0;

/* =========================================================================
 * Freestanding String & Formatting Helpers
 * ========================================================================= */

static void vd_scat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 1) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len + i < cap - 1) {
        dst[len + i] = src[i];
        ++i;
    }
    dst[len + i] = 0;
}

static void vd_scat_int(char *dst, int cap, long val) {
    char num[24];
    ag_int_str(num, val);
    vd_scat(dst, cap, num);
}

static void vd_set_toast(const char *msg, int ms) {
    ag_scpy(g_vd.toast, msg, (int)sizeof(g_vd.toast));
    g_vd.toast_ms = ms;
}

static void vd_set_badge(const char *msg, int ms) {
    ag_scpy(g_vd.badge, msg, (int)sizeof(g_vd.badge));
    g_vd.badge_ms = ms;
}

static unsigned vd_next_rng(unsigned *st) {
    unsigned x = *st;
    if (!x) x = 0x9e3779b9u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *st = x;
    return x;
}

/* =========================================================================
 * Pure-Integer 808/909 Drum Kit Synthesis DSP Engine
 * ========================================================================= */

static void vd_init_tables(void) {
    for (int i = 0; i < 256; ++i) {
        int deg_x16 = (i * 360 * 16) / 256;
        int d0 = deg_x16 >> 4;
        int frac = deg_x16 & 15;
        int s0 = ag_sin256(d0);
        int s1 = ag_sin256(d0 + 1);
        int interp = s0 * (16 - frac) + s1 * frac; /* -4096..+4096 */
        g_sin_lut[i] = (short)ag_clamp(interp * 4, -16384, 16384);
    }
}

static inline int vd_sin_ph(unsigned ph) {
    unsigned idx = (ph >> 24) & 255u;
    unsigned frac = (ph >> 16) & 255u;
    int s0 = (int)g_sin_lut[idx];
    int s1 = (int)g_sin_lut[(idx + 1u) & 255u];
    return s0 + (((s1 - s0) * (int)frac) >> 8);
}

static inline unsigned vd_hz_q4_inc(unsigned hz_q4) {
    /* Phase increment for frequency given in Hz * 16 */
    if (hz_q4 > 124000u) hz_q4 = 124000u; /* Clamp safely below Nyquist */
    return (unsigned)(((unsigned long long)hz_q4 << 28) / (unsigned long long)VD_SAMPLE_RATE);
}

static inline int vd_env_decay(int env, int k_q16) {
    if (env <= 0) return 0;
    if (k_q16 < 4) k_q16 = 4;
    int d = (int)(((long long)env * (long long)k_q16) >> 16);
    if (d < 1) d = 1;
    env -= d;
    return env > 0 ? env : 0;
}

static inline short vd_softclip_s16(int x) {
    int s = x < 0 ? -x : x;
    if (s <= 22000) return (short)x;
    int over = s - 22000;
    int comp = 22000 + (int)(((long long)over * 10000LL) / (long long)(over + 10000));
    if (comp > 32700) comp = 32700;
    return (short)(x < 0 ? -comp : comp);
}

static inline int vd_semi_mul_q10(int semitones) {
    semitones = ag_clamp(semitones, -12, 12);
    return (int)vd_semi_q10[semitones + 12];
}

static unsigned vd_calc_loop_samples(int bpm) {
    bpm = ag_clamp(bpm, VD_BPM_MIN, VD_BPM_MAX);
    /* 16 sixteenth notes = 4 quarter-note beats = 240 / BPM seconds */
    unsigned samples = (unsigned)(((unsigned long long)VD_SAMPLE_RATE * 240ULL) /
                                  (unsigned long long)bpm);
    if (samples < 4096u) samples = 4096u;
    if (samples > VD_MAX_WAV_SAMPLES) samples = VD_MAX_WAV_SAMPLES;
    return samples;
}

static void vd_recalc_timing(int preserve_phase) {
    unsigned old_loop = g_vd.loop_samples;
    unsigned new_loop = vd_calc_loop_samples(g_vd.bpm);
    int sw = ag_clamp(g_vd.swing, VD_SWING_MIN, VD_SWING_MAX);

    for (int s = 0; s < VD_STEPS; ++s) {
        int pair = s >> 1;
        unsigned p0 = (unsigned)(((unsigned long long)pair * new_loop) / 8ULL);
        unsigned p1 = (unsigned)(((unsigned long long)(pair + 1) * new_loop) / 8ULL);
        unsigned plen = p1 - p0;
        if ((s & 1) == 0) {
            g_vd.step_start[s] = p0;
        } else {
            unsigned off = (unsigned)(((unsigned long long)plen * (unsigned)sw) / 100ULL);
            if (off < 1u) off = 1u;
            if (off >= plen) off = plen - 1u;
            g_vd.step_start[s] = p0 + off;
        }
    }

    g_vd.loop_samples = new_loop;
    if (preserve_phase && old_loop > 0u) {
        g_vd.play_sample = (unsigned)(((unsigned long long)g_vd.play_sample * new_loop) /
                                      (unsigned long long)old_loop);
        if (g_vd.play_sample >= new_loop) g_vd.play_sample = 0u;
    } else if (g_vd.play_sample >= new_loop) {
        g_vd.play_sample = 0u;
    }
}

static int vd_track_audible(int inst) {
    if (inst < 0 || inst >= VD_INSTS) return 0;
    int any_solo = 0;
    for (int i = 0; i < VD_INSTS; ++i) {
        if (g_vd.track[i].solo) { any_solo = 1; break; }
    }
    if (any_solo) return g_vd.track[inst].solo ? 1 : 0;
    return g_vd.track[inst].muted ? 0 : 1;
}

/* Trigger a single drum voice inside a given voice pool */
static void vd_spawn_voice(DrumVoice *pool, int pool_n, int inst, int variant,
                           int vel, int pitch_off, unsigned seed) {
    if (inst < 0 || inst >= VD_INSTS) return;
    vel = ag_clamp(vel, 1, 127);

    /* Classic TR-808/909 Hi-Hat Choke: Closed Hat cuts active Open Hats */
    if (inst == INST_CL_HAT) {
        for (int i = 0; i < pool_n; ++i) {
            if (pool[i].active && pool[i].inst == INST_OP_HAT) {
                pool[i].choked = 1;
            }
        }
    }

    /* Pick free slot or steal the oldest / quietest voice */
    int slot = -1;
    for (int i = 0; i < pool_n; ++i) {
        if (!pool[i].active) { slot = i; break; }
    }
    if (slot < 0) {
        int lowest_env = 0x7fffffff;
        slot = 0;
        for (int i = 0; i < pool_n; ++i) {
            if (pool[i].env_amp < lowest_env) {
                lowest_env = pool[i].env_amp;
                slot = i;
            }
        }
    }

    const DrumTrack *tr = &g_vd.track[inst];
    int semi = ag_clamp(tr->tune + pitch_off, -12, 12);
    int decay_pct = ag_clamp(tr->decay, 20, 150);
    int lvl = ag_clamp(tr->level, 0, 100);
    int pan = ag_clamp(tr->pan, -50, 50);

    /* Stereo pan gains (0..256): center = 200/200, hard L/R = 256/64 */
    int base_g = (vel * lvl * 256) / (127 * 100);
    int pan_l = 200 - (pan * 2); /* 300..100 */
    int pan_r = 200 + (pan * 2); /* 100..300 */
    int gl = (base_g * pan_l) / 200;
    int gr = (base_g * pan_r) / 200;

    DrumVoice *v = &pool[slot];
    vu_memset(v, 0, sizeof(*v));
    v->active = 1;
    v->inst = inst;
    v->variant = variant ? 1 : 0;
    v->choked = 0;
    v->sample_idx = 0u;
    v->pitch_q10 = vd_semi_mul_q10(semi);
    v->decay_pct = decay_pct;
    v->gain_l = ag_clamp(gl, 0, 320);
    v->gain_r = ag_clamp(gr, 0, 320);
    v->rng = seed ? seed : (0x27d4eb2du ^ (unsigned)(inst * 4099 + vel * 131));
    v->env_amp = 65536;
    v->env_pitch = 65536;
    v->env_sub = 65536;

    /* Per-instrument safety maximum duration (samples at 16 kHz) */
    static const unsigned base_max[VD_INSTS] = {
        11200u, /* KICK 808  : up to 700 ms */
         6400u, /* SNARE 909 : up to 400 ms */
         7200u, /* CLAP      : up to 450 ms */
         2400u, /* CL HAT    : up to 150 ms */
         9600u, /* OP HAT    : up to 600 ms */
         8000u, /* LO TOM    : up to 500 ms */
         6400u, /* COWBELL   : up to 400 ms */
         4800u  /* RIM/ZAP   : up to 300 ms */
    };
    v->max_len = (base_max[inst] * (unsigned)decay_pct) / 100u;
    if (v->max_len < 640u) v->max_len = 640u;
}

/* Render one mono sample (-16384..+16384) of an active 808/909 drum voice */
static int vd_render_voice_sample(DrumVoice *v) {
    if (!v->active) return 0;

    unsigned n = v->sample_idx;
    if (n >= v->max_len || v->env_amp <= 16) {
        v->active = 0;
        return 0;
    }

    int dcy = v->decay_pct;
    int pq = v->pitch_q10;
    int out = 0;

    switch (v->inst) {
    case INST_KICK: {
        /* TR-808 Bass Drum: fast exponential pitch dive + warm sub sine + click */
        int base_hz = v->variant ? 40 : 52;
        int sweep_hz = v->variant ? 115 : 155;
        int cur_hz_q4 = (base_hz << 4) + ((sweep_hz * (v->env_pitch >> 4)) >> 8);
        cur_hz_q4 = (cur_hz_q4 * pq) >> 10;
        v->ph0 += vd_hz_q4_inc((unsigned)ag_max(cur_hz_q4, 320));

        int body = vd_sin_ph(v->ph0);
        /* Warm 2nd-harmonic saturation during initial punch */
        int warm = (vd_sin_ph(v->ph0 << 1) * (v->env_pitch >> 8)) >> 11;
        int click = 0;
        if (n < 48u) {
            /* Crisp 3 ms beater attack click */
            int c_env = (int)(48u - n) * 260;
            click = ((vd_sin_ph(v->ph0 * 3u) >> 1) * c_env) >> 14;
        }
        int sig = ((body * 5) >> 2) + warm + click;
        sig = ag_clamp(sig, -22000, 22000);

        int env = v->env_amp;
        if (n < 16u) env = (env * (int)(n + 1u)) >> 4; /* 1 ms de-click */
        out = (int)(((long long)sig * (long long)env) >> 16);

        v->env_pitch = vd_env_decay(v->env_pitch, v->variant ? 310 : 390);
        int k_amp = ((v->variant ? 16 : 26) * 100) / dcy;
        v->env_amp = vd_env_decay(v->env_amp, k_amp);
        break;
    }

    case INST_SNARE: {
        /* TR-909 Snare: dual pitched shell oscillators + band-passed wire noise */
        int f1_q4 = ((188 << 4) + ((78 * (v->env_pitch >> 4)) >> 8));
        int f2_q4 = ((332 << 4) + ((95 * (v->env_pitch >> 4)) >> 8));
        f1_q4 = (f1_q4 * pq) >> 10;
        f2_q4 = (f2_q4 * pq) >> 10;
        v->ph0 += vd_hz_q4_inc((unsigned)ag_max(f1_q4, 480));
        v->ph1 += vd_hz_q4_inc((unsigned)ag_max(f2_q4, 640));

        int tone = (vd_sin_ph(v->ph0) * 3 + vd_sin_ph(v->ph1) * 2) >> 2;
        int tone_s = (int)(((long long)tone * (long long)v->env_sub) >> 16);

        int noise = (int)((vd_next_rng(&v->rng) >> 17) & 32767u) - 16384;
        /* HP (~850 Hz) into LP (~5600 Hz) for crisp 909 snare wires */
        v->lp1 += ((noise - v->lp1) * 76) >> 8;
        int hp = noise - v->lp1;
        v->lp2 += ((hp - v->lp2) * 208) >> 8;
        int wire_s = (int)(((long long)v->lp2 * (long long)v->env_amp) >> 16);

        out = ((tone_s * 145) >> 8) + ((wire_s * 185) >> 8);
        out = ag_clamp(out, -20000, 20000);

        v->env_pitch = vd_env_decay(v->env_pitch, 430);
        v->env_sub = vd_env_decay(v->env_sub, (125 * 100) / dcy);
        int k_wire = ((v->variant ? 145 : 70) * 100) / dcy;
        v->env_amp = vd_env_decay(v->env_amp, k_wire);
        break;
    }

    case INST_CLAP: {
        /* TR-808 Handclap: 4 staggered rapid noise bursts + band-passed reverb tail */
        int noise = (int)((vd_next_rng(&v->rng) >> 17) & 32767u) - 16384;
        /* Band-pass (~900..2900 Hz) */
        v->lp1 += ((noise - v->lp1) * 84) >> 8;
        int hp = noise - v->lp1;
        v->lp2 += ((hp - v->lp2) * 140) >> 8;
        int bp = v->lp2;

        /* Subtle 1250 Hz resonant woody clap body */
        int cf_q4 = (1250 * 16 * pq) >> 10;
        v->ph0 += vd_hz_q4_inc((unsigned)ag_max(cf_q4, 1600));
        int clap_sig = bp + (vd_sin_ph(v->ph0) >> 3);

        unsigned gap = v->variant ? 112u : 156u; /* 7 ms or ~9.8 ms burst spacing */
        int env = 0;
        if (n < gap * 3u) {
            unsigned tap = n / gap;       /* 0, 1, 2 */
            unsigned pos = n - tap * gap;
            int lin = 65536 - (int)((pos * 65536u) / gap);
            int shaped = (int)(((long long)lin * (long long)lin) >> 16);
            int tap_scale = 180 + (int)tap * 36; /* Builds across the 3 flams */
            env = (shaped * tap_scale) >> 8;
        } else {
            env = v->env_amp;
            int k_tail = ((v->variant ? 135 : 58) * 100) / dcy;
            v->env_amp = vd_env_decay(v->env_amp, k_tail);
        }

        out = (int)(((long long)clap_sig * (long long)env * 3LL) >> 17);
        out = ag_clamp(out, -20000, 20000);
        break;
    }

    case INST_CL_HAT:
    case INST_OP_HAT: {
        /* TR-808 6-Oscillator Inharmonic Metallic Square Cluster + High-Pass Air */
        static const unsigned short cl_hz[6] = { 205u, 304u, 369u, 522u, 540u, 800u };
        static const unsigned short op_hz[6] = { 218u, 324u, 392u, 554u, 578u, 848u };
        const unsigned short *f = (v->inst == INST_CL_HAT) ? cl_hz : op_hz;

        v->ph0 += vd_hz_q4_inc(((unsigned)f[0] * 16u * (unsigned)pq) >> 10);
        v->ph1 += vd_hz_q4_inc(((unsigned)f[1] * 16u * (unsigned)pq) >> 10);
        v->ph2 += vd_hz_q4_inc(((unsigned)f[2] * 16u * (unsigned)pq) >> 10);
        v->ph3 += vd_hz_q4_inc(((unsigned)f[3] * 16u * (unsigned)pq) >> 10);
        v->ph4 += vd_hz_q4_inc(((unsigned)f[4] * 16u * (unsigned)pq) >> 10);
        v->ph5 += vd_hz_q4_inc(((unsigned)f[5] * 16u * (unsigned)pq) >> 10);

        int metal = 0;
        metal += (v->ph0 & 0x80000000u) ? 2000 : -2000;
        metal += (v->ph1 & 0x80000000u) ? 2000 : -2000;
        metal += (v->ph2 & 0x80000000u) ? 2000 : -2000;
        metal += (v->ph3 & 0x80000000u) ? 2000 : -2000;
        metal += (v->ph4 & 0x80000000u) ? 2000 : -2000;
        metal += (v->ph5 & 0x80000000u) ? 2000 : -2000;
        /* TR-808 metallic XOR sidebands for authentic cymbal shimmer */
        metal += ((v->ph0 ^ v->ph3) & 0x80000000u) ? 2600 : -2600;
        metal += ((v->ph1 ^ v->ph5) & 0x80000000u) ? 2600 : -2600;

        int noise = (int)((vd_next_rng(&v->rng) >> 17) & 32767u) - 16384;
        int raw = ((metal * 165) >> 8) + ((noise * 120) >> 8);

        /* Steep 2-pole High-Pass (~4200 Hz) for sparkling hi-hat shimmer */
        v->lp1 += ((raw - v->lp1) * 124) >> 8;
        int hp1 = raw - v->lp1;
        v->lp2 += ((hp1 - v->lp2) * 124) >> 8;
        int hp2 = hp1 - v->lp2;

        out = (int)(((long long)hp2 * (long long)v->env_amp * 5LL) >> 18);
        out = ag_clamp(out, -18000, 18000);

        int k_hat;
        if (v->inst == INST_CL_HAT) {
            k_hat = ((v->variant ? 360 : 230) * 100) / dcy;
        } else if (v->choked) {
            k_hat = 1100; /* Rapid 3.7 ms smooth pedal choke */
        } else {
            k_hat = ((v->variant ? 95 : 30) * 100) / dcy;
        }
        v->env_amp = vd_env_decay(v->env_amp, k_hat);
        break;
    }

    case INST_LO_TOM: {
        /* TR-808 Analog Floor/Hi Tom: pitch-swept resonant sine + stick click */
        int cur_hz_q4 = (82 << 4) + ((118 * (v->env_pitch >> 4)) >> 8);
        cur_hz_q4 = (cur_hz_q4 * pq) >> 10;
        v->ph0 += vd_hz_q4_inc((unsigned)ag_max(cur_hz_q4, 480));

        int body = vd_sin_ph(v->ph0) + (vd_sin_ph(v->ph0 << 1) >> 3);
        int stick = 0;
        if (n < 36u) {
            int nz = (int)((vd_next_rng(&v->rng) >> 18) & 16383u) - 8192;
            stick = (nz * (int)(36u - n)) / 64;
        }
        int env = v->env_amp;
        if (n < 12u) env = (env * (int)(n + 1u)) / 12;
        out = (int)(((long long)(body + stick) * (long long)env) >> 16);
        out = ag_clamp(out, -20000, 20000);

        v->env_pitch = vd_env_decay(v->env_pitch, 145);
        v->env_amp = vd_env_decay(v->env_amp, (46 * 100) / dcy);
        break;
    }

    case INST_COWBELL: {
        /* Iconic TR-808 Dual-Square Cowbell: 540 Hz + 800 Hz through bandpass */
        unsigned inc0 = vd_hz_q4_inc(((540u * 16u) * (unsigned)pq) >> 10);
        unsigned inc1 = vd_hz_q4_inc(((800u * 16u) * (unsigned)pq) >> 10);
        v->ph0 += inc0;
        v->ph1 += inc1;

        int sq0 = (v->ph0 & 0x80000000u) ? 9000 : -9000;
        int sq1 = (v->ph1 & 0x80000000u) ? 7800 : -7800;
        int raw = sq0 + sq1;

        /* Band-pass (~520..1950 Hz) creates the signature hollow metallic clank */
        v->lp1 += ((raw - v->lp1) * 52) >> 8;
        int hp = raw - v->lp1;
        v->lp2 += ((hp - v->lp2) * 116) >> 8;

        int env = ((v->env_sub * 115) >> 8) + ((v->env_amp * 145) >> 8);
        out = (int)(((long long)v->lp2 * (long long)env * 3LL) >> 17);
        out = ag_clamp(out, -19000, 19000);

        v->env_sub = vd_env_decay(v->env_sub, 290);
        v->env_amp = vd_env_decay(v->env_amp, (54 * 100) / dcy);
        break;
    }

    case INST_RIM_ZAP:
    default: {
        if (!v->variant) {
            /* TR-808 Woody Rimshot: dual resonant click modes + wood impulse */
            unsigned inc0 = vd_hz_q4_inc(((468u * 16u) * (unsigned)pq) >> 10);
            unsigned inc1 = vd_hz_q4_inc(((1680u * 16u) * (unsigned)pq) >> 10);
            v->ph0 += inc0;
            v->ph1 += inc1;

            int ring = ((vd_sin_ph(v->ph0) * 3) >> 2) + vd_sin_ph(v->ph1);
            int tap = 0;
            if (n < 32u) {
                int nz = (int)((vd_next_rng(&v->rng) >> 17) & 32767u) - 16384;
                tap = (nz * (int)(32u - n)) >> 5;
            }
            int sig = ag_clamp(ring + tap, -20000, 20000);
            out = (int)(((long long)sig * (long long)v->env_amp) >> 16);
            v->env_amp = vd_env_decay(v->env_amp, (255 * 100) / dcy);
        } else {
            /* Pad 16: Electro Funk Laser Zap (swept saw+sine 1480 Hz -> 140 Hz) */
            int cur_hz_q4 = (140 << 4) + ((1340 * (v->env_pitch >> 4)) >> 8);
            cur_hz_q4 = (cur_hz_q4 * pq) >> 10;
            v->ph0 += vd_hz_q4_inc((unsigned)ag_max(cur_hz_q4, 640));

            int saw = (int)(v->ph0 >> 17) - 16384;
            int sine = vd_sin_ph(v->ph0);
            int sig = (saw + sine) >> 1;
            v->lp1 += ((sig - v->lp1) * 168) >> 8;
            out = (int)(((long long)v->lp1 * (long long)v->env_amp) >> 16);

            v->env_pitch = vd_env_decay(v->env_pitch, 92);
            v->env_amp = vd_env_decay(v->env_amp, (76 * 100) / dcy);
        }
        break;
    }
    }

    v->sample_idx = n + 1u;
    return out;
}

/* Optional/fallback hardware synth trigger via VIBE_AUDIO_SYNTH */
static void vd_fire_hw_synth(int inst, int vel, int pitch_off) {
    if (g_vd.audio_mode == AUDIO_UNAVAIL || g_vd.audio_muted) return;
    const SynthDrumPatch *sp = &vd_hw_synth[inst];
    int semi = ag_clamp(g_vd.track[inst].tune + pitch_off, -12, 12);
    unsigned freq = ((unsigned)sp->freq_hz * (unsigned)vd_semi_mul_q10(semi)) >> 10;
    freq = (unsigned)ag_clamp((int)freq, 40, 6000);
    unsigned vol = (unsigned)((vel * g_vd.master_vol * g_vd.track[inst].level) / (127 * 100));
    vol = (unsigned)ag_clamp((int)vol, 10, 95);
    unsigned voice = g_vd.synth_rr & 3u;
    g_vd.synth_rr = (g_vd.synth_rr + 1u) & 3u;
    long rc = vibe_audio_synth(voice, 4u, (unsigned)sp->wave, freq, vol, (unsigned)sp->ms);
    if (rc == -VIBE_ENOSYS) {
        g_vd.audio_mode = AUDIO_UNAVAIL;
    }
}

/* Trigger an MPC pad (0..15) interactively or from live step playback */
static void vd_trigger_pad(int pad, int vel, int from_user) {
    if (pad < 0 || pad >= VD_PADS) return;
    const PadDef *pd = &vd_pads[pad];
    int inst = (int)pd->inst;
    vel = ag_clamp(vel, 1, 127);

    unsigned seed = vd_next_rng(&g_vd.rng_state);
    vd_spawn_voice(g_vd.voices, VD_MAX_VOICES, inst, (int)pd->variant,
                   vel, (int)pd->pitch_off, seed);

    g_vd.pad_flash[pad] = 255;
    g_vd.pad_vel[pad] = vel;
    g_vd.row_flash[inst] = 255;
    g_vd.last_vel = vel;
    g_vd.last_pad = pad;

    if (from_user) {
        g_vd.sel_inst = inst;
        /* Live Pad Overdub into current step when REC + PLAY active */
        if (g_vd.recording && g_vd.playing) {
            unsigned char cell = (vel >= 118) ? 3u : ((vel <= 76) ? 1u : 2u);
            g_vd.pattern[inst][g_vd.cur_step] = cell;
        }
    }

    if (g_vd.hw_synth_layer) {
        vd_fire_hw_synth(inst, vel, (int)pd->pitch_off);
    }
}

/* Trigger all active instruments on sequencer step `step` (0..15) */
static void vd_trigger_seq_step(int step) {
    if (step < 0 || step >= VD_STEPS) return;
    g_vd.cur_step = step;
    g_vd.step_flash[step] = 255;

    for (int inst = 0; inst < VD_INSTS; ++inst) {
        unsigned char cell = g_vd.pattern[inst][step];
        if (!cell || !vd_track_audible(inst)) continue;

        int vel = (cell == 3u) ? 127 : ((cell == 1u) ? 64 : 104);
        int pad = (cell == 1u) ? (inst + 8) : inst; /* Ghost flashes Pad Bank B */
        int variant = (cell == 1u && inst != INST_LO_TOM && inst != INST_COWBELL &&
                       inst != INST_RIM_ZAP) ? 1 : 0;

        unsigned seed = vd_next_rng(&g_vd.rng_state);
        vd_spawn_voice(g_vd.voices, VD_MAX_VOICES, inst, variant, vel, 0, seed);

        g_vd.pad_flash[pad] = (cell == 3u) ? 255 : ((cell == 1u) ? 175 : 225);
        g_vd.pad_vel[pad] = vel;
        g_vd.row_flash[inst] = 255;

        if (g_vd.hw_synth_layer) {
            vd_fire_hw_synth(inst, vel, 0);
        }
    }
}

static int vd_any_voice_active(void) {
    for (int i = 0; i < VD_MAX_VOICES; ++i) {
        if (g_vd.voices[i].active) return 1;
    }
    return 0;
}

/* Advance real-time DSP by dt_ms, feed live scope/VU, push stereo PCM */
static void vd_step_live_audio(unsigned dt_ms) {
    if (dt_ms == 0u) return;
    if (dt_ms > 50u) dt_ms = 50u;

    unsigned long long acc = (unsigned long long)dt_ms * (unsigned long long)VD_SAMPLE_RATE +
                             (unsigned long long)g_vd.play_frac;
    unsigned frames = (unsigned)(acc / 1000ULL);
    g_vd.play_frac = (unsigned)(acc % 1000ULL);
    if (frames == 0u) return;
    if (frames > VD_LIVE_CHUNK_MAX) frames = VD_LIVE_CHUNK_MAX;

    int active_audio = g_vd.playing || vd_any_voice_active();
    int peak_l = 0, peak_r = 0;
    int mvol = ag_clamp(g_vd.master_vol, 0, 100);

    if (!active_audio) {
        /* Gently write silence into oscilloscope so trace settles flat */
        for (unsigned i = 0; i < frames; ++i) {
            g_vd.scope_l[g_vd.scope_wr] = 0;
            g_vd.scope_r[g_vd.scope_wr] = 0;
            g_vd.scope_wr = (g_vd.scope_wr + 1u) & (VD_SCOPE_LEN - 1u);
        }
    } else {
        int had_voice = 0;
        for (unsigned i = 0; i < frames; ++i) {
            if (g_vd.playing && g_vd.loop_samples > 0u) {
                /* Sample-accurate swing-timed step trigger */
                for (int s = 0; s < VD_STEPS; ++s) {
                    if (g_vd.play_sample == g_vd.step_start[s]) {
                        vd_trigger_seq_step(s);
                        break;
                    }
                }
                g_vd.play_sample++;
                if (g_vd.play_sample >= g_vd.loop_samples) {
                    g_vd.play_sample = 0u;
                }
            }

            int sum_l = 0, sum_r = 0;
            for (int vi = 0; vi < VD_MAX_VOICES; ++vi) {
                if (!g_vd.voices[vi].active) continue;
                had_voice = 1;
                int s = vd_render_voice_sample(&g_vd.voices[vi]);
                sum_l += (s * g_vd.voices[vi].gain_l) >> 8;
                sum_r += (s * g_vd.voices[vi].gain_r) >> 8;
            }

            sum_l = (sum_l * mvol * 3) / 200; /* 1.5x studio bus punch */
            sum_r = (sum_r * mvol * 3) / 200;

            short out_l = vd_softclip_s16(sum_l);
            short out_r = vd_softclip_s16(sum_r);

            g_live_pcm[i * 2u + 0u] = out_l;
            g_live_pcm[i * 2u + 1u] = out_r;

            g_vd.scope_l[g_vd.scope_wr] = out_l;
            g_vd.scope_r[g_vd.scope_wr] = out_r;
            g_vd.scope_wr = (g_vd.scope_wr + 1u) & (VD_SCOPE_LEN - 1u);

            int al = ag_abs((int)out_l);
            int ar = ag_abs((int)out_r);
            if (al > peak_l) peak_l = al;
            if (ar > peak_r) peak_r = ar;
        }

        if (had_voice && g_vd.audio_mode != AUDIO_UNAVAIL && !g_vd.audio_muted) {
            long rc = vibe_audio_pcm_push(g_live_pcm, frames, VD_SAMPLE_RATE, 1);
            if (rc == -VIBE_ENOSYS) {
                g_vd.audio_mode = AUDIO_UNAVAIL;
            } else if (rc > 0) {
                g_vd.audio_mode = AUDIO_LIVE_PCM;
                g_vd.pcm_pushed += (unsigned)rc;
            }
        }
    }

    /* Update smooth stereo VU meters & peak holds (0..1000 scale) */
    int tgt_l = ag_clamp((peak_l * 1000) / 31500, 0, 1000);
    int tgt_r = ag_clamp((peak_r * 1000) / 31500, 0, 1000);
    int fall = (int)dt_ms * 2;
    if (tgt_l >= g_vd.vu_l) g_vd.vu_l = tgt_l;
    else g_vd.vu_l = ag_max(0, g_vd.vu_l - fall);

    if (tgt_r >= g_vd.vu_r) g_vd.vu_r = tgt_r;
    else g_vd.vu_r = ag_max(0, g_vd.vu_r - fall);

    if (g_vd.vu_l >= g_vd.hold_l) {
        g_vd.hold_l = g_vd.vu_l;
        g_vd.hold_ms_l = 420;
    } else if (g_vd.hold_ms_l > 0) {
        g_vd.hold_ms_l = ag_max(0, g_vd.hold_ms_l - (int)dt_ms);
    } else {
        g_vd.hold_l = ag_max(g_vd.vu_l, g_vd.hold_l - (int)dt_ms);
    }

    if (g_vd.vu_r >= g_vd.hold_r) {
        g_vd.hold_r = g_vd.vu_r;
        g_vd.hold_ms_r = 420;
    } else if (g_vd.hold_ms_r > 0) {
        g_vd.hold_ms_r = ag_max(0, g_vd.hold_ms_r - (int)dt_ms);
    } else {
        g_vd.hold_r = ag_max(g_vd.vu_r, g_vd.hold_r - (int)dt_ms);
    }

    /* Decay pad & track LED flashes smoothly */
    int flash_step = (int)dt_ms * 2;
    for (int p = 0; p < VD_PADS; ++p) {
        if (g_vd.pad_flash[p] > 0) {
            g_vd.pad_flash[p] = ag_max(0, g_vd.pad_flash[p] - flash_step);
        }
    }
    for (int i = 0; i < VD_INSTS; ++i) {
        if (g_vd.row_flash[i] > 0) {
            g_vd.row_flash[i] = ag_max(0, g_vd.row_flash[i] - flash_step);
        }
    }
    for (int s = 0; s < VD_STEPS; ++s) {
        if (g_vd.step_flash[s] > 0) {
            g_vd.step_flash[s] = ag_max(0, g_vd.step_flash[s] - flash_step);
        }
    }
    if (g_vd.toast_ms > 0) g_vd.toast_ms = ag_max(0, g_vd.toast_ms - (int)dt_ms);
    if (g_vd.badge_ms > 0) g_vd.badge_ms = ag_max(0, g_vd.badge_ms - (int)dt_ms);
}

/* Offline full 16-step beat loop render into mono 8-bit unsigned PCM for WAV export.
 * Wraps decaying tails past bar end back into start of bar for seamless looping! */
static unsigned vd_render_loop_wav(void) {
    if (!g_wav_u8 || !g_mix_acc) return 0u;
    vd_recalc_timing(0);
    unsigned n_samples = g_vd.loop_samples;
    if (n_samples == 0u || n_samples > VD_MAX_WAV_SAMPLES) return 0u;

    for (unsigned i = 0; i < n_samples; ++i) g_mix_acc[i] = 0;

    DrumVoice off_voices[VD_MAX_VOICES];
    vu_memset(off_voices, 0, sizeof(off_voices));
    unsigned seed = 0x51a7c3d1u;

    /* Render 1 full bar + 4800-sample tail (300 ms) wrapped seamlessly into bar start */
    unsigned tail = 4800u;
    unsigned total_sim = n_samples + tail;

    for (unsigned i = 0; i < total_sim; ++i) {
        if (i < n_samples) {
            for (int s = 0; s < VD_STEPS; ++s) {
                if (i == g_vd.step_start[s]) {
                    for (int inst = 0; inst < VD_INSTS; ++inst) {
                        unsigned char cell = g_vd.pattern[inst][s];
                        if (!cell || !vd_track_audible(inst)) continue;
                        int vel = (cell == 3u) ? 127 : ((cell == 1u) ? 64 : 104);
                        int variant = (cell == 1u && inst != INST_LO_TOM &&
                                       inst != INST_COWBELL && inst != INST_RIM_ZAP) ? 1 : 0;
                        vd_spawn_voice(off_voices, VD_MAX_VOICES, inst, variant,
                                       vel, 0, vd_next_rng(&seed));
                    }
                    break;
                }
            }
        }

        int mono = 0;
        for (int vi = 0; vi < VD_MAX_VOICES; ++vi) {
            if (!off_voices[vi].active) continue;
            int smp = vd_render_voice_sample(&off_voices[vi]);
            int g_avg = (off_voices[vi].gain_l + off_voices[vi].gain_r) >> 1;
            mono += (smp * g_avg) >> 8;
        }

        unsigned dst = (i < n_samples) ? i : (i - n_samples);
        if (dst < n_samples) {
            g_mix_acc[dst] += mono;
        }
    }

    int mvol = ag_clamp(g_vd.master_vol, 0, 100);
    for (unsigned i = 0; i < n_samples; ++i) {
        int scaled = (g_mix_acc[i] * mvol * 3) / 200;
        short s16 = vd_softclip_s16(scaled);
        int u8v = 128 + ((int)s16 >> 8);
        g_wav_u8[i] = (unsigned char)ag_clamp(u8v, 0, 255);
    }
    return n_samples;
}

/* =========================================================================
 * Presets, Pattern Editing & File Export (WAV + BMP)
 * ========================================================================= */

static void vd_load_preset(int idx) {
    idx = ag_clamp(idx, 0, VD_PRESETS - 1);
    const BeatPreset *pr = &vd_presets[idx];
    g_vd.preset_idx = idx;
    g_vd.bpm = pr->bpm;
    g_vd.swing = pr->swing;

    for (int i = 0; i < VD_INSTS; ++i) {
        g_vd.track[i].tune = (int)pr->tune[i];
        g_vd.track[i].decay = (int)pr->decay[i];
        g_vd.track[i].level = (int)pr->level[i];
        g_vd.track[i].pan = (int)pr->pan[i];
        g_vd.track[i].muted = 0;
        g_vd.track[i].solo = 0;
        for (int s = 0; s < VD_STEPS; ++s) {
            g_vd.pattern[i][s] = pr->steps[i][s];
        }
    }

    vd_recalc_timing(0);

    char msg[80];
    ag_scpy(msg, "Loaded preset: ", (int)sizeof(msg));
    vd_scat(msg, (int)sizeof(msg), vd_preset_names[idx]);
    vd_scat(msg, (int)sizeof(msg), " (");
    vd_scat_int(msg, (int)sizeof(msg), g_vd.bpm);
    vd_scat(msg, (int)sizeof(msg), " BPM, ");
    vd_scat_int(msg, (int)sizeof(msg), g_vd.swing);
    vd_scat(msg, (int)sizeof(msg), "% SWG)");
    vd_set_toast(msg, 2200);
    vd_set_badge(vd_preset_names[idx], 1500);
}

static void vd_clear_pattern(void) {
    for (int i = 0; i < VD_INSTS; ++i) {
        for (int s = 0; s < VD_STEPS; ++s) g_vd.pattern[i][s] = 0u;
    }
    vd_set_toast("Cleared all 8x16 sequencer steps", 1800);
    vd_set_badge("CLEARED", 1200);
}

static void vd_randomize_groove(void) {
    /* Generate a musically cohesive procedural 808/909 groove */
    for (int i = 0; i < VD_INSTS; ++i) {
        for (int s = 0; s < VD_STEPS; ++s) g_vd.pattern[i][s] = 0u;
    }

    /* Kick anchors downbeat + syncopated hits */
    g_vd.pattern[INST_KICK][0] = 3u;
    for (int s = 2; s < VD_STEPS; ++s) {
        unsigned r = vd_next_rng(&g_vd.rng_state) & 15u;
        if ((s == 8 || s == 10) && r < 11u) g_vd.pattern[INST_KICK][s] = 3u;
        else if ((s & 1) == 0 && r < 4u) g_vd.pattern[INST_KICK][s] = 2u;
        else if (r == 0u) g_vd.pattern[INST_KICK][s] = 1u;
    }

    /* Snare & Clap anchor backbeats 4 and 12 + funky ghosts */
    g_vd.pattern[INST_SNARE][4] = 3u;
    g_vd.pattern[INST_SNARE][12] = 3u;
    if ((vd_next_rng(&g_vd.rng_state) & 3u) != 0u) {
        g_vd.pattern[INST_CLAP][4] = 2u;
        g_vd.pattern[INST_CLAP][12] = 2u;
    }
    for (int s = 0; s < VD_STEPS; ++s) {
        if (s != 4 && s != 12 && (vd_next_rng(&g_vd.rng_state) & 15u) < 2u) {
            g_vd.pattern[INST_SNARE][s] = 1u;
        }
    }

    /* Closed & Open Hats */
    int hat_mode = (int)(vd_next_rng(&g_vd.rng_state) & 1u);
    for (int s = 0; s < VD_STEPS; ++s) {
        if (hat_mode == 0) {
            g_vd.pattern[INST_CL_HAT][s] = (s & 1) ? 1u : 2u;
        } else if ((s & 1) == 0) {
            g_vd.pattern[INST_CL_HAT][s] = 2u;
        }
        if ((s == 2 || s == 6 || s == 10 || s == 14) &&
            (vd_next_rng(&g_vd.rng_state) & 3u) == 0u) {
            g_vd.pattern[INST_OP_HAT][s] = 2u;
        }
    }

    /* Accent percussion (Tom, Cowbell, Rim/Zap) */
    for (int inst = INST_LO_TOM; inst < VD_INSTS; ++inst) {
        for (int s = 0; s < VD_STEPS; ++s) {
            unsigned r = vd_next_rng(&g_vd.rng_state) & 15u;
            if (r == 0u) g_vd.pattern[inst][s] = 2u;
            else if (r == 1u) g_vd.pattern[inst][s] = 1u;
        }
    }

    vd_set_toast("Generated fresh procedural 808/909 groove", 1800);
    vd_set_badge("RANDOM BEAT", 1200);
}

static void vd_row_fill(int inst, int stride) {
    if (inst < 0 || inst >= VD_INSTS || stride <= 0) return;
    for (int s = 0; s < VD_STEPS; ++s) {
        g_vd.pattern[inst][s] = ((s % stride) == 0) ? ((s % 4 == 0) ? 3u : 2u) : 0u;
    }
    char msg[64];
    ag_scpy(msg, vd_inst_names[inst], (int)sizeof(msg));
    vd_scat(msg, (int)sizeof(msg), stride == 4 ? ": filled 4-on-floor" : ": filled 8th notes");
    vd_set_toast(msg, 1500);
}

static void vd_row_shift(int inst, int dir) {
    if (inst < 0 || inst >= VD_INSTS) return;
    unsigned char tmp[VD_STEPS];
    for (int s = 0; s < VD_STEPS; ++s) {
        int src = (s - dir + VD_STEPS) % VD_STEPS;
        tmp[s] = g_vd.pattern[inst][src];
    }
    for (int s = 0; s < VD_STEPS; ++s) g_vd.pattern[inst][s] = tmp[s];
}

static void vd_export_wav_interactive(void) {
    unsigned count = vd_render_loop_wav();
    if (count == 0u) {
        vd_set_toast("WAV export failed: synth buffer empty", 2200);
        vd_set_badge("WAV ERR", 1600);
        return;
    }

    char saved_path[64];
    ag_scpy(saved_path, "/home/user/drums.wav", (int)sizeof(saved_path));
    long rc = ag_save_wav_u8(saved_path, g_wav_u8, count, VD_SAMPLE_RATE);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(saved_path, "/home/user/drums-", (int)sizeof(saved_path));
            vd_scat_int(saved_path, (int)sizeof(saved_path), n);
            vd_scat(saved_path, (int)sizeof(saved_path), ".wav");
            rc = ag_save_wav_u8(saved_path, g_wav_u8, count, VD_SAMPLE_RATE);
            if (rc > 44 || rc != -VIBE_EEXIST) break;
        }
    }

    if (rc > 44) {
        char msg[96];
        ag_scpy(msg, "Saved 16kHz loop WAV -> ", (int)sizeof(msg));
        vd_scat(msg, (int)sizeof(msg), saved_path);
        vd_scat(msg, (int)sizeof(msg), " (");
        vd_scat_int(msg, (int)sizeof(msg), rc);
        vd_scat(msg, (int)sizeof(msg), " B)");
        vd_set_toast(msg, 2800);
        vd_set_badge("WAV SAVED", 1800);
    } else {
        vd_set_toast("WAV export failed (check /home/user)", 2400);
        vd_set_badge("WAV ERR", 1600);
    }
}

static void vd_export_bmp_interactive(void) {
    char saved_path[64];
    ag_scpy(saved_path, "/home/user/drums.bmp", (int)sizeof(saved_path));
    long rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(saved_path, "/home/user/drums-", (int)sizeof(saved_path));
            vd_scat_int(saved_path, (int)sizeof(saved_path), n);
            vd_scat(saved_path, (int)sizeof(saved_path), ".bmp");
            rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
            if (rc >= 54 || rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= 54) {
        char msg[96];
        ag_scpy(msg, "Saved studio snapshot -> ", (int)sizeof(msg));
        vd_scat(msg, (int)sizeof(msg), saved_path);
        vd_set_toast(msg, 2400);
        vd_set_badge("BMP SAVED", 1600);
    } else {
        vd_set_toast("BMP snapshot failed", 2200);
        vd_set_badge("BMP ERR", 1600);
    }
}

/* =========================================================================
 * Tactile MPC Studio UI Renderer (640 x 360)
 * ========================================================================= */

static int vd_step_x(int s) {
    return STEP_X0 + s * (STEP_W + STEP_GAP) + (s >> 2) * BEAT_EXTRA;
}

/* Crisp compact 1-character toggle button (for 11px Mute/Solo switches) */
static int vd_mini_toggle(int x, int y, int w, int h, char ch, int active,
                          unsigned accent, int clicked, int mx, int my) {
    unsigned bg = active ? ag_blend(AG_PANEL2, accent, 145) : AG_PANEL2;
    unsigned bd = active ? accent : AG_BORDER;
    unsigned fg = active ? 0xffffffu : AG_MUTED;
    ag_panel(x, y, w, h, bg, bd);
    ag_char(x + (w - 5) / 2, y + (h - 7) / 2, ch, fg, 1);
    return clicked && ag_hit(mx, my, x, y, w, h);
}

static void vd_draw_header_deck(int clicked, int mx, int my,
                                int *want_wav, int *want_bmp) {
    ag_panel(CTRL_X, HDR_Y, CTRL_W, HDR_H, AG_PANEL, AG_BORDER);

    /* Row 1 (y = 31): Transport, Edit & Export Actions */
    int y1 = HDR_Y + 4;
    if (ag_button(10, y1, 52, 18, g_vd.playing ? "PAUSE" : "PLAY",
                  g_vd.playing, g_vd.playing ? AG_OK : AG_WARN, clicked, mx, my)) {
        g_vd.playing = !g_vd.playing;
        if (g_vd.playing) {
            g_vd.play_sample = 0u;
            g_vd.play_frac = 0u;
            vd_set_toast("Sequencer PLAYING", 1200);
        } else {
            if (g_vd.audio_mode == AUDIO_LIVE_PCM) (void)vibe_audio_stop(3u);
            vd_set_toast("Sequencer PAUSED (Pads still live!)", 1500);
        }
    }

    if (ag_button(65, y1, 36, 18, "REC", g_vd.recording, AG_DANGER,
                  clicked, mx, my)) {
        g_vd.recording = !g_vd.recording;
        vd_set_toast(g_vd.recording
                     ? "REC ARMED: Hit pads during playback to overdub steps"
                     : "REC OFF", 2000);
    }

    if (ag_button(104, y1, 34, 18, "CLR", 0, AG_BORDER2, clicked, mx, my)) {
        vd_clear_pattern();
    }

    if (ag_button(141, y1, 34, 18, "RND", 0, AG_ACCENT2, clicked, mx, my)) {
        vd_randomize_groove();
    }

    if (ag_button(178, y1, 56, 18, "WAV [S]", 0, AG_ACCENT, clicked, mx, my)) {
        *want_wav = 1;
    }

    if (ag_button(237, y1, 36, 18, "BMP", 0, AG_ACCENT2, clicked, mx, my)) {
        *want_bmp = 1;
    }

    /* Live Audio Status & Synth+ Hybrid Toggle Pill */
    const char *aud_lbl = "AUDIO: SIM";
    unsigned aud_col = AG_MUTED;
    int aud_act = 0;
    if (g_vd.audio_mode == AUDIO_LIVE_PCM) {
        if (g_vd.audio_muted) {
            aud_lbl = "AUDIO: MUTED";
            aud_col = AG_WARN;
        } else if (g_vd.hw_synth_layer) {
            aud_lbl = "PCM+SYNTH ON";
            aud_col = AG_OK;
            aud_act = 1;
        } else {
            aud_lbl = "LIVE 16K PCM";
            aud_col = AG_OK;
            aud_act = 1;
        }
    } else if (g_vd.audio_mode == AUDIO_UNAVAIL) {
        aud_lbl = "DSP->WAV/SIM";
        aud_col = AG_ACCENT;
    }
    if (ag_button(276, y1, 134, 18, aud_lbl, aud_act, aud_col, clicked, mx, my)) {
        if (g_vd.audio_mode == AUDIO_LIVE_PCM) {
            if (!g_vd.audio_muted && !g_vd.hw_synth_layer) {
                g_vd.hw_synth_layer = 1;
                vd_set_toast("Live Audio: 16kHz PCM + Kernel Synth Layer ON", 1800);
            } else if (!g_vd.audio_muted) {
                g_vd.audio_muted = 1;
                g_vd.hw_synth_layer = 0;
                (void)vibe_audio_stop(0u);
                vd_set_toast("Live Audio MUTED (WAV export unaffected)", 1800);
            } else {
                g_vd.audio_muted = 0;
                vd_set_toast("Live Audio: 16kHz Stereo PCM ON", 1800);
            }
        } else {
            /* Re-probe kernel audio or preview kit kick */
            long info = vibe_audio_info();
            if (info >= 0) {
                g_vd.audio_mode = AUDIO_LIVE_PCM;
                vd_set_toast("Kernel VIBE_AUDIO detected: Live PCM ON", 1800);
            } else {
                vd_trigger_pad(0, 120, 1);
                vd_set_toast("VIBE_AUDIO unavailable (-ENOSYS): DSP Scope & WAV active", 2200);
            }
        }
    }

    /* Row 2 (y = 52): 4 Classic Beat Presets */
    int y2 = HDR_Y + 25;
    static const int px[VD_PRESETS] = { 10, 111, 210, 309 };
    static const int pw[VD_PRESETS] = { 98,  96,  96, 101 };
    static const unsigned pcol[VD_PRESETS] = {
        0xef4444u, 0x38bdf8u, 0x22c55eu, 0xa855f7u
    };
    for (int p = 0; p < VD_PRESETS; ++p) {
        if (ag_button(px[p], y2, pw[p], 18, vd_preset_btn[p],
                      g_vd.preset_idx == p, pcol[p], clicked, mx, my)) {
            vd_load_preset(p);
        }
    }

    /* Row 3 (y = 73): BPM (70..180), Swing (50..70%), Master Volume (0..100) */
    int y3 = HDR_Y + 46;
    if (ag_slider(10, y3, 144, 18, "BPM", &g_vd.bpm, VD_BPM_MIN, VD_BPM_MAX,
                  clicked, mx, my)) {
        vd_recalc_timing(1);
    }
    if (ag_slider(158, y3, 128, 18, "SWING%", &g_vd.swing, VD_SWING_MIN, VD_SWING_MAX,
                  clicked, mx, my)) {
        vd_recalc_timing(1);
    }
    (void)ag_slider(290, y3, 120, 18, "MASTER", &g_vd.master_vol, 0, 100,
                    clicked, mx, my);
}

static void vd_draw_stereo_scope(void) {
    ag_panel(SCOPE_X, HDR_Y, SCOPE_W, HDR_H, AG_PANEL, AG_BORDER);

    /* Header line inside scope panel */
    ag_text(SCOPE_X + 5, HDR_Y + 3, "STEREO SCOPE", AG_MUTED);
    ag_text(SCOPE_X + 94, HDR_Y + 3, "L", 0x38bdf8u);
    ag_text(SCOPE_X + 104, HDR_Y + 3, "R", 0xc084fcu);

    /* Active Step Counter (01/16) */
    char stbuf[10];
    int sn = g_vd.cur_step + 1;
    stbuf[0] = (char)('0' + (sn / 10));
    stbuf[1] = (char)('0' + (sn % 10));
    stbuf[2] = '/';
    stbuf[3] = '1';
    stbuf[4] = '6';
    stbuf[5] = 0;
    ag_text(SCOPE_X + 148, HDR_Y + 3, stbuf, g_vd.playing ? AG_OK : AG_MUTED);
    ag_text(SCOPE_X + 194, HDR_Y + 3, "VU", AG_MUTED);

    /* Oscilloscope CRT well */
    ag_panel(SCOPE_VX, SCOPE_VY, SCOPE_VW, SCOPE_VH, AG_WELL, AG_BORDER);

    int mid_l = SCOPE_VY + 13;
    int mid_r = SCOPE_VY + 38;
    int amp_h = 11;

    /* Subtle CRT graticule & stereo divider */
    ag_rect(SCOPE_VX + 1, SCOPE_VY + 25, SCOPE_VW - 2, 1, 0x1e293bu);
    for (int gx = SCOPE_VX + 31; gx < SCOPE_VX + SCOPE_VW - 2; gx += 31) {
        ag_rect(gx, SCOPE_VY + 1, 1, SCOPE_VH - 2, 0x151e2eu);
    }
    ag_rect(SCOPE_VX + 1, mid_l, SCOPE_VW - 2, 1, 0x172538u);
    ag_rect(SCOPE_VX + 1, mid_r, SCOPE_VW - 2, 1, 0x251738u);

    /* Find rising zero-crossing in recent ring buffer for rock-solid waveform lock */
    unsigned start = (g_vd.scope_wr + 2u) & (VD_SCOPE_LEN - 1u);
    unsigned best = start;
    for (unsigned k = 0; k < 64u; ++k) {
        unsigned i0 = (start + k) & (VD_SCOPE_LEN - 1u);
        unsigned i1 = (start + k + 1u) & (VD_SCOPE_LEN - 1u);
        int s0 = (int)g_vd.scope_l[i0] + (int)g_vd.scope_r[i0];
        int s1 = (int)g_vd.scope_l[i1] + (int)g_vd.scope_r[i1];
        if (s0 <= 0 && s1 > 0) { best = i1; break; }
    }

    int inner_w = SCOPE_VW - 4;
    int prev_yl = mid_l, prev_yr = mid_r;
    for (int x = 0; x < inner_w; ++x) {
        unsigned idx = (best + (unsigned)x) & (VD_SCOPE_LEN - 1u);
        int sl = (int)g_vd.scope_l[idx];
        int sr = (int)g_vd.scope_r[idx];
        int yl = mid_l - ((sl * amp_h) / 32768);
        int yr = mid_r - ((sr * amp_h) / 32768);
        yl = ag_clamp(yl, SCOPE_VY + 2, SCOPE_VY + 24);
        yr = ag_clamp(yr, SCOPE_VY + 27, SCOPE_VY + SCOPE_VH - 2);

        int px = SCOPE_VX + 2 + x;
        if (x > 0) {
            ag_line(px - 1, prev_yl, px, yl, 0x38bdf8u);
            ag_line(px - 1, prev_yr, px, yr, 0xc084fcu);
        } else {
            ag_px(px, yl, 0x38bdf8u);
            ag_px(px, yr, 0xc084fcu);
        }
        /* Subtle phosphor fill toward channel center */
        if (yl < mid_l) ag_px_a(px, yl + 1, 0x38bdf8u, 70);
        else if (yl > mid_l) ag_px_a(px, yl - 1, 0x38bdf8u, 70);
        if (yr < mid_r) ag_px_a(px, yr + 1, 0xc084fcu, 70);
        else if (yr > mid_r) ag_px_a(px, yr - 1, 0xc084fcu, 70);

        prev_yl = yl;
        prev_yr = yr;
    }

    /* Tiny channel badges */
    ag_text(SCOPE_VX + 3, SCOPE_VY + 3, "L", 0x38bdf8u);
    ag_text(SCOPE_VX + 3, SCOPE_VY + 28, "R", 0xc084fcu);

    /* Dual Stereo Segmented LED Peak VU Meters */
    int vu_x[2] = { SCOPE_VX + SCOPE_VW + 4, SCOPE_VX + SCOPE_VW + 13 };
    int vu_v[2] = { g_vd.vu_l, g_vd.vu_r };
    int vh_v[2] = { g_vd.hold_l, g_vd.hold_r };
    for (int ch = 0; ch < 2; ++ch) {
        ag_panel(vu_x[ch], SCOPE_VY, 8, SCOPE_VH, AG_WELL, AG_BORDER);
        int segs = 12;
        int lit = (vu_v[ch] * segs + 450) / 1000;
        int hold_seg = (vh_v[ch] * segs) / 1000;
        for (int s = 0; s < segs; ++s) {
            int sy = SCOPE_VY + SCOPE_VH - 4 - s * 4;
            unsigned col = (s >= 10) ? AG_DANGER : ((s >= 7) ? AG_WARN : AG_OK);
            if (s < lit) {
                ag_rect(vu_x[ch] + 1, sy, 6, 3, col);
            } else if (hold_seg > 0 && s == hold_seg - 1) {
                ag_rect(vu_x[ch] + 1, sy, 6, 2, 0xffffffu);
            } else {
                ag_rect(vu_x[ch] + 1, sy, 6, 3, 0x162030u);
            }
        }
    }
}

static void vd_draw_mpc_pads(int clicked, int mx, int my) {
    ag_panel(MPC_X, BODY_Y, MPC_W, BODY_H, AG_PANEL, AG_BORDER);

    /* Header bar */
    ag_text(MPC_X + 6, BODY_Y + 5, "MPC-16 VELOCITY PADS", AG_TEXT);
    char vbuf[16];
    ag_scpy(vbuf, "VEL ", (int)sizeof(vbuf));
    vd_scat_int(vbuf, (int)sizeof(vbuf), g_vd.last_vel);
    int vw = ag_slen(vbuf) * 6;
    ag_text(MPC_X + MPC_W - vw - 6, BODY_Y + 5, vbuf, AG_ACCENT);

    for (int p = 0; p < VD_PADS; ++p) {
        int col = p & 3;
        int row = p >> 2;
        int px = PAD_X0 + col * (PAD_SZ + PAD_GAP);
        int py = PAD_Y0 + row * (PAD_SZ + PAD_GAP);

        const PadDef *pd = &vd_pads[p];
        int inst = (int)pd->inst;
        unsigned ic = vd_inst_colors[inst];
        int flash = g_vd.pad_flash[p];
        int is_sel = (inst == g_vd.sel_inst && p < 8);
        int is_muted = !vd_track_audible(inst);

        /* Handle tactile pad click with vertical velocity sensitivity */
        if (clicked && ag_hit(mx, my, px, py, PAD_SZ, PAD_SZ)) {
            /* Clicking lower on the pad hits harder (real MPC rubber feel!) */
            int rel_y = ag_clamp(my - py, 0, PAD_SZ - 1);
            int delta = ((rel_y * 30) / PAD_SZ) - 10; /* -10..+20 */
            int vel = ag_clamp((int)pd->base_vel + delta, 40, 127);
            vd_trigger_pad(p, vel, 1);
            flash = g_vd.pad_flash[p];
        }

        /* Recessed dark MPC pad socket */
        ag_rect(px - 1, py - 1, PAD_SZ + 2, PAD_SZ + 2, AG_WELL);

        /* Rubber pad surface tinted by instrument + live hit flash bloom */
        unsigned base_bg = (p < 8) ? 0x1c2434u : 0x171d2bu;
        if (is_muted) base_bg = 0x131722u;
        unsigned pad_bg = ag_blend(base_bg, ic, is_muted ? 14 : (p < 8 ? 38 : 24));
        if (flash > 0) {
            pad_bg = ag_blend(pad_bg, ic, (flash * 190) >> 8);
            if (flash > 140) {
                pad_bg = ag_blend(pad_bg, 0xffffffu, ((flash - 140) * 140) / 115);
            }
        }

        /* Sculpted 3D rubber bevel */
        ag_rect(px, py, PAD_SZ, PAD_SZ, pad_bg);
        unsigned bd_col = flash > 20 ? ag_blend(ic, 0xffffffu, flash >> 1)
                                     : (is_sel ? ic : ag_blend(AG_BORDER, ic, 60));
        ag_frame(px, py, PAD_SZ, PAD_SZ, bd_col);
        /* Top/left inner highlight + bottom/right bevel shadow */
        ag_rect(px + 1, py + 1, PAD_SZ - 2, 1, ag_blend(pad_bg, 0xffffffu, 45));
        ag_rect(px + 1, py + PAD_SZ - 2, PAD_SZ - 2, 1, ag_blend(pad_bg, 0x000000u, 110));

        /* Backlit RGB LED Strip across top of pad */
        unsigned led_col = is_muted ? 0x334155u
                                    : (flash > 0 ? ag_blend(ic, 0xffffffu, flash >> 1) : ic);
        ag_rect(px + 3, py + 3, PAD_SZ - 6, 3, led_col);

        /* Pad index (01..16) top-left, key hint top-right */
        char pnum[4];
        int pn = p + 1;
        pnum[0] = (char)('0' + (pn / 10));
        pnum[1] = (char)('0' + (pn % 10));
        pnum[2] = 0;
        unsigned meta_col = flash > 120 ? 0x0f172au : AG_MUTED;
        ag_text(px + 4, py + 9, pnum, meta_col);
        int kw = ag_slen(pd->key_hint) * 6;
        ag_text(px + PAD_SZ - kw - 3, py + 9, pd->key_hint,
                flash > 120 ? 0x0f172au : ag_blend(AG_MUTED, ic, 90));

        /* Centered 2-line Instrument Label */
        unsigned fg = flash > 150 ? 0x090d16u : (is_muted ? 0x64748bu : 0xf1f5f9u);
        int l1w = ag_slen(pd->line1) * 6;
        int l2w = ag_slen(pd->line2) * 6;
        ag_text(px + (PAD_SZ - l1w) / 2, py + 20, pd->line1, fg);
        ag_text(px + (PAD_SZ - l2w) / 2, py + 30, pd->line2,
                flash > 150 ? 0x0f172au : ag_blend(fg, ic, 75));

        /* Bottom animated hit-velocity bar */
        ag_rect(px + 4, py + PAD_SZ - 7, PAD_SZ - 8, 3, AG_WELL);
        if (flash > 0 && g_vd.pad_vel[p] > 0) {
            int bar_max = PAD_SZ - 8;
            int bar_w = (bar_max * g_vd.pad_vel[p] * flash) / (127 * 255);
            if (bar_w < 2) bar_w = 2;
            ag_rect(px + 4, py + PAD_SZ - 7, bar_w, 3,
                    ag_blend(ic, 0xffffffu, flash >> 2));
        }
    }
}

static void vd_draw_sequencer(int clicked, int mx, int my) {
    ag_panel(SEQ_X, BODY_Y, SEQ_W, BODY_H, AG_PANEL, AG_BORDER);

    /* Top Ruler: Track column title + TR-808 4-Beat Step Ruler + Playhead LEDs */
    ag_text(TRK_HDR_X + 2, RULER_Y + 3, "808/909 KIT", AG_TEXT);
    ag_text(TRK_HDR_X + 66, RULER_Y + 3, "M", AG_MUTED);
    ag_text(TRK_HDR_X + 78, RULER_Y + 3, "S", AG_MUTED);

    for (int s = 0; s < VD_STEPS; ++s) {
        int sx = vd_step_x(s);
        int beat = s >> 2;
        unsigned bc = vd_beat_colors[beat];
        int is_cur = (g_vd.playing && s == g_vd.cur_step);

        /* Beat color accent bar across top */
        ag_rect(sx, RULER_Y, STEP_W, 2, bc);

        /* Step number (1..16) */
        char sn[4];
        ag_int_str(sn, s + 1);
        int sw = ag_slen(sn) * 6;
        ag_text(sx + (STEP_W - sw) / 2, RULER_Y + 4, sn,
                is_cur ? 0xffffffu : ((s & 3) == 0 ? bc : AG_MUTED));

        /* Playhead LED pip */
        ag_rect(sx + 3, RULER_Y + 12, STEP_W - 6, 3,
                is_cur ? 0x38bdf8u : 0x161f30u);
    }

    /* 8 Drum Track Rows x 16 Step Matrix */
    for (int inst = 0; inst < VD_INSTS; ++inst) {
        int ry = ROW_Y0 + inst * ROW_STEP;
        unsigned ic = vd_inst_colors[inst];
        int is_sel = (inst == g_vd.sel_inst);
        int aud = vd_track_audible(inst);
        int rflash = g_vd.row_flash[inst];

        /* Left Track Header Panel */
        unsigned hbg = is_sel ? ag_blend(AG_PANEL2, ic, 45) : AG_WELL;
        unsigned hbd = is_sel ? ic : AG_BORDER;
        ag_panel(TRK_HDR_X, ry, TRK_HDR_W, ROW_H, hbg, hbd);

        /* Left live activity LED bar */
        unsigned led = !aud ? 0x334155u
                            : (rflash > 0 ? ag_blend(ic, 0xffffffu, rflash >> 1) : ic);
        ag_rect(TRK_HDR_X + 2, ry + 2, 3, ROW_H - 4, led);

        /* Track name (clicking selects track + auditions drum sound!) */
        if (clicked && ag_hit(mx, my, TRK_HDR_X, ry, 62, ROW_H)) {
            g_vd.sel_inst = inst;
            vd_trigger_pad(inst, 118, 1);
        }
        ag_text_clip(TRK_HDR_X + 7, ry + 6, 55, vd_inst_names[inst],
                     aud ? (is_sel ? 0xffffffu : AG_TEXT) : 0x64748bu);

        /* Mute (M) mini button */
        int mx_btn = TRK_HDR_X + 63;
        if (vd_mini_toggle(mx_btn, ry + 2, 11, ROW_H - 4, 'M',
                           g_vd.track[inst].muted, AG_DANGER, clicked, mx, my)) {
            g_vd.track[inst].muted = !g_vd.track[inst].muted;
        }

        /* Solo (S) mini button */
        int sx_btn = TRK_HDR_X + 75;
        if (vd_mini_toggle(sx_btn, ry + 2, 11, ROW_H - 4, 'S',
                           g_vd.track[inst].solo, AG_WARN, clicked, mx, my)) {
            g_vd.track[inst].solo = !g_vd.track[inst].solo;
        }

        /* 16 Step Cells */
        for (int s = 0; s < VD_STEPS; ++s) {
            int cx = vd_step_x(s);
            int is_cur = (g_vd.playing && s == g_vd.cur_step);

            if (clicked && ag_hit(mx, my, cx, ry, STEP_W, ROW_H)) {
                /* Cycle: OFF -> NORMAL -> ACCENT -> OFF (Ghost promotes -> NORMAL) */
                unsigned char v = g_vd.pattern[inst][s];
                if (v == 0u || v == 1u) g_vd.pattern[inst][s] = 2u;
                else if (v == 2u) g_vd.pattern[inst][s] = 3u;
                else g_vd.pattern[inst][s] = 0u;
                g_vd.sel_inst = inst;
                if (g_vd.pattern[inst][s] > 0u && !g_vd.playing) {
                    vd_trigger_pad(inst, g_vd.pattern[inst][s] == 3u ? 127 : 104, 1);
                }
            }

            unsigned char cell = g_vd.pattern[inst][s];
            int beat_alt = (s >> 2) & 1;
            unsigned base = beat_alt ? 0x151d2bu : 0x0f1520u;
            if (is_cur) base = ag_blend(base, 0x38bdf8u, 45);

            if (cell == 0u) {
                ag_panel(cx, ry, STEP_W, ROW_H, base, is_cur ? 0x38bdf8u : 0x222c40u);
                ag_rect(cx + 5, ry + 9, STEP_W - 10, 2, 0x1f293du);
            } else {
                unsigned c = aud ? ic : 0x475569u;
                if (cell == 1u) {
                    /* Ghost note: half-height glowing bar */
                    ag_panel(cx, ry, STEP_W, ROW_H, base, ag_blend(AG_BORDER, c, 90));
                    ag_rect(cx + 2, ry + 10, STEP_W - 4, ROW_H - 12,
                            is_cur ? ag_blend(c, 0xffffffu, 110) : ag_blend(base, c, 165));
                } else if (cell == 2u) {
                    /* Normal hit: full illuminated keycap */
                    unsigned fill = is_cur ? ag_blend(c, 0xffffffu, 130)
                                           : ag_blend(AG_WELL, c, 195);
                    ag_panel(cx, ry, STEP_W, ROW_H, fill, is_cur ? 0xffffffu : c);
                    ag_rect(cx + 2, ry + 2, STEP_W - 4, 3,
                            ag_blend(c, 0xffffffu, 120));
                } else {
                    /* Accent hit (3): blazing hot LED keycap + white dot */
                    unsigned fill = is_cur ? 0xffffffu : ag_blend(c, 0xffffffu, 75);
                    ag_panel(cx, ry, STEP_W, ROW_H, fill, 0xffffffu);
                    ag_rect(cx + 2, ry + 2, STEP_W - 4, 3, 0xffffffu);
                    ag_rect(cx + 7, ry + 9, 3, 3, 0xffffffu);
                }
            }
        }
    }

    /* Bottom Selected Voice Synth DSP Strip (y = 297..336) */
    int si = ag_clamp(g_vd.sel_inst, 0, VD_INSTS - 1);
    DrumTrack *tr = &g_vd.track[si];
    unsigned sc = vd_inst_colors[si];
    ag_panel(VOICE_X, VOICE_Y, VOICE_W, VOICE_H, AG_WELL, ag_blend(AG_BORDER, sc, 90));

    /* Strip Row A: Selected Voice Badge + Quick Row Pattern Tools */
    int vy1 = VOICE_Y + 3;
    ag_rect(VOICE_X + 4, vy1 + 1, 4, 12, sc);
    char vtitle[32];
    ag_scpy(vtitle, "VOICE: ", (int)sizeof(vtitle));
    vd_scat(vtitle, (int)sizeof(vtitle), vd_inst_names[si]);
    ag_text(VOICE_X + 12, vy1 + 3, vtitle, AG_TEXT);

    if (ag_button(VOICE_X + 152, vy1, 34, 14, "4/4", 0, sc, clicked, mx, my)) {
        vd_row_fill(si, 4);
    }
    if (ag_button(VOICE_X + 189, vy1, 34, 14, "8TH", 0, sc, clicked, mx, my)) {
        vd_row_fill(si, 2);
    }
    if (ag_button(VOICE_X + 226, vy1, 24, 14, "<<", 0, AG_BORDER2, clicked, mx, my)) {
        vd_row_shift(si, -1);
    }
    if (ag_button(VOICE_X + 253, vy1, 24, 14, ">>", 0, AG_BORDER2, clicked, mx, my)) {
        vd_row_shift(si, 1);
    }
    if (ag_button(VOICE_X + 280, vy1, 52, 14, "CLR ROW", 0, AG_DANGER, clicked, mx, my)) {
        for (int s = 0; s < VD_STEPS; ++s) g_vd.pattern[si][s] = 0u;
    }
    if (ag_button(VOICE_X + 335, vy1, 51, 14, "HIT PAD", 0, sc, clicked, mx, my)) {
        vd_trigger_pad(si, 124, 1);
    }

    /* Strip Row B: 4 Per-Voice DSP Sliders (TUNE, DCY, LVL, PAN) */
    int vy2 = VOICE_Y + 20;
    (void)ag_slider(VOICE_X + 4,   vy2, 93, 16, "TUNE", &tr->tune,  -12,  12, clicked, mx, my);
    (void)ag_slider(VOICE_X + 100, vy2, 93, 16, "DCY%", &tr->decay,  20, 150, clicked, mx, my);
    (void)ag_slider(VOICE_X + 196, vy2, 93, 16, "LVL",  &tr->level,   0, 100, clicked, mx, my);
    (void)ag_slider(VOICE_X + 292, vy2, 94, 16, "PAN",  &tr->pan,   -50,  50, clicked, mx, my);
}

static void vd_draw_frame(int clicked, int mx, int my,
                          int *want_wav, int *want_bmp) {
    ag_clear(AG_BG);

    /* Top Studio Bar */
    char top_badge[28];
    if (g_vd.badge_ms > 0 && g_vd.badge[0]) {
        ag_scpy(top_badge, g_vd.badge, (int)sizeof(top_badge));
    } else if (g_vd.playing) {
        ag_scpy(top_badge, g_vd.recording ? "REC " : "PLAY ", (int)sizeof(top_badge));
        vd_scat_int(top_badge, (int)sizeof(top_badge), g_vd.bpm);
        vd_scat(top_badge, (int)sizeof(top_badge), " BPM");
    } else {
        ag_scpy(top_badge, "PAUSED ", (int)sizeof(top_badge));
        vd_scat_int(top_badge, (int)sizeof(top_badge), g_vd.bpm);
        vd_scat(top_badge, (int)sizeof(top_badge), " BPM");
    }
    ag_topbar("VIBEDRUMS", "MPC-16 / 808-909 DRUM STUDIO", top_badge);

    vd_draw_header_deck(clicked, mx, my, want_wav, want_bmp);
    vd_draw_stereo_scope();
    vd_draw_mpc_pads(clicked, mx, my);
    vd_draw_sequencer(clicked, mx, my);

    /* Bottom Status Bar */
    const char *left_msg = (g_vd.toast_ms > 0 && g_vd.toast[0])
        ? g_vd.toast
        : "Space:Play  1-8/S1-8:Pads  P:Preset  [/]:BPM  -/=:Swing  S:WAV  E:BMP  Q:Quit";
    char right_msg[36];
    ag_scpy(right_msg, "16kHz ", (int)sizeof(right_msg));
    vd_scat(right_msg, (int)sizeof(right_msg),
            g_vd.audio_mode == AUDIO_LIVE_PCM ? "LIVE" : "DSP");
    vd_scat(right_msg, (int)sizeof(right_msg), " | SWG ");
    vd_scat_int(right_msg, (int)sizeof(right_msg), g_vd.swing);
    vd_scat(right_msg, (int)sizeof(right_msg), "%");
    ag_statusbar(left_msg, right_msg);
}

/* =========================================================================
 * Keyboard Input Handling
 * ========================================================================= */

static int vd_handle_key(int key, int *want_wav, int *want_bmp) {
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1; /* Clean exit */
    }

    if (key == ' ') {
        g_vd.playing = !g_vd.playing;
        if (g_vd.playing) {
            g_vd.play_sample = 0u;
            g_vd.play_frac = 0u;
            vd_set_toast("Sequencer PLAYING", 1200);
        } else {
            if (g_vd.audio_mode == AUDIO_LIVE_PCM) (void)vibe_audio_stop(3u);
            vd_set_toast("Sequencer PAUSED", 1200);
        }
        return 0;
    }

    /* Keys 1..8 -> MPC Main Pads 0..7 (8 Iconic 808/909 Instruments) */
    if (key >= '1' && key <= '8') {
        int pad = key - '1';
        vd_trigger_pad(pad, (int)vd_pads[pad].base_vel, 1);
        return 0;
    }

    /* Shift+1..8 (! @ # $ % ^ & *) -> MPC Variant Pads 8..15 */
    static const char shift_nums[8] = { '!', '@', '#', '$', '%', '^', '&', '*' };
    for (int i = 0; i < 8; ++i) {
        if (key == (int)shift_nums[i]) {
            int pad = 8 + i;
            vd_trigger_pad(pad, (int)vd_pads[pad].base_vel, 1);
            return 0;
        }
    }

    if (key == 's' || key == 'S') {
        *want_wav = 1;
    } else if (key == 'e' || key == 'E') {
        *want_bmp = 1;
    } else if (key == 'p' || key == 'P') {
        vd_load_preset((g_vd.preset_idx + 1) % VD_PRESETS);
    } else if (key == 'r' || key == 'R') {
        g_vd.recording = !g_vd.recording;
        vd_set_toast(g_vd.recording ? "REC ARMED: Live pad overdub ON" : "REC OFF", 1600);
    } else if (key == '[') {
        g_vd.bpm = ag_clamp(g_vd.bpm - 4, VD_BPM_MIN, VD_BPM_MAX);
        vd_recalc_timing(1);
    } else if (key == ']') {
        g_vd.bpm = ag_clamp(g_vd.bpm + 4, VD_BPM_MIN, VD_BPM_MAX);
        vd_recalc_timing(1);
    } else if (key == '-' || key == '_') {
        g_vd.swing = ag_clamp(g_vd.swing - 2, VD_SWING_MIN, VD_SWING_MAX);
        vd_recalc_timing(1);
    } else if (key == '=' || key == '+') {
        g_vd.swing = ag_clamp(g_vd.swing + 2, VD_SWING_MIN, VD_SWING_MAX);
        vd_recalc_timing(1);
    } else if (key == '\t') {
        g_vd.sel_inst = (g_vd.sel_inst + 1) % VD_INSTS;
    } else if (key == 'm' || key == 'M') {
        g_vd.track[g_vd.sel_inst].muted = !g_vd.track[g_vd.sel_inst].muted;
    } else if (key == 'o' || key == 'O') {
        g_vd.track[g_vd.sel_inst].solo = !g_vd.track[g_vd.sel_inst].solo;
    } else if (key == 'g' || key == 'G') {
        vd_randomize_groove();
    } else if (key == 'x' || key == 'X' || key == 8 || key == 127) {
        vd_clear_pattern();
    } else if (key == 't' || key == 'T') {
        g_vd.hw_synth_layer = !g_vd.hw_synth_layer;
        vd_set_toast(g_vd.hw_synth_layer
                     ? "Kernel VIBE_AUDIO_SYNTH layer ON"
                     : "Kernel VIBE_AUDIO_SYNTH layer OFF", 1600);
    }

    return 0;
}

/* =========================================================================
 * CLI Helpers, Buffer Allocation & Headless Self-Test
 * ========================================================================= */

static int vd_alloc_buffers(int need_canvas) {
    if (need_canvas) {
        if (ag_init() < 0) return -1;
    } else {
        if (!ag_fb) {
            ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
            if (!ag_fb) return -1;
        }
        if (!ag_io_scratch) {
            ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
            if (!ag_io_scratch) return -1;
        }
    }
    if (!g_wav_u8) {
        g_wav_u8 = (unsigned char *)vibe_alloc(VD_MAX_WAV_SAMPLES);
        if (!g_wav_u8) return -1;
    }
    if (!g_mix_acc) {
        g_mix_acc = (int *)vibe_alloc(VD_MAX_WAV_SAMPLES * 4u);
        if (!g_mix_acc) return -1;
    }
    return 0;
}

static void vd_print_help(void) {
    vibe_print(
        "VibeDrums - 16-Pad MPC Drum Machine & 808/909 Step Sequencer\n"
        "Usage: run vibedrums [options]\n"
        "  (no args)     Launch 640x360 tactile MPC drum studio\n"
        "  --self-test   Verify all 8 drum voices + Preset 1 WAV & BMP export\n"
        "  --help        Show this usage message\n"
        "Studio keys:\n"
        "  Space: Play/Pause     1-8: MPC Main Pads    Shift+1-8: Variant Pads\n"
        "  P: Cycle 4 Presets    [/]: BPM (70..180)    -/=: Swing (50..70%)\n"
        "  R: Live Pad Rec       M/O: Mute/Solo        G: Random   X: Clear\n"
        "  S: Export drums.wav   E: Save drums.bmp     Q/Esc: Quit\n"
    );
}

static int vd_verify_voice_energy(int inst, int variant) {
    DrumVoice pool[2];
    vu_memset(pool, 0, sizeof(pool));
    vd_spawn_voice(pool, 2, inst, variant, 120, 0, 0x31415926u + (unsigned)inst * 97u);

    int lo = 32767, hi = -32768;
    unsigned long long energy = 0ULL;
    unsigned rendered = 0u;
    for (unsigned i = 0; i < 4096u; ++i) {
        if (!pool[0].active) break;
        int s = vd_render_voice_sample(&pool[0]);
        if (s < lo) lo = s;
        if (s > hi) hi = s;
        energy += (unsigned long long)((long long)s * (long long)s);
        rendered++;
    }
    if (rendered < 64u || (hi - lo) < 3000 || energy < 10000000ULL) {
        vibe_print("vibedrums: voice DSP failed for ");
        vibe_print(vd_inst_names[inst]);
        vibe_print("\n");
        return 0;
    }
    return 1;
}

static int vd_run_self_test(void) {
    if (vd_alloc_buffers(0) < 0) {
        vibe_print("vibedrums: alloc failed\n");
        return 1;
    }

    vu_memset(&g_vd, 0, sizeof(g_vd));
    vd_init_tables();
    g_vd.master_vol = 90;
    g_vd.rng_state = 0x80890916u;

    /* Probe kernel audio availability gracefully */
    long ainfo = vibe_audio_info();
    if (ainfo >= 0) {
        g_vd.audio_mode = AUDIO_LIVE_PCM;
    } else if (ainfo == -VIBE_ENOSYS) {
        g_vd.audio_mode = AUDIO_UNAVAIL;
    } else {
        g_vd.audio_mode = AUDIO_UNAVAIL;
    }

    /* Load Preset 1 (Hip-Hop 808) */
    vd_load_preset(0);

    /* 1. Verify all 8 iconic 808/909 drum voices (+ Pad 16 Laser Zap) */
    for (int inst = 0; inst < VD_INSTS; ++inst) {
        if (!vd_verify_voice_energy(inst, 0)) return 1;
    }
    if (!vd_verify_voice_energy(INST_RIM_ZAP, 1)) return 1;

    /* Verify Open -> Closed Hi-Hat Choke behavior */
    DrumVoice choke_pool[4];
    vu_memset(choke_pool, 0, sizeof(choke_pool));
    vd_spawn_voice(choke_pool, 4, INST_OP_HAT, 0, 120, 0, 0x1111u);
    vd_spawn_voice(choke_pool, 4, INST_CL_HAT, 0, 120, 0, 0x2222u);
    if (!choke_pool[0].choked) {
        vibe_print("vibedrums: hi-hat choke failed\n");
        return 1;
    }

    /* 2. Synthesize Preset 1 full 16-step beat loop & export WAV (> 44 B) */
    unsigned count = vd_render_loop_wav();
    if (count < 8000u || count > VD_MAX_WAV_SAMPLES) {
        vibe_print("vibedrums: invalid loop sample count\n");
        return 1;
    }

    int lo = 255, hi = 0;
    unsigned long long var_acc = 0ULL;
    for (unsigned i = 0; i < count; ++i) {
        int v = (int)g_wav_u8[i];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        int d = v - 128;
        var_acc += (unsigned long long)(d * d);
    }
    if ((hi - lo) < 80 || (var_acc / (unsigned long long)count) < 80ULL) {
        vibe_print("vibedrums: silent or flat loop PCM\n");
        return 1;
    }

    const char *wav_path = "/home/user/vibedrums-test.wav";
    long rc_wav = ag_save_wav_u8(wav_path, g_wav_u8, count, VD_SAMPLE_RATE);
    if (rc_wav == -VIBE_EEXIST) {
        long sz = vibe_file_size(wav_path);
        if (sz <= 44) {
            vibe_print("vibedrums: existing test wav invalid\n");
            return 1;
        }
    } else if (rc_wav <= 44) {
        vibe_print("vibedrums: wav export failed\n");
        return 1;
    }

    /* 3. Populate live stereo oscilloscope & hit animations, render studio BMP */
    g_vd.playing = 1;
    g_vd.play_sample = 0u;
    g_vd.audio_muted = 1; /* Keep headless self-test silent on speaker */
    for (int t = 0; t < 16; ++t) {
        vd_step_live_audio(20u);
    }
    g_vd.pad_flash[0] = 230;
    g_vd.pad_vel[0] = 124;
    g_vd.pad_flash[3] = 180;
    g_vd.pad_vel[3] = 104;

    int dummy_w = 0, dummy_b = 0;
    vd_draw_frame(0, -1, -1, &dummy_w, &dummy_b);

    /* Confirm rendered 640x360 studio frame is non-blank */
    unsigned non_bg = 0u;
    for (int i = 0; i < AG_W * AG_H; i += 13) {
        if (ag_fb[i] != AG_BG) non_bg++;
    }
    if (non_bg < 4000u) {
        vibe_print("vibedrums: frame render blank\n");
        return 1;
    }

    const char *bmp_path = "/home/user/vibedrums-test.bmp";
    long rc_bmp = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (rc_bmp == -VIBE_EEXIST) {
        long rd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibedrums: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc_bmp < 54) {
        vibe_print("vibedrums: bmp export failed\n");
        return 1;
    }

    vibe_print("vibedrums: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vd_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vd_run_self_test();
        }
        vibe_print("vibedrums: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vd_print_help();
        return 1;
    }

    if (vd_alloc_buffers(1) < 0) {
        vibe_print("vibedrums: canvas or memory unavailable\n");
        return 1;
    }

    vu_memset(&g_vd, 0, sizeof(g_vd));
    vd_init_tables();

    unsigned seed = (unsigned)vibe_clock_ms();
    g_vd.rng_state = seed ? (seed ^ 0x80890916u) : 0x51f8a3c7u;
    g_vd.master_vol = 90;
    g_vd.playing = 1;
    g_vd.sel_inst = INST_KICK;
    g_vd.last_vel = 122;

    /* Probe kernel VIBE_AUDIO subsystem gracefully */
    long ainfo = vibe_audio_info();
    if (ainfo >= 0) {
        g_vd.audio_mode = AUDIO_LIVE_PCM;
    } else {
        g_vd.audio_mode = AUDIO_UNAVAIL;
    }

    vd_load_preset(0); /* Start with iconic Hip-Hop 808 groove */
    vd_set_toast("Space:Play  1-8/S1-8:MPC Pads  P:Presets  S:Export drums.wav  Q:Quit", 3600);

    /* Prime ~24 ms of live audio cushion before the main UI loop */
    vd_step_live_audio(24u);

    unsigned last_ms = (unsigned)vibe_clock_ms();

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 50u) dt_ms = 50u;
        last_ms = now_ms;

        int want_wav = 0;
        int want_bmp = 0;
        int quit = 0;

        /* Drain queued keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (vd_handle_key((int)k, &want_wav, &want_bmp)) {
                quit = 1;
                break;
            }
        }
        if (quit) break;

        /* Poll next queued mouse click */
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

        /* Advance live 808/909 DSP synthesizer, stereo scope & VIBE_AUDIO stream */
        vd_step_live_audio(dt_ms > 0u ? dt_ms : 16u);

        /* Render studio UI & handle interactive clicks */
        vd_draw_frame(clicked, mx, my, &want_wav, &want_bmp);
        if (clicked) {
            int dw = 0, db = 0;
            vd_draw_frame(0, -1, -1, &dw, &db);
        }

        if (want_wav) {
            vd_export_wav_interactive();
            int dw = 0, db = 0;
            vd_draw_frame(0, -1, -1, &dw, &db);
        }

        if (want_bmp) {
            vd_export_bmp_interactive();
            int dw = 0, db = 0;
            vd_draw_frame(0, -1, -1, &dw, &db);
        }

        if (ag_present() < 0) break;

        unsigned elapsed = (unsigned)vibe_clock_ms() - now_ms;
        if (elapsed < 16u) {
            vibe_sleep(16u - elapsed);
        } else {
            vibe_sleep(1u);
        }
    }

    if (g_vd.audio_mode == AUDIO_LIVE_PCM) {
        (void)vibe_audio_stop(3u);
    }
    return 0;
}
