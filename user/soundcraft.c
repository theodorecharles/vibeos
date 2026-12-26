/* SoundCraft — 4-Track Synthesizer & 16-Step Beat/Melody DAW for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Pure integer DSP synthesis (oscillators, ADSR, pitch-drop kick, LFSR
 * hi-hat/snare, soft-clipping mixer), live oscilloscope & 16-band DFT
 * spectrum visualizer, and 8-bit 11025 Hz mono WAV export via VibeFS. */

#include "vibe_util.h"
#include "art_gfx.h"

#define SC_TRACKS        4
#define SC_STEPS         16
#define SC_NOTES         13     /* C4..C5 (Lead) and C2..C3 (Bass) */
#define SC_PRESETS       3
#define SC_SAMPLE_RATE   11025u
#define SC_MAX_SAMPLES   65492u /* 65536 - 44 byte WAV header */
#define SC_BPM_MIN       60
#define SC_BPM_MAX       180
#define SC_SPEC_BINS     16
#define SC_VU_SLICES     64     /* 4 slices per step across the 16-step loop */

enum {
    TRK_LEAD = 0,
    TRK_BASS = 1,
    TRK_KICK = 2,
    TRK_PERC = 3
};

enum {
    WF_SINE = 0,
    WF_SQUARE = 1,
    WF_SAW = 2,
    WF_TRI = 3
};

/* Layout constants (640 x 360) */
#define SCOPE_X    8
#define SCOPE_Y    28
#define SCOPE_W    368
#define SCOPE_H    86

#define SPEC_X     382
#define SPEC_Y     28
#define SPEC_W     250
#define SPEC_H     86

#define CTRL_X     8
#define CTRL_Y     119
#define CTRL_W     624
#define CTRL_H     48

#define GRID_PNL_X 8
#define GRID_PNL_Y 172
#define GRID_PNL_W 624
#define GRID_PNL_H 166

#define HDR_X      12
#define HDR_W      108
#define STEP_X0    124
#define STEP_W     30
#define STEP_GAP   1
#define BEAT_GAP   2
#define RULER_Y    176
#define ROW_Y0     194
#define ROW_H      32
#define ROW_STEP   35

/* Equal-temperament frequencies scaled by 16 (Hz * 16) for pure integer phase math */
static const unsigned sc_lead_freq_x16[SC_NOTES] = {
    4186u, 4435u, 4699u, 4978u, 5274u, 5588u, 5920u,
    6272u, 6645u, 7040u, 7459u, 7902u, 8372u
};

static const unsigned sc_bass_freq_x16[SC_NOTES] = {
    1047u, 1109u, 1175u, 1245u, 1319u, 1397u, 1480u,
    1568u, 1661u, 1760u, 1865u, 1976u, 2093u
};

static const char *const sc_lead_names[SC_NOTES] = {
    "C4", "C#4", "D4", "D#4", "E4", "F4", "F#4",
    "G4", "G#4", "A4", "A#4", "B4", "C5"
};

static const char *const sc_bass_names[SC_NOTES] = {
    "C2", "C#2", "D2", "D#2", "E2", "F2", "F#2",
    "G2", "G#2", "A2", "A#2", "B2", "C3"
};

static const unsigned char sc_is_sharp[SC_NOTES] = {
    0, 1, 0, 1, 0, 0, 1, 0, 1, 0, 1, 0, 0
};

static const char *const sc_wf_short[4] = { "SIN", "SQR", "SAW", "TRI" };
static const char *const sc_wf_full[4]  = { "SINE", "SQUARE", "SAW", "TRIANGLE" };
static const char *const sc_preset_names[SC_PRESETS] = {
    "SYNTHWAVE", "CHIPTUNE", "AMBIENT"
};

static const unsigned sc_track_colors[SC_TRACKS] = {
    0x38bdf8u, /* Lead: Cyan */
    0xa855f7u, /* Bass: Violet */
    0xf59e0bu, /* Kick: Amber */
    0x22c55eu  /* Hat:  Emerald (Snare uses 0xf43f5e Rose) */
};

/* 16 logarithmically-spaced spectrum center frequencies (Hz) */
static const unsigned sc_spec_freqs[SC_SPEC_BINS] = {
    65u, 95u, 130u, 175u, 230u, 300u, 390u, 510u,
    660u, 860u, 1120u, 1460u, 1900u, 2500u, 3300u, 4400u
};

/* Application & sequencer state */
typedef struct {
    unsigned char gate[SC_TRACKS][SC_STEPS]; /* Lead/Bass/Kick: 0/1; Perc: 0=off,1=HH,2=SN */
    unsigned char note[2][SC_STEPS];         /* 0..12 for Track 0 (Lead) & Track 1 (Bass) */
    unsigned char mute[SC_TRACKS];
    int bpm;
    int volume;        /* 0..100 */
    int waveform;      /* WF_SINE..WF_TRI */
    int preset_idx;    /* 0..2 */
    int playing;       /* 0 or 1 */
    int sel_track;     /* 0..3 */
    int sel_step;      /* 0..15 */
    int brush_note[2]; /* Default note when enabling a cleared Lead/Bass step */

    unsigned samples_per_step;
    unsigned total_samples;
    unsigned play_sample;
    unsigned play_frac;

    int spec_level[SC_SPEC_BINS]; /* 0..255 smoothed magnitude */
    int spec_peak[SC_SPEC_BINS];  /* 0..255 peak hold */
    int track_vu[SC_TRACKS];      /* 0..255 live VU meter */
    unsigned char vu_map[SC_TRACKS][SC_VU_SLICES];

    char status_msg[96];
    char top_badge[24];
    unsigned badge_until_ms;
    int dirty_synth;
} SoundCraft;

static SoundCraft g_sc;
static int *g_mix_buf = (int *)0;
static unsigned char *g_pcm_buf = (unsigned char *)0;
static unsigned char g_hann128[128];

/* --- String formatting helpers (freestanding, zero libc) --- */

static void sc_str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void sc_str_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sc_str_append(dst, cap, tmp);
}

/* --- Integer DSP primitives --- */

static void sc_init_tables(void) {
    /* Raised-cosine Hann window over 128 samples, scaled to 0..255 */
    for (int i = 0; i < 128; ++i) {
        int deg = (i * 360) / 127;
        int c = ag_cos256(deg); /* +256 .. -256 */
        int w = (256 - c) >> 1; /* 0 .. 256 */
        if (w > 255) w = 255;
        if (w < 0) w = 0;
        g_hann128[i] = (unsigned char)w;
    }
}

static int sc_alloc_audio_buffers(void) {
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!g_mix_buf) {
        g_mix_buf = (int *)vibe_alloc(SC_MAX_SAMPLES * (unsigned)sizeof(int));
        if (!g_mix_buf) return -VIBE_ENOMEM;
    }
    if (!g_pcm_buf) {
        g_pcm_buf = (unsigned char *)vibe_alloc(SC_MAX_SAMPLES);
        if (!g_pcm_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

static inline unsigned sc_phase_inc(unsigned freq_x16) {
    /* phase_inc = (freq_x16 / 16) * (2^32 / SC_SAMPLE_RATE) = (freq_x16 << 28) / SC_SAMPLE_RATE */
    unsigned long long num = ((unsigned long long)freq_x16) << 28;
    return (unsigned)(num / (unsigned long long)SC_SAMPLE_RATE);
}

/* Interpolated sine wave from 32-bit phase, output in -256..+256 */
static inline int sc_sine_phase(unsigned phase) {
    unsigned long long scaled = ((unsigned long long)phase * 360u) >> 24;
    int deg = (int)(scaled >> 8);
    int frac = (int)(scaled & 255u);
    int s0 = ag_sin256(deg);
    int s1 = ag_sin256(deg + 1);
    return s0 + (((s1 - s0) * frac) >> 8);
}

/* Oscillator sample in -256..+256 */
static inline int sc_osc(int wf, unsigned phase) {
    unsigned p = phase >> 16; /* 0..65535 */
    switch (wf) {
    case WF_SINE:
        return sc_sine_phase(phase);
    case WF_SQUARE:
        return (p < 32768u) ? 204 : -204;
    case WF_SAW: {
        int raw = ((int)p >> 7) - 256; /* -256..+255 */
        return (raw * 224) >> 8;
    }
    case WF_TRI:
    default:
        if (p < 16384u) return (int)(p >> 6);
        if (p < 49152u) return 256 - (int)((p - 16384u) >> 6);
        return -256 + (int)((p - 49152u) >> 6);
    }
}

/* Smooth C1 integer soft clipper: linear up to +-10240, soft knee into +-16256 */
static int sc_softclip(int x) {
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
        y = 10240 + (int)(((long long)over * 6016) / (over + 6016));
    }
    if (y > 16256) y = 16256;
    return neg ? -y : y;
}

/* Integer ADSR envelope (returns 0..256) */
static int sc_adsr(unsigned i, unsigned atk, unsigned dec, int sus,
                   unsigned gate_len, unsigned rel) {
    if (i < atk) {
        return atk > 0 ? (int)((i * 256u) / atk) : 256;
    }
    if (i < gate_len) {
        unsigned d = i - atk;
        if (d < dec && dec > 0) {
            return 256 - (int)(((unsigned)(256 - sus) * d) / dec);
        }
        return sus;
    }
    unsigned r = i - gate_len;
    if (r < rel && rel > 0) {
        /* Release starts from whatever level the envelope was at gate_len */
        int start_lvl = sus;
        if (gate_len < atk && atk > 0) {
            start_lvl = (int)((gate_len * 256u) / atk);
        } else if (gate_len < atk + dec && dec > 0) {
            start_lvl = 256 - (int)(((unsigned)(256 - sus) * (gate_len - atk)) / dec);
        }
        return (int)(((unsigned)start_lvl * (rel - r)) / rel);
    }
    return 0;
}

static inline void sc_record_vu(int trk, unsigned idx, unsigned total, int val) {
    int av = ag_abs(val) >> 5; /* ~0..255 */
    if (av > 255) av = 255;
    unsigned slice = (idx * SC_VU_SLICES) / total;
    if (slice < SC_VU_SLICES && (unsigned char)av > g_sc.vu_map[trk][slice]) {
        g_sc.vu_map[trk][slice] = (unsigned char)av;
    }
}

/* Synthesize the entire 16-step loop into g_pcm_buf (11025 Hz unsigned 8-bit mono) */
static void sc_synthesize(void) {
    g_sc.bpm = ag_clamp(g_sc.bpm, SC_BPM_MIN, SC_BPM_MAX);
    g_sc.volume = ag_clamp(g_sc.volume, 0, 100);

    unsigned sps = (SC_SAMPLE_RATE * 15u) / (unsigned)g_sc.bpm;
    if (sps < 256u) sps = 256u;
    unsigned total = sps * (unsigned)SC_STEPS;
    if (total > SC_MAX_SAMPLES) {
        sps = SC_MAX_SAMPLES / (unsigned)SC_STEPS;
        total = sps * (unsigned)SC_STEPS;
    }

    g_sc.samples_per_step = sps;
    g_sc.total_samples = total;
    if (g_sc.play_sample >= total) g_sc.play_sample = 0;

    for (unsigned i = 0; i < total; ++i) g_mix_buf[i] = 0;
    for (int t = 0; t < SC_TRACKS; ++t) {
        for (int s = 0; s < SC_VU_SLICES; ++s) g_sc.vu_map[t][s] = 0;
    }

    /* Ambient preset uses softer, dreamier envelopes */
    int ambient = (g_sc.preset_idx == 2);

    for (int step = 0; step < SC_STEPS; ++step) {
        unsigned start = (unsigned)step * sps;

        /* --- Track 0: Lead Synth (oscillator + subtle chorus + ADSR + gentle LPF) --- */
        if (g_sc.gate[TRK_LEAD][step] && !g_sc.mute[TRK_LEAD]) {
            int ni = ag_clamp((int)g_sc.note[TRK_LEAD][step], 0, SC_NOTES - 1);
            unsigned fx16 = sc_lead_freq_x16[ni];
            unsigned inc1 = sc_phase_inc(fx16);
            unsigned inc2 = sc_phase_inc(fx16 + (fx16 >> 8) + 1u); /* ~0.4% shimmer detune */
            unsigned ph1 = 0, ph2 = 0x40000000u;
            unsigned atk = ambient ? 380u : 88u;
            unsigned dec = ambient ? 1200u : 750u;
            int sus = ambient ? 185 : 165;
            unsigned gate_len = ambient ? (sps * 9u) / 10u : (sps * 3u) / 4u;
            unsigned rel = ambient ? 2200u : 950u;
            unsigned dur = gate_len + rel;
            if (dur > total) dur = total;
            int lp = 0;
            int wf = g_sc.waveform;

            for (unsigned i = 0; i < dur; ++i) {
                int env = sc_adsr(i, atk, dec, sus, gate_len, rel);
                if (env <= 0 && i >= gate_len) break;
                int s1 = sc_osc(wf, ph1);
                int sig;
                if (wf == WF_SAW) {
                    int s2 = sc_osc(WF_SAW, ph2);
                    int raw = (s1 * 2 + s2) / 3;
                    /* Gentle warm low-pass on saw so 8-bit export is silky */
                    lp += ((raw - lp) * 148) >> 8;
                    sig = lp;
                } else if (wf == WF_SQUARE) {
                    lp += ((s1 - lp) * 184) >> 8;
                    sig = lp;
                } else {
                    sig = s1;
                }
                int out = (sig * env * 34) >> 8; /* Rich melodic presence */
                unsigned idx = start + i;
                if (idx >= total) idx -= total;
                g_mix_buf[idx] += out;
                sc_record_vu(TRK_LEAD, idx, total, out);
                ph1 += inc1;
                ph2 += inc2;
            }
        }

        /* --- Track 1: Bass Synth (sub triangle + filtered pluck saw + ADSR) --- */
        if (g_sc.gate[TRK_BASS][step] && !g_sc.mute[TRK_BASS]) {
            int ni = ag_clamp((int)g_sc.note[TRK_BASS][step], 0, SC_NOTES - 1);
            unsigned fx16 = sc_bass_freq_x16[ni];
            unsigned inc = sc_phase_inc(fx16);
            unsigned ph = 0;
            unsigned atk = ambient ? 180u : 44u;
            unsigned dec = 900u;
            int sus = ambient ? 175 : 140;
            unsigned gate_len = ambient ? sps : (sps * 4u) / 5u;
            unsigned rel = ambient ? 1600u : 600u;
            unsigned dur = gate_len + rel;
            if (dur > total) dur = total;
            int lp = 0;
            int fenv = 256;

            for (unsigned i = 0; i < dur; ++i) {
                int env = sc_adsr(i, atk, dec, sus, gate_len, rel);
                if (env <= 0 && i >= gate_len) break;
                int tri = sc_osc(WF_TRI, ph);
                int saw = sc_osc(WF_SAW, ph);
                /* Dynamic filter cutoff sweeps bright-to-warm on each bass pluck */
                int cutoff = 44 + ((fenv * 124) >> 8);
                lp += ((saw - lp) * cutoff) >> 8;
                int sig = (tri * 156 + lp * 128) >> 8;
                int out = (sig * env * 36) >> 8; /* Punchy low-end presence */
                unsigned idx = start + i;
                if (idx >= total) idx -= total;
                g_mix_buf[idx] += out;
                sc_record_vu(TRK_BASS, idx, total, out);
                ph += inc;
                if ((i & 7u) == 7u && fenv > 0) {
                    fenv = (fenv * 250) >> 8;
                }
            }
        }

        /* --- Track 2: Kick Drum (synthesized pitch-drop sine thump + click) --- */
        if (g_sc.gate[TRK_KICK][step] && !g_sc.mute[TRK_KICK]) {
            unsigned dur = 2400u; /* ~217 ms */
            if (dur > total) dur = total;
            unsigned ph = 0;
            int f_cur = 2880 << 8;  /* 180 Hz in Hz*16*256 */
            int f_end = 768 << 8;   /* 48 Hz */
            int env = 65536;

            for (unsigned i = 0; i < dur; ++i) {
                unsigned fx16 = (unsigned)(f_cur >> 8);
                ph += sc_phase_inc(fx16);
                int s = sc_sine_phase(ph);
                /* Short punchy beater transient during first 3 ms */
                int click = 0;
                if (i < 34u) {
                    int c_env = (int)(34u - i) * 7;
                    click = (sc_sine_phase(ph * 5u) * c_env) >> 9;
                }
                int amp = (i < 16u) ? (int)((i * (unsigned)env) / 16u) : env;
                int sig = s + click;
                /* Slight warm punch saturation on kick body */
                int out = (int)(((long long)sig * amp * 40) >> 16);
                unsigned idx = start + i;
                if (idx >= total) idx -= total;
                g_mix_buf[idx] += out;
                sc_record_vu(TRK_KICK, idx, total, out);

                /* Exponential pitch sweep (tau ~16ms) & amplitude decay (tau ~65ms) */
                f_cur = f_end + (int)(((long long)(f_cur - f_end) * 4073) >> 12);
                env = (int)(((long long)env * 65444) >> 16);
                if (env < 64) break;
            }
        }

        /* --- Track 3: Hi-Hat (1) / Snare (2) using 16-bit Galois LFSR --- */
        if (g_sc.gate[TRK_PERC][step] && !g_sc.mute[TRK_PERC]) {
            int mode = (int)g_sc.gate[TRK_PERC][step];
            unsigned short lfsr = (unsigned short)(0xACE1u ^ (unsigned short)(step * 0x1357u + 17u));
            if (lfsr == 0) lfsr = 0xACE1u;

            if (mode == 1) {
                /* Crisp Metallic Closed Hi-Hat: High-passed LFSR noise burst */
                unsigned dur = 950u; /* ~86 ms */
                if (dur > total) dur = total;
                int env = 65536;
                int prev_n = 0;

                for (unsigned i = 0; i < dur; ++i) {
                    unsigned lsb = lfsr & 1u;
                    lfsr >>= 1;
                    if (lsb) lfsr ^= 0xB400u;
                    int n = (int)(lfsr & 511u) - 256;
                    int hp = (n - prev_n) >> 1; /* 1-pole high-pass removes low mud */
                    prev_n = n;
                    int out = (int)(((long long)hp * env * 28) >> 16);
                    unsigned idx = start + i;
                    if (idx >= total) idx -= total;
                    g_mix_buf[idx] += out;
                    sc_record_vu(TRK_PERC, idx, total, out);

                    env = (int)(((long long)env * 65210) >> 16);
                    if (env < 64) break;
                }
            } else {
                /* Snappy Snare: Pitch-drop drum body + band-shaped LFSR snare wire burst */
                unsigned dur = 1900u; /* ~172 ms */
                if (dur > total) dur = total;
                unsigned ph = 0;
                int f_cur = 3520 << 8; /* 220 Hz */
                int f_end = 2080 << 8; /* 130 Hz */
                int b_env = 65536;
                int n_env = 65536;
                int prev_n = 0;
                int n_lp = 0;

                for (unsigned i = 0; i < dur; ++i) {
                    unsigned lsb = lfsr & 1u;
                    lfsr >>= 1;
                    if (lsb) lfsr ^= 0xB400u;
                    int n = (int)(lfsr & 511u) - 256;
                    int hp = n - prev_n;
                    prev_n = n;
                    n_lp += ((hp - n_lp) * 180) >> 8;

                    ph += sc_phase_inc((unsigned)(f_cur >> 8));
                    int body = sc_sine_phase(ph);

                    int b_part = (int)(((long long)body * b_env * 24) >> 16);
                    int n_part = (int)(((long long)n_lp * n_env * 20) >> 16);
                    int out = b_part + n_part;
                    unsigned idx = start + i;
                    if (idx >= total) idx -= total;
                    g_mix_buf[idx] += out;
                    sc_record_vu(TRK_PERC, idx, total, out);

                    f_cur = f_end + (int)(((long long)(f_cur - f_end) * 4076) >> 12);
                    b_env = (int)(((long long)b_env * 65366) >> 16);
                    n_env = (int)(((long long)n_env * 65430) >> 16);
                    if (n_env < 64 && b_env < 64) break;
                }
            }
        }
    }

    /* Master volume scaling + smooth soft-clipping mixer -> 8-bit unsigned PCM */
    int vol = g_sc.volume;
    for (unsigned i = 0; i < total; ++i) {
        int scaled = (int)(((long long)g_mix_buf[i] * vol) / 100);
        int clipped = sc_softclip(scaled);
        int u8s = 128 + ((clipped + 64) >> 7);
        g_pcm_buf[i] = (unsigned char)ag_clamp(u8s, 0, 255);
    }
    g_sc.dirty_synth = 0;
}

/* --- Presets & Pattern Management --- */

static void sc_clear_pattern(void) {
    for (int t = 0; t < SC_TRACKS; ++t) {
        for (int s = 0; s < SC_STEPS; ++s) {
            g_sc.gate[t][s] = 0;
        }
        g_sc.mute[t] = 0;
    }
    for (int s = 0; s < SC_STEPS; ++s) {
        g_sc.note[TRK_LEAD][s] = 0; /* C4 */
        g_sc.note[TRK_BASS][s] = 0; /* C2 */
    }
    g_sc.brush_note[TRK_LEAD] = 7; /* G4 */
    g_sc.brush_note[TRK_BASS] = 0; /* C2 */
    g_sc.dirty_synth = 1;
}

static void sc_load_preset(int idx) {
    /* Preset 0: Synthwave (C minor outrun groove, 118 BPM, Saw) */
    static const unsigned char p0_gate[SC_TRACKS][SC_STEPS] = {
        { 1,0,1,1, 1,0,1,1, 1,0,1,1, 1,0,1,1 }, /* Lead */
        { 1,1,1,1, 1,0,1,1, 1,1,1,1, 1,1,1,1 }, /* Bass */
        { 1,0,0,0, 1,0,0,0, 1,0,0,0, 1,0,1,0 }, /* Kick */
        { 1,0,1,0, 2,0,1,1, 1,0,1,0, 2,0,1,1 }  /* Hat=1 / Snare=2 */
    };
    static const unsigned char p0_note[2][SC_STEPS] = {
        { 0,0,3,7, 12,12,10,7, 8,8,7,5, 3,3,7,10 }, /* C4 D#4 G4 C5 A#4 G4 G#4 G4 F4 D#4 G4 A#4 */
        { 0,0,0,12, 0,0,7,10, 8,8,8,3, 10,10,7,10 } /* C2..C3 -> G#2 -> A#2 */
    };

    /* Preset 1: Chiptune (8-bit heroic C-major adventure, 144 BPM, Square) */
    static const unsigned char p1_gate[SC_TRACKS][SC_STEPS] = {
        { 1,1,1,1, 1,0,1,1, 1,1,1,1, 1,1,1,1 },
        { 1,0,1,0, 1,0,1,0, 1,0,1,0, 1,0,1,0 },
        { 1,0,0,1, 0,0,1,0, 1,0,0,1, 0,0,0,0 },
        { 0,0,1,0, 2,0,1,0, 1,0,1,0, 2,0,1,2 }
    };
    static const unsigned char p1_note[2][SC_STEPS] = {
        { 0,4,7,12, 11,11,7,4, 5,9,12,9, 7,4,2,7 }, /* C4 E4 G4 C5 B4 G4 E4 F4 A4 C5 A4 G4 E4 D4 G4 */
        { 0,0,12,12, 7,7,4,4, 5,5,5,5, 7,7,7,7 }   /* C2 C3 G2 E2 F2 G2 */
    };

    /* Preset 2: Ambient Pulse (Dreamy deep space C minor pentatonic, 88 BPM, Sine) */
    static const unsigned char p2_gate[SC_TRACKS][SC_STEPS] = {
        { 1,0,0,1, 0,0,1,0, 0,0,1,0, 1,0,1,0 },
        { 1,0,0,0, 1,0,0,0, 1,0,0,0, 1,0,0,0 },
        { 1,0,0,0, 0,0,0,0, 1,0,1,0, 0,0,0,0 },
        { 0,0,1,0, 0,0,1,0, 0,0,1,0, 2,0,1,0 }
    };
    static const unsigned char p2_note[2][SC_STEPS] = {
        { 7,7,7,12, 12,12,3,3, 3,3,10,10, 7,7,5,5 }, /* G4 C5 D#4 A#4 G4 F4 */
        { 0,0,0,0, 0,0,0,0, 8,8,8,8, 10,10,10,10 }   /* C2 -> G#2 -> A#2 */
    };

    idx = ag_clamp(idx, 0, SC_PRESETS - 1);
    g_sc.preset_idx = idx;

    const unsigned char (*pg)[SC_STEPS] = (idx == 0) ? p0_gate : (idx == 1 ? p1_gate : p2_gate);
    const unsigned char (*pn)[SC_STEPS] = (idx == 0) ? p0_note : (idx == 1 ? p1_note : p2_note);

    for (int t = 0; t < SC_TRACKS; ++t) {
        g_sc.mute[t] = 0;
        for (int s = 0; s < SC_STEPS; ++s) {
            g_sc.gate[t][s] = pg[t][s];
        }
    }
    for (int t = 0; t < 2; ++t) {
        for (int s = 0; s < SC_STEPS; ++s) {
            g_sc.note[t][s] = pn[t][s];
        }
    }

    if (idx == 0) {
        g_sc.bpm = 118;
        g_sc.waveform = WF_SAW;
    } else if (idx == 1) {
        g_sc.bpm = 144;
        g_sc.waveform = WF_SQUARE;
    } else {
        g_sc.bpm = 88;
        g_sc.waveform = WF_SINE;
    }
    g_sc.brush_note[TRK_LEAD] = g_sc.note[TRK_LEAD][0];
    g_sc.brush_note[TRK_BASS] = g_sc.note[TRK_BASS][0];
    g_sc.dirty_synth = 1;
}

/* --- WAV Export --- */

static long sc_export_wav_interactive(char *saved_path, int path_cap) {
    if (g_sc.dirty_synth) sc_synthesize();
    ag_scpy(saved_path, "/home/user/soundcraft.wav", path_cap);
    long rc = ag_save_wav_u8(saved_path, g_pcm_buf, g_sc.total_samples, SC_SAMPLE_RATE);
    if (rc == -VIBE_EEXIST) {
        /* VibeFS never overwrites existing files: pick next numbered slot */
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(saved_path, "/home/user/soundcraft-", path_cap);
            sc_str_append_int(saved_path, path_cap, n);
            sc_str_append(saved_path, path_cap, ".wav");
            rc = ag_save_wav_u8(saved_path, g_pcm_buf, g_sc.total_samples, SC_SAMPLE_RATE);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void sc_trigger_export(unsigned now_ms) {
    char path[64];
    long rc = sc_export_wav_interactive(path, (int)sizeof(path));
    if (rc > 44) {
        ag_scpy(g_sc.status_msg, "Saved ", (int)sizeof(g_sc.status_msg));
        sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), path);
        sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), " (");
        sc_str_append_int(g_sc.status_msg, (int)sizeof(g_sc.status_msg), rc);
        sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), " B) - run: play ");
        sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), path);
        ag_scpy(g_sc.top_badge, "WAV EXPORTED!", (int)sizeof(g_sc.top_badge));
        g_sc.badge_until_ms = now_ms + 3000u;
    } else {
        ag_scpy(g_sc.status_msg, "Export failed (err ", (int)sizeof(g_sc.status_msg));
        sc_str_append_int(g_sc.status_msg, (int)sizeof(g_sc.status_msg), rc);
        sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), ")");
        ag_scpy(g_sc.top_badge, "SAVE ERROR", (int)sizeof(g_sc.top_badge));
        g_sc.badge_until_ms = now_ms + 3000u;
    }
}

/* --- Real-Time Spectrum DFT & VU Update --- */

static unsigned sc_view_sample(void) {
    if (g_sc.total_samples == 0) return 0;
    if (g_sc.playing) return g_sc.play_sample % g_sc.total_samples;
    return ((unsigned)g_sc.sel_step * g_sc.samples_per_step) % g_sc.total_samples;
}

static void sc_update_analyzers(void) {
    unsigned total = g_sc.total_samples;
    if (total == 0) return;

    unsigned pos = sc_view_sample();

    /* 128-sample Hann-windowed 16-bin integer DFT */
    int win[128];
    for (int n = 0; n < 128; ++n) {
        unsigned idx = pos + (unsigned)n;
        if (idx >= total) idx -= total;
        int s = (int)g_pcm_buf[idx] - 128;
        win[n] = (s * (int)g_hann128[n]) >> 8;
    }

    for (int b = 0; b < SC_SPEC_BINS; ++b) {
        unsigned step_deg_x256 = (sc_spec_freqs[b] * 360u * 256u) / SC_SAMPLE_RATE;
        unsigned ang = 0;
        int re = 0, im = 0;
        for (int n = 0; n < 128; ++n) {
            int deg = (int)(ang >> 8);
            int x = win[n];
            re += x * ag_cos256(deg);
            im += x * ag_sin256(deg);
            ang += step_deg_x256;
        }
        int r = re >> 11;
        int m = im >> 11;
        unsigned mag = ag_isqrt((unsigned)(r * r + m * m));
        /* Logarithmic-like sqrt compression + gentle HF tilt for lively 16-band display */
        unsigned tilted = (mag * (unsigned)(14 + b * 2)) >> 4;
        int scaled = (int)ag_isqrt(tilted * 220u);
        if (scaled > 255) scaled = 255;

        if (scaled >= g_sc.spec_level[b]) {
            g_sc.spec_level[b] = scaled;
        } else {
            g_sc.spec_level[b] = (g_sc.spec_level[b] * 3 + scaled) >> 2;
        }
        if (g_sc.spec_level[b] > g_sc.spec_peak[b]) {
            g_sc.spec_peak[b] = g_sc.spec_level[b];
        } else if (g_sc.spec_peak[b] > 4) {
            g_sc.spec_peak[b] -= 4;
        } else {
            g_sc.spec_peak[b] = 0;
        }
    }

    /* Update per-track live VU bars from synthesized slice map */
    unsigned slice = (pos * SC_VU_SLICES) / total;
    if (slice >= SC_VU_SLICES) slice = 0;
    for (int t = 0; t < SC_TRACKS; ++t) {
        int target = (int)g_sc.vu_map[t][slice];
        if (!g_sc.playing) target = (target * 3) >> 2;
        if (target >= g_sc.track_vu[t]) {
            g_sc.track_vu[t] = target;
        } else {
            g_sc.track_vu[t] = (g_sc.track_vu[t] * 3 + target) >> 2;
        }
    }
}

/* --- Geometry Helper --- */

static int sc_step_x(int step) {
    return STEP_X0 + step * (STEP_W + STEP_GAP) + (step / 4) * BEAT_GAP;
}

/* --- Rendering --- */

static void sc_draw_oscilloscope(void) {
    ag_panel(SCOPE_X, SCOPE_Y, SCOPE_W, SCOPE_H, AG_WELL, AG_BORDER);

    int ix = SCOPE_X + 4;
    int iy = SCOPE_Y + 13;
    int iw = SCOPE_W - 8;  /* 360 */
    int ih = SCOPE_H - 17; /* 69 */
    int cy = iy + ih / 2;

    /* Subtle oscilloscope graticule */
    for (int gx = ix + 45; gx < ix + iw; gx += 45) {
        ag_rect(gx, iy, 1, ih, 0x151d2du);
    }
    ag_rect(ix, iy + ih / 4, iw, 1, 0x151d2du);
    ag_rect(ix, iy + (ih * 3) / 4, iw, 1, 0x151d2du);
    ag_rect(ix, cy, iw, 1, 0x22304au);

    /* Header HUD */
    ag_text(SCOPE_X + 6, SCOPE_Y + 4, "OSCILLOSCOPE", AG_MUTED);
    char info[40];
    ag_scpy(info, sc_wf_full[g_sc.waveform], (int)sizeof(info));
    sc_str_append(info, (int)sizeof(info), "  11kHz 8B");
    int inf_w = ag_slen(info) * 6;
    ag_text(SCOPE_X + SCOPE_W - inf_w - 6, SCOPE_Y + 4, info, AG_ACCENT);

    unsigned total = g_sc.total_samples;
    if (total == 0) return;

    /* Rising zero-crossing trigger stabilization within +-64 samples */
    unsigned base = sc_view_sample();
    unsigned trig = base;
    for (unsigned off = 0; off < 96u && off + 1u < total; ++off) {
        unsigned i0 = (base + off) % total;
        unsigned i1 = (i0 + 1u) % total;
        if (g_pcm_buf[i0] <= 128u && g_pcm_buf[i1] > 128u) {
            trig = i1;
            break;
        }
    }

    int prev_y = cy;
    unsigned wave_col = g_sc.playing ? AG_ACCENT : ag_blend(AG_ACCENT, AG_ACCENT2, 100);
    unsigned fill_col = ag_blend(AG_WELL, wave_col, 55);

    for (int x = 0; x < iw; ++x) {
        unsigned idx = (trig + (unsigned)x) % total;
        int s = (int)g_pcm_buf[idx] - 128; /* -128..+127 */
        int y = cy - (s * (ih / 2 - 2)) / 128;
        y = ag_clamp(y, iy + 1, iy + ih - 2);

        /* Soft vertical glow fill toward centerline */
        if (y < cy) {
            ag_rect(ix + x, y, 1, cy - y, fill_col);
        } else if (y > cy) {
            ag_rect(ix + x, cy + 1, 1, y - cy, fill_col);
        }

        if (x > 0) {
            ag_line(ix + x - 1, prev_y, ix + x, y, wave_col);
        }
        ag_px(ix + x, y, 0xd8f3ffu);
        prev_y = y;
    }
}

static void sc_draw_spectrum(void) {
    ag_panel(SPEC_X, SPEC_Y, SPEC_W, SPEC_H, AG_WELL, AG_BORDER);

    int ix = SPEC_X + 6;
    int iy = SPEC_Y + 14;
    int ih = SPEC_H - 19; /* 67 */
    int base_y = iy + ih;

    /* Horizontal guide lines */
    ag_rect(ix, iy + ih / 3, SPEC_W - 12, 1, 0x151d2du);
    ag_rect(ix, iy + (ih * 2) / 3, SPEC_W - 12, 1, 0x151d2du);

    ag_text(SPEC_X + 6, SPEC_Y + 4, "SPECTRUM 65Hz-4.4k", AG_MUTED);
    int cur_step = (g_sc.samples_per_step > 0)
                 ? (int)((sc_view_sample() / g_sc.samples_per_step) % SC_STEPS)
                 : 0;
    char sbuf[16];
    ag_scpy(sbuf, "STEP ", (int)sizeof(sbuf));
    if (cur_step + 1 < 10) sc_str_append(sbuf, (int)sizeof(sbuf), "0");
    sc_str_append_int(sbuf, (int)sizeof(sbuf), cur_step + 1);
    int sw = ag_slen(sbuf) * 6;
    ag_text(SPEC_X + SPEC_W - sw - 6, SPEC_Y + 4, sbuf, g_sc.playing ? AG_OK : AG_MUTED);

    for (int b = 0; b < SC_SPEC_BINS; ++b) {
        int bx = ix + b * 15;
        int bw = 12;
        int h = (g_sc.spec_level[b] * ih) / 255;
        if (h < 1) h = 1;
        if (h > ih) h = ih;

        /* Segmented studio LED bar with cyan -> violet -> amber gradient */
        for (int row = 0; row < h; ++row) {
            int y = base_y - 1 - row;
            if ((row % 3) == 2) continue; /* Crisp LED segment gap */
            unsigned col;
            if (row < ih / 2) {
                col = ag_blend(AG_ACCENT, AG_ACCENT2, (row * 255) / (ih / 2));
            } else {
                col = ag_blend(AG_ACCENT2, AG_WARN, ((row - ih / 2) * 255) / (ih / 2));
            }
            ag_rect(bx, y, bw, 1, col);
        }

        /* Peak-hold LED cap */
        int ph = (g_sc.spec_peak[b] * ih) / 255;
        if (ph > 2) {
            int py = base_y - ag_clamp(ph, 2, ih);
            ag_rect(bx, py, bw, 2, 0xe8f7ffu);
        }
    }
}

static void sc_draw_controls(int clicked, int mx, int my, unsigned now_ms) {
    ag_panel(CTRL_X, CTRL_Y, CTRL_W, CTRL_H, AG_PANEL, AG_BORDER);

    /* --- Row 1: Play/Pause, BPM Slider, Volume Slider, Presets, Export WAV --- */
    int r1y = CTRL_Y + 4;
    if (ag_button(13, r1y, 64, 18, g_sc.playing ? "PAUSE" : "PLAY",
                  g_sc.playing, AG_OK, clicked, mx, my)) {
        g_sc.playing = !g_sc.playing;
    }

    if (ag_slider(83, r1y, 136, 18, "BPM", &g_sc.bpm, SC_BPM_MIN, SC_BPM_MAX,
                  clicked, mx, my)) {
        g_sc.dirty_synth = 1;
    }

    if (ag_slider(225, r1y, 120, 18, "VOL", &g_sc.volume, 0, 100,
                  clicked, mx, my)) {
        g_sc.dirty_synth = 1;
    }

    /* Preset selector buttons */
    static const int px_pos[SC_PRESETS] = { 353, 425, 489 };
    static const int px_wid[SC_PRESETS] = { 68, 60, 56 };
    for (int p = 0; p < SC_PRESETS; ++p) {
        if (ag_button(px_pos[p], r1y, px_wid[p], 18, sc_preset_names[p],
                      g_sc.preset_idx == p, AG_ACCENT2, clicked, mx, my)) {
            sc_load_preset(p);
            ag_scpy(g_sc.status_msg, "Loaded preset: ", (int)sizeof(g_sc.status_msg));
            sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), sc_preset_names[p]);
        }
    }

    if (ag_button(551, r1y, 76, 18, "EXPORT WAV", 0, AG_OK, clicked, mx, my)) {
        sc_trigger_export(now_ms);
    }

    /* --- Row 2: Waveform Toggle, Pitch Note Selector, Clear --- */
    int r2y = CTRL_Y + 26;
    ag_text(13, r2y + 5, "WAVE:", AG_MUTED);
    for (int w = 0; w < 4; ++w) {
        int wx = 47 + w * 35;
        if (ag_button(wx, r2y, 32, 18, sc_wf_short[w],
                      g_sc.waveform == w, AG_ACCENT, clicked, mx, my)) {
            g_sc.waveform = w;
            g_sc.dirty_synth = 1;
            ag_scpy(g_sc.status_msg, "Lead waveform: ", (int)sizeof(g_sc.status_msg));
            sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), sc_wf_full[w]);
        }
    }

    ag_rect(190, r2y + 1, 1, 16, AG_BORDER);

    /* Pitch selector targets Lead (C4..C5) by default, or Bass (C2..C3) when Track 1 selected */
    int pitch_trk = (g_sc.sel_track == TRK_BASS) ? TRK_BASS : TRK_LEAD;
    unsigned pitch_col = sc_track_colors[pitch_trk];
    int active_pitch = (int)g_sc.note[pitch_trk][g_sc.sel_step];
    ag_text(195, r2y + 5, pitch_trk == TRK_BASS ? "BS:" : "LD:", pitch_col);

    for (int n = 0; n < SC_NOTES; ++n) {
        int nx = 217 + n * 27;
        int nw = 26;
        int sel = (n == active_pitch);
        unsigned bg = sel ? ag_blend(AG_PANEL2, pitch_col, 150)
                          : (sc_is_sharp[n] ? AG_WELL : AG_PANEL2);
        unsigned bd = sel ? pitch_col : AG_BORDER;
        unsigned fg = sel ? 0xffffffu : (sc_is_sharp[n] ? AG_MUTED : AG_TEXT);

        ag_panel(nx, r2y, nw, 18, bg, bd);
        if (sel) ag_rect(nx + 1, r2y + 1, nw - 2, 2, pitch_col);
        const char *nm = (pitch_trk == TRK_BASS) ? sc_bass_names[n] : sc_lead_names[n];
        int lw = ag_slen(nm) * 6;
        ag_text(nx + (nw - lw) / 2, r2y + 6, nm, fg);

        if (clicked && ag_hit(mx, my, nx, r2y, nw, 18)) {
            g_sc.sel_track = pitch_trk;
            g_sc.note[pitch_trk][g_sc.sel_step] = (unsigned char)n;
            g_sc.gate[pitch_trk][g_sc.sel_step] = 1;
            g_sc.brush_note[pitch_trk] = n;
            g_sc.dirty_synth = 1;
        }
    }

    if (ag_button(573, r2y, 54, 18, "CLEAR", 0, AG_DANGER, clicked, mx, my)) {
        sc_clear_pattern();
        ag_scpy(g_sc.status_msg, "Cleared all 4 tracks (1-3 to reload a preset)",
                (int)sizeof(g_sc.status_msg));
    }
}

static void sc_draw_sequencer(int clicked, int mx, int my) {
    ag_panel(GRID_PNL_X, GRID_PNL_Y, GRID_PNL_W, GRID_PNL_H, AG_PANEL, AG_BORDER);

    int play_step = (g_sc.samples_per_step > 0)
                  ? (int)((g_sc.play_sample / g_sc.samples_per_step) % SC_STEPS)
                  : 0;

    /* Step ruler & animated playhead LEDs */
    ag_text(HDR_X + 2, RULER_Y + 4, "TRACK / MUTE", AG_MUTED);
    for (int s = 0; s < SC_STEPS; ++s) {
        int sx = sc_step_x(s);
        int is_play = g_sc.playing && (s == play_step);
        int is_beat = ((s & 3) == 0);
        unsigned bg = is_play ? AG_OK : (is_beat ? AG_PANEL2 : AG_WELL);
        unsigned bd = is_play ? 0x86efacu : AG_BORDER;
        unsigned fg = is_play ? 0x05180bu : (is_beat ? AG_TEXT : AG_MUTED);

        ag_panel(sx, RULER_Y, STEP_W, 14, bg, bd);
        char num[4];
        ag_int_str(num, s + 1);
        int nw = ag_slen(num) * 6;
        ag_text(sx + (STEP_W - nw) / 2, RULER_Y + 4, num, fg);

        /* Clicking step number jumps selection & playhead preview */
        if (clicked && ag_hit(mx, my, sx, RULER_Y, STEP_W, 14)) {
            g_sc.sel_step = s;
            if (g_sc.total_samples > 0) {
                g_sc.play_sample = ((unsigned)s * g_sc.samples_per_step) % g_sc.total_samples;
            }
        }
    }

    static const char *const trk_titles[SC_TRACKS] = {
        "LEAD SYNTH", "BASS SYNTH", "KICK DRUM", "HAT / SNARE"
    };
    static const char *const trk_subs[SC_TRACKS] = {
        "C4-C5 ", "C2-C3 SUB", "PITCH DROP", "LFSR HH/SN"
    };

    /* 4 Tracks x 16 Steps */
    for (int t = 0; t < SC_TRACKS; ++t) {
        int ry = ROW_Y0 + t * ROW_STEP;
        unsigned tcol = sc_track_colors[t];
        int muted = (int)g_sc.mute[t];
        int trk_sel = (g_sc.sel_track == t);

        /* Track header card */
        unsigned hbg = trk_sel ? ag_blend(AG_PANEL2, tcol, 32) : AG_WELL;
        unsigned hbd = trk_sel ? tcol : AG_BORDER;
        ag_panel(HDR_X, ry, HDR_W, ROW_H, hbg, hbd);
        ag_rect(HDR_X + 1, ry + 1, 4, ROW_H - 2, muted ? AG_BORDER2 : tcol);
        ag_text(HDR_X + 8, ry + 4, trk_titles[t], muted ? AG_MUTED : AG_TEXT);

        if (t == TRK_LEAD) {
            char sub[20];
            ag_scpy(sub, trk_subs[0], (int)sizeof(sub));
            sc_str_append(sub, (int)sizeof(sub), sc_wf_short[g_sc.waveform]);
            ag_text(HDR_X + 8, ry + 14, sub, AG_MUTED);
        } else {
            ag_text(HDR_X + 8, ry + 14, trk_subs[t], AG_MUTED);
        }

        /* Mute toggle button */
        int m_x = HDR_X + HDR_W - 22;
        int m_y = ry + 3;
        int m_hit = ag_button(m_x, m_y, 19, 13, "M", muted, AG_DANGER, clicked, mx, my);
        if (m_hit) {
            g_sc.mute[t] = (unsigned char)!g_sc.mute[t];
            g_sc.dirty_synth = 1;
        } else if (clicked && ag_hit(mx, my, HDR_X, ry, HDR_W, ROW_H)) {
            g_sc.sel_track = t;
        }

        /* Live track VU meter */
        int vu_x = HDR_X + 8;
        int vu_y = ry + 24;
        int vu_w = HDR_W - 14;
        ag_rect(vu_x, vu_y, vu_w, 4, 0x080b12u);
        int fill = (g_sc.track_vu[t] * vu_w) / 255;
        if (fill > 0 && !muted) {
            ag_rect(vu_x, vu_y, fill, 4, tcol);
        }

        /* 16 clickable step pads */
        for (int s = 0; s < SC_STEPS; ++s) {
            int sx = sc_step_x(s);
            int g = (int)g_sc.gate[t][s];
            int is_play = g_sc.playing && (s == play_step);
            int is_sel = (t == g_sc.sel_track && s == g_sc.sel_step);
            int beat_alt = ((s / 4) & 1);

            unsigned pad_col = tcol;
            if (t == TRK_PERC && g == 2) pad_col = 0xf43f5eu; /* Snare Rose */

            unsigned bg;
            if (g) {
                int alpha = muted ? 40 : (is_play ? 200 : 125);
                bg = ag_blend(AG_PANEL, pad_col, alpha);
            } else {
                bg = beat_alt ? 0x101725u : AG_WELL;
                if (is_play) bg = ag_blend(bg, AG_ACCENT, 48);
            }

            unsigned bd = is_sel ? 0xffffffu : (is_play ? AG_OK : (g ? pad_col : AG_BORDER));
            ag_panel(sx, ry, STEP_W, ROW_H, bg, bd);

            if (g) {
                /* Bright LED cap on top of active step */
                ag_rect(sx + 1, ry + 1, STEP_W - 2, 3, muted ? AG_BORDER2 : pad_col);

                if (t == TRK_LEAD || t == TRK_BASS) {
                    int ni = ag_clamp((int)g_sc.note[t][s], 0, SC_NOTES - 1);
                    const char *nm = (t == TRK_LEAD) ? sc_lead_names[ni] : sc_bass_names[ni];
                    int lw = ag_slen(nm) * 6;
                    ag_text(sx + (STEP_W - lw) / 2, ry + 9, nm, muted ? AG_MUTED : 0xffffffu);

                    /* Mini pitch-height bar inside the step pad */
                    int pw = 4 + (ni * (STEP_W - 10)) / (SC_NOTES - 1);
                    ag_rect(sx + 3, ry + ROW_H - 6, STEP_W - 6, 3, 0x0a0e18u);
                    ag_rect(sx + 3, ry + ROW_H - 6, pw, 3, muted ? AG_BORDER2 : pad_col);
                } else if (t == TRK_KICK) {
                    ag_text(sx + 9, ry + 9, "BD", muted ? AG_MUTED : 0xffffffu);
                    ag_rect(sx + 5, ry + ROW_H - 7, STEP_W - 10, 3, muted ? AG_BORDER2 : pad_col);
                } else {
                    const char *pl = (g == 2) ? "SN" : "HH";
                    ag_text(sx + 9, ry + 9, pl, muted ? AG_MUTED : 0xffffffu);
                    ag_rect(sx + 5, ry + ROW_H - 7, STEP_W - 10, 3, muted ? AG_BORDER2 : pad_col);
                }
            } else if ((s & 3) == 0) {
                /* Subtle downbeat marker dot on empty beat-1 pads */
                ag_rect(sx + STEP_W / 2 - 1, ry + ROW_H / 2 - 1, 2, 2, 0x26324au);
            }

            if (is_sel) {
                ag_frame(sx + 1, ry + 1, STEP_W - 2, ROW_H - 2, 0xffffffu);
            }

            if (clicked && ag_hit(mx, my, sx, ry, STEP_W, ROW_H)) {
                g_sc.sel_track = t;
                g_sc.sel_step = s;
                if (t == TRK_PERC) {
                    g_sc.gate[t][s] = (unsigned char)((g + 1) % 3);
                } else if (t == TRK_KICK) {
                    g_sc.gate[t][s] = (unsigned char)(g ? 0 : 1);
                } else {
                    if (g) {
                        g_sc.gate[t][s] = 0;
                    } else {
                        g_sc.gate[t][s] = 1;
                        /* If step had default note 0 and user picked a brush note, apply brush */
                        if (g_sc.note[t][s] == 0 && g_sc.brush_note[t] != 0) {
                            g_sc.note[t][s] = (unsigned char)g_sc.brush_note[t];
                        }
                    }
                }
                g_sc.dirty_synth = 1;
            }
        }
    }
}

static void sc_draw_frame(int clicked, int mx, int my, unsigned now_ms) {
    ag_clear(AG_BG);

    /* Top studio chrome bar */
    char pill[32];
    if (g_sc.top_badge[0] && (int)(g_sc.badge_until_ms - now_ms) > 0) {
        ag_scpy(pill, g_sc.top_badge, (int)sizeof(pill));
    } else {
        ag_scpy(pill, g_sc.playing ? "PLAY " : "STOP ", (int)sizeof(pill));
        sc_str_append_int(pill, (int)sizeof(pill), g_sc.bpm);
        sc_str_append(pill, (int)sizeof(pill), " BPM");
    }
    ag_topbar("SOUNDCRAFT", "4-Track Synth & 16-Step DAW", pill);

    sc_draw_oscilloscope();
    sc_draw_spectrum();
    sc_draw_controls(clicked, mx, my, now_ms);
    sc_draw_sequencer(clicked, mx, my);

    /* Right status bar metrics */
    char right[40];
    unsigned dur_tenths = (g_sc.total_samples * 10u + SC_SAMPLE_RATE / 2u) / SC_SAMPLE_RATE;
    ag_scpy(right, "", (int)sizeof(right));
    sc_str_append_int(right, (int)sizeof(right), (long)g_sc.total_samples);
    sc_str_append(right, (int)sizeof(right), " smp  ");
    sc_str_append_int(right, (int)sizeof(right), (long)(dur_tenths / 10u));
    sc_str_append(right, (int)sizeof(right), ".");
    sc_str_append_int(right, (int)sizeof(right), (long)(dur_tenths % 10u));
    sc_str_append(right, (int)sizeof(right), "s");

    ag_statusbar(g_sc.status_msg, right);
}

/* --- Keyboard Handler --- */

static int sc_handle_key(int key, unsigned now_ms) {
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1; /* Quit cleanly */
    }
    if (key == ' ') {
        g_sc.playing = !g_sc.playing;
    } else if (key == 's' || key == 'S') {
        sc_trigger_export(now_ms);
    } else if (key == 'w' || key == 'W') {
        g_sc.waveform = (g_sc.waveform + 1) & 3;
        g_sc.dirty_synth = 1;
        ag_scpy(g_sc.status_msg, "Lead waveform: ", (int)sizeof(g_sc.status_msg));
        sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), sc_wf_full[g_sc.waveform]);
    } else if (key == '1' || key == '2' || key == '3') {
        int p = key - '1';
        sc_load_preset(p);
        ag_scpy(g_sc.status_msg, "Loaded preset: ", (int)sizeof(g_sc.status_msg));
        sc_str_append(g_sc.status_msg, (int)sizeof(g_sc.status_msg), sc_preset_names[p]);
    } else if (key == 'c' || key == 'C') {
        sc_clear_pattern();
        ag_scpy(g_sc.status_msg, "Cleared all 4 tracks", (int)sizeof(g_sc.status_msg));
    } else if (key == 'm' || key == 'M') {
        g_sc.mute[g_sc.sel_track] = (unsigned char)!g_sc.mute[g_sc.sel_track];
        g_sc.dirty_synth = 1;
    } else if (key == '[' || key == '{') {
        g_sc.bpm = ag_clamp(g_sc.bpm - 4, SC_BPM_MIN, SC_BPM_MAX);
        g_sc.dirty_synth = 1;
    } else if (key == ']' || key == '}') {
        g_sc.bpm = ag_clamp(g_sc.bpm + 4, SC_BPM_MIN, SC_BPM_MAX);
        g_sc.dirty_synth = 1;
    } else if (key == '+' || key == '=') {
        int pt = (g_sc.sel_track == TRK_BASS) ? TRK_BASS : TRK_LEAD;
        int n = ag_clamp((int)g_sc.note[pt][g_sc.sel_step] + 1, 0, SC_NOTES - 1);
        g_sc.note[pt][g_sc.sel_step] = (unsigned char)n;
        g_sc.gate[pt][g_sc.sel_step] = 1;
        g_sc.brush_note[pt] = n;
        g_sc.dirty_synth = 1;
    } else if (key == '-' || key == '_') {
        int pt = (g_sc.sel_track == TRK_BASS) ? TRK_BASS : TRK_LEAD;
        int n = ag_clamp((int)g_sc.note[pt][g_sc.sel_step] - 1, 0, SC_NOTES - 1);
        g_sc.note[pt][g_sc.sel_step] = (unsigned char)n;
        g_sc.gate[pt][g_sc.sel_step] = 1;
        g_sc.brush_note[pt] = n;
        g_sc.dirty_synth = 1;
    } else if (key == ',') {
        g_sc.sel_step = (g_sc.sel_step + SC_STEPS - 1) % SC_STEPS;
    } else if (key == '.') {
        g_sc.sel_step = (g_sc.sel_step + 1) % SC_STEPS;
    } else if (key == '\t') {
        g_sc.sel_track = (g_sc.sel_track + 1) % SC_TRACKS;
    }
    return 0;
}

/* --- CLI Helpers --- */

static void sc_print_help(void) {
    vibe_print(
        "SoundCraft - 4-Track Synthesizer & 16-Step Sequencer DAW\n"
        "Usage: run soundcraft [options]\n"
        "  (no args)     Launch 640x360 interactive synth studio\n"
        "  --self-test   Synthesize starter groove to /home/user/soundcraft-test.wav\n"
        "  --help        Show this usage message\n"
        "Studio keys:\n"
        "  Space: Play/Pause   S: Export WAV   W: Waveform   1-3: Presets\n"
        "  +/-: Step pitch     [/]: BPM        M: Mute       C: Clear   Q/Esc: Quit\n"
    );
}

static int sc_run_self_test(void) {
    if (sc_alloc_audio_buffers() < 0) {
        vibe_print("soundcraft: alloc failed\n");
        return 1;
    }
    sc_init_tables();
    g_sc.volume = 85;
    sc_load_preset(0); /* Starter Synthwave groove */
    sc_synthesize();

    if (g_sc.total_samples == 0 || g_sc.total_samples > SC_MAX_SAMPLES) {
        vibe_print("soundcraft: invalid sample count\n");
        return 1;
    }

    /* Sanity-check real DSP output energy (not flat silence) */
    int lo = 255, hi = 0;
    for (unsigned i = 0; i < g_sc.total_samples; ++i) {
        int v = (int)g_pcm_buf[i];
        if (v < lo) lo = v;
        if (v > hi) hi = v;
    }
    if (hi - lo < 40) {
        vibe_print("soundcraft: silent output\n");
        return 1;
    }

    const char *path = "/home/user/soundcraft-test.wav";
    long rc = ag_save_wav_u8(path, g_pcm_buf, g_sc.total_samples, SC_SAMPLE_RATE);
    if (rc == -VIBE_EEXIST) {
        /* If already created by an earlier run, verify existing file is > 44 bytes */
        long sz = vibe_file_size(path);
        if (sz <= 44) {
            vibe_print("soundcraft: existing test wav invalid\n");
            return 1;
        }
    } else if (rc <= 44) {
        vibe_print("soundcraft: wav export failed\n");
        return 1;
    }

    vibe_print("soundcraft: OK\n");
    return 0;
}

/* --- Entry Point --- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            sc_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return sc_run_self_test();
        }
        vibe_print("soundcraft: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        sc_print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("soundcraft: canvas unavailable\n");
        return 1;
    }
    if (sc_alloc_audio_buffers() < 0) {
        vibe_print("soundcraft: out of memory\n");
        return 1;
    }

    sc_init_tables();
    g_sc.volume = 85;
    g_sc.playing = 1;
    g_sc.sel_track = TRK_LEAD;
    g_sc.sel_step = 0;
    sc_load_preset(0);
    sc_synthesize();
    ag_scpy(g_sc.status_msg,
            "Space:Play  S:Export WAV  W:Wave  1-3:Preset  +/-:Pitch  Q/Esc:Quit",
            (int)sizeof(g_sc.status_msg));

    unsigned last_ms = (unsigned)vibe_clock_ms();

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 200u) dt_ms = 200u;
        last_ms = now_ms;

        if (g_sc.playing && g_sc.total_samples > 0 && dt_ms > 0) {
            unsigned long long acc =
                (unsigned long long)dt_ms * (unsigned long long)SC_SAMPLE_RATE +
                (unsigned long long)g_sc.play_frac;
            unsigned adv = (unsigned)(acc / 1000u);
            g_sc.play_frac = (unsigned)(acc % 1000u);
            g_sc.play_sample = (g_sc.play_sample + adv) % g_sc.total_samples;
        }

        /* Process queued keys */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (sc_handle_key((int)k, now_ms)) { quit = 1; break; }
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

        if (g_sc.dirty_synth) sc_synthesize();
        sc_update_analyzers();
        sc_draw_frame(clicked, mx, my, now_ms);

        /* If an interactive click changed state or synth parameters, redraw immediately */
        if (g_sc.dirty_synth) {
            sc_synthesize();
            sc_update_analyzers();
            sc_draw_frame(0, 0, 0, now_ms);
        } else if (clicked) {
            sc_update_analyzers();
            sc_draw_frame(0, 0, 0, now_ms);
        }

        if (ag_present() < 0) break;
        vibe_sleep(25);
    }

    return 0;
}
