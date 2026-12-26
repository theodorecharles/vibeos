/* VibeSFX — Retro Procedural Game SFX Synthesizer Studio for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Pure integer fixed-point DSP synthesis at 11025 Hz (up to 2.0s / 22050
 * samples): 5 waveforms, pitch slide, arpeggio jump, vibrato LFO, ADSR
 * envelope, clocked LFSR noise + crunch mix, 2-pole low-pass filter,
 * live waveform scope with animated playhead scrub, ADSR & pitch curve
 * overlay, and real 8-bit mono PCM WAV + 24-bit BMP export via VibeFS. */

#include "vibe_util.h"
#include "art_gfx.h"

#define SFX_SAMPLE_RATE  11025u
#define SFX_MIN_SAMPLES  256u    /* ~23 ms minimum (>= SFX_CURVE_PTS) */
#define SFX_MAX_SAMPLES  22050u  /* 2.00 s maximum (<= 65492 WAV limit) */
#define SFX_CURVE_PTS    256     /* Inner plot width for scope & curves */
#define SFX_LOOP_GAP_MS  240u    /* Short rest between looped sweeps */

enum {
    WF_SQUARE = 0,
    WF_SAW    = 1,
    WF_SINE   = 2,
    WF_TRI    = 3,
    WF_NOISE  = 4,
    WF_COUNT  = 5
};

enum {
    GEN_LASER     = 0,
    GEN_COIN      = 1,
    GEN_EXPLOSION = 2,
    GEN_POWERUP   = 3,
    GEN_JUMP      = 4,
    GEN_HIT       = 5,
    GEN_BLIP      = 6,
    GEN_COUNT     = 7
};

enum {
    SL_BASE_FREQ = 0,
    SL_SLIDE     = 1,
    SL_ATTACK    = 2,
    SL_SUSTAIN   = 3,
    SL_DECAY     = 4,
    SL_DUTY      = 5,
    SL_VIBRATO   = 6,
    SL_LOWPASS   = 7,
    SL_ARP       = 8,
    SL_NOISE_MIX = 9,
    SL_COUNT     = 10
};

/* Layout constants (640 x 360) */
#define LEFT_X    6
#define LEFT_Y    28
#define LEFT_W    136
#define LEFT_H    310

#define MID_X     146
#define MID_W     266
#define SCOPE_Y   28
#define SCOPE_H   152
#define CURVE_Y   184
#define CURVE_H   154

#define RIGHT_X   416
#define RIGHT_Y   28
#define RIGHT_W   218
#define RIGHT_H   310

#define PLOT_X    (MID_X + 5)
#define PLOT_W    SFX_CURVE_PTS /* 256 px */
#define SCOPE_IY  (SCOPE_Y + 16)
#define SCOPE_IH  116
#define CURVE_IY  (CURVE_Y + 16)
#define CURVE_IH  112

static const char *const sfx_wf_short[WF_COUNT] = {
    "SQR", "SAW", "SIN", "TRI", "NOI"
};

static const char *const sfx_wf_full[WF_COUNT] = {
    "SQUARE", "SAW", "SINE", "TRIANGLE", "NOISE"
};

static const unsigned sfx_wf_colors[WF_COUNT] = {
    0x38bdf8u, /* Square: Cyan */
    0xf59e0bu, /* Saw: Amber */
    0x22c55eu, /* Sine: Emerald */
    0xa855f7u, /* Triangle: Violet */
    0xef4444u  /* Noise: Red */
};

static const char *const sfx_gen_labels[GEN_COUNT] = {
    "1 LASER/SHOOT",
    "2 COIN/PICKUP",
    "3 EXPLOSION",
    "4 POWERUP",
    "5 JUMP",
    "6 HIT/HURT",
    "7 UI BLIP"
};

static const char *const sfx_gen_names[GEN_COUNT] = {
    "LASER", "COIN", "EXPLOSION", "POWERUP", "JUMP", "HIT/HURT", "UI BLIP"
};

static const unsigned sfx_gen_colors[GEN_COUNT] = {
    0x38bdf8u, /* Laser: Cyan */
    0xf59e0bu, /* Coin: Gold */
    0xef4444u, /* Explosion: Red */
    0x22c55eu, /* Powerup: Emerald */
    0xa855f7u, /* Jump: Violet */
    0xf43f5eu, /* Hit/Hurt: Rose */
    0x2dd4bfu  /* UI Blip: Teal */
};

/* 2^(k/16) in Q12 fixed point (4096..8192) for pure-integer octave math */
static const unsigned short sfx_pow2_lut[17] = {
    4096u, 4277u, 4467u, 4664u, 4871u, 5087u, 5312u, 5547u,
    5793u, 6049u, 6317u, 6597u, 6889u, 7194u, 7512u, 7845u,
    8192u
};

typedef struct {
    int waveform;       /* WF_SQUARE..WF_NOISE */
    int base_freq;      /* 60..2400 Hz */
    int pitch_slide;    /* -100..+100 */
    int attack_ms;      /* 0..500 ms */
    int sustain_ms;     /* 10..700 ms */
    int decay_ms;       /* 20..800 ms */
    int duty;           /* 10..90 % */
    int vibrato;        /* 0..100 % */
    int lowpass;        /* 5..100 % */
    int arp_semi;       /* -12..+12 semitones */
    int noise_mix;      /* 0..100 % */
    int vib_rate_hz;    /* 10..26 Hz LFO rate */
    int arp_split_pct;  /* 18..45 % point where arpeggio jumps */
    int sustain_punch;  /* 0..60 % onset punch */
} SfxPatch;

typedef struct {
    SfxPatch patch;
    int active_gen;       /* 0..6 or -1 for custom/random */
    int sel_slider;       /* 0..SL_COUNT-1 for keyboard tweaking */
    int playing;          /* 1 while playhead sweeps */
    int loop;             /* 1 to continuously re-sweep */
    int dirty;            /* 1 when synth buffer needs rebuild */
    int pending_bmp;      /* 1 to snapshot BMP right after frame render */

    unsigned total_samples;
    unsigned atk_samples;
    unsigned sus_samples;
    unsigned dec_samples;

    unsigned play_sample;
    unsigned play_frac;
    unsigned loop_wait_ms;

    int peak_pct;         /* 0..100 */
    int rms_pct;          /* 0..100 */
    int start_freq_hz;
    int end_freq_hz;

    unsigned char env_curve[SFX_CURVE_PTS];   /* 0..255 exact ADSR amplitude */
    unsigned short freq_curve[SFX_CURVE_PTS]; /* Hz exact pitch trajectory */
    unsigned char scope_min[SFX_CURVE_PTS];   /* 0..255 column min PCM */
    unsigned char scope_max[SFX_CURVE_PTS];   /* 0..255 column max PCM */

    unsigned rng_state;
    char patch_tag[20];
    char status_msg[96];
    char top_badge[24];
    unsigned badge_until_ms;
} VibeSfx;

static VibeSfx g_sfx;
static unsigned char *g_pcm_buf = (unsigned char *)0;
static int *g_raw_buf = (int *)0;

/* --- String Helpers (freestanding, zero libc) --- */

static void sfx_str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void sfx_str_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sfx_str_cat(dst, cap, tmp);
}

/* --- PRNG (xorshift32) --- */

static unsigned sfx_rand(void) {
    unsigned x = g_sfx.rng_state;
    if (x == 0u) x = 0x51f8a3c7u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_sfx.rng_state = x;
    return x;
}

static int sfx_rand_range(int lo, int hi) {
    if (hi <= lo) return lo;
    unsigned span = (unsigned)(hi - lo + 1);
    return lo + (int)(sfx_rand() % span);
}

/* --- Fixed-Point Integer Math Helpers --- */

/* Compute 2^(oct_q12 / 4096) scaled to Q12 (1.0 = 4096).
 * Handles oct_q12 in [-4*4096, +3*4096] without overflow. */
static unsigned sfx_pow2_q12(int oct_q12) {
    oct_q12 = ag_clamp(oct_q12, -16384, 12288);
    int ipart = (oct_q12 >= 0) ? (oct_q12 >> 12) : -(((-oct_q12) + 4095) >> 12);
    int frac = oct_q12 - (ipart * 4096); /* 0..4095 */
    int idx = frac >> 8;                 /* 0..15 */
    int rem = frac & 255;                /* 0..255 */
    unsigned a = (unsigned)sfx_pow2_lut[idx];
    unsigned b = (unsigned)sfx_pow2_lut[idx + 1];
    unsigned mant = a + (((b - a) * (unsigned)rem) >> 8);
    if (ipart >= 0) return mant << ipart;
    return mant >> (-ipart);
}

/* Approximate log2(v) * 256 for octave-scaled frequency plotting. */
static int sfx_log2_q8(unsigned v) {
    if (v <= 1u) return 0;
    int bit = 0;
    unsigned t = v;
    while (t > 1u) {
        t >>= 1;
        ++bit;
    }
    unsigned base = 1u << bit;
    unsigned frac = ((v - base) << 8) >> bit;
    return (bit << 8) + (int)frac;
}

/* Interpolated sine wave from 32-bit phase, output in -16384..+16384. */
static int sfx_sine_q14(unsigned phase) {
    unsigned long long ang = ((unsigned long long)phase * 92160ULL) >> 32;
    int deg = (int)(ang >> 8);
    int frac = (int)(ang & 255u);
    int s0 = ag_sin256(deg);
    int s1 = ag_sin256(deg + 1);
    return (s0 * (256 - frac) + s1 * frac) >> 2;
}

/* --- Buffer Allocation --- */

static int sfx_alloc_buffers(void) {
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!g_pcm_buf) {
        g_pcm_buf = (unsigned char *)vibe_alloc(SFX_MAX_SAMPLES);
        if (!g_pcm_buf) return -VIBE_ENOMEM;
    }
    if (!g_raw_buf) {
        g_raw_buf = (int *)vibe_alloc(SFX_MAX_SAMPLES * (unsigned)sizeof(int));
        if (!g_raw_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

/* --- Patch Clamping & Preset Generators --- */

static void sfx_clamp_patch(SfxPatch *p) {
    p->waveform      = ag_clamp(p->waveform, 0, WF_COUNT - 1);
    p->base_freq     = ag_clamp(p->base_freq, 60, 2400);
    p->pitch_slide   = ag_clamp(p->pitch_slide, -100, 100);
    p->attack_ms     = ag_clamp(p->attack_ms, 0, 500);
    p->sustain_ms    = ag_clamp(p->sustain_ms, 10, 700);
    p->decay_ms      = ag_clamp(p->decay_ms, 20, 800);
    p->duty          = ag_clamp(p->duty, 10, 90);
    p->vibrato       = ag_clamp(p->vibrato, 0, 100);
    p->lowpass       = ag_clamp(p->lowpass, 5, 100);
    p->arp_semi      = ag_clamp(p->arp_semi, -12, 12);
    p->noise_mix     = ag_clamp(p->noise_mix, 0, 100);
    p->vib_rate_hz   = ag_clamp(p->vib_rate_hz, 8, 28);
    p->arp_split_pct = ag_clamp(p->arp_split_pct, 15, 55);
    p->sustain_punch = ag_clamp(p->sustain_punch, 0, 60);
}

static void sfx_restart_playhead(void) {
    g_sfx.play_sample = 0;
    g_sfx.play_frac = 0;
    g_sfx.loop_wait_ms = 0;
    g_sfx.playing = 1;
}

/* Generate one of the 7 classic retro game SFX archetypes.
 * When canonical != 0, produces the iconic signature sound; when 0, creates
 * fresh procedural variations within the archetype's sweet spot. */
static void sfx_generate(int gen_id, int canonical) {
    SfxPatch *p = &g_sfx.patch;
    gen_id = ag_clamp(gen_id, 0, GEN_COUNT - 1);

    p->vib_rate_hz = 16;
    p->arp_split_pct = 30;
    p->sustain_punch = 25;
    p->arp_semi = 0;
    p->noise_mix = 0;

    switch (gen_id) {
    case GEN_LASER:
        if (canonical) {
            p->waveform      = WF_SQUARE;
            p->base_freq     = 1180;
            p->pitch_slide   = -78;
            p->attack_ms     = 2;
            p->sustain_ms    = 85;
            p->decay_ms      = 175;
            p->duty          = 35;
            p->vibrato       = 0;
            p->lowpass       = 88;
            p->sustain_punch = 30;
        } else {
            p->waveform      = (sfx_rand() & 1u) ? WF_SQUARE : WF_SAW;
            p->base_freq     = sfx_rand_range(860, 1720);
            p->pitch_slide   = sfx_rand_range(-94, -56);
            p->attack_ms     = sfx_rand_range(0, 8);
            p->sustain_ms    = sfx_rand_range(45, 130);
            p->decay_ms      = sfx_rand_range(100, 240);
            p->duty          = sfx_rand_range(20, 58);
            p->vibrato       = (sfx_rand() % 4u == 0u) ? sfx_rand_range(6, 18) : 0;
            p->lowpass       = sfx_rand_range(70, 100);
            p->sustain_punch = sfx_rand_range(15, 40);
        }
        break;

    case GEN_COIN:
        if (canonical) {
            p->waveform      = WF_SQUARE;
            p->base_freq     = 988;  /* B5 -> E6 (+5 semitones) */
            p->pitch_slide   = 0;
            p->attack_ms     = 2;
            p->sustain_ms    = 175;
            p->decay_ms      = 310;
            p->duty          = 50;
            p->vibrato       = 0;
            p->lowpass       = 96;
            p->arp_semi      = 5;
            p->arp_split_pct = 22;
            p->sustain_punch = 35;
        } else {
            static const int coin_arps[4] = { 4, 5, 7, 12 };
            p->waveform      = (sfx_rand() % 3u == 0u) ? WF_TRI : WF_SQUARE;
            p->base_freq     = sfx_rand_range(780, 1240);
            p->pitch_slide   = sfx_rand_range(-3, 5);
            p->attack_ms     = sfx_rand_range(0, 6);
            p->sustain_ms    = sfx_rand_range(130, 230);
            p->decay_ms      = sfx_rand_range(220, 410);
            p->duty          = sfx_rand_range(42, 56);
            p->vibrato       = 0;
            p->lowpass       = sfx_rand_range(86, 100);
            p->arp_semi      = coin_arps[sfx_rand() & 3u];
            p->arp_split_pct = sfx_rand_range(18, 28);
            p->sustain_punch = sfx_rand_range(20, 45);
        }
        break;

    case GEN_EXPLOSION:
        if (canonical) {
            p->waveform      = WF_NOISE;
            p->base_freq     = 240;
            p->pitch_slide   = -48;
            p->attack_ms     = 4;
            p->sustain_ms    = 210;
            p->decay_ms      = 560;
            p->duty          = 55;
            p->vibrato       = 10;
            p->lowpass       = 36;
            p->noise_mix     = 35;
            p->vib_rate_hz   = 12;
            p->sustain_punch = 55;
        } else {
            p->waveform      = WF_NOISE;
            p->base_freq     = sfx_rand_range(130, 380);
            p->pitch_slide   = sfx_rand_range(-70, -28);
            p->attack_ms     = sfx_rand_range(0, 18);
            p->sustain_ms    = sfx_rand_range(140, 310);
            p->decay_ms      = sfx_rand_range(420, 760);
            p->duty          = sfx_rand_range(28, 76);
            p->vibrato       = sfx_rand_range(0, 22);
            p->lowpass       = sfx_rand_range(24, 52);
            p->noise_mix     = sfx_rand_range(20, 60);
            p->vib_rate_hz   = sfx_rand_range(9, 16);
            p->sustain_punch = sfx_rand_range(40, 60);
        }
        break;

    case GEN_POWERUP:
        if (canonical) {
            p->waveform      = WF_SQUARE;
            p->base_freq     = 420;
            p->pitch_slide   = 66;
            p->attack_ms     = 18;
            p->sustain_ms    = 260;
            p->decay_ms      = 280;
            p->duty          = 45;
            p->vibrato       = 52;
            p->lowpass       = 92;
            p->arp_semi      = 0;
            p->vib_rate_hz   = 20;
            p->sustain_punch = 15;
        } else {
            static const int pw_wfs[3] = { WF_SQUARE, WF_TRI, WF_SAW };
            p->waveform      = pw_wfs[sfx_rand() % 3u];
            p->base_freq     = sfx_rand_range(280, 560);
            p->pitch_slide   = sfx_rand_range(45, 86);
            p->attack_ms     = sfx_rand_range(8, 40);
            p->sustain_ms    = sfx_rand_range(190, 360);
            p->decay_ms      = sfx_rand_range(180, 380);
            p->duty          = sfx_rand_range(30, 65);
            p->vibrato       = sfx_rand_range(34, 78);
            p->lowpass       = sfx_rand_range(76, 100);
            p->arp_semi      = (sfx_rand() % 3u == 0u) ? 5 : 0;
            p->arp_split_pct = 35;
            p->vib_rate_hz   = sfx_rand_range(15, 25);
            p->sustain_punch = sfx_rand_range(10, 25);
        }
        break;

    case GEN_JUMP:
        if (canonical) {
            p->waveform      = WF_SQUARE;
            p->base_freq     = 300;
            p->pitch_slide   = 56;
            p->attack_ms     = 2;
            p->sustain_ms    = 125;
            p->decay_ms      = 135;
            p->duty          = 48;
            p->vibrato       = 0;
            p->lowpass       = 90;
            p->sustain_punch = 20;
        } else {
            p->waveform      = WF_SQUARE;
            p->base_freq     = sfx_rand_range(210, 440);
            p->pitch_slide   = sfx_rand_range(38, 76);
            p->attack_ms     = sfx_rand_range(0, 8);
            p->sustain_ms    = sfx_rand_range(85, 180);
            p->decay_ms      = sfx_rand_range(90, 200);
            p->duty          = sfx_rand_range(34, 58);
            p->vibrato       = (sfx_rand() % 4u == 0u) ? sfx_rand_range(5, 14) : 0;
            p->lowpass       = sfx_rand_range(78, 100);
            p->sustain_punch = sfx_rand_range(10, 30);
        }
        break;

    case GEN_HIT:
        if (canonical) {
            p->waveform      = WF_SAW;
            p->base_freq     = 460;
            p->pitch_slide   = -68;
            p->attack_ms     = 0;
            p->sustain_ms    = 65;
            p->decay_ms      = 135;
            p->duty          = 35;
            p->vibrato       = 8;
            p->lowpass       = 60;
            p->arp_semi      = 0;
            p->noise_mix     = 58;
            p->sustain_punch = 50;
        } else {
            p->waveform      = (sfx_rand() % 3u == 0u) ? WF_SQUARE : WF_SAW;
            p->base_freq     = sfx_rand_range(280, 680);
            p->pitch_slide   = sfx_rand_range(-90, -48);
            p->attack_ms     = sfx_rand_range(0, 5);
            p->sustain_ms    = sfx_rand_range(35, 100);
            p->decay_ms      = sfx_rand_range(85, 195);
            p->duty          = sfx_rand_range(20, 52);
            p->vibrato       = sfx_rand_range(0, 18);
            p->lowpass       = sfx_rand_range(42, 76);
            p->arp_semi      = (sfx_rand() % 3u == 0u) ? -5 : 0;
            p->arp_split_pct = 28;
            p->noise_mix     = sfx_rand_range(42, 75);
            p->sustain_punch = sfx_rand_range(35, 60);
        }
        break;

    default: /* GEN_BLIP */
        if (canonical) {
            p->waveform      = WF_TRI;
            p->base_freq     = 840;
            p->pitch_slide   = 10;
            p->attack_ms     = 2;
            p->sustain_ms    = 36;
            p->decay_ms      = 58;
            p->duty          = 50;
            p->vibrato       = 0;
            p->lowpass       = 95;
            p->sustain_punch = 12;
        } else {
            static const int bl_wfs[3] = { WF_SINE, WF_TRI, WF_SQUARE };
            p->waveform      = bl_wfs[sfx_rand() % 3u];
            p->base_freq     = sfx_rand_range(580, 1380);
            p->pitch_slide   = sfx_rand_range(-8, 22);
            p->attack_ms     = sfx_rand_range(1, 6);
            p->sustain_ms    = sfx_rand_range(24, 60);
            p->decay_ms      = sfx_rand_range(36, 85);
            p->duty          = sfx_rand_range(40, 60);
            p->vibrato       = 0;
            p->lowpass       = sfx_rand_range(85, 100);
            p->sustain_punch = sfx_rand_range(5, 20);
        }
        break;
    }

    sfx_clamp_patch(p);
    g_sfx.active_gen = gen_id;
    ag_scpy(g_sfx.patch_tag, sfx_gen_names[gen_id], (int)sizeof(g_sfx.patch_tag));
    g_sfx.dirty = 1;
    sfx_restart_playhead();
}

static void sfx_mutate(void) {
    SfxPatch *p = &g_sfx.patch;
    p->base_freq     += sfx_rand_range(-160, 160);
    p->pitch_slide   += sfx_rand_range(-14, 14);
    p->attack_ms     += sfx_rand_range(-15, 15);
    p->sustain_ms    += sfx_rand_range(-40, 40);
    p->decay_ms      += sfx_rand_range(-55, 55);
    p->duty          += sfx_rand_range(-10, 10);
    p->vibrato       += sfx_rand_range(-12, 12);
    p->lowpass       += sfx_rand_range(-12, 12);
    if (p->arp_semi != 0 || (sfx_rand() % 5u == 0u)) {
        p->arp_semi += sfx_rand_range(-2, 2);
    }
    if (p->noise_mix > 0 || (sfx_rand() % 5u == 0u)) {
        p->noise_mix += sfx_rand_range(-12, 12);
    }
    sfx_clamp_patch(p);
    g_sfx.dirty = 1;
    sfx_restart_playhead();
}

static void sfx_randomize(void) {
    SfxPatch *p = &g_sfx.patch;
    p->waveform      = sfx_rand_range(0, WF_COUNT - 1);
    p->base_freq     = sfx_rand_range(110, 1800);
    p->pitch_slide   = sfx_rand_range(-90, 90);
    p->attack_ms     = (sfx_rand() % 3u == 0u) ? sfx_rand_range(20, 220) : sfx_rand_range(0, 18);
    p->sustain_ms    = sfx_rand_range(40, 420);
    p->decay_ms      = sfx_rand_range(80, 620);
    p->duty          = sfx_rand_range(15, 85);
    p->vibrato       = (sfx_rand() & 1u) ? sfx_rand_range(15, 85) : 0;
    p->lowpass       = sfx_rand_range(25, 100);
    p->arp_semi      = (sfx_rand() % 3u == 0u) ? sfx_rand_range(-12, 12) : 0;
    p->noise_mix     = (sfx_rand() % 3u == 0u) ? sfx_rand_range(15, 70) : 0;
    p->vib_rate_hz   = sfx_rand_range(10, 24);
    p->arp_split_pct = sfx_rand_range(20, 42);
    p->sustain_punch = sfx_rand_range(0, 50);
    sfx_clamp_patch(p);
    g_sfx.active_gen = -1;
    ag_scpy(g_sfx.patch_tag, "RANDOM", (int)sizeof(g_sfx.patch_tag));
    g_sfx.dirty = 1;
    sfx_restart_playhead();
}

/* --- Pure Integer Fixed-Point DSP Synthesizer --- */

static void sfx_synthesize(void) {
    const SfxPatch *p = &g_sfx.patch;

    unsigned atk = ((unsigned)p->attack_ms * SFX_SAMPLE_RATE) / 1000u;
    unsigned sus = ((unsigned)p->sustain_ms * SFX_SAMPLE_RATE) / 1000u;
    unsigned dec = ((unsigned)p->decay_ms * SFX_SAMPLE_RATE) / 1000u;
    unsigned total = atk + sus + dec;

    if (total < SFX_MIN_SAMPLES) {
        dec += SFX_MIN_SAMPLES - total;
        total = SFX_MIN_SAMPLES;
    }
    if (total > SFX_MAX_SAMPLES) {
        /* Proportionally fit into 2.00s (22050 samples) */
        atk = (unsigned)(((unsigned long long)atk * SFX_MAX_SAMPLES) / total);
        sus = (unsigned)(((unsigned long long)sus * SFX_MAX_SAMPLES) / total);
        dec = SFX_MAX_SAMPLES - atk - sus;
        total = SFX_MAX_SAMPLES;
    }

    g_sfx.atk_samples = atk;
    g_sfx.sus_samples = sus;
    g_sfx.dec_samples = dec;
    g_sfx.total_samples = total;

    unsigned arp_sample = (total * (unsigned)p->arp_split_pct) / 100u;
    int arp_oct_q12 = (p->arp_semi * 4096) / 12;

    /* Vibrato LFO phase step per sample in 32-bit phase units */
    unsigned vib_inc = (unsigned)((((unsigned long long)p->vib_rate_hz) << 32) / SFX_SAMPLE_RATE);
    unsigned vib_phase = 0u;

    /* Main oscillator & noise LFSR state */
    unsigned osc_phase = 0u;
    unsigned long long n_accum = 0ULL;
    unsigned long long mix_n_accum = 0ULL;
    unsigned lfsr1 = 0xace1u;
    unsigned lfsr2 = 0xbeefu;
    int noise_hold1 = 0;
    int noise_hold2 = 0;

    /* 2-stage integer low-pass filter state & coefficient */
    int lp_alpha = 40 + ((p->lowpass * p->lowpass * 4056) / 10000);
    lp_alpha = ag_clamp(lp_alpha, 40, 4096);
    int lp1 = 0, lp2 = 0;

    /* Sustain onset punch base level */
    int base_sus = 16384 - (p->sustain_punch * 64);
    if (base_sus < 11000) base_sus = 11000;

    /* Square DC offset compensation for asymmetric duty cycle */
    int duty_th = (p->duty * 65536) / 100;
    int sq_dc = ((2 * p->duty - 100) * 16384) / 100;
    int tri_pk = ag_clamp(duty_th, 6554, 58982);

    int peak_abs = 0;
    unsigned long long sum_sq = 0ULL;

    for (int c = 0; c < SFX_CURVE_PTS; ++c) {
        g_sfx.env_curve[c] = 0;
        g_sfx.freq_curve[c] = (unsigned short)p->base_freq;
    }

    for (unsigned i = 0; i < total; ++i) {
        /* 1. Exact pitch trajectory (slide + arpeggio jump + vibrato LFO) */
        long long slide_num = (long long)p->pitch_slide * 3LL * 4096LL * (long long)i;
        int slide_oct = (int)(slide_num / (100LL * (long long)total));

        int cur_arp = (p->arp_semi != 0 && i >= arp_sample) ? arp_oct_q12 : 0;

        int vib_oct = 0;
        if (p->vibrato > 0) {
            int vib_s = sfx_sine_q14(vib_phase); /* -16384..+16384 */
            vib_oct = (int)(((long long)vib_s * (long long)p->vibrato * 1434LL) /
                            (16384LL * 100LL));
        }
        vib_phase += vib_inc;

        int total_oct = slide_oct + cur_arp + vib_oct;
        unsigned mul_q12 = sfx_pow2_q12(total_oct);
        unsigned freq_q8 = ((unsigned)p->base_freq * mul_q12) >> 4;
        if (freq_q8 < (35u << 8)) freq_q8 = 35u << 8;
        if (freq_q8 > (4800u << 8)) freq_q8 = 4800u << 8;

        unsigned freq_hz = freq_q8 >> 8;
        if (i == 0) g_sfx.start_freq_hz = (int)freq_hz;
        if (i == total - 1u) g_sfx.end_freq_hz = (int)freq_hz;

        unsigned phase_inc = (unsigned)((((unsigned long long)freq_q8) << 24) / SFX_SAMPLE_RATE);

        /* 2. Oscillator sample generation (-16384..+16384) */
        int p16 = (int)(osc_phase >> 16);
        int osc = 0;

        switch (p->waveform) {
        case WF_SQUARE:
            osc = ((p16 < duty_th) ? 16384 : -16384) - sq_dc;
            break;
        case WF_SAW:
            osc = 16384 - (p16 >> 1);
            break;
        case WF_SINE:
            osc = sfx_sine_q14(osc_phase);
            break;
        case WF_TRI:
            if (p16 < tri_pk) {
                osc = -16384 + (int)(((long long)p16 * 32768LL) / tri_pk);
            } else {
                osc = 16384 - (int)(((long long)(p16 - tri_pk) * 32768LL) / (65536 - tri_pk));
            }
            break;
        default: { /* WF_NOISE: frequency-clocked Galois LFSR */
            unsigned prev_hi = (unsigned)(n_accum >> 32);
            n_accum += (unsigned long long)phase_inc * 6ULL;
            if ((unsigned)(n_accum >> 32) != prev_hi || i == 0) {
                unsigned bit = lfsr1 & 1u;
                lfsr1 >>= 1;
                if (bit) lfsr1 ^= 0xb400u;
                int raw_n = (int)(lfsr1 & 0x7fffu) - 16384;
                if (p->duty < 35) {
                    /* Retro gritty 3-bit quantized noise at low duty */
                    raw_n = (raw_n / 4096) * 4096;
                }
                noise_hold1 = raw_n;
            }
            osc = noise_hold1;
            break;
        }
        }
        osc_phase += phase_inc;

        /* Optional crunchy LFSR noise mix (e.g. Hit/Hurt noise + saw) */
        if (p->noise_mix > 0 && p->waveform != WF_NOISE) {
            unsigned prev_hi = (unsigned)(mix_n_accum >> 32);
            mix_n_accum += (unsigned long long)phase_inc * 5ULL + 0x28000000ULL;
            if ((unsigned)(mix_n_accum >> 32) != prev_hi || i == 0) {
                unsigned bit = lfsr2 & 1u;
                lfsr2 >>= 1;
                if (bit) lfsr2 ^= 0xb400u;
                noise_hold2 = (int)(lfsr2 & 0x7fffu) - 16384;
            }
            int nm = p->noise_mix;
            osc = (osc * (100 - nm) + noise_hold2 * nm) / 100;
        }

        /* 3. Two-pole integer low-pass filter */
        if (p->lowpass < 98) {
            lp1 += ((osc - lp1) * lp_alpha) >> 12;
            lp2 += ((lp1 - lp2) * lp_alpha) >> 12;
            osc = lp2;
        }

        /* 4. ADSR amplitude envelope (0..16384) */
        int env = 0;
        if (i < atk) {
            env = (int)(((long long)i * 16384LL) / (long long)atk);
        } else if (i < atk + sus) {
            unsigned s_pos = i - atk;
            int punch = (sus > 0u)
                ? (int)(((long long)(16384 - base_sus) * (long long)(sus - s_pos)) / (long long)sus)
                : 0;
            env = base_sus + punch;
        } else {
            unsigned d_pos = i - atk - sus;
            unsigned rem = (d_pos < dec) ? (dec - d_pos) : 0u;
            if (dec > 0u) {
                int lin = (int)(((long long)rem * (long long)base_sus) / (long long)dec);
                int quad = (int)(((long long)lin * (long long)rem) / (long long)dec);
                env = (lin + quad) >> 1;
            } else {
                env = 0;
            }
        }

        /* Tiny anti-click fade on last 16 samples */
        if (total > 32u && i >= total - 16u) {
            unsigned tail = total - 1u - i;
            env = (env * (int)tail) / 16;
        }
        env = ag_clamp(env, 0, 16384);

        int sample = (int)(((long long)osc * (long long)env) >> 14);
        g_raw_buf[i] = sample;

        int absv = ag_abs(sample);
        if (absv > peak_abs) peak_abs = absv;
        sum_sq += (unsigned long long)((long long)sample * (long long)sample);

        /* Record exact curves for the 256-px ADSR & Pitch visualizer */
        unsigned bin = (unsigned)(((unsigned long long)i * (unsigned long long)SFX_CURVE_PTS) / total);
        if (bin < (unsigned)SFX_CURVE_PTS) {
            unsigned char e8 = (unsigned char)ag_clamp((env * 255) / 16384, 0, 255);
            if (e8 > g_sfx.env_curve[bin]) g_sfx.env_curve[bin] = e8;
            g_sfx.freq_curve[bin] = (unsigned short)freq_hz;
        }
    }

    /* Normalize cleanly into 8-bit unsigned PCM (0..255, centered at 128)
     * with a bounded gain ceiling so quiet filtered tails stay punchy. */
    int norm_div = peak_abs;
    if (norm_div < 3072) norm_div = 3072;

    int pcm_peak_dev = 0;
    for (unsigned i = 0; i < total; ++i) {
        int s = (g_raw_buf[i] * 116) / norm_div;
        s = ag_clamp(s, -126, 126);
        int dev = ag_abs(s);
        if (dev > pcm_peak_dev) pcm_peak_dev = dev;
        g_pcm_buf[i] = (unsigned char)(128 + s);
    }

    /* Build per-column min/max waveform envelope for crisp full-buffer scope */
    for (int col = 0; col < SFX_CURVE_PTS; ++col) {
        unsigned s0 = (unsigned)(((unsigned long long)col * total) / SFX_CURVE_PTS);
        unsigned s1 = (unsigned)(((unsigned long long)(col + 1) * total) / SFX_CURVE_PTS);
        if (s1 <= s0) s1 = s0 + 1u;
        if (s1 > total) s1 = total;
        unsigned char lo = 255u, hi = 0u;
        for (unsigned j = s0; j < s1; ++j) {
            unsigned char v = g_pcm_buf[j];
            if (v < lo) lo = v;
            if (v > hi) hi = v;
        }
        g_sfx.scope_min[col] = lo;
        g_sfx.scope_max[col] = hi;
    }

    /* Telemetry metrics */
    g_sfx.peak_pct = ag_clamp((pcm_peak_dev * 100) / 127, 0, 100);
    unsigned mean_sq = (unsigned)(sum_sq / (unsigned long long)total);
    unsigned rms_raw = ag_isqrt(mean_sq);
    unsigned rms_scaled = (rms_raw * 116u) / (unsigned)norm_div;
    g_sfx.rms_pct = ag_clamp((int)((rms_scaled * 100u) / 127u), 0, 100);
    g_sfx.dirty = 0;
}

/* --- WAV & BMP File Export --- */

static long sfx_export_wav_interactive(char *saved_path, int cap) {
    if (g_sfx.dirty) sfx_synthesize();
    ag_scpy(saved_path, "/home/user/sfx.wav", cap);
    long rc = ag_save_wav_u8(saved_path, g_pcm_buf, g_sfx.total_samples, SFX_SAMPLE_RATE);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(saved_path, "/home/user/sfx-", cap);
            sfx_str_cat_int(saved_path, cap, n);
            sfx_str_cat(saved_path, cap, ".wav");
            rc = ag_save_wav_u8(saved_path, g_pcm_buf, g_sfx.total_samples, SFX_SAMPLE_RATE);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void sfx_trigger_wav_export(unsigned now_ms) {
    char path[64];
    long rc = sfx_export_wav_interactive(path, (int)sizeof(path));
    if (rc > 44) {
        ag_scpy(g_sfx.status_msg, "Saved ", (int)sizeof(g_sfx.status_msg));
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), path);
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), " (");
        sfx_str_cat_int(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), rc);
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), "B) - play ");
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), path);
        ag_scpy(g_sfx.top_badge, "WAV EXPORTED!", (int)sizeof(g_sfx.top_badge));
        g_sfx.badge_until_ms = now_ms + 3000u;
    } else {
        ag_scpy(g_sfx.status_msg, "WAV export failed (err ", (int)sizeof(g_sfx.status_msg));
        sfx_str_cat_int(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), rc);
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), ")");
        ag_scpy(g_sfx.top_badge, "WAV ERROR", (int)sizeof(g_sfx.top_badge));
        g_sfx.badge_until_ms = now_ms + 3000u;
    }
}

static void sfx_do_bmp_export(unsigned now_ms) {
    char path[64];
    ag_scpy(path, "/home/user/vibesfx.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(path, "/home/user/vibesfx-", (int)sizeof(path));
            sfx_str_cat_int(path, (int)sizeof(path), n);
            sfx_str_cat(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    if (rc > 54) {
        ag_scpy(g_sfx.status_msg, "Saved studio snapshot to ", (int)sizeof(g_sfx.status_msg));
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), path);
        ag_scpy(g_sfx.top_badge, "BMP SAVED!", (int)sizeof(g_sfx.top_badge));
        g_sfx.badge_until_ms = now_ms + 2500u;
    } else {
        ag_scpy(g_sfx.status_msg, "BMP export failed (err ", (int)sizeof(g_sfx.status_msg));
        sfx_str_cat_int(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), rc);
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), ")");
        ag_scpy(g_sfx.top_badge, "BMP ERROR", (int)sizeof(g_sfx.top_badge));
        g_sfx.badge_until_ms = now_ms + 2500u;
    }
}

/* --- Custom Studio Slider Widget (Units + Bipolar Zero-Center Support) --- */

static int sfx_slider_widget(int x, int y, int w, int h, const char *label,
                             int *val, int vmin, int vmax, const char *unit,
                             int bipolar, unsigned accent, int selected,
                             int clicked, int mx, int my) {
    int changed = 0;
    if (clicked && ag_hit(mx, my, x, y, w, h) && vmax > vmin) {
        int rel = ag_clamp(mx - (x + 2), 0, ag_max(w - 4, 1));
        int nv = vmin + (rel * (vmax - vmin)) / ag_max(w - 4, 1);
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) {
            *val = nv;
            changed = 1;
        }
    }

    int v = ag_clamp(*val, vmin, vmax);
    int inner_w = w - 4;
    int pos = (vmax > vmin) ? ((v - vmin) * inner_w) / (vmax - vmin) : 0;

    unsigned bd = selected ? accent : AG_BORDER;
    ag_panel(x, y, w, h, AG_WELL, bd);

    unsigned fill_col = ag_blend(AG_PANEL2, accent, 125);
    if (bipolar && vmin < 0 && vmax > 0) {
        int zero_pos = ((0 - vmin) * inner_w) / (vmax - vmin);
        ag_rect(x + 2 + zero_pos, y + 2, 1, h - 4, AG_BORDER2);
        if (pos > zero_pos) {
            ag_rect(x + 2 + zero_pos, y + 2, pos - zero_pos, h - 4, fill_col);
        } else if (pos < zero_pos) {
            ag_rect(x + 2 + pos, y + 2, zero_pos - pos, h - 4, fill_col);
        }
    } else if (pos > 0) {
        ag_rect(x + 2, y + 2, pos, h - 4, fill_col);
    }

    /* Crisp thumb indicator */
    int tx = x + 2 + ag_clamp(pos - 1, 0, inner_w - 3);
    ag_rect(tx, y + 1, 3, h - 2, accent);

    /* Label & formatted value with unit */
    int ty = y + (h - 7) / 2;
    ag_text_clip(x + 5, ty, w - 46, label, selected ? 0xffffffu : AG_TEXT);

    char vbuf[20];
    vbuf[0] = 0;
    if (bipolar && v > 0) sfx_str_cat(vbuf, (int)sizeof(vbuf), "+");
    sfx_str_cat_int(vbuf, (int)sizeof(vbuf), v);
    if (unit && unit[0]) sfx_str_cat(vbuf, (int)sizeof(vbuf), unit);
    int vw = ag_slen(vbuf) * 6;
    ag_text(x + w - vw - 4, ty, vbuf, 0xffffffu);

    return changed;
}

/* --- Left Sidebar: 7 SFX Generators + Mutate/Random + Transport + Export --- */

static void sfx_draw_left_sidebar(int clicked, int mx, int my, unsigned now_ms) {
    ag_panel(LEFT_X, LEFT_Y, LEFT_W, LEFT_H, AG_PANEL, AG_BORDER);
    ag_rect(LEFT_X + 6, LEFT_Y + 5, 3, 7, AG_ACCENT);
    ag_text(LEFT_X + 12, LEFT_Y + 5, "SFX GENERATORS", AG_MUTED);

    int bx = LEFT_X + 6;
    int bw = LEFT_W - 12; /* 124 px */

    for (int g = 0; g < GEN_COUNT; ++g) {
        int by = LEFT_Y + 16 + g * 26;
        int active = (g_sfx.active_gen == g);
        unsigned col = sfx_gen_colors[g];

        unsigned bg = active ? ag_blend(AG_PANEL2, col, 95) : AG_PANEL2;
        unsigned bd = active ? col : AG_BORDER;
        ag_panel(bx, by, bw, 23, bg, bd);
        ag_rect(bx + 1, by + 1, 4, 21, active ? col : ag_blend(AG_PANEL2, col, 140));
        ag_text_clip(bx + 9, by + 8, bw - 12, sfx_gen_labels[g], active ? 0xffffffu : AG_TEXT);

        if (clicked && ag_hit(mx, my, bx, by, bw, 23)) {
            int canon = (g_sfx.active_gen != g);
            sfx_generate(g, canon);
            ag_scpy(g_sfx.status_msg, canon ? "Loaded " : "Generated variation: ",
                    (int)sizeof(g_sfx.status_msg));
            sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), sfx_gen_names[g]);
            sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg),
                        " (click again for new variation)");
        }
    }

    /* Divider */
    ag_rect(bx, LEFT_Y + 199, bw, 1, AG_BORDER);

    /* Mutate & Randomize */
    if (ag_button(bx, LEFT_Y + 204, 60, 22, "M:MUTATE", 0, AG_ACCENT2, clicked, mx, my)) {
        sfx_mutate();
        ag_scpy(g_sfx.status_msg, "Mutated current SFX patch parameters",
                (int)sizeof(g_sfx.status_msg));
        ag_scpy(g_sfx.top_badge, "MUTATED", (int)sizeof(g_sfx.top_badge));
        g_sfx.badge_until_ms = now_ms + 1400u;
    }
    if (ag_button(bx + 64, LEFT_Y + 204, 60, 22, "R:RAND", 0, AG_WARN, clicked, mx, my)) {
        sfx_randomize();
        ag_scpy(g_sfx.status_msg, "Randomized full DSP synth patch",
                (int)sizeof(g_sfx.status_msg));
        ag_scpy(g_sfx.top_badge, "RANDOMIZED", (int)sizeof(g_sfx.top_badge));
        g_sfx.badge_until_ms = now_ms + 1400u;
    }

    /* Replay & Loop */
    if (ag_button(bx, LEFT_Y + 230, 74, 22, "REPLAY", g_sfx.playing, AG_OK, clicked, mx, my)) {
        sfx_restart_playhead();
        ag_scpy(g_sfx.status_msg, "Replaying waveform scrub...",
                (int)sizeof(g_sfx.status_msg));
    }
    if (ag_button(bx + 78, LEFT_Y + 230, 46, 22, "LOOP", g_sfx.loop, AG_ACCENT, clicked, mx, my)) {
        g_sfx.loop = !g_sfx.loop;
        if (g_sfx.loop && !g_sfx.playing) sfx_restart_playhead();
    }

    /* Divider */
    ag_rect(bx, LEFT_Y + 256, bw, 1, AG_BORDER);

    /* WAV & BMP Export */
    if (ag_button(bx, LEFT_Y + 261, bw, 21, "S: EXPORT WAV", 1, AG_ACCENT, clicked, mx, my)) {
        sfx_trigger_wav_export(now_ms);
    }
    if (ag_button(bx, LEFT_Y + 286, bw, 20, "E: EXPORT BMP", 0, AG_BORDER2, clicked, mx, my)) {
        g_sfx.pending_bmp = 1;
    }
}

/* --- Center Top Visualizer: Full Time-Domain Waveform Scope + Playhead --- */

static int sfx_playhead_x(void) {
    if (g_sfx.total_samples == 0u) return 0;
    unsigned ps = g_sfx.play_sample;
    if (ps >= g_sfx.total_samples) ps = g_sfx.total_samples - 1u;
    int px = (int)(((unsigned long long)ps * (unsigned long long)(PLOT_W - 1)) /
                   (unsigned long long)(g_sfx.total_samples > 1u ? g_sfx.total_samples - 1u : 1u));
    return ag_clamp(px, 0, PLOT_W - 1);
}

static void sfx_draw_scope(int clicked, int mx, int my) {
    ag_panel(MID_X, SCOPE_Y, MID_W, SCOPE_H, AG_PANEL, AG_BORDER);

    /* Header */
    ag_text(MID_X + 6, SCOPE_Y + 5, "WAVEFORM SCOPE", AG_MUTED);
    unsigned dur_ms = (g_sfx.total_samples * 1000u) / SFX_SAMPLE_RATE;
    char hdr[32];
    hdr[0] = 0;
    sfx_str_cat_int(hdr, (int)sizeof(hdr), (long)dur_ms);
    sfx_str_cat(hdr, (int)sizeof(hdr), "ms  11kHz 8B");
    int hw = ag_slen(hdr) * 6;
    ag_text(MID_X + MID_W - hw - 6, SCOPE_Y + 5, hdr, AG_ACCENT);

    /* Scope well */
    ag_panel(PLOT_X - 1, SCOPE_IY - 1, PLOT_W + 2, SCOPE_IH + 2, AG_WELL, AG_BORDER);

    int cy = SCOPE_IY + SCOPE_IH / 2;
    int half_h = SCOPE_IH / 2 - 4;

    /* Graticule */
    for (int gx = 64; gx < PLOT_W; gx += 64) {
        ag_rect(PLOT_X + gx, SCOPE_IY, 1, SCOPE_IH, 0x151e30u);
    }
    ag_rect(PLOT_X, SCOPE_IY + SCOPE_IH / 4, PLOT_W, 1, 0x151e30u);
    ag_rect(PLOT_X, SCOPE_IY + (SCOPE_IH * 3) / 4, PLOT_W, 1, 0x151e30u);
    ag_rect(PLOT_X, cy, PLOT_W, 1, 0x263552u);

    /* Click inside scope to scrub playhead directly */
    if (clicked && ag_hit(mx, my, PLOT_X, SCOPE_IY, PLOT_W, SCOPE_IH) && g_sfx.total_samples > 0u) {
        int rel = ag_clamp(mx - PLOT_X, 0, PLOT_W - 1);
        g_sfx.play_sample = (unsigned)(((unsigned long long)rel * g_sfx.total_samples) / PLOT_W);
        g_sfx.play_frac = 0;
        g_sfx.loop_wait_ms = 0;
        g_sfx.playing = 1;
    }

    int play_x = sfx_playhead_x();
    unsigned base_col = (g_sfx.active_gen >= 0) ? sfx_gen_colors[g_sfx.active_gen] : AG_ACCENT;
    unsigned fill_dim = ag_blend(AG_WELL, base_col, 72);
    unsigned fill_lit = ag_blend(AG_WELL, base_col, 130);
    unsigned edge_dim = ag_blend(base_col, 0xffffffu, 40);
    unsigned edge_lit = ag_blend(base_col, 0xffffffu, 110);

    int prev_hi = cy, prev_lo = cy;
    for (int x = 0; x < PLOT_W; ++x) {
        int s_hi = (int)g_sfx.scope_max[x] - 128;
        int s_lo = (int)g_sfx.scope_min[x] - 128;
        int y_top = ag_clamp(cy - (s_hi * half_h) / 128, SCOPE_IY + 1, SCOPE_IY + SCOPE_IH - 2);
        int y_bot = ag_clamp(cy - (s_lo * half_h) / 128, SCOPE_IY + 1, SCOPE_IY + SCOPE_IH - 2);
        if (y_bot < y_top) { int t = y_top; y_top = y_bot; y_bot = t; }

        int swept = (x <= play_x);
        unsigned fcol = swept ? fill_lit : fill_dim;
        unsigned ecol = swept ? edge_lit : edge_dim;

        /* Shaded PCM envelope column */
        ag_rect(PLOT_X + x, y_top, 1, y_bot - y_top + 1, fcol);

        /* Crisp upper/lower peak trace */
        if (x > 0) {
            ag_line(PLOT_X + x - 1, prev_hi, PLOT_X + x, y_top, ecol);
            ag_line(PLOT_X + x - 1, prev_lo, PLOT_X + x, y_bot, ecol);
        }
        ag_px(PLOT_X + x, y_top, 0xffffffu);
        ag_px(PLOT_X + x, y_bot, ecol);

        prev_hi = y_top;
        prev_lo = y_bot;
    }

    /* Animated playhead trail + cursor + live sample marker */
    for (int t = 1; t <= 10; ++t) {
        int tx = play_x - t;
        if (tx >= 0) {
            ag_rect_a(PLOT_X + tx, SCOPE_IY, 1, SCOPE_IH, base_col, (11 - t) * 7);
        }
    }
    ag_rect(PLOT_X + play_x, SCOPE_IY, 1, SCOPE_IH, 0xffffffu);
    /* Scrubber crown triangle (clamped inside scope well) */
    int tri_l = ag_max(PLOT_X + play_x - 3, PLOT_X);
    int tri_r = ag_min(PLOT_X + play_x + 3, PLOT_X + PLOT_W - 1);
    ag_tri(tri_l, SCOPE_IY,
           tri_r, SCOPE_IY,
           PLOT_X + play_x, SCOPE_IY + 4, 0xffffffu);

    int live_amp = 0;
    if (g_sfx.total_samples > 0u) {
        unsigned ps = g_sfx.play_sample;
        if (ps >= g_sfx.total_samples) ps = g_sfx.total_samples - 1u;
        int sv = (int)g_pcm_buf[ps] - 128;
        live_amp = ag_abs(sv);
        int py = ag_clamp(cy - (sv * half_h) / 128, SCOPE_IY + 2, SCOPE_IY + SCOPE_IH - 3);
        ag_fill_circle(PLOT_X + play_x, py, 2, 0xffffffu);
    }

    /* Scope footer: time readout + live VU bar + peak % */
    int fy = SCOPE_IY + SCOPE_IH + 5;
    unsigned cur_ms = (g_sfx.play_sample * 1000u) / SFX_SAMPLE_RATE;
    char tbuf[28];
    ag_scpy(tbuf, "T:", (int)sizeof(tbuf));
    sfx_str_cat_int(tbuf, (int)sizeof(tbuf), (long)cur_ms);
    sfx_str_cat(tbuf, (int)sizeof(tbuf), "/");
    sfx_str_cat_int(tbuf, (int)sizeof(tbuf), (long)dur_ms);
    sfx_str_cat(tbuf, (int)sizeof(tbuf), "ms");
    ag_text(PLOT_X, fy, tbuf, AG_TEXT);

    /* Live playhead amplitude meter */
    int vu_x = PLOT_X + 104;
    int vu_w = 96;
    ag_panel(vu_x, fy + 1, vu_w, 6, AG_WELL, AG_BORDER);
    int vu_fill = (live_amp * (vu_w - 2)) / 127;
    if (vu_fill > 0) {
        for (int vx = 0; vx < vu_fill; ++vx) {
            unsigned vc = (vx < (vu_w * 6) / 10) ? AG_OK :
                          ((vx < (vu_w * 85) / 100) ? AG_WARN : AG_DANGER);
            ag_rect(vu_x + 1 + vx, fy + 2, 1, 4, vc);
        }
    }

    char pkbuf[16];
    ag_scpy(pkbuf, "PK ", (int)sizeof(pkbuf));
    sfx_str_cat_int(pkbuf, (int)sizeof(pkbuf), g_sfx.peak_pct);
    sfx_str_cat(pkbuf, (int)sizeof(pkbuf), "%");
    int pw = ag_slen(pkbuf) * 6;
    ag_text(PLOT_X + PLOT_W - pw, fy, pkbuf, AG_MUTED);
}

/* --- Center Bottom Visualizer: Exact ADSR Envelope & Pitch Curve Overlay --- */

static int sfx_freq_to_y(unsigned hz) {
    /* Log-octave plot spanning 50 Hz (bottom) .. 3200 Hz (top) = 6 octaves */
    const int log_lo = 1424; /* sfx_log2_q8(50) */
    const int log_hi = 2960; /* sfx_log2_q8(3200) */
    int lv = sfx_log2_q8(hz < 35u ? 35u : hz);
    int norm = ((lv - log_lo) * (CURVE_IH - 10)) / (log_hi - log_lo);
    norm = ag_clamp(norm, 0, CURVE_IH - 10);
    return CURVE_IY + CURVE_IH - 5 - norm;
}

static int sfx_env_to_y(int env8) {
    int norm = (env8 * (CURVE_IH - 10)) / 255;
    norm = ag_clamp(norm, 0, CURVE_IH - 10);
    return CURVE_IY + CURVE_IH - 5 - norm;
}

static void sfx_draw_curves(void) {
    ag_panel(MID_X, CURVE_Y, MID_W, CURVE_H, AG_PANEL, AG_BORDER);

    /* Header + legend */
    ag_text(MID_X + 6, CURVE_Y + 5, "ADSR & PITCH CURVE", AG_MUTED);
    ag_rect(MID_X + MID_W - 84, CURVE_Y + 6, 6, 5, AG_OK);
    ag_text(MID_X + MID_W - 76, CURVE_Y + 5, "ENV", AG_OK);
    ag_rect(MID_X + MID_W - 44, CURVE_Y + 6, 6, 5, AG_WARN);
    ag_text(MID_X + MID_W - 36, CURVE_Y + 5, "FRQ", AG_WARN);

    /* Graph well */
    ag_panel(PLOT_X - 1, CURVE_IY - 1, PLOT_W + 2, CURVE_IH + 2, AG_WELL, AG_BORDER);

    /* Phase region tint bands (Attack / Sustain / Decay) */
    unsigned tot = g_sfx.total_samples > 0u ? g_sfx.total_samples : 1u;
    int x_atk = (int)(((unsigned long long)g_sfx.atk_samples * PLOT_W) / tot);
    int x_sus = (int)(((unsigned long long)(g_sfx.atk_samples + g_sfx.sus_samples) * PLOT_W) / tot);
    x_atk = ag_clamp(x_atk, 0, PLOT_W);
    x_sus = ag_clamp(x_sus, x_atk, PLOT_W);

    if (x_atk > 0) ag_rect_a(PLOT_X, CURVE_IY, x_atk, CURVE_IH, 0x38bdf8u, 16);
    if (x_sus > x_atk) ag_rect_a(PLOT_X + x_atk, CURVE_IY, x_sus - x_atk, CURVE_IH, 0x22c55eu, 14);
    if (PLOT_W > x_sus) ag_rect_a(PLOT_X + x_sus, CURVE_IY, PLOT_W - x_sus, CURVE_IH, 0xa855f7u, 14);

    /* Horizontal reference gridlines */
    for (int r = 1; r <= 3; ++r) {
        ag_rect(PLOT_X, CURVE_IY + (CURVE_IH * r) / 4, PLOT_W, 1, 0x151e30u);
    }

    /* Dashed vertical phase boundary dividers */
    for (int dy = 2; dy < CURVE_IH - 2; dy += 4) {
        if (x_atk > 1 && x_atk < PLOT_W - 1) ag_rect(PLOT_X + x_atk, CURVE_IY + dy, 1, 2, 0x3b4d6eu);
        if (x_sus > 1 && x_sus < PLOT_W - 1) ag_rect(PLOT_X + x_sus, CURVE_IY + dy, 1, 2, 0x3b4d6eu);
    }

    /* Phase labels where wide enough */
    if (x_atk >= 12) ag_text(PLOT_X + x_atk / 2 - 2, CURVE_IY + 3, "A", 0x67c8f8u);
    if (x_sus - x_atk >= 12) ag_text(PLOT_X + (x_atk + x_sus) / 2 - 2, CURVE_IY + 3, "S", 0x4ade80u);
    if (PLOT_W - x_sus >= 12) ag_text(PLOT_X + (x_sus + PLOT_W) / 2 - 2, CURVE_IY + 3, "D", 0xc084fcu);

    /* 1. ADSR Envelope shaded area + bright emerald trace */
    int base_y = CURVE_IY + CURVE_IH - 5;
    int prev_ey = base_y;
    for (int x = 0; x < PLOT_W; ++x) {
        int ey = sfx_env_to_y((int)g_sfx.env_curve[x]);
        if (ey < base_y) {
            ag_rect_a(PLOT_X + x, ey, 1, base_y - ey, AG_OK, 44);
        }
        if (x > 0) {
            ag_line(PLOT_X + x - 1, prev_ey, PLOT_X + x, ey, AG_OK);
            ag_line(PLOT_X + x - 1, ag_max(prev_ey - 1, CURVE_IY + 1),
                    PLOT_X + x, ag_max(ey - 1, CURVE_IY + 1), ag_blend(AG_OK, 0xffffffu, 70));
        }
        prev_ey = ey;
    }

    /* 2. Exact Pitch Frequency Trajectory (amber/gold 2px trace) */
    int prev_fy = sfx_freq_to_y(g_sfx.freq_curve[0]);
    for (int x = 1; x < PLOT_W; ++x) {
        int fy = sfx_freq_to_y(g_sfx.freq_curve[x]);
        ag_line(PLOT_X + x - 1, prev_fy, PLOT_X + x, fy, AG_WARN);
        ag_line(PLOT_X + x - 1, ag_max(prev_fy - 1, CURVE_IY + 1),
                PLOT_X + x, ag_max(fy - 1, CURVE_IY + 1), 0xfde047u);
        prev_fy = fy;
    }

    /* 3. Synchronized Playhead Cursor + Glowing Marker Dots on Both Curves */
    int play_x = sfx_playhead_x();
    ag_rect_a(PLOT_X + play_x, CURVE_IY, 1, CURVE_IH, 0xffffffu, 150);

    int cur_ey = sfx_env_to_y((int)g_sfx.env_curve[play_x]);
    int cur_fy = sfx_freq_to_y(g_sfx.freq_curve[play_x]);
    ag_fill_circle(PLOT_X + play_x, cur_ey, 2, AG_OK);
    ag_px(PLOT_X + play_x, cur_ey, 0xffffffu);
    ag_fill_circle(PLOT_X + play_x, cur_fy, 2, AG_WARN);
    ag_px(PLOT_X + play_x, cur_fy, 0xffffffu);

    /* Footer telemetry: frequency trajectory + instantaneous frequency + RMS */
    int ty = CURVE_IY + CURVE_IH + 8;
    char fbuf[48];
    ag_scpy(fbuf, "F:", (int)sizeof(fbuf));
    sfx_str_cat_int(fbuf, (int)sizeof(fbuf), g_sfx.start_freq_hz);
    sfx_str_cat(fbuf, (int)sizeof(fbuf), ">");
    sfx_str_cat_int(fbuf, (int)sizeof(fbuf), g_sfx.end_freq_hz);
    sfx_str_cat(fbuf, (int)sizeof(fbuf), "Hz  @");
    sfx_str_cat_int(fbuf, (int)sizeof(fbuf), (long)g_sfx.freq_curve[play_x]);
    sfx_str_cat(fbuf, (int)sizeof(fbuf), "Hz");
    ag_text_clip(PLOT_X, ty, 190, fbuf, AG_WARN);

    char rbuf[20];
    ag_scpy(rbuf, "RMS ", (int)sizeof(rbuf));
    sfx_str_cat_int(rbuf, (int)sizeof(rbuf), g_sfx.rms_pct);
    sfx_str_cat(rbuf, (int)sizeof(rbuf), "%");
    int rw = ag_slen(rbuf) * 6;
    ag_text(PLOT_X + PLOT_W - rw, ty, rbuf, AG_OK);
}

/* --- Right Column: Waveform Selector + 10 DSP Parameter Sliders --- */

typedef struct {
    const char *label;
    int vmin;
    int vmax;
    int step;
    const char *unit;
    int bipolar;
    unsigned accent;
} SliderSpec;

static const SliderSpec sfx_slider_specs[SL_COUNT] = {
    { "BASE FREQ",       60, 2400, 40, "Hz", 0, AG_ACCENT  },
    { "PITCH SLIDE",   -100,  100,  5, "",   1, AG_WARN    },
    { "ATTACK",           0,  500, 10, "ms", 0, AG_OK      },
    { "SUSTAIN",         10,  700, 20, "ms", 0, AG_OK      },
    { "DECAY",           20,  800, 25, "ms", 0, AG_OK      },
    { "DUTY CYCLE",      10,   90,  5, "%",  0, AG_ACCENT2 },
    { "VIBRATO DEPTH",    0,  100,  5, "%",  0, AG_WARN    },
    { "LOW-PASS FILTER",  5,  100,  5, "%",  0, AG_ACCENT  },
    { "ARP JUMP",       -12,   12,  1, "st", 1, AG_ACCENT2 },
    { "NOISE MIX",        0,  100,  5, "%",  0, AG_DANGER  }
};

static int *sfx_slider_ptr(int idx) {
    switch (idx) {
    case SL_BASE_FREQ: return &g_sfx.patch.base_freq;
    case SL_SLIDE:     return &g_sfx.patch.pitch_slide;
    case SL_ATTACK:    return &g_sfx.patch.attack_ms;
    case SL_SUSTAIN:   return &g_sfx.patch.sustain_ms;
    case SL_DECAY:     return &g_sfx.patch.decay_ms;
    case SL_DUTY:      return &g_sfx.patch.duty;
    case SL_VIBRATO:   return &g_sfx.patch.vibrato;
    case SL_LOWPASS:   return &g_sfx.patch.lowpass;
    case SL_ARP:       return &g_sfx.patch.arp_semi;
    default:           return &g_sfx.patch.noise_mix;
    }
}

static void sfx_draw_dsp_rack(int clicked, int mx, int my) {
    ag_panel(RIGHT_X, RIGHT_Y, RIGHT_W, RIGHT_H, AG_PANEL, AG_BORDER);
    ag_rect(RIGHT_X + 6, RIGHT_Y + 5, 3, 7, AG_WARN);
    ag_text(RIGHT_X + 12, RIGHT_Y + 5, "DSP SYNTH RACK", AG_MUTED);
    ag_text(RIGHT_X + RIGHT_W - 42, RIGHT_Y + 5, "W:WAVE", AG_MUTED);

    /* 5 Waveform buttons (Square, Saw, Sine, Triangle, Noise) */
    int wx0 = RIGHT_X + 5;
    int wy = RIGHT_Y + 17;
    for (int w = 0; w < WF_COUNT; ++w) {
        int bx = wx0 + w * 42;
        int active = (g_sfx.patch.waveform == w);
        if (ag_button(bx, wy, 40, 21, sfx_wf_short[w], active, sfx_wf_colors[w],
                      clicked, mx, my)) {
            g_sfx.patch.waveform = w;
            g_sfx.dirty = 1;
            sfx_restart_playhead();
            ag_scpy(g_sfx.status_msg, "Waveform: ", (int)sizeof(g_sfx.status_msg));
            sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), sfx_wf_full[w]);
        }
    }

    /* 10 DSP Parameter Sliders */
    int sx = RIGHT_X + 5;
    int sw = RIGHT_W - 10; /* 208 px */
    for (int i = 0; i < SL_COUNT; ++i) {
        int sy = RIGHT_Y + 43 + i * 26;
        const SliderSpec *sp = &sfx_slider_specs[i];
        int *ptr = sfx_slider_ptr(i);

        if (clicked && ag_hit(mx, my, sx, sy, sw, 22)) {
            g_sfx.sel_slider = i;
        }

        if (sfx_slider_widget(sx, sy, sw, 22, sp->label, ptr, sp->vmin, sp->vmax,
                              sp->unit, sp->bipolar, sp->accent,
                              (g_sfx.sel_slider == i), clicked, mx, my)) {
            sfx_clamp_patch(&g_sfx.patch);
            g_sfx.dirty = 1;
            sfx_restart_playhead();
        }
    }
}

/* --- Full Frame Composer --- */

static void sfx_draw_frame(int clicked, int mx, int my, unsigned now_ms) {
    ag_clear(AG_BG);

    char pill[32];
    if (g_sfx.top_badge[0] && (int)(g_sfx.badge_until_ms - now_ms) > 0) {
        ag_scpy(pill, g_sfx.top_badge, (int)sizeof(pill));
    } else {
        ag_scpy(pill, g_sfx.patch_tag, (int)sizeof(pill));
        sfx_str_cat(pill, (int)sizeof(pill), "  ");
        sfx_str_cat(pill, (int)sizeof(pill), sfx_wf_short[g_sfx.patch.waveform]);
    }
    ag_topbar("VIBESFX", "Retro Game SFX Synth Studio", pill);

    sfx_draw_left_sidebar(clicked, mx, my, now_ms);
    sfx_draw_scope(clicked, mx, my);
    sfx_draw_curves();
    sfx_draw_dsp_rack(clicked, mx, my);

    /* Right status bar metrics */
    char right[40];
    unsigned wav_bytes = 44u + g_sfx.total_samples;
    unsigned kb10 = (wav_bytes * 10u + 512u) / 1024u;
    right[0] = 0;
    sfx_str_cat_int(right, (int)sizeof(right), (long)g_sfx.total_samples);
    sfx_str_cat(right, (int)sizeof(right), " smp  ");
    sfx_str_cat_int(right, (int)sizeof(right), (long)(kb10 / 10u));
    sfx_str_cat(right, (int)sizeof(right), ".");
    sfx_str_cat_int(right, (int)sizeof(right), (long)(kb10 % 10u));
    sfx_str_cat(right, (int)sizeof(right), "KB");

    ag_statusbar(g_sfx.status_msg, right);
}

/* --- Keyboard Controls --- */

static int sfx_handle_key(int key, unsigned now_ms) {
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1;
    }
    if (key >= '1' && key <= '7') {
        int g = key - '1';
        int canon = (g_sfx.active_gen != g);
        sfx_generate(g, canon);
        ag_scpy(g_sfx.status_msg, canon ? "Loaded " : "Generated variation: ",
                (int)sizeof(g_sfx.status_msg));
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg), sfx_gen_names[g]);
    } else if (key == 'm' || key == 'M') {
        sfx_mutate();
        ag_scpy(g_sfx.status_msg, "Mutated current SFX patch",
                (int)sizeof(g_sfx.status_msg));
        ag_scpy(g_sfx.top_badge, "MUTATED", (int)sizeof(g_sfx.top_badge));
        g_sfx.badge_until_ms = now_ms + 1400u;
    } else if (key == 'r' || key == 'R') {
        sfx_randomize();
        ag_scpy(g_sfx.status_msg, "Randomized full DSP patch",
                (int)sizeof(g_sfx.status_msg));
        ag_scpy(g_sfx.top_badge, "RANDOMIZED", (int)sizeof(g_sfx.top_badge));
        g_sfx.badge_until_ms = now_ms + 1400u;
    } else if (key == 's' || key == 'S') {
        sfx_trigger_wav_export(now_ms);
    } else if (key == 'e' || key == 'E') {
        g_sfx.pending_bmp = 1;
    } else if (key == 'w' || key == 'W') {
        g_sfx.patch.waveform = (g_sfx.patch.waveform + 1) % WF_COUNT;
        g_sfx.dirty = 1;
        sfx_restart_playhead();
        ag_scpy(g_sfx.status_msg, "Waveform: ", (int)sizeof(g_sfx.status_msg));
        sfx_str_cat(g_sfx.status_msg, (int)sizeof(g_sfx.status_msg),
                    sfx_wf_full[g_sfx.patch.waveform]);
    } else if (key == ' ') {
        sfx_restart_playhead();
    } else if (key == 'l' || key == 'L') {
        g_sfx.loop = !g_sfx.loop;
        if (g_sfx.loop && !g_sfx.playing) sfx_restart_playhead();
    } else if (key == '\t' || key == 'j' || key == 'J' || key == ']') {
        g_sfx.sel_slider = (g_sfx.sel_slider + 1) % SL_COUNT;
    } else if (key == 'k' || key == 'K' || key == '[') {
        g_sfx.sel_slider = (g_sfx.sel_slider + SL_COUNT - 1) % SL_COUNT;
    } else if (key == '+' || key == '=') {
        const SliderSpec *sp = &sfx_slider_specs[g_sfx.sel_slider];
        int *ptr = sfx_slider_ptr(g_sfx.sel_slider);
        *ptr = ag_clamp(*ptr + sp->step, sp->vmin, sp->vmax);
        g_sfx.dirty = 1;
        sfx_restart_playhead();
    } else if (key == '-' || key == '_') {
        const SliderSpec *sp = &sfx_slider_specs[g_sfx.sel_slider];
        int *ptr = sfx_slider_ptr(g_sfx.sel_slider);
        *ptr = ag_clamp(*ptr - sp->step, sp->vmin, sp->vmax);
        g_sfx.dirty = 1;
        sfx_restart_playhead();
    }
    return 0;
}

/* --- CLI Help & Self-Test --- */

static void sfx_print_help(void) {
    vibe_print(
        "VibeSFX - Retro Procedural Game SFX Synthesizer Studio\n"
        "Usage: run vibesfx [options]\n"
        "  (no args)     Launch 640x360 interactive SFX studio\n"
        "  --self-test   Synthesize Laser/Coin/Explosion & export /home/user/vibesfx-test.wav\n"
        "  --help        Show this usage message\n"
        "Studio keys:\n"
        "  1-7: Generators (Laser/Coin/Explosion/Powerup/Jump/Hit/Blip)\n"
        "  M: Mutate   R: Randomize   W: Waveform   Space: Replay   L: Loop\n"
        "  Tab/[/]: Select slider   -/+: Adjust   S: Export WAV   E: Export BMP   Q/Esc: Quit\n"
    );
}

static int sfx_verify_patch_pcm(const char *name, unsigned long long *energy_out) {
    if (g_sfx.total_samples < SFX_MIN_SAMPLES || g_sfx.total_samples > SFX_MAX_SAMPLES) {
        vibe_print("vibesfx: invalid sample count for ");
        vibe_print(name);
        vibe_print("\n");
        return 0;
    }

    int lo = 255, hi = 0;
    long long sum = 0;
    for (unsigned i = 0; i < g_sfx.total_samples; ++i) {
        int v = (int)g_pcm_buf[i];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
        sum += v;
    }
    int mean = (int)(sum / (long long)g_sfx.total_samples);

    unsigned long long var_acc = 0ULL;
    for (unsigned i = 0; i < g_sfx.total_samples; ++i) {
        long long d = (long long)g_pcm_buf[i] - (long long)mean;
        var_acc += (unsigned long long)(d * d);
    }
    unsigned long long variance = var_acc / (unsigned long long)g_sfx.total_samples;
    if (energy_out) *energy_out = variance;

    if (hi - lo < 80 || variance < 100ULL) {
        vibe_print("vibesfx: flat PCM variance for ");
        vibe_print(name);
        vibe_print("\n");
        return 0;
    }
    return 1;
}

static int sfx_run_self_test(void) {
    if (sfx_alloc_buffers() < 0) {
        vibe_print("vibesfx: alloc failed\n");
        return 1;
    }
    g_sfx.rng_state = 0x51f8a3c7u;

    /* 1. Laser patch: downward sweep + non-flat PCM variance */
    sfx_generate(GEN_LASER, 1);
    sfx_synthesize();
    if (!sfx_verify_patch_pcm("laser", (unsigned long long *)0)) return 1;
    if (g_sfx.end_freq_hz >= g_sfx.start_freq_hz) {
        vibe_print("vibesfx: laser did not sweep downward\n");
        return 1;
    }

    /* 2. Coin patch: dual-tone upward arpeggio + non-flat PCM variance */
    sfx_generate(GEN_COIN, 1);
    sfx_synthesize();
    if (!sfx_verify_patch_pcm("coin", (unsigned long long *)0)) return 1;
    if (g_sfx.end_freq_hz <= g_sfx.start_freq_hz) {
        vibe_print("vibesfx: coin arpeggio did not step upward\n");
        return 1;
    }

    /* 3. Explosion patch: filtered LFSR noise + decay + WAV export */
    sfx_generate(GEN_EXPLOSION, 1);
    sfx_synthesize();
    if (!sfx_verify_patch_pcm("explosion", (unsigned long long *)0)) return 1;
    if (g_sfx.env_curve[24] <= g_sfx.env_curve[240]) {
        vibe_print("vibesfx: explosion did not decay\n");
        return 1;
    }

    const char *path = "/home/user/vibesfx-test.wav";
    long rc = ag_save_wav_u8(path, g_pcm_buf, g_sfx.total_samples, SFX_SAMPLE_RATE);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(path);
        if (sz <= 44) {
            vibe_print("vibesfx: existing test wav invalid\n");
            return 1;
        }
    } else if (rc <= 44) {
        vibe_print("vibesfx: wav export failed\n");
        return 1;
    }

    vibe_print("vibesfx: OK\n");
    return 0;
}

/* --- Entry Point --- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            sfx_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return sfx_run_self_test();
        }
        vibe_print("vibesfx: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        sfx_print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibesfx: canvas unavailable\n");
        return 1;
    }
    if (sfx_alloc_buffers() < 0) {
        vibe_print("vibesfx: out of memory\n");
        return 1;
    }

    unsigned seed = (unsigned)vibe_clock_ms();
    g_sfx.rng_state = seed ? (seed ^ 0x9e3779b9u) : 0x51f8a3c7u;
    g_sfx.loop = 1;
    g_sfx.sel_slider = SL_BASE_FREQ;
    sfx_generate(GEN_LASER, 1);
    sfx_synthesize();
    ag_scpy(g_sfx.status_msg,
            "1-7:Gen  M:Mut  R:Rnd  W:Wave  Space:Play  S:WAV  E:BMP  Q:Quit",
            (int)sizeof(g_sfx.status_msg));

    unsigned last_ms = (unsigned)vibe_clock_ms();

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 200u) dt_ms = 200u;
        last_ms = now_ms;

        /* Advance animated playhead in real time at 11025 Hz */
        if (g_sfx.playing && g_sfx.total_samples > 0u && dt_ms > 0u) {
            if (g_sfx.loop_wait_ms > 0u) {
                if (dt_ms >= g_sfx.loop_wait_ms) {
                    g_sfx.loop_wait_ms = 0u;
                    g_sfx.play_sample = 0u;
                    g_sfx.play_frac = 0u;
                } else {
                    g_sfx.loop_wait_ms -= dt_ms;
                }
            } else {
                unsigned long long acc =
                    (unsigned long long)dt_ms * (unsigned long long)SFX_SAMPLE_RATE +
                    (unsigned long long)g_sfx.play_frac;
                unsigned adv = (unsigned)(acc / 1000u);
                g_sfx.play_frac = (unsigned)(acc % 1000u);
                if (g_sfx.play_sample + adv >= g_sfx.total_samples) {
                    g_sfx.play_sample = g_sfx.total_samples - 1u;
                    if (g_sfx.loop) {
                        g_sfx.loop_wait_ms = SFX_LOOP_GAP_MS;
                    } else {
                        g_sfx.playing = 0;
                    }
                } else {
                    g_sfx.play_sample += adv;
                }
            }
        }

        /* Drain queued key events */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (sfx_handle_key((int)k, now_ms)) { quit = 1; break; }
        }
        if (quit) break;

        /* Process next queued mouse click */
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

        if (g_sfx.dirty) sfx_synthesize();
        sfx_draw_frame(clicked, mx, my, now_ms);

        /* Immediately re-synthesize & redraw if a click modified DSP state */
        if (g_sfx.dirty) {
            sfx_synthesize();
            sfx_draw_frame(0, 0, 0, now_ms);
        } else if (clicked) {
            sfx_draw_frame(0, 0, 0, now_ms);
        }

        /* Snapshot BMP from freshly rendered studio framebuffer */
        if (g_sfx.pending_bmp) {
            g_sfx.pending_bmp = 0;
            sfx_do_bmp_export(now_ms);
            sfx_draw_frame(0, 0, 0, now_ms);
        }

        if (ag_present() < 0) break;
        vibe_sleep(25);
    }

    return 0;
}
