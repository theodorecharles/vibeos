/* VibeGuitar — 6-String Rosewood Fretboard Studio, Chord & Scale Voicing
 * Explorer & Real Karplus-Strong Plucked-String Physical Modeling Synthesizer
 * for VibeOS (x86-64 ELF64, 640x360).
 *
 * Pure integer fixed-point DSP at 11025 Hz (zero libc, zero floating-point):
 *   - 6-String x 12-Fret Rosewood Fretboard with procedural woodgrain, bone
 *     nut, nickel frets, mother-of-pearl inlay dots (frets 3, 5, 7, 9, 12),
 *     clickable (string, fret) plucking, X/O nut toggles & vibrating strings
 *   - Pure-integer Karplus-Strong plucked-string physical model with shaped
 *     pick-position noise excitation, allpass fractional-delay tuning (<1 cent
 *     A440 equal temperament), frequency-compensated damping, acoustic body
 *     resonance, Brightness/Damping/Strum-Speed sliders & Tone mode selector
 *   - 12 Essential Chords (C, G, D, A, E, F, Am, Em, Dm, Bm, Cmaj7, G7) with
 *     exact per-tuning fingerings, barre bars, muted X / open O badges, note
 *     readouts, Strum Down (Space), Arpeggiate (a), Strum Up (u), Prog (p)
 *   - Scale Overlay (None, Major, Minor Pentatonic, Blues, Dorian) + Root
 *     selector (C..B) + Tuning switcher (Standard EADGBE, Drop D, Open G)
 *   - Live triggered plucked-string waveform oscilloscope, live VIBE_AUDIO
 *     playback via vibe_audio_pcm_push() (gracefully ignoring -VIBE_ENOSYS),
 *     strummed progression WAV export (/home/user/guitar.wav) & BMP snapshot */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Core Constants & Layout Geometry (640 x 360)
 * ========================================================================= */

#define VG_STRINGS          6
#define VG_FRETS            12
#define VG_CHORDS           12
#define VG_SCALES           5
#define VG_TUNINGS          3
#define VG_TONES            3

#define VG_MIDI_MIN         36      /* C2 (65.41 Hz) */
#define VG_MIDI_MAX         84      /* C6 (1046.50 Hz) */
#define VG_MIDI_COUNT       (VG_MIDI_MAX - VG_MIDI_MIN + 1)

#define VG_SAMPLE_RATE      11025u
#define VG_KS_MAX_DELAY     256
#define VG_MAX_WAV_SAMPLES  65492u  /* 65536 - 44-byte WAV header (~5.94 s) */
#define VG_LIVE_CHUNK_MAX   1024u
#define VG_SCOPE_LEN        256
#define VG_MAX_SCHED        48

#define VG_STRUM_MIN_MS     8
#define VG_STRUM_MAX_MS     90

/* Upper Studio Deck (y = 27..101, h = 75) */
#define TOP_Y               27
#define TOP_H               75

#define INFO_X              6
#define INFO_W              184

#define DSP_X               194
#define DSP_W               238

#define SCOPE_X             436
#define SCOPE_W             198
#define SCOPE_VX            440
#define SCOPE_VY            42
#define SCOPE_VW            190
#define SCOPE_VH            55

/* Centerpiece: 6-String x 12-Fret Rosewood Fretboard (y = 106..248, h = 143) */
#define FB_TRAY_X           6
#define FB_TRAY_Y           106
#define FB_TRAY_W           628
#define FB_TRAY_H           143

#define FB_PEG_X            10
#define FB_PEG_W            21
#define FB_BADGE_X          34
#define FB_BADGE_W          17
#define FB_NUT_X            53
#define FB_NUT_W            8
#define FB_WOOD_X           61
#define FB_WOOD_W           564
#define FB_WOOD_Y           121
#define FB_WOOD_H           113
#define FB_INNER_Y          123
#define FB_INNER_H          109

#define FB_STR_Y0           132     /* Row 0 = High e (string 5) */
#define FB_STR_STEP         18      /* Rows at 132, 150, 168, 186, 204, 222 */
#define FB_BRIDGE_X         626

/* Lower Explorer Deck (y = 252..338, h = 87) */
#define BOT_Y               252
#define BOT_H               87

#define CHORD_X             6
#define CHORD_W             408

#define SCALE_X             418
#define SCALE_W             216

enum {
    TUNING_STD    = 0,
    TUNING_DROP_D = 1,
    TUNING_OPEN_G = 2
};

enum {
    SCALE_NONE   = 0,
    SCALE_MAJOR  = 1,
    SCALE_MPENT  = 2,
    SCALE_BLUES  = 3,
    SCALE_DORIAN = 4
};

enum {
    TONE_ACOUSTIC = 0,
    TONE_ELECTRIC = 1,
    TONE_NYLON    = 2
};

enum {
    AUDIO_UNKNOWN  = 0,
    AUDIO_LIVE_PCM = 1,
    AUDIO_UNAVAIL  = 2
};

/* =========================================================================
 * Equal-Temperament LUTs, Tunings, Scales & 12 Essential Chord Voicings
 * ========================================================================= */

/* Exact Q12 Karplus-Strong period (11025 * 4096 / freq_hz) for MIDI 36..84
 * (C2..C6, A4 = 440.00 Hz). Gives < 1 cent accuracy via allpass delay. */
static const unsigned vg_period_q12[VG_MIDI_COUNT] = {
    690428u, 651677u, 615101u, 580578u, 547993u, 517237u, 488206u, 460805u,
    434942u, 410531u, 387490u, 365741u, 345214u, 325839u, 307551u, 290289u,
    273997u, 258618u, 244103u, 230403u, 217471u, 205265u, 193745u, 182871u,
    172607u, 162919u, 153775u, 145145u, 136998u, 129309u, 122052u, 115201u,
    108736u, 102633u,  96872u,  91435u,  86303u,  81460u,  76888u,  72572u,
     68499u,  64655u,  61026u,  57601u,  54368u,  51316u,  48436u,  45718u,
     43152u
};

/* Rounded Hz frequencies for MIDI 36..84 (for UI note readout) */
static const unsigned short vg_midi_hz[VG_MIDI_COUNT] = {
      65u,   69u,   73u,   78u,   82u,   87u,   92u,   98u,
     104u,  110u,  117u,  123u,  131u,  139u,  147u,  156u,
     165u,  175u,  185u,  196u,  208u,  220u,  233u,  247u,
     262u,  277u,  294u,  311u,  330u,  349u,  370u,  392u,
     415u,  440u,  466u,  494u,  523u,  554u,  587u,  622u,
     659u,  698u,  740u,  784u,  831u,  880u,  932u,  988u,
    1047u
};

static const char *const vg_pc_names[12] = {
    "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
};

/* Ergonomically tapered 12-fret pixel widths summing to exactly 564 px */
static const int vg_fret_widths[VG_FRETS] = {
    56, 54, 52, 50, 49, 47, 46, 45, 43, 42, 41, 39
};

/* Tunings (string 0 = 6th/lowest pitch .. string 5 = 1st/highest pitch) */
typedef struct {
    const char *short_name;
    const char *full_name;
    unsigned char midi[VG_STRINGS];
    const char *peg_label[VG_STRINGS];
} GuitarTuning;

static const GuitarTuning vg_tunings[VG_TUNINGS] = {
    {
        "EADGBE", "STD EADGBE",
        { 40, 45, 50, 55, 59, 64 },
        { "E", "A", "D", "G", "B", "e" }
    },
    {
        "DROP D", "DROP D",
        { 38, 45, 50, 55, 59, 64 },
        { "D", "A", "D", "G", "B", "e" }
    },
    {
        "OPEN G", "OPEN G",
        { 38, 43, 50, 55, 59, 62 },
        { "D", "G", "D", "G", "B", "d" }
    }
};

/* Scale overlays (12-bit pitch-class masks relative to root) */
static const unsigned short vg_scale_masks[VG_SCALES] = {
    0x000u, /* None */
    0xab5u, /* Major:            0, 2, 4, 5, 7, 9, 11 */
    0x4a9u, /* Minor Pentatonic: 0, 3, 5, 7, 10 */
    0x4e9u, /* Blues:            0, 3, 5, 6, 7, 10 */
    0x6adu  /* Dorian:           0, 2, 3, 5, 7, 9, 10 */
};

static const char *const vg_scale_btn[VG_SCALES] = {
    "OFF", "MAJ", "PENT", "BLUE", "DOR"
};

static const char *const vg_scale_full[VG_SCALES] = {
    "NONE", "MAJOR", "MIN PENT", "BLUES", "DORIAN"
};

static const char *const vg_tone_names[VG_TONES] = {
    "ACOUSTIC", "ELECTRIC", "NYLON"
};

/* 12 Essential Chords with authentic voicings across all 3 tunings */
typedef struct {
    signed char fret[VG_STRINGS];    /* -1 = muted X, 0 = open O, 1..12 = fret */
    unsigned char finger[VG_STRINGS]; /* 0 = open/muted, 1..4 = finger */
} ChordVoicing;

typedef struct {
    const char *name;
    const char *quality;
    const char *tones;
    unsigned char root_pc;
    ChordVoicing v[VG_TUNINGS];
    unsigned char prog[4]; /* Musical 4-chord acoustic progression anchored here */
} ChordDef;

static const ChordDef vg_chords[VG_CHORDS] = {
    {
        "C", "MAJOR", "C E G", 0,
        {
            { { -1, 3, 2, 0, 1, 0 }, { 0, 3, 2, 0, 1, 0 } }, /* STD */
            { { -1, 3, 2, 0, 1, 0 }, { 0, 3, 2, 0, 1, 0 } }, /* DROP D */
            { { -1, 5, 5, 5, 5, 5 }, { 0, 1, 1, 1, 1, 1 } }  /* OPEN G */
        },
        { 0, 1, 6, 5 } /* C -> G -> Am -> F */
    },
    {
        "G", "MAJOR", "G B D", 7,
        {
            { {  3, 2, 0, 0, 0, 3 }, { 2, 1, 0, 0, 0, 3 } },
            { {  5, 5, 0, 0, 0, 3 }, { 2, 3, 0, 0, 0, 1 } },
            { {  0, 0, 0, 0, 0, 0 }, { 0, 0, 0, 0, 0, 0 } }
        },
        { 1, 2, 7, 0 } /* G -> D -> Em -> C */
    },
    {
        "D", "MAJOR", "D F# A", 2,
        {
            { { -1,-1, 0, 2, 3, 2 }, { 0, 0, 0, 1, 3, 2 } },
            { {  0, 0, 0, 2, 3, 2 }, { 0, 0, 0, 1, 3, 2 } },
            { {  0, 7, 7, 7, 7, 7 }, { 0, 1, 1, 1, 1, 1 } }
        },
        { 2, 3, 9, 1 } /* D -> A -> Bm -> G */
    },
    {
        "A", "MAJOR", "A C# E", 9,
        {
            { { -1, 0, 2, 2, 2, 0 }, { 0, 0, 1, 2, 3, 0 } },
            { { -1, 0, 2, 2, 2, 0 }, { 0, 0, 1, 2, 3, 0 } },
            { { -1, 2, 2, 2, 2, 2 }, { 0, 1, 1, 1, 1, 1 } }
        },
        { 3, 4, 2, 3 } /* A -> E -> D -> A */
    },
    {
        "E", "MAJOR", "E G# B", 4,
        {
            { {  0, 2, 2, 1, 0, 0 }, { 0, 2, 3, 1, 0, 0 } },
            { {  2, 2, 2, 1, 0, 0 }, { 2, 2, 3, 1, 0, 0 } },
            { { -1, 9, 9, 9, 9, 9 }, { 0, 1, 1, 1, 1, 1 } }
        },
        { 4, 3, 2, 4 } /* E -> A -> D -> E */
    },
    {
        "F", "MAJOR BARRE", "F A C", 5,
        {
            { {  1, 3, 3, 2, 1, 1 }, { 1, 3, 4, 2, 1, 1 } },
            { {  3, 3, 3, 2, 1, 1 }, { 3, 3, 4, 2, 1, 1 } },
            { { -1,10,10,10,10,10 }, { 0, 1, 1, 1, 1, 1 } }
        },
        { 5, 0, 1, 6 } /* F -> C -> G -> Am */
    },
    {
        "Am", "MINOR", "A C E", 9,
        {
            { { -1, 0, 2, 2, 1, 0 }, { 0, 0, 2, 3, 1, 0 } },
            { { -1, 0, 2, 2, 1, 0 }, { 0, 0, 2, 3, 1, 0 } },
            { { -1, 2, 2, 2, 1, 2 }, { 0, 2, 2, 3, 1, 4 } }
        },
        { 6, 5, 0, 1 } /* Am -> F -> C -> G */
    },
    {
        "Em", "MINOR", "E G B", 4,
        {
            { {  0, 2, 2, 0, 0, 0 }, { 0, 2, 3, 0, 0, 0 } },
            { {  2, 2, 2, 0, 0, 0 }, { 1, 1, 1, 0, 0, 0 } },
            { {  2, 0, 2, 0, 0, 2 }, { 1, 0, 2, 0, 0, 3 } }
        },
        { 7, 0, 1, 2 } /* Em -> C -> G -> D */
    },
    {
        "Dm", "MINOR", "D F A", 2,
        {
            { { -1,-1, 0, 2, 3, 1 }, { 0, 0, 0, 2, 3, 1 } },
            { {  0, 0, 0, 2, 3, 1 }, { 0, 0, 0, 2, 3, 1 } },
            { {  0, 2, 0, 2, 3, 3 }, { 0, 1, 0, 2, 3, 4 } }
        },
        { 8, 6, 11, 0 } /* Dm -> Am -> G7 -> C */
    },
    {
        "Bm", "MINOR BARRE", "B D F#", 11,
        {
            { { -1, 2, 4, 4, 3, 2 }, { 0, 1, 3, 4, 2, 1 } },
            { { -1, 2, 4, 4, 3, 2 }, { 0, 1, 3, 4, 2, 1 } },
            { { -1, 4, 4, 4, 3, 4 }, { 0, 2, 2, 3, 1, 4 } }
        },
        { 9, 1, 2, 3 } /* Bm -> G -> D -> A */
    },
    {
        "Cmaj7", "MAJOR 7TH", "C E G B", 0,
        {
            { { -1, 3, 2, 0, 0, 0 }, { 0, 3, 2, 0, 0, 0 } },
            { { -1, 3, 2, 0, 0, 0 }, { 0, 3, 2, 0, 0, 0 } },
            { { -1, 5, 2, 0, 0, 2 }, { 0, 4, 1, 0, 0, 2 } }
        },
        { 10, 6, 8, 11 } /* Cmaj7 -> Am -> Dm -> G7 */
    },
    {
        "G7", "DOMINANT 7", "G B D F", 7,
        {
            { {  3, 2, 0, 0, 0, 1 }, { 3, 2, 0, 0, 0, 1 } },
            { {  5, 5, 0, 0, 0, 1 }, { 2, 3, 0, 0, 0, 1 } },
            { {  0, 0, 0, 0, 0, 3 }, { 0, 0, 0, 0, 0, 3 } }
        },
        { 11, 0, 6, 11 } /* G7 -> C -> Am -> G7 */
    }
};

/* =========================================================================
 * Karplus-Strong Physical Modeling DSP Structures & Studio State
 * ========================================================================= */

typedef struct {
    int active;
    int midi_note;
    int delay_len;          /* Integer ring-buffer length N (6..240) */
    int pos;                /* Current ring-buffer index (0..N-1) */
    int lp_w0;              /* Averaging filter current sample weight */
    int lp_w1;              /* Averaging filter previous sample weight */
    int lp_prev;            /* Previous delay output x[n-N-1] */
    int ap_c;               /* Q12 allpass fractional-delay coefficient */
    int ap_x_prev;          /* Allpass previous input */
    int ap_y_prev;          /* Allpass previous output */
    int decay_q15;          /* Frequency-compensated loop decay (Q15) */
    int dc_x_prev;          /* DC blocker state */
    int dc_y_prev;
    int energy_env;         /* Envelope tracker (0..32767) for string anim */
    unsigned silent_cnt;
    int buf[VG_KS_MAX_DELAY];
} KsString;

typedef struct {
    int bp;                 /* Resonant acoustic body bandpass state */
    int lp;                 /* Resonant acoustic body lowpass state */
    int warm_lp;            /* Soft warmth filter for nylon / electric */
} BodyFilter;

typedef struct {
    int active;
    unsigned delay_samples;
    int string_idx;         /* 0..5 */
    int fret;               /* 0..12 */
    int vel;                /* 1..127 */
    int chord_to_load;      /* -1 or 0..11 */
} PluckEvent;

typedef struct {
    /* Musical configuration */
    int chord_idx;                  /* 0..11 active preset chord */
    int custom_voicing;             /* 1 if user edited frets manually */
    int tuning_idx;                 /* 0..2 */
    int scale_idx;                  /* 0..4 */
    int root_pc;                    /* 0..11 */
    int tone_mode;                  /* 0..2 (Acoustic / Electric / Nylon) */
    int show_note_labels;           /* 0 = finger numbers, 1 = note names */

    /* Active 6-string fretting */
    signed char cur_fret[VG_STRINGS];    /* -1 muted, 0 open, 1..12 fret */
    unsigned char cur_finger[VG_STRINGS];

    /* Karplus-Strong DSP Controls */
    int brightness;                 /* 0..100 */
    int damping;                    /* 0..100 */
    int strum_ms;                   /* 8..90 ms per string */

    /* Real-time Karplus-Strong engine */
    KsString strings[VG_STRINGS];
    BodyFilter body;
    PluckEvent sched[VG_MAX_SCHED];
    int prog_playing;
    unsigned prog_sample_rem;
    int prog_step;
    int prog_anchor_chord;

    /* Per-string visual animation & pluck readout */
    int vib_amp[VG_STRINGS];        /* 0..1024 transverse amplitude */
    int vib_phase[VG_STRINGS];      /* degrees (0..359) */
    int pluck_flash[VG_STRINGS];    /* 0..255 dot/string flash */
    int last_str;                   /* 0..5 or -1 */
    int last_fret;                  /* 0..12 */
    int last_midi;                  /* 36..84 */

    /* Live audio stream & oscilloscope */
    int audio_mode;
    int audio_muted;
    unsigned play_frac;
    unsigned rng_state;
    short scope_buf[VG_SCOPE_LEN];
    unsigned scope_wr;
    int peak_meter;                 /* 0..32767 decaying peak */

    /* Precomputed layout & rosewood grain */
    int fret_x[VG_FRETS + 1];       /* x edges: fret_x[0]=61 .. fret_x[12]=625 */
    unsigned wood_row[FB_INNER_H];

    /* UI notifications */
    char toast[96];
    int toast_ms;
    char badge[24];
    int badge_ms;
} GuitarState;

static GuitarState g_vg;
static short g_live_pcm[VG_LIVE_CHUNK_MAX];
static unsigned char *g_wav_u8 = (unsigned char *)0;
static int *g_mix_tmp = (int *)0;

/* =========================================================================
 * Pure-Integer Helpers & String Formatting
 * ========================================================================= */

static unsigned vg_rng_next(unsigned *state) {
    unsigned x = *state;
    if (x == 0u) x = 0x6d2b79f5u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static void vg_scat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n + i < cap - 1) {
        dst[n + i] = src[i];
        ++i;
    }
    if (cap > 0) dst[n + i] = 0;
}

static void vg_scat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vg_scat(dst, cap, tmp);
}

static void vg_set_toast(const char *msg, int ms) {
    ag_scpy(g_vg.toast, msg, (int)sizeof(g_vg.toast));
    g_vg.toast_ms = ms;
}

static void vg_set_badge(const char *msg, int ms) {
    ag_scpy(g_vg.badge, msg, (int)sizeof(g_vg.badge));
    g_vg.badge_ms = ms;
}

static int vg_string_midi(int tuning_idx, int s, int fret) {
    if (tuning_idx < 0 || tuning_idx >= VG_TUNINGS) tuning_idx = 0;
    if (s < 0 || s >= VG_STRINGS) s = 0;
    if (fret < 0) fret = 0;
    int m = (int)vg_tunings[tuning_idx].midi[s] + fret;
    return ag_clamp(m, VG_MIDI_MIN, VG_MIDI_MAX);
}

static void vg_format_midi_note(char *out, int cap, int midi) {
    int pc = ((midi % 12) + 12) % 12;
    int oct = (midi / 12) - 1;
    ag_scpy(out, vg_pc_names[pc], cap);
    vg_scat_int(out, cap, oct);
}

static int vg_in_scale(int pc) {
    if (g_vg.scale_idx <= SCALE_NONE || g_vg.scale_idx >= VG_SCALES) return 0;
    int rel = (pc - g_vg.root_pc + 12) % 12;
    return (vg_scale_masks[g_vg.scale_idx] & (1u << rel)) ? 1 : 0;
}

static short vg_softclip_s16(int x) {
    int neg = 0;
    if (x < 0) {
        neg = 1;
        x = -x;
    }
    if (x > 24000) {
        int over = x - 24000;
        /* Smooth rational knee compressing 24000..infinity into 24000..32000 */
        x = 24000 + (over * 8000) / (over + 8000);
        if (x > 32700) x = 32700;
    }
    return (short)(neg ? -x : x);
}

/* =========================================================================
 * Pure-Integer Karplus-Strong Plucked-String DSP Engine (11025 Hz)
 * ========================================================================= */

static void vg_ks_configure_filter(KsString *ks, int brightness, int damping, int tone_mode) {
    brightness = ag_clamp(brightness, 0, 100);
    damping = ag_clamp(damping, 0, 100);

    /* Low-pass averaging filter: lp_w1 in [32..128], lp_w0 = 256 - lp_w1.
     * Higher lp_w1 = stronger adjacent-sample averaging = warmer decay. */
    int w1 = 128 - (brightness * 74) / 100;
    if (tone_mode == TONE_ELECTRIC) w1 -= 16;
    else if (tone_mode == TONE_NYLON) w1 += 18;
    w1 = ag_clamp(w1, 32, 128);

    ks->lp_w1 = w1;
    ks->lp_w0 = 256 - w1;

    /* Exact period in Q12 minus low-pass phase delay (w1/256 = (w1<<4)/4096) */
    int midi = ag_clamp(ks->midi_note, VG_MIDI_MIN, VG_MIDI_MAX);
    int p_q12 = (int)vg_period_q12[midi - VG_MIDI_MIN];
    int rem_q12 = p_q12 - (w1 << 4);
    int n = rem_q12 >> 12;
    int delta_q12 = rem_q12 - (n << 12);

    /* Keep fractional delay delta in [0.2, 1.2) so allpass |c| <= 0.67 */
    if (delta_q12 < 819) {
        n -= 1;
        delta_q12 += 4096;
    }
    n = ag_clamp(n, 6, VG_KS_MAX_DELAY - 1);
    int ap_c = ((4096 - delta_q12) * 4096) / (4096 + delta_q12);
    ap_c = ag_clamp(ap_c, -3000, 3000);

    ks->delay_len = n;
    ks->ap_c = ap_c;

    /* Frequency-compensated per-cycle damping so low E2 and high E4 ring
     * with matched natural musical sustain instead of treble dying 4x faster */
    int d_eff = 260 + damping * 10 + (damping * damping * 16) / 100;
    if (tone_mode == TONE_ELECTRIC) d_eff = (d_eff * 68) / 100;
    else if (tone_mode == TONE_NYLON) d_eff = (d_eff * 116) / 100;

    int loss = (n * d_eff) >> 8;
    loss = ag_clamp(loss, 6, 4200);
    ks->decay_q15 = 32768 - loss;
}

static void vg_ks_pluck(KsString *ks, int midi, int vel, int brightness,
                        int damping, int tone_mode, unsigned *rng) {
    vu_memset(ks, 0, sizeof(*ks));
    ks->midi_note = ag_clamp(midi, VG_MIDI_MIN, VG_MIDI_MAX);
    vel = ag_clamp(vel, 16, 127);
    brightness = ag_clamp(brightness, 0, 100);
    damping = ag_clamp(damping, 0, 100);

    vg_ks_configure_filter(ks, brightness, damping, tone_mode);
    int n = ks->delay_len;

    /* 1. Generate bipolar pluck noise + warm triangular string displacement */
    int raw[VG_KS_MAX_DELAY];
    int tri_mix = (tone_mode == TONE_NYLON) ? 8500
                : (tone_mode == TONE_ACOUSTIC ? 5200 : 3200);
    int half = n >> 1;
    if (half < 1) half = 1;

    for (int i = 0; i < n; ++i) {
        int nz = (int)((vg_rng_next(rng) >> 16) & 32767u) - 16384;
        int tri;
        if (i < half) tri = -tri_mix + (2 * tri_mix * i) / half;
        else tri = tri_mix - (2 * tri_mix * (i - half)) / ag_max(1, n - half);
        raw[i] = nz + tri;
    }

    /* 2. Brightness-shaped pluck low-pass passes (pick stiffness & hardness) */
    int alpha = 52 + (brightness * 188) / 100;
    if (tone_mode == TONE_NYLON) alpha = (alpha * 155) / 256;
    else if (tone_mode == TONE_ELECTRIC) alpha = ag_min(248, (alpha * 285) / 256);
    alpha = ag_clamp(alpha, 32, 248);

    int passes = (tone_mode == TONE_NYLON) ? 3 : 2;
    int acc = raw[n - 1];
    for (int p = 0; p < passes; ++p) {
        for (int i = 0; i < n; ++i) {
            acc = acc + ((raw[i] - acc) * alpha) / 256;
            raw[i] = acc;
        }
    }

    /* 3. Pick-position comb filter modeling pluck location along string */
    int pick_div = (tone_mode == TONE_ELECTRIC) ? 7
                 : (tone_mode == TONE_NYLON ? 3 : 5);
    int pick_off = ag_max(1, n / pick_div);
    int comb_depth = (tone_mode == TONE_ELECTRIC) ? 168 : 136;
    for (int i = 0; i < n; ++i) {
        int j = i + pick_off;
        if (j >= n) j -= n;
        ks->buf[i] = raw[i] - (raw[j] * comb_depth) / 256;
    }

    /* 4. Strict zero-DC centering */
    long long sum = 0;
    for (int i = 0; i < n; ++i) sum += (long long)ks->buf[i];
    int mean = (int)(sum / (long long)n);
    int peak = 0;
    for (int i = 0; i < n; ++i) {
        ks->buf[i] -= mean;
        int a = ag_abs(ks->buf[i]);
        if (a > peak) peak = a;
    }

    /* 5. Normalize excitation & apply pluck velocity */
    if (peak < 32) {
        for (int i = 0; i < n; ++i) {
            ks->buf[i] = (i < half) ? 14000 : -14000;
        }
        peak = 14000;
    }
    int target_peak = (21000 * vel) / 127;
    for (int i = 0; i < n; ++i) {
        ks->buf[i] = (int)(((long long)ks->buf[i] * (long long)target_peak) / (long long)peak);
    }

    ks->pos = 0;
    ks->lp_prev = ks->buf[n - 1];
    ks->ap_x_prev = 0;
    ks->ap_y_prev = 0;
    ks->dc_x_prev = 0;
    ks->dc_y_prev = 0;
    ks->energy_env = target_peak;
    ks->silent_cnt = 0u;
    ks->active = 1;
}

static int vg_ks_step(KsString *ks) {
    if (!ks->active) return 0;

    int x0 = ks->buf[ks->pos];
    /* Karplus-Strong adjacent-sample weighted average */
    int lp = (ks->lp_w0 * x0 + ks->lp_w1 * ks->lp_prev) / 256;
    ks->lp_prev = x0;

    /* 1st-order Allpass fractional delay for exact pitch */
    int ap = ks->ap_x_prev + (ks->ap_c * (lp - ks->ap_y_prev)) / 4096;
    ks->ap_x_prev = lp;
    ks->ap_y_prev = ap;

    /* Frequency-compensated loop decay (truncates cleanly toward zero) */
    int fb = (ap * ks->decay_q15) / 32768;
    fb = ag_clamp(fb, -32760, 32760);

    ks->buf[ks->pos] = fb;
    ks->pos++;
    if (ks->pos >= ks->delay_len) ks->pos = 0;

    /* Gentle DC blocker (~14 Hz @ 11025 Hz) */
    int out = x0 - ks->dc_x_prev + (ks->dc_y_prev * 254) / 256;
    out = ag_clamp(out, -32760, 32760);
    ks->dc_x_prev = x0;
    ks->dc_y_prev = out;

    /* Track decaying string amplitude envelope */
    int a = ag_abs(out);
    if (a > ks->energy_env) {
        ks->energy_env = a;
    } else if (ks->energy_env > 0) {
        ks->energy_env -= (ks->energy_env >> 9) + 1;
        if (ks->energy_env < 0) ks->energy_env = 0;
    }

    if (a < 16 && ks->energy_env < 22) {
        ks->silent_cnt++;
        if (ks->silent_cnt > (unsigned)(ks->delay_len * 4 + 256)) {
            ks->active = 0;
            ks->energy_env = 0;
        }
    } else {
        ks->silent_cnt = 0u;
    }

    return out;
}

/* Sum 6 Karplus-Strong strings + tone-specific guitar body resonance */
static short vg_mix_strings(KsString strings[VG_STRINGS], BodyFilter *body, int tone_mode) {
    int sum = 0;
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (strings[s].active) sum += vg_ks_step(&strings[s]);
    }

    /* Headroom bus scaling across 6 polyphonic strings */
    int dry = (sum * 11) / 24;
    int wet = dry;

    if (tone_mode == TONE_ACOUSTIC) {
        /* State-variable resonant wooden soundboard around ~190 Hz (f ≈ 28/256) */
        int hp = dry - body->lp - (body->bp * 110) / 256;
        body->bp = ag_clamp(body->bp + (hp * 28) / 256, -32000, 32000);
        body->lp = ag_clamp(body->lp + (body->bp * 28) / 256, -32000, 32000);
        wet = dry + (body->bp * 56) / 256;
    } else if (tone_mode == TONE_NYLON) {
        /* Warm classical box resonance + gentle treble smoothing */
        int hp = dry - body->lp - (body->bp * 124) / 256;
        body->bp = ag_clamp(body->bp + (hp * 24) / 256, -32000, 32000);
        body->lp = ag_clamp(body->lp + (body->bp * 24) / 256, -32000, 32000);
        body->warm_lp = body->warm_lp + ((dry - body->warm_lp) * 145) / 256;
        wet = body->warm_lp + (body->bp * 68) / 256;
    } else {
        /* Electric clean/crunch: gentle magnetic pickup presence + tube drive */
        body->warm_lp = body->warm_lp + ((dry - body->warm_lp) * 76) / 256;
        int pres = dry - body->warm_lp;
        wet = (dry * 290) / 256 + (pres * 52) / 256;
    }

    return vg_softclip_s16(wet);
}

/* =========================================================================
 * Fretboard Voicing Management, Plucking & Scheduled Strums
 * ========================================================================= */

static void vg_clear_schedule(void) {
    for (int i = 0; i < VG_MAX_SCHED; ++i) g_vg.sched[i].active = 0;
}

static void vg_schedule_event(unsigned delay_samples, int s, int fret, int vel, int chord_load) {
    for (int i = 0; i < VG_MAX_SCHED; ++i) {
        if (!g_vg.sched[i].active) {
            g_vg.sched[i].active = 1;
            g_vg.sched[i].delay_samples = delay_samples;
            g_vg.sched[i].string_idx = s;
            g_vg.sched[i].fret = fret;
            g_vg.sched[i].vel = vel;
            g_vg.sched[i].chord_to_load = chord_load;
            return;
        }
    }
}

static void vg_apply_chord_voicing(int chord_idx) {
    chord_idx = ag_clamp(chord_idx, 0, VG_CHORDS - 1);
    g_vg.chord_idx = chord_idx;
    g_vg.custom_voicing = 0;
    const ChordVoicing *cv = &vg_chords[chord_idx].v[g_vg.tuning_idx];
    for (int s = 0; s < VG_STRINGS; ++s) {
        g_vg.cur_fret[s] = cv->fret[s];
        g_vg.cur_finger[s] = cv->finger[s];
    }
}

static void vg_pluck_string_live(int s, int fret, int vel) {
    if (s < 0 || s >= VG_STRINGS || fret < 0 || fret > VG_FRETS) return;
    int midi = vg_string_midi(g_vg.tuning_idx, s, fret);
    vg_ks_pluck(&g_vg.strings[s], midi, vel,
                g_vg.brightness, g_vg.damping, g_vg.tone_mode, &g_vg.rng_state);

    /* Kick visual transverse string vibration & highlight flash */
    g_vg.vib_amp[s] = 560 + (vel * 460) / 127;
    if (g_vg.vib_amp[s] > 1024) g_vg.vib_amp[s] = 1024;
    g_vg.vib_phase[s] = (int)(vg_rng_next(&g_vg.rng_state) % 180u);
    g_vg.pluck_flash[s] = 255;

    g_vg.last_str = s;
    g_vg.last_fret = fret;
    g_vg.last_midi = midi;
}

static void vg_damp_muted_strings(void) {
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (g_vg.cur_fret[s] < 0) {
            g_vg.strings[s].active = 0;
            g_vg.strings[s].energy_env = 0;
            g_vg.vib_amp[s] = 0;
        }
    }
}

static void vg_trigger_strum(int up_strum) {
    vg_clear_schedule();
    vg_damp_muted_strings();

    unsigned step_samples = ((unsigned)g_vg.strum_ms * VG_SAMPLE_RATE) / 1000u;
    if (step_samples < 40u) step_samples = 40u;

    int count = 0;
    for (int i = 0; i < VG_STRINGS; ++i) {
        int s = up_strum ? (VG_STRINGS - 1 - i) : i;
        int fret = (int)g_vg.cur_fret[s];
        if (fret < 0) continue;

        int vel;
        if (!up_strum) {
            vel = (count == 0) ? 124 : (106 + ((i * 3) & 15));
        } else {
            vel = 96 + ((i * 4) & 15);
        }
        if (vel > 127) vel = 127;

        if (count == 0) {
            vg_pluck_string_live(s, fret, vel);
        } else {
            vg_schedule_event((unsigned)count * step_samples, s, fret, vel, -1);
        }
        count++;
    }

    if (count > 0) {
        vg_set_badge(up_strum ? "STRUM UP" : "STRUM DOWN", 900);
    }
}

static void vg_trigger_arpeggio(void) {
    vg_clear_schedule();
    vg_damp_muted_strings();

    int active_s[VG_STRINGS];
    int n_act = 0;
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (g_vg.cur_fret[s] >= 0) active_s[n_act++] = s;
    }
    if (n_act == 0) return;

    unsigned gap_ms = (unsigned)ag_clamp(g_vg.strum_ms * 4, 95, 220);
    unsigned gap_samples = (gap_ms * VG_SAMPLE_RATE) / 1000u;

    /* Fingerpicking up-and-back arpeggio across active chord strings */
    int seq_idx = 0;
    for (int i = 0; i < n_act; ++i) {
        int s = active_s[i];
        int vel = (i == 0) ? 122 : (102 + (i * 3));
        if (seq_idx == 0) {
            vg_pluck_string_live(s, (int)g_vg.cur_fret[s], vel);
        } else {
            vg_schedule_event((unsigned)seq_idx * gap_samples, s,
                              (int)g_vg.cur_fret[s], vel, -1);
        }
        seq_idx++;
    }
    for (int i = n_act - 2; i >= 1; --i) {
        int s = active_s[i];
        int vel = 94 + (i * 3);
        vg_schedule_event((unsigned)seq_idx * gap_samples, s,
                          (int)g_vg.cur_fret[s], vel, -1);
        seq_idx++;
    }

    vg_set_badge("ARPEGGIO", 1400);
}

static void vg_queue_progression_bar(int chord_idx, unsigned base_delay) {
    const ChordVoicing *cv = &vg_chords[chord_idx].v[g_vg.tuning_idx];
    unsigned step_samples = ((unsigned)g_vg.strum_ms * VG_SAMPLE_RATE) / 1000u;
    if (step_samples < 50u) step_samples = 50u;

    /* Down-strum at beat 1 (also switches UI chord display) */
    int first = 1;
    int idx = 0;
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (cv->fret[s] < 0) continue;
        int vel = (idx == 0) ? 124 : (108 + (s * 2));
        vg_schedule_event(base_delay + (unsigned)idx * step_samples,
                          s, (int)cv->fret[s], vel, first ? chord_idx : -1);
        first = 0;
        idx++;
    }

    /* Acoustic up-strum accent at beat 2.5 (~700 ms later) */
    unsigned up_delay = base_delay + (VG_SAMPLE_RATE * 720u) / 1000u;
    int up_idx = 0;
    for (int s = VG_STRINGS - 1; s >= 2; --s) {
        if (cv->fret[s] < 0) continue;
        vg_schedule_event(up_delay + (unsigned)up_idx * (step_samples * 3u / 4u),
                          s, (int)cv->fret[s], 92, -1);
        up_idx++;
    }
}

static void vg_start_progression(void) {
    vg_clear_schedule();
    g_vg.prog_playing = 1;
    g_vg.prog_anchor_chord = g_vg.chord_idx;
    g_vg.prog_step = 0;
    g_vg.prog_sample_rem = 0u;

    const unsigned char *prog = vg_chords[g_vg.prog_anchor_chord].prog;
    char msg[88];
    ag_scpy(msg, "Playing progression: ", (int)sizeof(msg));
    for (int i = 0; i < 4; ++i) {
        if (i > 0) vg_scat(msg, (int)sizeof(msg), " - ");
        vg_scat(msg, (int)sizeof(msg), vg_chords[prog[i]].name);
    }
    vg_set_toast(msg, 2600);
    vg_set_badge("PROG LOOP", 1400);
}

static void vg_stop_progression(void) {
    g_vg.prog_playing = 0;
    vg_clear_schedule();
    vg_set_toast("Progression stopped", 1200);
    vg_set_badge("STOPPED", 900);
}

static void vg_select_chord(int idx, int auto_strum) {
    g_vg.prog_playing = 0;
    vg_apply_chord_voicing(idx);
    if (auto_strum) {
        vg_trigger_strum(0);
    }
    char msg[80];
    ag_scpy(msg, "Chord ", (int)sizeof(msg));
    vg_scat(msg, (int)sizeof(msg), vg_chords[g_vg.chord_idx].name);
    vg_scat(msg, (int)sizeof(msg), " (");
    vg_scat(msg, (int)sizeof(msg), vg_chords[g_vg.chord_idx].tones);
    vg_scat(msg, (int)sizeof(msg), ") - ");
    vg_scat(msg, (int)sizeof(msg), vg_tunings[g_vg.tuning_idx].full_name);
    vg_set_toast(msg, 1800);
}

static void vg_refresh_active_filters(void) {
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (g_vg.strings[s].active) {
            vg_ks_configure_filter(&g_vg.strings[s],
                                   g_vg.brightness, g_vg.damping, g_vg.tone_mode);
        }
    }
}

/* =========================================================================
 * Real-Time Audio Stepper, Oscilloscope & VIBE_AUDIO_PCM_PUSH
 * ========================================================================= */

static int vg_any_activity(void) {
    if (g_vg.prog_playing) return 1;
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (g_vg.strings[s].active) return 1;
    }
    for (int i = 0; i < VG_MAX_SCHED; ++i) {
        if (g_vg.sched[i].active) return 1;
    }
    return 0;
}

static void vg_step_live_audio(unsigned dt_ms) {
    if (dt_ms == 0u) return;
    if (dt_ms > 50u) dt_ms = 50u;

    /* Advance visual timers & vibrating string physics */
    if (g_vg.toast_ms > 0) {
        g_vg.toast_ms -= (int)dt_ms;
        if (g_vg.toast_ms < 0) g_vg.toast_ms = 0;
    }
    if (g_vg.badge_ms > 0) {
        g_vg.badge_ms -= (int)dt_ms;
        if (g_vg.badge_ms < 0) g_vg.badge_ms = 0;
    }

    for (int s = 0; s < VG_STRINGS; ++s) {
        if (g_vg.pluck_flash[s] > 0) {
            g_vg.pluck_flash[s] -= (int)dt_ms * 2;
            if (g_vg.pluck_flash[s] < 0) g_vg.pluck_flash[s] = 0;
        }
        /* Drive visual string oscillation from actual Karplus-Strong energy */
        int target_vib = (g_vg.strings[s].active)
                       ? ag_clamp(g_vg.strings[s].energy_env / 16, 0, 1024)
                       : 0;
        if (target_vib > g_vg.vib_amp[s]) {
            g_vg.vib_amp[s] = target_vib;
        } else {
            int drop = (int)dt_ms * 6;
            if (g_vg.vib_amp[s] > target_vib + drop) g_vg.vib_amp[s] -= drop;
            else g_vg.vib_amp[s] = target_vib;
        }
        if (g_vg.vib_amp[s] > 0) {
            /* Faster visual shimmer on thinner treble strings */
            int spd = 34 + s * 11;
            g_vg.vib_phase[s] = (g_vg.vib_phase[s] + spd) % 360;
        }
    }

    unsigned long long acc = (unsigned long long)dt_ms * (unsigned long long)VG_SAMPLE_RATE
                           + (unsigned long long)g_vg.play_frac;
    unsigned frames = (unsigned)(acc / 1000ULL);
    g_vg.play_frac = (unsigned)(acc % 1000ULL);
    if (frames == 0u) return;
    if (frames > VG_LIVE_CHUNK_MAX) frames = VG_LIVE_CHUNK_MAX;

    if (!vg_any_activity()) {
        for (unsigned i = 0; i < frames; ++i) {
            g_vg.scope_buf[g_vg.scope_wr] = 0;
            g_vg.scope_wr = (g_vg.scope_wr + 1u) & (VG_SCOPE_LEN - 1u);
        }
        g_vg.peak_meter = (g_vg.peak_meter * 210) / 256;
        return;
    }

    int chunk_peak = 0;
    for (unsigned i = 0; i < frames; ++i) {
        /* Advance auto chord progression bar timer (~1.35 sec per chord) */
        if (g_vg.prog_playing) {
            if (g_vg.prog_sample_rem == 0u) {
                const unsigned char *prog = vg_chords[g_vg.prog_anchor_chord].prog;
                int ch = (int)prog[g_vg.prog_step & 3];
                vg_queue_progression_bar(ch, 0u);
                g_vg.prog_step = (g_vg.prog_step + 1) & 3;
                g_vg.prog_sample_rem = (VG_SAMPLE_RATE * 1350u) / 1000u;
            }
            g_vg.prog_sample_rem--;
        }

        /* Process sample-accurate strum & arpeggio events */
        for (int e = 0; e < VG_MAX_SCHED; ++e) {
            if (!g_vg.sched[e].active) continue;
            if (g_vg.sched[e].delay_samples == 0u) {
                int cl = g_vg.sched[e].chord_to_load;
                if (cl >= 0 && cl < VG_CHORDS) {
                    vg_apply_chord_voicing(cl);
                    vg_damp_muted_strings();
                }
                vg_pluck_string_live(g_vg.sched[e].string_idx,
                                     g_vg.sched[e].fret,
                                     g_vg.sched[e].vel);
                g_vg.sched[e].active = 0;
            } else {
                g_vg.sched[e].delay_samples--;
            }
        }

        short sample = vg_mix_strings(g_vg.strings, &g_vg.body, g_vg.tone_mode);
        g_live_pcm[i] = sample;

        g_vg.scope_buf[g_vg.scope_wr] = sample;
        g_vg.scope_wr = (g_vg.scope_wr + 1u) & (VG_SCOPE_LEN - 1u);

        int a = ag_abs((int)sample);
        if (a > chunk_peak) chunk_peak = a;
    }

    if (chunk_peak > g_vg.peak_meter) {
        g_vg.peak_meter = chunk_peak;
    } else {
        g_vg.peak_meter = (g_vg.peak_meter * 224) / 256;
    }

    if (g_vg.audio_mode == AUDIO_LIVE_PCM && !g_vg.audio_muted) {
        long rc = vibe_audio_pcm_push(g_live_pcm, frames, VG_SAMPLE_RATE, 0);
        if (rc == -VIBE_ENOSYS) {
            g_vg.audio_mode = AUDIO_UNAVAIL;
        }
    }
}

/* =========================================================================
 * Offline Karplus-Strong Chord Progression Renderer & WAV/BMP Exporters
 * ========================================================================= */

/* Renders a sequence of chord indices (with down + bounce up strums) into
 * g_wav_u8[] at 11025 Hz using an isolated 6-string Karplus-Strong engine. */
static unsigned vg_render_chords_wav(const int *chord_list, int num_chords,
                                     unsigned samples_per_chord,
                                     int include_up_bounce) {
    if (!g_wav_u8 || !g_mix_tmp || num_chords <= 0) return 0u;
    unsigned total = (unsigned)num_chords * samples_per_chord;
    if (total > VG_MAX_WAV_SAMPLES) total = VG_MAX_WAV_SAMPLES;

    KsString ks[VG_STRINGS];
    BodyFilter body;
    vu_memset(ks, 0, sizeof(ks));
    vu_memset(&body, 0, sizeof(body));
    unsigned rng = 0x56475549u; /* deterministic acoustic pick seed */

    unsigned step_samples = ((unsigned)g_vg.strum_ms * VG_SAMPLE_RATE) / 1000u;
    if (step_samples < 50u) step_samples = 50u;

    /* Pre-schedule strum plucks across the chord sequence */
    typedef struct {
        unsigned sample_pos;
        int s;
        int midi;
        int vel;
        int damp_unused_mask; /* bitmask of strings to mute on chord change */
    } OffEvent;

    OffEvent evs[96];
    int n_ev = 0;

    for (int c = 0; c < num_chords; ++c) {
        int ch = ag_clamp(chord_list[c], 0, VG_CHORDS - 1);
        const ChordVoicing *cv = &vg_chords[ch].v[g_vg.tuning_idx];
        unsigned base = (unsigned)c * samples_per_chord;
        int mute_mask = 0;
        for (int s = 0; s < VG_STRINGS; ++s) {
            if (cv->fret[s] < 0) mute_mask |= (1 << s);
        }

        /* Down-strum on beat 1 */
        int k = 0;
        for (int s = 0; s < VG_STRINGS; ++s) {
            if (cv->fret[s] < 0) continue;
            if (n_ev < 96) {
                evs[n_ev].sample_pos = base + (unsigned)k * step_samples;
                evs[n_ev].s = s;
                evs[n_ev].midi = vg_string_midi(g_vg.tuning_idx, s, (int)cv->fret[s]);
                evs[n_ev].vel = (k == 0) ? 124 : (108 + s * 2);
                evs[n_ev].damp_unused_mask = (k == 0) ? mute_mask : 0;
                n_ev++;
            }
            k++;
        }

        /* Optional light acoustic up-strum halfway through bar */
        if (include_up_bounce && samples_per_chord >= 12000u) {
            unsigned up_base = base + (samples_per_chord * 56u) / 100u;
            int u = 0;
            for (int s = VG_STRINGS - 1; s >= 2; --s) {
                if (cv->fret[s] < 0) continue;
                if (n_ev < 96) {
                    evs[n_ev].sample_pos = up_base + (unsigned)u * (step_samples * 3u / 4u);
                    evs[n_ev].s = s;
                    evs[n_ev].midi = vg_string_midi(g_vg.tuning_idx, s, (int)cv->fret[s]);
                    evs[n_ev].vel = 90;
                    evs[n_ev].damp_unused_mask = 0;
                    n_ev++;
                }
                u++;
            }
        }
    }

    int peak = 1;
    for (unsigned i = 0; i < total; ++i) {
        for (int e = 0; e < n_ev; ++e) {
            if (evs[e].sample_pos == i) {
                if (evs[e].damp_unused_mask) {
                    for (int s = 0; s < VG_STRINGS; ++s) {
                        if (evs[e].damp_unused_mask & (1 << s)) ks[s].active = 0;
                    }
                }
                vg_ks_pluck(&ks[evs[e].s], evs[e].midi, evs[e].vel,
                            g_vg.brightness, g_vg.damping, g_vg.tone_mode, &rng);
            }
        }
        int smp = (int)vg_mix_strings(ks, &body, g_vg.tone_mode);
        g_mix_tmp[i] = smp;
        int a = ag_abs(smp);
        if (a > peak) peak = a;
    }

    /* Gentle fade-out on final 40 ms + clean normalization to 8-bit unsigned PCM */
    unsigned fade = 440u;
    if (fade > total) fade = total;
    for (unsigned i = 0; i < total; ++i) {
        int s = g_mix_tmp[i];
        if (i >= total - fade) {
            unsigned rem = total - i;
            s = (s * (int)rem) / (int)fade;
        }
        int norm = (s * 120) / ag_max(peak, 8192);
        int u8v = 128 + norm;
        g_wav_u8[i] = (unsigned char)ag_clamp(u8v, 0, 255);
    }

    return total;
}

static void vg_export_wav_interactive(void) {
    const unsigned char *prog = vg_chords[g_vg.chord_idx].prog;
    int seq[4];
    for (int i = 0; i < 4; ++i) seq[i] = (int)prog[i];

    /* 4 chords x 15435 samples = 61740 samples (5.60 sec @ 11025 Hz) */
    unsigned count = vg_render_chords_wav(seq, 4, 15435u, 1);
    if (count == 0u) {
        vg_set_toast("WAV export failed: synth buffer error", 2200);
        vg_set_badge("WAV ERR", 1400);
        return;
    }

    char path[64];
    ag_scpy(path, "/home/user/guitar.wav", (int)sizeof(path));
    long rc = ag_save_wav_u8(path, g_wav_u8, count, VG_SAMPLE_RATE);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(path, "/home/user/guitar-", (int)sizeof(path));
            vg_scat_int(path, (int)sizeof(path), n);
            vg_scat(path, (int)sizeof(path), ".wav");
            rc = ag_save_wav_u8(path, g_wav_u8, count, VG_SAMPLE_RATE);
            if (rc > 44 || rc != -VIBE_EEXIST) break;
        }
    }

    if (rc > 44) {
        char msg[96];
        ag_scpy(msg, "Exported 11kHz progression -> ", (int)sizeof(msg));
        vg_scat(msg, (int)sizeof(msg), path);
        vg_scat(msg, (int)sizeof(msg), " (");
        vg_scat_int(msg, (int)sizeof(msg), rc);
        vg_scat(msg, (int)sizeof(msg), " B)");
        vg_set_toast(msg, 2800);
        vg_set_badge("WAV SAVED", 1800);
    } else {
        vg_set_toast("WAV export failed (check /home/user)", 2400);
        vg_set_badge("WAV ERR", 1500);
    }
}

static void vg_export_bmp_interactive(void) {
    char path[64];
    ag_scpy(path, "/home/user/vibeguitar.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(path, "/home/user/vibeguitar-", (int)sizeof(path));
            vg_scat_int(path, (int)sizeof(path), n);
            vg_scat(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc >= 54 || rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= 54) {
        char msg[96];
        ag_scpy(msg, "Saved screenshot -> ", (int)sizeof(msg));
        vg_scat(msg, (int)sizeof(msg), path);
        vg_set_toast(msg, 2500);
        vg_set_badge("BMP SAVED", 1600);
    } else {
        vg_set_toast("BMP export failed (check /home/user)", 2400);
        vg_set_badge("BMP ERR", 1500);
    }
}

/* =========================================================================
 * Precomputation (Fret Geometry & Procedural Rosewood Grain)
 * ========================================================================= */

static void vg_init_tables(void) {
    int x = FB_WOOD_X;
    g_vg.fret_x[0] = x;
    for (int f = 0; f < VG_FRETS; ++f) {
        x += vg_fret_widths[f];
        g_vg.fret_x[f + 1] = x;
    }

    /* Warm rosewood fingerboard rows with subtle cylindrical radius lighting
     * and organic dark mahogany/ebony grain streaks */
    unsigned h = 0x9e3779b9u;
    for (int row = 0; row < FB_INNER_H; ++row) {
        int dist = ag_abs(row - (FB_INNER_H / 2));
        int sheen = 22 - (dist * 22) / (FB_INNER_H / 2 + 1);
        h = h * 1664525u + 1013904223u;
        int grain = ((int)((h >> 24) & 31u) - 16) / 2;
        if ((row % 11) == 3 || (row % 17) == 7) grain -= 9;
        if ((row % 13) == 5) grain += 5;

        int r = ag_clamp(58 + sheen + grain, 28, 94);
        int g = ag_clamp(31 + (sheen * 3) / 5 + (grain * 3) / 5, 14, 58);
        int b = ag_clamp(22 + sheen / 3 + grain / 3, 10, 42);
        g_vg.wood_row[row] = ag_rgb(r, g, b);
    }
}

/* =========================================================================
 * Studio UI Rendering — Upper Deck, Rosewood Fretboard & Explorer Deck
 * ========================================================================= */

static void vg_draw_chord_inspector(void) {
    ag_panel(INFO_X, TOP_Y, INFO_W, TOP_H, AG_PANEL, AG_BORDER);
    ag_rect(INFO_X + 1, TOP_Y + 1, INFO_W - 2, 12, 0x131a27u);
    ag_text(INFO_X + 6, TOP_Y + 3, "CHORD INSPECTOR", AG_MUTED);

    const ChordDef *cd = &vg_chords[g_vg.chord_idx];
    if (g_vg.custom_voicing) {
        ag_text_s(INFO_X + 7, TOP_Y + 17, "CUST", 0xf59e0bu, 2);
        ag_text(INFO_X + 60, TOP_Y + 21, "CUSTOM VOICING", AG_MUTED);
    } else {
        ag_text_s(INFO_X + 7, TOP_Y + 17, cd->name, 0xf8fafcu, 2);
        int nx = INFO_X + 12 + ag_slen(cd->name) * 12;
        ag_text_clip(nx, TOP_Y + 21, INFO_X + INFO_W - nx - 4, cd->quality, AG_ACCENT);
    }

    /* Dynamically compute distinct sounding pitch classes from active voicing */
    unsigned pc_mask = 0u;
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (g_vg.cur_fret[s] >= 0) {
            int m = vg_string_midi(g_vg.tuning_idx, s, (int)g_vg.cur_fret[s]);
            pc_mask |= (1u << (m % 12));
        }
    }

    char notes_line[40];
    ag_scpy(notes_line, "NOTES:", (int)sizeof(notes_line));
    int root = g_vg.custom_voicing ? 0 : (int)cd->root_pc;
    for (int step = 0; step < 12; ++step) {
        int pc = (root + step) % 12;
        if (pc_mask & (1u << pc)) {
            vg_scat(notes_line, (int)sizeof(notes_line), " ");
            vg_scat(notes_line, (int)sizeof(notes_line), vg_pc_names[pc]);
        }
    }
    ag_text_clip(INFO_X + 7, TOP_Y + 46, INFO_W - 14, notes_line, 0xfde68au);

    /* Fret shape formula (low E -> high e) + tuning badge */
    char shape[36];
    ag_scpy(shape, "TAB: ", (int)sizeof(shape));
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (s > 0) vg_scat(shape, (int)sizeof(shape), " ");
        if (g_vg.cur_fret[s] < 0) vg_scat(shape, (int)sizeof(shape), "X");
        else vg_scat_int(shape, (int)sizeof(shape), g_vg.cur_fret[s]);
    }
    ag_text_clip(INFO_X + 7, TOP_Y + 60, INFO_W - 14, shape, AG_TEXT);
}

static void vg_draw_dsp_deck(int clicked, int mx, int my, int *want_wav, int *want_bmp) {
    ag_panel(DSP_X, TOP_Y, DSP_W, TOP_H, AG_PANEL, AG_BORDER);

    /* Row 1: Transport & Export buttons */
    int bx = DSP_X + 4;
    int by = TOP_Y + 4;
    if (ag_button(bx, by, 52, 17, "STRUM", 0, AG_ACCENT, clicked, mx, my)) {
        g_vg.prog_playing = 0;
        vg_trigger_strum(0);
    }
    bx += 55;
    if (ag_button(bx, by, 38, 17, "ARP", 0, AG_ACCENT2, clicked, mx, my)) {
        g_vg.prog_playing = 0;
        vg_trigger_arpeggio();
    }
    bx += 41;
    if (ag_button(bx, by, 52, 17, g_vg.prog_playing ? "STOP" : "PROG",
                  g_vg.prog_playing, AG_OK, clicked, mx, my)) {
        if (g_vg.prog_playing) vg_stop_progression();
        else vg_start_progression();
    }
    bx += 55;
    if (ag_button(bx, by, 40, 17, "WAV", 0, AG_WARN, clicked, mx, my)) {
        *want_wav = 1;
    }
    bx += 43;
    if (ag_button(bx, by, 39, 17, "BMP", 0, AG_ACCENT, clicked, mx, my)) {
        *want_bmp = 1;
    }

    /* Row 2: Brightness & Damping sliders */
    int sy1 = TOP_Y + 25;
    if (ag_slider(DSP_X + 4, sy1, 113, 15, "BRIGHT", &g_vg.brightness, 0, 100,
                  clicked, mx, my)) {
        vg_refresh_active_filters();
        vg_set_toast("Adjusted Karplus-Strong brightness filter", 1100);
    }
    if (ag_slider(DSP_X + 121, sy1, 113, 15, "DAMP", &g_vg.damping, 0, 100,
                  clicked, mx, my)) {
        vg_refresh_active_filters();
        vg_set_toast("Adjusted Karplus-Strong string damping", 1100);
    }

    /* Row 3: Strum Speed slider & Guitar Tone Mode button */
    int sy2 = TOP_Y + 43;
    if (ag_slider(DSP_X + 4, sy2, 113, 15, "STRUM", &g_vg.strum_ms,
                  VG_STRUM_MIN_MS, VG_STRUM_MAX_MS, clicked, mx, my)) {
        vg_set_toast("Adjusted strum speed (ms per string)", 1100);
    }

    char tone_lbl[24];
    ag_scpy(tone_lbl, "TONE: ", (int)sizeof(tone_lbl));
    vg_scat(tone_lbl, (int)sizeof(tone_lbl), vg_tone_names[g_vg.tone_mode]);
    unsigned tone_col = (g_vg.tone_mode == TONE_ACOUSTIC) ? 0xf59e0bu
                      : (g_vg.tone_mode == TONE_ELECTRIC ? 0x38bdf8u : 0x22c55eu);
    if (ag_button(DSP_X + 121, sy2, 113, 15, tone_lbl, 1, tone_col,
                  clicked, mx, my)) {
        g_vg.tone_mode = (g_vg.tone_mode + 1) % VG_TONES;
        vg_refresh_active_filters();
        vg_trigger_strum(0);
    }

    /* Row 4: Live 6-string Karplus-Strong energy mini-meters */
    int my0 = TOP_Y + 62;
    ag_text(DSP_X + 6, my0 + 1, "STR:", AG_MUTED);
    for (int s = 0; s < VG_STRINGS; ++s) {
        int mx0 = DSP_X + 34 + s * 33;
        ag_panel(mx0, my0, 30, 9, AG_WELL, AG_BORDER);
        int fill = (g_vg.strings[s].energy_env * 26) / 14000;
        fill = ag_clamp(fill, 0, 26);
        if (fill > 0) {
            unsigned col = (s < 3) ? 0xf59e0bu : 0x38bdf8u;
            ag_rect(mx0 + 2, my0 + 2, fill, 5, col);
        }
    }
}

static void vg_draw_oscilloscope(void) {
    ag_panel(SCOPE_X, TOP_Y, SCOPE_W, TOP_H, AG_PANEL, AG_BORDER);
    ag_rect(SCOPE_X + 1, TOP_Y + 1, SCOPE_W - 2, 12, 0x131a27u);
    ag_text(SCOPE_X + 6, TOP_Y + 3, "PLUCK WAVEFORM", AG_MUTED);

    const char *amode = (g_vg.audio_mode == AUDIO_LIVE_PCM) ? "PCM LIVE" : "KS DSP";
    unsigned acol = (g_vg.audio_mode == AUDIO_LIVE_PCM) ? AG_OK : AG_WARN;
    int aw = ag_slen(amode) * 6;
    ag_text(SCOPE_X + SCOPE_W - aw - 6, TOP_Y + 3, amode, acol);

    /* Dark CRT scope well + subtle reference grid */
    ag_panel(SCOPE_VX, SCOPE_VY, SCOPE_VW, SCOPE_VH, AG_WELL, AG_BORDER);
    int mid_y = SCOPE_VY + SCOPE_VH / 2;
    for (int x = SCOPE_VX + 2; x < SCOPE_VX + SCOPE_VW - 2; x += 4) {
        ag_px(x, mid_y, 0x263248u);
        ag_px(x, SCOPE_VY + SCOPE_VH / 4, 0x161f30u);
        ag_px(x, SCOPE_VY + (SCOPE_VH * 3) / 4, 0x161f30u);
    }
    for (int gx = 1; gx < 4; ++gx) {
        int x = SCOPE_VX + (SCOPE_VW * gx) / 4;
        for (int y = SCOPE_VY + 2; y < SCOPE_VY + SCOPE_VH - 2; y += 3) {
            ag_px(x, y, 0x161f30u);
        }
    }

    /* Find stable rising zero-crossing trigger point */
    unsigned base = (g_vg.scope_wr - (unsigned)SCOPE_VW + VG_SCOPE_LEN) & (VG_SCOPE_LEN - 1u);
    unsigned trig = base;
    for (unsigned off = 0; off < 60u; ++off) {
        unsigned idx0 = (base - off + VG_SCOPE_LEN) & (VG_SCOPE_LEN - 1u);
        unsigned idx1 = (idx0 + 1u) & (VG_SCOPE_LEN - 1u);
        if (g_vg.scope_buf[idx0] <= 0 && g_vg.scope_buf[idx1] > 0) {
            trig = idx0;
            break;
        }
    }

    unsigned trace_col = (g_vg.tone_mode == TONE_ACOUSTIC) ? 0xfbbf24u
                       : (g_vg.tone_mode == TONE_ELECTRIC ? 0x38bdf8u : 0x34d399u);
    unsigned glow_col = ag_blend(AG_WELL, trace_col, 90);

    int prev_x = SCOPE_VX + 1;
    int prev_y = mid_y;
    for (int i = 0; i < SCOPE_VW - 2; ++i) {
        unsigned idx = (trig + (unsigned)i) & (VG_SCOPE_LEN - 1u);
        int smp = (int)g_vg.scope_buf[idx];
        int dy = (smp * (SCOPE_VH / 2 - 4)) / 24000;
        dy = ag_clamp(dy, -(SCOPE_VH / 2 - 3), SCOPE_VH / 2 - 3);
        int px = SCOPE_VX + 1 + i;
        int py = mid_y - dy;
        if (i > 0) {
            ag_line(prev_x, prev_y - 1, px, py - 1, glow_col);
            ag_line(prev_x, prev_y + 1, px, py + 1, glow_col);
            ag_line(prev_x, prev_y, px, py, trace_col);
        } else {
            ag_px(px, py, trace_col);
        }
        prev_x = px;
        prev_y = py;
    }

    /* Bottom peak-level micro bar inside scope */
    int pw = (g_vg.peak_meter * (SCOPE_VW - 4)) / 28000;
    pw = ag_clamp(pw, 0, SCOPE_VW - 4);
    if (pw > 0) {
        ag_rect(SCOPE_VX + 2, SCOPE_VY + SCOPE_VH - 3, pw, 2, trace_col);
    }
}

static void vg_draw_pearl_inlay(int cx, int cy) {
    ag_fill_circle(cx, cy, 6, 0x1d0e09u);
    ag_fill_circle(cx, cy, 5, 0xe4dfd0u);
    ag_fill_circle(cx + 1, cy + 1, 3, 0xd1dde8u);
    ag_fill_circle(cx - 1, cy - 1, 2, 0xfaf7efu);
    ag_px(cx - 2, cy - 2, 0xffffffu);
}

static void vg_draw_fretboard(int clicked, int mx, int my) {
    ag_panel(FB_TRAY_X, FB_TRAY_Y, FB_TRAY_W, FB_TRAY_H, 0x121824u, AG_BORDER);

    /* Top fret-number ruler (NUT, 1..12) */
    ag_text(FB_NUT_X - 4, FB_TRAY_Y + 4, "NUT", AG_MUTED);
    for (int f = 1; f <= VG_FRETS; ++f) {
        int fx0 = g_vg.fret_x[f - 1];
        int fx1 = g_vg.fret_x[f];
        int cx = (fx0 + fx1) / 2;
        char num[6];
        ag_int_str(num, f);
        int nw = ag_slen(num) * 6;
        int is_dot = (f == 3 || f == 5 || f == 7 || f == 9 || f == 12);
        ag_text(cx - nw / 2, FB_TRAY_Y + 4, num, is_dot ? 0xfde68au : AG_MUTED);
    }

    /* Left headstock backdrop */
    ag_rect(FB_TRAY_X + 2, FB_WOOD_Y, FB_NUT_X - FB_TRAY_X - 2, FB_WOOD_H, 0x151110u);
    ag_frame(FB_TRAY_X + 2, FB_WOOD_Y, FB_NUT_X - FB_TRAY_X - 2, FB_WOOD_H, 0x2c221du);

    /* Maple neck binding strips (top & bottom of rosewood board) */
    ag_rect(FB_WOOD_X, FB_WOOD_Y, FB_WOOD_W, 2, 0xd8cbb2u);
    ag_rect(FB_WOOD_X, FB_WOOD_Y + FB_WOOD_H - 2, FB_WOOD_W, 2, 0xb8aa90u);

    /* Procedural Rosewood fingerboard woodgrain */
    for (int r = 0; r < FB_INNER_H; ++r) {
        unsigned base = g_vg.wood_row[r];
        unsigned *dst = ag_fb + (FB_INNER_Y + r) * AG_W + FB_WOOD_X;
        unsigned stripe_shift = (unsigned)((r * 19) & 31);
        for (int x = 0; x < FB_WOOD_W; ++x) {
            unsigned c = base;
            /* Subtle horizontal dark rosewood pore streaks */
            if ((((unsigned)x + stripe_shift) & 63u) < 9u && ((r + (x >> 6)) & 3) == 0) {
                c = ag_blend(c, 0x160a06u, 52);
            }
            dst[x] = c;
        }
    }

    /* Subtle soundhole dark acoustic trim & bridge saddle on far right */
    ag_rect(FB_WOOD_X + FB_WOOD_W, FB_WOOD_Y, 7, FB_WOOD_H, 0x201510u);
    ag_rect(FB_BRIDGE_X - 1, FB_WOOD_Y + 2, 2, FB_WOOD_H - 4, 0x9aa6b8u);
    ag_rect(FB_BRIDGE_X + 1, FB_WOOD_Y + 2, 1, FB_WOOD_H - 4, 0xe8eef6u);

    /* Mother-of-Pearl inlay dots at frets 3, 5, 7, 9 (single) & 12 (double) */
    static const int single_inlays[4] = { 3, 5, 7, 9 };
    for (int i = 0; i < 4; ++i) {
        int f = single_inlays[i];
        int cx = (g_vg.fret_x[f - 1] + g_vg.fret_x[f]) / 2;
        vg_draw_pearl_inlay(cx, FB_STR_Y0 + (FB_STR_STEP * 5) / 2);
    }
    int c12 = (g_vg.fret_x[11] + g_vg.fret_x[12]) / 2;
    vg_draw_pearl_inlay(c12, FB_STR_Y0 + FB_STR_STEP + FB_STR_STEP / 2);
    vg_draw_pearl_inlay(c12, FB_STR_Y0 + FB_STR_STEP * 3 + FB_STR_STEP / 2);

    /* Metallic Nickel-Silver Fret Wires (1..12) */
    for (int f = 1; f <= VG_FRETS; ++f) {
        int fx = g_vg.fret_x[f];
        ag_rect_a(fx - 2, FB_INNER_Y, 1, FB_INNER_H, 0x0b0503u, 150);
        ag_rect(fx - 1, FB_INNER_Y, 1, FB_INNER_H, 0x8f9baau);
        ag_rect(fx, FB_INNER_Y, 1, FB_INNER_H, 0xe2e8f2u);
        ag_rect(fx, FB_INNER_Y + 28, 1, FB_INNER_H - 56, 0xf8fafcu);
        ag_rect(fx + 1, FB_INNER_Y, 1, FB_INNER_H, 0x677282u);
    }

    /* Bone / Ivory Nut at fret 0 */
    ag_rect(FB_NUT_X, FB_WOOD_Y, 1, FB_WOOD_H, 0x9b8e78u);
    ag_rect(FB_NUT_X + 1, FB_WOOD_Y, 3, FB_WOOD_H, 0xf3ebdbu);
    ag_rect(FB_NUT_X + 4, FB_WOOD_Y, 2, FB_WOOD_H, 0xd8cbb3u);
    ag_rect(FB_NUT_X + 6, FB_WOOD_Y, 1, FB_WOOD_H, 0x8e806au);
    ag_rect(FB_NUT_X + 7, FB_WOOD_Y, 1, FB_WOOD_H, 0x1a0d08u);

    /* 6 Guitar Strings (row 0 = High e string 5 .. row 5 = Low E string 0) */
    static const unsigned str_base_col[VG_STRINGS] = {
        0xc48b48u, /* 6th Low E : thick phosphor bronze */
        0xd09a5bu, /* 5th A     : wound bronze */
        0xdcad74u, /* 4th D     : light wound bronze */
        0xc7d1deu, /* 3rd G     : bright nickel */
        0xdbe3eeu, /* 2nd B     : plain steel */
        0xeef4fcu  /* 1st High e: thin bright steel */
    };
    static const unsigned str_hi_col[VG_STRINGS] = {
        0xefc282u, 0xf3ce98u, 0xf6dbafu, 0xeaf1fau, 0xffffffu, 0xffffffu
    };
    static const int str_thick[VG_STRINGS] = { 3, 2, 2, 2, 1, 1 };

    for (int s = 0; s < VG_STRINGS; ++s) {
        int row = VG_STRINGS - 1 - s;
        int sy = FB_STR_Y0 + row * FB_STR_STEP;
        int fret = (int)g_vg.cur_fret[s];
        int muted = (fret < 0);

        /* Nut string slot notch */
        ag_rect(FB_NUT_X + 1, sy, 5, 1, 0x5c5040u);

        unsigned scol = muted ? ag_blend(str_base_col[s], 0x2a1a14u, 150) : str_base_col[s];
        unsigned hcol = muted ? ag_blend(str_hi_col[s], 0x2a1a14u, 160) : str_hi_col[s];
        if (g_vg.pluck_flash[s] > 0) {
            scol = ag_blend(scol, 0xfef08au, g_vg.pluck_flash[s] / 2);
            hcol = 0xffffffu;
        }
        int th = str_thick[s];

        /* Active vibrating section starts at fretted wire (or nut if open) */
        int vib_x0 = (fret >= 1 && fret <= VG_FRETS) ? g_vg.fret_x[fret] : (FB_NUT_X + FB_NUT_W);
        int vib_x1 = FB_BRIDGE_X;

        /* Draw static string section from nut to active fret wire */
        int static_x0 = FB_NUT_X - 1;
        int sh_y = sy + ((th + 1) / 2) + 1;
        if (vib_x0 > FB_WOOD_X) {
            ag_rect_a(FB_WOOD_X, sh_y, vib_x0 - FB_WOOD_X, 1, 0x000000u, 95);
        }
        ag_rect(static_x0, sy - (th / 2), vib_x0 - static_x0, th, scol);
        if (th >= 2) ag_rect(static_x0, sy - (th / 2), vib_x0 - static_x0, 1, hcol);

        /* Draw active section (with real-time standing-wave vibration!) */
        int amp_px_q4 = (g_vg.vib_amp[s] * (42 + (5 - s) * 6)) / 1024; /* up to ~4.5 px */
        if (amp_px_q4 < 3 || muted) {
            ag_rect_a(vib_x0, sh_y, vib_x1 - vib_x0, 1, 0x000000u, 95);
            for (int x = vib_x0; x < vib_x1; ++x) {
                unsigned c = scol;
                if (s < 3 && (x & 1)) c = ag_blend(c, 0x543418u, 70);
                ag_rect(x, sy - (th / 2), 1, th, c);
                if (th >= 2) ag_px(x, sy - (th / 2), hcol);
            }
        } else {
            int span = ag_max(1, vib_x1 - vib_x0);
            int osc = ag_sin256(g_vg.vib_phase[s]); /* -256..+256 */
            unsigned halo = (s < 3) ? 0xfbbf24u : 0x38bdf8u;
            int prev_x = vib_x0;
            int prev_y = sy;
            for (int x = vib_x0; x < vib_x1 + 4; x += 4) {
                int rx = (x > vib_x1) ? vib_x1 : x;
                int seg_w = (rx + 4 <= vib_x1) ? 4 : ag_max(1, vib_x1 - rx);
                int env = ag_sin256(((rx - vib_x0) * 180) / span); /* 0..256 */
                int max_d = (amp_px_q4 * env) / 4096; /* pixels */
                int dy = (amp_px_q4 * env * osc) / (4096 * 256);

                /* Translucent vibrating blur envelope */
                if (max_d >= 1 && rx < vib_x1) {
                    int a = ag_clamp(30 + (g_vg.vib_amp[s] / 12), 20, 105);
                    ag_rect_a(rx, sy - max_d, seg_w, max_d * 2 + 1, halo, a);
                }

                int cy = sy + dy;
                if (rx > vib_x0) {
                    ag_line(prev_x, prev_y, rx, cy, scol);
                    if (th >= 2) ag_line(prev_x, prev_y - 1, rx, cy - 1, hcol);
                    if (th >= 3) ag_line(prev_x, prev_y + 1, rx, cy + 1, ag_blend(scol, 0x3a2010u, 110));
                }
                prev_x = rx;
                prev_y = cy;
                if (rx == vib_x1) break;
            }
        }

        /* Left Tuning Peg Label (clicking plucks open string!) */
        int peg_y = sy - 7;
        int open_pc = vg_string_midi(g_vg.tuning_idx, s, 0) % 12;
        int open_in_sc = (g_vg.scale_idx != SCALE_NONE && vg_in_scale(open_pc));
        int open_is_root = (open_in_sc && open_pc == g_vg.root_pc);
        int peg_act = (g_vg.pluck_flash[s] > 100 && g_vg.last_fret == 0);
        unsigned peg_bg = peg_act ? ag_blend(AG_PANEL2, AG_ACCENT, 120)
                        : (open_is_root ? 0x452208u : (open_in_sc ? 0x0f2e2cu : 0x202736u));
        unsigned peg_bd = peg_act ? AG_ACCENT
                        : (open_is_root ? 0xf59e0bu : (open_in_sc ? 0x2dd4bfu : 0x3f4c68u));
        ag_panel(FB_PEG_X, peg_y, FB_PEG_W, 14, peg_bg, peg_bd);
        const char *plbl = vg_tunings[g_vg.tuning_idx].peg_label[s];
        ag_text(FB_PEG_X + 8, peg_y + 4, plbl, peg_act ? 0xffffffu : AG_TEXT);
        if (clicked && ag_hit(mx, my, FB_PEG_X, peg_y, FB_PEG_W, 14)) {
            g_vg.prog_playing = 0;
            g_vg.cur_fret[s] = 0;
            g_vg.cur_finger[s] = 0;
            g_vg.custom_voicing = 1;
            vg_pluck_string_live(s, 0, 118);
        }

        /* Nut Muted (X) / Open (O) Badge (clicking toggles Mute <-> Open) */
        int bg_y = sy - 7;
        if (muted) {
            ag_panel(FB_BADGE_X, bg_y, FB_BADGE_W, 14, 0x31141au, AG_DANGER);
            ag_text(FB_BADGE_X + 6, bg_y + 4, "X", 0xfca5a5u);
        } else if (fret == 0) {
            unsigned obg = (g_vg.pluck_flash[s] > 60) ? 0x14532du : 0x0e2a20u;
            ag_panel(FB_BADGE_X, bg_y, FB_BADGE_W, 14, obg, AG_OK);
            ag_text(FB_BADGE_X + 6, bg_y + 4, "O", 0x86efacu);
        } else {
            ag_panel(FB_BADGE_X, bg_y, FB_BADGE_W, 14, 0x141b28u, 0x2f3b52u);
            ag_fill_circle(FB_BADGE_X + 8, sy, 2, 0x475569u);
        }
        if (clicked && ag_hit(mx, my, FB_BADGE_X, bg_y, FB_BADGE_W, 14)) {
            g_vg.prog_playing = 0;
            g_vg.custom_voicing = 1;
            if (muted) {
                g_vg.cur_fret[s] = 0;
                g_vg.cur_finger[s] = 0;
                vg_pluck_string_live(s, 0, 116);
            } else {
                g_vg.cur_fret[s] = -1;
                g_vg.cur_finger[s] = 0;
                g_vg.strings[s].active = 0;
                g_vg.strings[s].energy_env = 0;
                g_vg.vib_amp[s] = 0;
            }
        }
    }

    /* Scale Overlay Markers across all (string, fret 0..12) */
    if (g_vg.scale_idx != SCALE_NONE) {
        for (int s = 0; s < VG_STRINGS; ++s) {
            int row = VG_STRINGS - 1 - s;
            int sy = FB_STR_Y0 + row * FB_STR_STEP;
            for (int f = 1; f <= VG_FRETS; ++f) {
                int midi = vg_string_midi(g_vg.tuning_idx, s, f);
                int pc = midi % 12;
                if (!vg_in_scale(pc)) continue;

                /* Skip drawing scale badge under active chord dot (halo drawn later) */
                if ((int)g_vg.cur_fret[s] == f) continue;

                int cx = (g_vg.fret_x[f - 1] + g_vg.fret_x[f]) / 2;
                int rel = (pc - g_vg.root_pc + 12) % 12;
                int is_root = (rel == 0);
                int is_blue = (g_vg.scale_idx == SCALE_BLUES && rel == 6);

                unsigned fill = is_root ? 0x78350fu : (is_blue ? 0x4c1d95u : 0x134e4au);
                unsigned ring = is_root ? 0xf59e0bu : (is_blue ? 0xc084fcu : 0x2dd4bfu);
                const char *nm = vg_pc_names[pc];
                int sharp = (nm[1] != 0);

                if (sharp) {
                    ag_panel(cx - 7, sy - 5, 15, 11, fill, ring);
                    ag_text(cx - 5, sy - 3, nm, 0xf8fafcu);
                } else {
                    ag_fill_circle(cx, sy, 6, fill);
                    ag_circle(cx, sy, 6, ring);
                    ag_text(cx - 2, sy - 3, nm, 0xf8fafcu);
                }
            }
        }
    }

    /* Draw Barre Bar when index finger (1) spans >= 2 strings at same fret */
    if (!g_vg.custom_voicing) {
        int barre_fret = 0;
        int min_row = 99, max_row = -1, cnt = 0;
        for (int s = 0; s < VG_STRINGS; ++s) {
            if (g_vg.cur_fret[s] >= 1 && g_vg.cur_finger[s] == 1) {
                int row = VG_STRINGS - 1 - s;
                if (barre_fret == 0 || barre_fret == (int)g_vg.cur_fret[s]) {
                    barre_fret = (int)g_vg.cur_fret[s];
                    if (row < min_row) min_row = row;
                    if (row > max_row) max_row = row;
                    cnt++;
                }
            }
        }
        if (cnt >= 2 && barre_fret >= 1 && barre_fret <= VG_FRETS) {
            int cx = (g_vg.fret_x[barre_fret - 1] + g_vg.fret_x[barre_fret]) / 2;
            int y0 = FB_STR_Y0 + min_row * FB_STR_STEP;
            int y1 = FB_STR_Y0 + max_row * FB_STR_STEP;
            ag_rect_a(cx - 5, y0, 11, y1 - y0 + 1, 0x0284c7u, 155);
            ag_rect(cx - 5, y0, 1, y1 - y0 + 1, 0x7dd3fcu);
            ag_rect(cx + 5, y0, 1, y1 - y0 + 1, 0x7dd3fcu);
        }
    }

    /* Draw Active Fretted Chord Dots + Interactive (string, fret) Click Hitboxes */
    for (int s = 0; s < VG_STRINGS; ++s) {
        int row = VG_STRINGS - 1 - s;
        int sy = FB_STR_Y0 + row * FB_STR_STEP;
        int active_f = (int)g_vg.cur_fret[s];

        if (active_f >= 1 && active_f <= VG_FRETS) {
            int cx = (g_vg.fret_x[active_f - 1] + g_vg.fret_x[active_f]) / 2;
            int midi = vg_string_midi(g_vg.tuning_idx, s, active_f);
            int pc = midi % 12;
            int is_chord_root = (!g_vg.custom_voicing && pc == (int)vg_chords[g_vg.chord_idx].root_pc);

            unsigned dot_col = is_chord_root ? 0xf59e0bu : 0x0ea5e9u;
            unsigned bd_col = is_chord_root ? 0xfef08au : 0xbae6fdu;
            if (g_vg.pluck_flash[s] > 0) {
                dot_col = ag_blend(dot_col, 0xffffffu, g_vg.pluck_flash[s] / 2);
                bd_col = 0xffffffu;
            }

            /* Outer scale-match halo if scale overlay is active and tone matches */
            if (g_vg.scale_idx != SCALE_NONE && vg_in_scale(pc)) {
                ag_circle(cx, sy, 8, (pc == g_vg.root_pc) ? 0xfbbf24u : 0x2dd4bfu);
            }

            /* Determine label text: finger number (1..4) or note name */
            char lbl[4];
            if (!g_vg.show_note_labels && g_vg.cur_finger[s] >= 1 && g_vg.cur_finger[s] <= 4) {
                lbl[0] = (char)('0' + g_vg.cur_finger[s]);
                lbl[1] = 0;
            } else {
                ag_scpy(lbl, vg_pc_names[pc], (int)sizeof(lbl));
            }

            if (lbl[1] != 0) {
                ag_panel(cx - 8, sy - 6, 17, 13, dot_col, bd_col);
                ag_text(cx - 5, sy - 3, lbl, 0x0b0f17u);
            } else {
                ag_fill_circle(cx + 1, sy + 1, 7, 0x090403u);
                ag_fill_circle(cx, sy, 7, dot_col);
                ag_circle(cx, sy, 7, bd_col);
                ag_text(cx - 2, sy - 3, lbl, 0x0b0f17u);
            }
        }

        /* Clickable (string, fret 1..12) positions on the rosewood neck */
        if (clicked && my >= sy - 8 && my <= sy + 9) {
            for (int f = 1; f <= VG_FRETS; ++f) {
                int fx0 = g_vg.fret_x[f - 1];
                int fx1 = g_vg.fret_x[f];
                if (mx >= fx0 && mx < fx1) {
                    g_vg.prog_playing = 0;
                    g_vg.cur_fret[s] = (signed char)f;
                    g_vg.cur_finger[s] = 0;
                    g_vg.custom_voicing = 1;
                    vg_pluck_string_live(s, f, 120);

                    char note[8], msg[72];
                    vg_format_midi_note(note, (int)sizeof(note), g_vg.last_midi);
                    ag_scpy(msg, "Plucked String ", (int)sizeof(msg));
                    vg_scat_int(msg, (int)sizeof(msg), VG_STRINGS - s);
                    vg_scat(msg, (int)sizeof(msg), " Fret ");
                    vg_scat_int(msg, (int)sizeof(msg), f);
                    vg_scat(msg, (int)sizeof(msg), " -> ");
                    vg_scat(msg, (int)sizeof(msg), note);
                    vg_scat(msg, (int)sizeof(msg), " (");
                    vg_scat_int(msg, (int)sizeof(msg), vg_midi_hz[g_vg.last_midi - VG_MIDI_MIN]);
                    vg_scat(msg, (int)sizeof(msg), " Hz)");
                    vg_set_toast(msg, 1800);
                    break;
                }
            }
        }
    }

    /* Bottom Fretboard Legend & Last Plucked Note Readout */
    ag_text(FB_TRAY_X + 8, FB_TRAY_Y + FB_TRAY_H - 10,
            "CLICK FRETS TO PLUCK | CLICK X/O TO MUTE | KEYS 1-6: PICK STRINGS", AG_MUTED);
    if (g_vg.last_str >= 0) {
        char last_txt[44], nbuf[8];
        vg_format_midi_note(nbuf, (int)sizeof(nbuf), g_vg.last_midi);
        ag_scpy(last_txt, "LAST: ", (int)sizeof(last_txt));
        vg_scat(last_txt, (int)sizeof(last_txt), nbuf);
        vg_scat(last_txt, (int)sizeof(last_txt), " (");
        vg_scat_int(last_txt, (int)sizeof(last_txt), vg_midi_hz[g_vg.last_midi - VG_MIDI_MIN]);
        vg_scat(last_txt, (int)sizeof(last_txt), "Hz) F");
        vg_scat_int(last_txt, (int)sizeof(last_txt), g_vg.last_fret);
        int lw = ag_slen(last_txt) * 6;
        ag_text(FB_TRAY_X + FB_TRAY_W - lw - 8, FB_TRAY_Y + FB_TRAY_H - 10,
                last_txt, 0x38bdf8u);
    }
}

static void vg_draw_chord_rack(int clicked, int mx, int my) {
    ag_panel(CHORD_X, BOT_Y, CHORD_W, BOT_H, AG_PANEL, AG_BORDER);
    ag_text(CHORD_X + 7, BOT_Y + 5, "12 ESSENTIAL CHORDS (CLICK TO LOAD & STRUM)", AG_MUTED);

    /* Right header toggles: Strum Up + Finger/Note dot labels */
    if (ag_button(CHORD_X + CHORD_W - 134, BOT_Y + 2, 42, 13, "UP(U)", 0,
                  AG_ACCENT2, clicked, mx, my)) {
        g_vg.prog_playing = 0;
        vg_trigger_strum(1);
    }
    if (ag_button(CHORD_X + CHORD_W - 88, BOT_Y + 2, 84, 13,
                  g_vg.show_note_labels ? "DOTS: NOTES" : "DOTS: FINGER",
                  g_vg.show_note_labels, AG_WARN, clicked, mx, my)) {
        g_vg.show_note_labels = !g_vg.show_note_labels;
    }

    /* 2 rows x 6 columns of tactile chord buttons */
    for (int i = 0; i < VG_CHORDS; ++i) {
        int col = i % 6;
        int row = i / 6;
        int x = CHORD_X + 5 + col * 67;
        int y = BOT_Y + 19 + row * 33;
        int w = 64;
        int h = 30;

        int active = (!g_vg.custom_voicing && g_vg.chord_idx == i);
        unsigned acc = (i >= 6 && i <= 9) ? AG_ACCENT2
                     : (i >= 10 ? AG_WARN : AG_ACCENT);
        unsigned bg = active ? ag_blend(AG_PANEL2, acc, 95) : AG_PANEL2;
        unsigned bd = active ? acc : AG_BORDER;

        ag_panel(x, y, w, h, bg, bd);
        if (active) ag_rect(x + 1, y + 1, w - 2, 2, acc);

        const ChordDef *cd = &vg_chords[i];
        int nw = ag_slen(cd->name) * 6;
        ag_text(x + (w - nw) / 2, y + 6, cd->name, active ? 0xffffffu : AG_TEXT);

        int tw = ag_slen(cd->tones) * 6;
        int tx = x + (w - tw) / 2;
        if (tx < x + 3) tx = x + 3;
        ag_text_clip(tx, y + 18, w - 6, cd->tones, active ? 0xfde68au : AG_MUTED);

        if (clicked && ag_hit(mx, my, x, y, w, h)) {
            vg_select_chord(i, 1);
        }
    }
}

static void vg_draw_scale_tuning_rack(int clicked, int mx, int my) {
    ag_panel(SCALE_X, BOT_Y, SCALE_W, BOT_H, AG_PANEL, AG_BORDER);

    /* Section 1: Scale Overlay Toggle */
    ag_text(SCALE_X + 6, BOT_Y + 4, "SCALE OVERLAY", AG_MUTED);
    if (g_vg.scale_idx != SCALE_NONE) {
        char sc_lbl[24];
        ag_scpy(sc_lbl, vg_pc_names[g_vg.root_pc], (int)sizeof(sc_lbl));
        vg_scat(sc_lbl, (int)sizeof(sc_lbl), " ");
        vg_scat(sc_lbl, (int)sizeof(sc_lbl), vg_scale_full[g_vg.scale_idx]);
        int sw = ag_slen(sc_lbl) * 6;
        ag_text(SCALE_X + SCALE_W - sw - 6, BOT_Y + 4, sc_lbl, 0x2dd4bfu);
    }

    static const int s_widths[VG_SCALES] = { 34, 36, 42, 42, 42 };
    int sx = SCALE_X + 4;
    for (int i = 0; i < VG_SCALES; ++i) {
        int act = (g_vg.scale_idx == i);
        unsigned acc = (i == SCALE_NONE) ? AG_MUTED : 0x14b8a6u;
        if (ag_button(sx, BOT_Y + 13, s_widths[i], 16, vg_scale_btn[i],
                      act, acc, clicked, mx, my)) {
            g_vg.scale_idx = i;
            char msg[64];
            ag_scpy(msg, "Scale overlay: ", (int)sizeof(msg));
            if (i == SCALE_NONE) vg_scat(msg, (int)sizeof(msg), "OFF");
            else {
                vg_scat(msg, (int)sizeof(msg), vg_pc_names[g_vg.root_pc]);
                vg_scat(msg, (int)sizeof(msg), " ");
                vg_scat(msg, (int)sizeof(msg), vg_scale_full[i]);
            }
            vg_set_toast(msg, 1600);
        }
        sx += s_widths[i] + 3;
    }

    /* Section 2: 12-Tone Root Selector (C..B) */
    ag_text(SCALE_X + 6, BOT_Y + 33, "SCALE ROOT", AG_MUTED);
    for (int pc = 0; pc < 12; ++pc) {
        int rx = SCALE_X + 5 + pc * 17;
        int ry = BOT_Y + 42;
        int act = (g_vg.root_pc == pc);
        unsigned bg = act ? ag_blend(AG_PANEL2, AG_WARN, 130) : AG_WELL;
        unsigned bd = act ? AG_WARN : AG_BORDER;
        ag_panel(rx, ry, 16, 15, bg, bd);
        const char *nm = vg_pc_names[pc];
        int tx = rx + (nm[1] ? 2 : 5);
        ag_text(tx, ry + 4, nm, act ? 0xffffffu : AG_TEXT);
        if (clicked && ag_hit(mx, my, rx, ry, 16, 15)) {
            g_vg.root_pc = pc;
            if (g_vg.scale_idx == SCALE_NONE) g_vg.scale_idx = SCALE_MPENT;
            char msg[48];
            ag_scpy(msg, "Scale root: ", (int)sizeof(msg));
            vg_scat(msg, (int)sizeof(msg), vg_pc_names[pc]);
            vg_scat(msg, (int)sizeof(msg), " ");
            vg_scat(msg, (int)sizeof(msg), vg_scale_full[g_vg.scale_idx]);
            vg_set_toast(msg, 1500);
        }
    }

    /* Section 3: Guitar Tuning Switcher (Standard EADGBE / Drop D / Open G) */
    ag_text(SCALE_X + 6, BOT_Y + 60, "GUITAR TUNING", AG_MUTED);
    int tx = SCALE_X + 4;
    for (int t = 0; t < VG_TUNINGS; ++t) {
        int act = (g_vg.tuning_idx == t);
        if (ag_button(tx, BOT_Y + 69, 67, 15, vg_tunings[t].short_name,
                      act, AG_ACCENT, clicked, mx, my)) {
            if (g_vg.tuning_idx != t) {
                g_vg.tuning_idx = t;
                vg_apply_chord_voicing(g_vg.chord_idx);
                vg_trigger_strum(0);
                char msg[64];
                ag_scpy(msg, "Switched tuning -> ", (int)sizeof(msg));
                vg_scat(msg, (int)sizeof(msg), vg_tunings[t].full_name);
                vg_set_toast(msg, 1800);
                vg_set_badge(vg_tunings[t].short_name, 1400);
            }
        }
        tx += 70;
    }
}

static void vg_draw_frame(int clicked, int mx, int my, int *want_wav, int *want_bmp) {
    ag_clear(AG_BG);

    /* Top Chrome Bar */
    char badge[28];
    if (g_vg.badge_ms > 0 && g_vg.badge[0]) {
        ag_scpy(badge, g_vg.badge, (int)sizeof(badge));
    } else if (g_vg.prog_playing) {
        ag_scpy(badge, "PROG: ", (int)sizeof(badge));
        vg_scat(badge, (int)sizeof(badge), vg_chords[g_vg.chord_idx].name);
    } else if (g_vg.custom_voicing) {
        ag_scpy(badge, "CUSTOM | ", (int)sizeof(badge));
        vg_scat(badge, (int)sizeof(badge), vg_tunings[g_vg.tuning_idx].short_name);
    } else {
        ag_scpy(badge, vg_chords[g_vg.chord_idx].name, (int)sizeof(badge));
        vg_scat(badge, (int)sizeof(badge), " | ");
        vg_scat(badge, (int)sizeof(badge), vg_tunings[g_vg.tuning_idx].short_name);
    }
    ag_topbar("VIBEGUITAR", "ROSEWOOD FRETBOARD & KARPLUS-STRONG SYNTH", badge);

    /* Upper Studio Deck */
    vg_draw_chord_inspector();
    vg_draw_dsp_deck(clicked, mx, my, want_wav, want_bmp);
    vg_draw_oscilloscope();

    /* Centerpiece 6x12 Rosewood Fretboard */
    vg_draw_fretboard(clicked, mx, my);

    /* Lower Chord & Scale/Tuning Explorer Deck */
    vg_draw_chord_rack(clicked, mx, my);
    vg_draw_scale_tuning_rack(clicked, mx, my);

    /* Bottom Status Bar */
    const char *left = (g_vg.toast_ms > 0 && g_vg.toast[0])
        ? g_vg.toast
        : "Space:Strum A:Arp U:Up P:Prog 1-6:Pick [/]:Chord T:Tune S:WAV E:BMP Q:Quit";
    char right[40];
    ag_scpy(right, "11kHz KS | ", (int)sizeof(right));
    vg_scat(right, (int)sizeof(right), vg_tone_names[g_vg.tone_mode]);
    ag_statusbar(left, right);
}

/* =========================================================================
 * Keyboard Handler
 * ========================================================================= */

static int vg_handle_key(int key, int *want_wav, int *want_bmp) {
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1; /* Clean exit */
    }

    if (key == ' ') {
        g_vg.prog_playing = 0;
        vg_trigger_strum(0);
    } else if (key == 'a' || key == 'A') {
        g_vg.prog_playing = 0;
        vg_trigger_arpeggio();
    } else if (key == 'u' || key == 'U') {
        g_vg.prog_playing = 0;
        vg_trigger_strum(1);
    } else if (key == 'p' || key == 'P') {
        if (g_vg.prog_playing) vg_stop_progression();
        else vg_start_progression();
    } else if (key >= '1' && key <= '6') {
        /* Keys 1..6 pick Low E (string 0) .. High e (string 5) */
        int s = key - '1';
        int fret = (int)g_vg.cur_fret[s];
        if (fret < 0) fret = 0;
        g_vg.prog_playing = 0;
        vg_pluck_string_live(s, fret, 118);
    } else if (key == '[') {
        vg_select_chord((g_vg.chord_idx + VG_CHORDS - 1) % VG_CHORDS, 1);
    } else if (key == ']') {
        vg_select_chord((g_vg.chord_idx + 1) % VG_CHORDS, 1);
    } else if (key == 't' || key == 'T') {
        g_vg.tuning_idx = (g_vg.tuning_idx + 1) % VG_TUNINGS;
        vg_apply_chord_voicing(g_vg.chord_idx);
        vg_trigger_strum(0);
        vg_set_badge(vg_tunings[g_vg.tuning_idx].short_name, 1400);
    } else if (key == 'k' || key == 'K') {
        g_vg.scale_idx = (g_vg.scale_idx + 1) % VG_SCALES;
        vg_set_badge(vg_scale_full[g_vg.scale_idx], 1200);
    } else if (key == 'r' || key == 'R') {
        g_vg.root_pc = (g_vg.root_pc + 1) % 12;
        if (g_vg.scale_idx == SCALE_NONE) g_vg.scale_idx = SCALE_MPENT;
    } else if (key == 'm' || key == 'M') {
        g_vg.tone_mode = (g_vg.tone_mode + 1) % VG_TONES;
        vg_refresh_active_filters();
        vg_trigger_strum(0);
    } else if (key == 'n' || key == 'N') {
        g_vg.show_note_labels = !g_vg.show_note_labels;
    } else if (key == '-' || key == '_') {
        g_vg.brightness = ag_clamp(g_vg.brightness - 8, 0, 100);
        vg_refresh_active_filters();
    } else if (key == '=' || key == '+') {
        g_vg.brightness = ag_clamp(g_vg.brightness + 8, 0, 100);
        vg_refresh_active_filters();
    } else if (key == ',') {
        g_vg.strum_ms = ag_clamp(g_vg.strum_ms - 5, VG_STRUM_MIN_MS, VG_STRUM_MAX_MS);
    } else if (key == '.') {
        g_vg.strum_ms = ag_clamp(g_vg.strum_ms + 5, VG_STRUM_MIN_MS, VG_STRUM_MAX_MS);
    } else if (key == 's' || key == 'S') {
        *want_wav = 1;
    } else if (key == 'e' || key == 'E') {
        *want_bmp = 1;
    }

    return 0;
}

/* =========================================================================
 * Allocation, CLI Usage & Comprehensive Headless Self-Test
 * ========================================================================= */

static int vg_alloc_buffers(int need_canvas) {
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
        g_wav_u8 = (unsigned char *)vibe_alloc(VG_MAX_WAV_SAMPLES);
        if (!g_wav_u8) return -1;
    }
    if (!g_mix_tmp) {
        g_mix_tmp = (int *)vibe_alloc(VG_MAX_WAV_SAMPLES * 4u);
        if (!g_mix_tmp) return -1;
    }
    return 0;
}

static void vg_print_help(void) {
    vibe_print(
        "VibeGuitar - 6-String Rosewood Fretboard & Karplus-Strong Synth Studio\n"
        "Usage: run vibeguitar [options]\n"
        "  (no args)     Launch 640x360 interactive fretboard & DSP studio\n"
        "  --self-test   Synthesize C Major & G Major Karplus-Strong chord strums,\n"
        "                verify decaying string energy & export test WAV/BMP\n"
        "  --help        Show this usage message\n"
        "Studio keys:\n"
        "  Space: Strum Down     A: Arpeggiate       U: Strum Up      P: Progression\n"
        "  1-6: Pick Strings     [/]: Prev/Next Chord                 T: Tuning\n"
        "  K: Scale Overlay      R: Scale Root       M: Tone Mode     N: Finger/Note\n"
        "  -/=: Brightness       ,/.: Strum Speed    S: guitar.wav    E: BMP   Q: Quit\n"
    );
}

/* Verify individual Karplus-Strong chord strum has strong non-flat energy
 * AND realistic decaying acoustic envelope (attack energy > late decay energy) */
static int vg_verify_chord_decay(int chord_idx) {
    KsString ks[VG_STRINGS];
    BodyFilter body;
    vu_memset(ks, 0, sizeof(ks));
    vu_memset(&body, 0, sizeof(body));
    unsigned rng = 0x13579bdfu + (unsigned)chord_idx * 97u;

    const ChordVoicing *cv = &vg_chords[chord_idx].v[TUNING_STD];
    unsigned step = 300u; /* ~27 ms strum spread */
    unsigned strum_at[VG_STRINGS];
    unsigned k = 0u;
    for (int s = 0; s < VG_STRINGS; ++s) {
        if (cv->fret[s] >= 0) {
            strum_at[s] = k * step;
            k++;
        } else {
            strum_at[s] = 999999u;
        }
    }

    int lo = 32767, hi = -32768;
    unsigned long long early_e = 0ULL;
    unsigned long long late_e = 0ULL;
    const unsigned total = 18000u; /* ~1.63 seconds */

    for (unsigned i = 0; i < total; ++i) {
        for (int s = 0; s < VG_STRINGS; ++s) {
            if (i == strum_at[s]) {
                int midi = vg_string_midi(TUNING_STD, s, (int)cv->fret[s]);
                vg_ks_pluck(&ks[s], midi, 118, g_vg.brightness, g_vg.damping,
                            g_vg.tone_mode, &rng);
            }
        }
        int smp = (int)vg_mix_strings(ks, &body, g_vg.tone_mode);
        if (smp < lo) lo = smp;
        if (smp > hi) hi = smp;

        unsigned long long sq = (unsigned long long)((long long)smp * (long long)smp);
        if (i >= 400u && i < 4400u) early_e += sq;
        else if (i >= 13000u && i < 17000u) late_e += sq;
    }

    /* Confirm strong non-flat amplitude & authentic physical string decay */
    if ((hi - lo) < 10000 || early_e < 400000000ULL || early_e <= late_e * 2ULL) {
        vibe_print("vibeguitar: Karplus-Strong decay check failed for ");
        vibe_print(vg_chords[chord_idx].name);
        vibe_print("\n");
        return 0;
    }
    return 1;
}

/* Verify Karplus-Strong allpass fractional delay tracks concert pitch via
 * autocorrelation lag peak on A2 (110 Hz -> lag ~100) & E4 (330 Hz -> ~33). */
static int vg_verify_ks_pitch_note(int midi, int min_lag, int max_lag, int search_lo, int search_hi) {
    KsString ks;
    unsigned rng = 0x2468ace0u + (unsigned)midi * 31u;
    vg_ks_pluck(&ks, midi, 120, 55, 25, TONE_ACOUSTIC, &rng);

    int buf[2400];
    for (int i = 0; i < 2400; ++i) buf[i] = vg_ks_step(&ks);

    long long best_ac = -1;
    int best_lag = 0;
    for (int lag = search_lo; lag <= search_hi; ++lag) {
        long long ac = 0;
        for (int i = 800; i < 2200; ++i) {
            ac += (long long)buf[i] * (long long)buf[i - lag];
        }
        if (ac > best_ac) {
            best_ac = ac;
            best_lag = lag;
        }
    }
    if (best_ac <= 0 || best_lag < min_lag || best_lag > max_lag) {
        vibe_print("vibeguitar: pitch verification failed\n");
        return 0;
    }
    return 1;
}

static int vg_verify_ks_pitch(void) {
    if (!vg_verify_ks_pitch_note(45, 98, 102, 70, 130)) return 0; /* A2 = 110.0 Hz (100.2) */
    if (!vg_verify_ks_pitch_note(64, 32, 35, 22, 48)) return 0;   /* E4 = 329.6 Hz (33.4) */
    return 1;
}

static int vg_run_self_test(void) {
    if (vg_alloc_buffers(0) < 0) {
        vibe_print("vibeguitar: alloc failed\n");
        return 1;
    }

    vu_memset(&g_vg, 0, sizeof(g_vg));
    vg_init_tables();

    g_vg.tuning_idx = TUNING_STD;
    g_vg.scale_idx = SCALE_MAJOR;
    g_vg.root_pc = 0; /* C Major */
    g_vg.tone_mode = TONE_ACOUSTIC;
    g_vg.brightness = 64;
    g_vg.damping = 32;
    g_vg.strum_ms = 28;
    g_vg.rng_state = 0x47545236u;
    g_vg.last_str = -1;

    /* Probe kernel audio subsystem gracefully without erroring on -VIBE_ENOSYS */
    long ainfo = vibe_audio_info();
    g_vg.audio_mode = (ainfo >= 0) ? AUDIO_LIVE_PCM : AUDIO_UNAVAIL;
    g_vg.audio_muted = 1; /* Keep headless self-test silent */

    /* 1. Verify Karplus-Strong C Major & G Major decaying string energy + pitch */
    if (!vg_verify_chord_decay(0)) return 1; /* C Major */
    if (!vg_verify_chord_decay(1)) return 1; /* G Major */
    if (!vg_verify_ks_pitch()) return 1;

    /* 2. Synthesize C Major -> G Major chord strum WAV (> 44 bytes) */
    const int test_chords[2] = { 0, 1 }; /* C Major, G Major */
    unsigned count = vg_render_chords_wav(test_chords, 2, 20000u, 1);
    if (count < 20000u || count > VG_MAX_WAV_SAMPLES) {
        vibe_print("vibeguitar: invalid WAV length\n");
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
    if ((hi - lo) < 80 || (var_acc / (unsigned long long)count) < 40ULL) {
        vibe_print("vibeguitar: flat or silent WAV PCM\n");
        return 1;
    }

    const char *wav_path = "/home/user/vibeguitar-test.wav";
    long rc_wav = ag_save_wav_u8(wav_path, g_wav_u8, count, VG_SAMPLE_RATE);
    if (rc_wav == -VIBE_EEXIST) {
        long sz = vibe_file_size(wav_path);
        if (sz <= 44) {
            vibe_print("vibeguitar: existing test wav invalid\n");
            return 1;
        }
    } else if (rc_wav <= 44) {
        vibe_print("vibeguitar: wav export failed\n");
        return 1;
    }

    /* 3. Render complete 640x360 Rosewood Fretboard Studio with live vibration
     *    & oscilloscope waveform and export /home/user/vibeguitar-test.bmp */
    vg_apply_chord_voicing(0); /* C Major */
    vg_trigger_strum(0);
    for (int t = 0; t < 12; ++t) {
        vg_step_live_audio(16u);
    }

    int dw = 0, db = 0;
    vg_draw_frame(0, -1, -1, &dw, &db);

    unsigned non_bg = 0u;
    for (int i = 0; i < AG_W * AG_H; i += 13) {
        if (ag_fb[i] != AG_BG) non_bg++;
    }
    if (non_bg < 4000u) {
        vibe_print("vibeguitar: rendered studio frame blank\n");
        return 1;
    }

    const char *bmp_path = "/home/user/vibeguitar-test.bmp";
    long rc_bmp = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (rc_bmp == -VIBE_EEXIST) {
        long rd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibeguitar: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc_bmp < 54) {
        vibe_print("vibeguitar: bmp export failed\n");
        return 1;
    }

    vibe_print("vibeguitar: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vg_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vg_run_self_test();
        }
        vibe_print("vibeguitar: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vg_print_help();
        return 1;
    }

    if (vg_alloc_buffers(1) < 0) {
        vibe_print("vibeguitar: canvas or memory unavailable\n");
        return 1;
    }

    vu_memset(&g_vg, 0, sizeof(g_vg));
    vg_init_tables();

    unsigned seed = (unsigned)vibe_clock_ms();
    g_vg.rng_state = seed ? (seed ^ 0x47545236u) : 0x51f8a3c7u;
    g_vg.tuning_idx = TUNING_STD;
    g_vg.scale_idx = SCALE_MAJOR;
    g_vg.root_pc = 0; /* C Major */
    g_vg.tone_mode = TONE_ACOUSTIC;
    g_vg.brightness = 64;
    g_vg.damping = 32;
    g_vg.strum_ms = 28;
    g_vg.last_str = -1;

    long ainfo = vibe_audio_info();
    g_vg.audio_mode = (ainfo >= 0) ? AUDIO_LIVE_PCM : AUDIO_UNAVAIL;

    /* Load opening C Major chord & perform an authentic welcome strum */
    vg_apply_chord_voicing(0);
    vg_trigger_strum(0);
    vg_set_toast("Space:Strum  A:Arp  Click Frets:Pluck  P:Prog  S:guitar.wav  Q:Quit", 3600);

    /* Prime ~20 ms of Karplus-Strong audio cushion */
    vg_step_live_audio(20u);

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
            if (vg_handle_key((int)k, &want_wav, &want_bmp)) {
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

        /* Advance real-time Karplus-Strong engine, vibrating strings & scope */
        vg_step_live_audio(dt_ms > 0u ? dt_ms : 16u);

        /* Render 640x360 studio frame & handle interactive clicks */
        vg_draw_frame(clicked, mx, my, &want_wav, &want_bmp);
        if (clicked) {
            int dw = 0, db = 0;
            vg_draw_frame(0, -1, -1, &dw, &db);
        }

        if (want_wav) {
            vg_export_wav_interactive();
            int dw = 0, db = 0;
            vg_draw_frame(0, -1, -1, &dw, &db);
        }

        if (want_bmp) {
            vg_export_bmp_interactive();
            int dw = 0, db = 0;
            vg_draw_frame(0, -1, -1, &dw, &db);
        }

        if (ag_present() < 0) break;

        unsigned elapsed = (unsigned)vibe_clock_ms() - now_ms;
        if (elapsed < 16u) {
            vibe_sleep(16u - elapsed);
        } else {
            vibe_sleep(1u);
        }
    }

    if (g_vg.audio_mode == AUDIO_LIVE_PCM) {
        (void)vibe_audio_stop(3u);
    }
    return 0;
}
