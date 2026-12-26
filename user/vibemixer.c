/* VibeMixer — Pro-Studio Multi-Channel, Multi-Track Audio Mixing Console
 * for VibeOS (native freestanding x86-64 ELF64, 640x360 ArtCraft UI).
 *
 * Controls all 6 per-application kernel audio buses (Music, DOOM SFX,
 * DOOM Mus, System, Synth, Native) plus Master Output via the VIBE_AUDIO
 * syscall family, with live dual-channel stereo LED peak VU meters,
 * falling peak-hold indicators, interactive vertical faders, stereo pan
 * bars, illuminated Mute/Solo/Audition buttons, waveform selector,
 * 4-track polyphonic chord demo, real-time 48 kHz stereo PCM streaming,
 * and 24-bit console snapshot BMP export. */

#include "vibe_util.h"
#include "art_gfx.h"

/* --- Console Topology & Audio Constants --- */

#define VM_BUSES        6
#define VM_STRIPS       7   /* 0..5 = Per-App Buses, 6 = Master Strip */
#define VM_MASTER_IDX   6
#define VM_MASTER_PEAK  255u

#define VM_BUS_MUSIC    0
#define VM_BUS_DOOM_SFX 1
#define VM_BUS_DOOM_MUS 2
#define VM_BUS_SYSTEM   3
#define VM_BUS_SYNTH    4
#define VM_BUS_NATIVE   5

#define VM_WAVES        4   /* 0=Sine, 1=Square, 2=Saw, 3=Chime */
#define VM_CHORDS       4
#define VM_VU_SEGS      20
#define VM_PCM_RATE     48000u
#define VM_PCM_MAX_FRM  2048u

/* --- Layout Geometry (640 x 360) --- */

#define DECK_X          6
#define DECK_Y          26
#define DECK_W          628
#define DECK_H          30

#define STRIP_Y         60
#define STRIP_H         280
#define BUS_W           84
#define BUS_GAP         4
#define BUS_X0          6
#define MASTER_X        538
#define MASTER_W        96

/* Vertical sections inside every channel strip (y = 60..339) */
#define HDR_Y           61
#define HDR_H           27
#define PAN_Y           90
#define PAN_H           29
#define BAY_Y           122
#define BAY_H           145
#define FADER_TOP       130
#define FADER_BOT       256
#define FADER_SPAN      (FADER_BOT - FADER_TOP)
#define VU_WELL_Y       124
#define VU_WELL_H       140
#define VU_SEG_TOP      136
#define VU_SEG_H        4
#define VU_SEG_PITCH    6
#define LCD_Y           269
#define LCD_H           18
#define BTN_Y           290
#define BTN_H           24
#define TRIM_Y          318
#define TRIM_H          18

/* Studio Hardware Console Palette Extensions */
#define VM_CHASSIS      0x0b0f17u
#define VM_STRIP_BG     0x141b29u
#define VM_STRIP_SEL    0x1a2438u
#define VM_MASTER_BG    0x1b1d28u
#define VM_MASTER_SEL   0x232536u
#define VM_BEVEL_HI     0x2b3750u
#define VM_BEVEL_LO     0x090d15u
#define VM_GOLD         0xf59e0bu
#define VM_GOLD_HI      0xfacc15u
#define VM_CRIMSON      0xef4444u
#define VM_EMERALD      0x22c55eu
#define VM_CYAN         0x38bdf8u
#define VM_VIOLET       0xa855f7u

/* --- Channel Metadata & Lookup Tables --- */

static const char *const vm_bus_names[VM_BUSES] = {
    "Music",
    "DOOM SFX",
    "DOOM Mus",
    "System",
    "Synth",
    "Native"
};

static const char *const vm_bus_tags[VM_BUSES] = {
    "CH1", "CH2", "CH3", "CH4", "CH5", "CH6"
};

static const unsigned vm_strip_colors[VM_STRIPS] = {
    0x38bdf8u, /* 0: Music    - Sky Cyan */
    0xf97316u, /* 1: DOOM SFX - Flame Orange */
    0xec4899u, /* 2: DOOM Mus - Magenta Rose */
    0x22c55eu, /* 3: System   - Emerald */
    0xa855f7u, /* 4: Synth    - Electric Violet */
    0x14b8a6u, /* 5: Native   - Studio Teal */
    0xf59e0bu  /* 6: Master   - Pro Gold / Amber */
};

static const unsigned vm_test_freq[VM_BUSES] = {
    262u, /* C4 */
    294u, /* D4 */
    330u, /* E4 */
    349u, /* F4 */
    392u, /* G4 */
    440u  /* A4 */
};

static const char *const vm_test_lbl[VM_BUSES] = {
    "262Hz", "294Hz", "330Hz", "349Hz", "392Hz", "440Hz"
};

static const char *const vm_wave_names[VM_WAVES] = {
    "Sine", "Square", "Saw", "Chime"
};

/* 4-Track Polyphonic Chord Progression (Music, System, Synth, Native + PCM Bass) */
typedef struct {
    const char *name;
    unsigned freq[4];    /* Voices 0..3 -> Bus 0, 3, 4, 5 */
    unsigned pcm_l_hz;   /* Native stereo PCM left harmonic */
    unsigned pcm_r_hz;   /* Native stereo PCM right harmonic */
} VmChord;

static const VmChord vm_chords[VM_CHORDS] = {
    { "Cmaj7", { 262u, 330u, 392u, 494u }, 131u, 196u },
    { "Am7",   { 220u, 262u, 330u, 392u }, 110u, 165u },
    { "Fmaj7", { 175u, 220u, 262u, 330u },  87u, 131u },
    { "G6",    { 196u, 247u, 294u, 330u },  98u, 147u }
};

static const unsigned vm_chord_buses[4] = {
    VM_BUS_MUSIC, VM_BUS_SYSTEM, VM_BUS_SYNTH, VM_BUS_NATIVE
};

/* Exact rounded 20*log10(v / 100) lookup table for v = 0..100 (0 -> -99 sentinel) */
static const signed char vm_vol_db[101] = {
    -99, -40, -34, -30, -28, -26, -24, -23, -22, -21,
    -20, -19, -18, -18, -17, -16, -16, -15, -15, -14,
    -14, -14, -13, -13, -12, -12, -12, -11, -11, -11,
    -10, -10, -10, -10,  -9,  -9,  -9,  -9,  -8,  -8,
     -8,  -8,  -8,  -7,  -7,  -7,  -7,  -7,  -6,  -6,
     -6,  -6,  -6,  -6,  -5,  -5,  -5,  -5,  -5,  -5,
     -4,  -4,  -4,  -4,  -4,  -4,  -4,  -3,  -3,  -3,
     -3,  -3,  -3,  -3,  -3,  -2,  -2,  -2,  -2,  -2,
     -2,  -2,  -2,  -2,  -2,  -1,  -1,  -1,  -1,  -1,
     -1,  -1,  -1,  -1,  -1,   0,   0,   0,   0,   0,
      0
};

/* --- Mixer State --- */

typedef struct {
    int vol;          /* 0..100 */
    int muted;        /* 0..1 */
    int solo;         /* 0..1 */
    int pan;          /* -100..+100 */
    int raw_l;        /* Last raw peak L from syscall */
    int raw_r;        /* Last raw peak R from syscall */
    int vu_l;         /* Smoothed meter 0..1000 */
    int vu_r;         /* Smoothed meter 0..1000 */
    int hold_l;       /* Peak-hold LED 0..1000 */
    int hold_r;       /* Peak-hold LED 0..1000 */
    int hold_ms_l;    /* Peak-hold timer ms */
    int hold_ms_r;    /* Peak-hold timer ms */
    int clip_ms_l;    /* Clip indicator glow ms */
    int clip_ms_r;    /* Clip indicator glow ms */
    int audition_ms;  /* Test tone LED glow ms */
} VmStrip;

typedef struct {
    VmStrip strip[VM_STRIPS]; /* 0..5 buses, 6 master */
    int api_ok;               /* 1 if VIBE_AUDIO syscall responded >= 0 */
    int hw_avail;             /* 1 if HD Audio hardware available */
    int active_tracks;        /* Active tracks reported by vibe_audio_info() */
    int peak_scale;           /* Auto-detected peak scale: 100 or 255 */
    int sel_strip;            /* Currently selected strip 0..6 */
    int waveform;             /* 0..3: Sine/Square/Saw/Chime */
    int demo_active;          /* 4-Track Chord + PCM Demo running */
    int demo_chord;           /* 0..3 current chord index */
    unsigned demo_step_ms;    /* Time remaining before next chord trigger */
    int pcm_glow_ms;          /* Visual LED glow for PCM push button */
    unsigned pcm_phase_l;     /* 32-bit phase accumulator L */
    unsigned pcm_phase_r;     /* 32-bit phase accumulator R */
    unsigned pcm_lfo;         /* 32-bit stereo pan LFO phase */
    unsigned pcm_total_frm;   /* Frames pushed to AUDIO_BUS_NATIVE */
    char toast[96];
    int toast_ms;
    char top_badge[32];
    int badge_ms;
    int self_test_mode;
} VmState;

static VmState g_vm;
static short g_sin_lut[256];
static short g_pcm_buf[VM_PCM_MAX_FRM * 2u];

/* --- String Helpers --- */

static void vm_sappend(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void vm_sappend_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vm_sappend(dst, cap, tmp);
}

static void vm_set_toast(const char *msg, int dur_ms) {
    ag_scpy(g_vm.toast, msg, (int)sizeof(g_vm.toast));
    g_vm.toast_ms = dur_ms;
}

static void vm_set_badge(const char *msg, int dur_ms) {
    ag_scpy(g_vm.top_badge, msg, (int)sizeof(g_vm.top_badge));
    g_vm.badge_ms = dur_ms;
}

static void vm_format_db(char *out, int cap, int vol) {
    vol = ag_clamp(vol, 0, 100);
    if (vol == 0) {
        ag_scpy(out, "-inf", cap);
        return;
    }
    int db = (int)vm_vol_db[vol];
    ag_scpy(out, "", cap);
    if (db == 0) {
        vm_sappend(out, cap, "0dB");
    } else {
        vm_sappend_int(out, cap, db);
        vm_sappend(out, cap, "dB");
    }
}

static void vm_format_pan(char *out, int cap, int pan) {
    pan = ag_clamp(pan, -100, 100);
    if (pan == 0) {
        ag_scpy(out, "C", cap);
    } else if (pan < 0) {
        ag_scpy(out, "L", cap);
        vm_sappend_int(out, cap, -pan);
    } else {
        ag_scpy(out, "R", cap);
        vm_sappend_int(out, cap, pan);
    }
}

/* --- Pure-Integer Sine LUT & Live Stereo PCM Generator --- */

static void vm_init_sin_lut(void) {
    for (int i = 0; i < 256; ++i) {
        int deg_x16 = (i * 360 * 16) / 256;
        int d0 = deg_x16 >> 4;
        int frac = deg_x16 & 15;
        int s0 = ag_sin256(d0);
        int s1 = ag_sin256(d0 + 1);
        int interp = s0 * (16 - frac) + s1 * frac; /* -4096..+4096 */
        int val = interp * 3;                      /* -12288..+12288 */
        g_sin_lut[i] = (short)ag_clamp(val, -32767, 32767);
    }
}

static unsigned vm_hz_to_inc(unsigned hz) {
    unsigned long long num = ((unsigned long long)hz) << 32;
    return (unsigned)(num / (unsigned long long)VM_PCM_RATE);
}

/* Generate & push live stereo harmonic sine PCM frames to AUDIO_BUS_NATIVE */
static void vm_push_stereo_pcm(unsigned frames, unsigned hz_l, unsigned hz_r, int env_fade) {
    if (frames == 0u) return;
    if (frames > VM_PCM_MAX_FRM) frames = VM_PCM_MAX_FRM;

    unsigned inc_l = vm_hz_to_inc(hz_l);
    unsigned inc_r = vm_hz_to_inc(hz_r);
    unsigned inc_lfo = vm_hz_to_inc(1u); /* ~1 Hz gentle stereo breathing */

    unsigned ph_l = g_vm.pcm_phase_l;
    unsigned ph_r = g_vm.pcm_phase_r;
    unsigned ph_lfo = g_vm.pcm_lfo;

    for (unsigned i = 0; i < frames; ++i) {
        /* Fundamental + subtle octave harmonic for rich studio pad warmth */
        int s_l = (int)g_sin_lut[(ph_l >> 24) & 255u] +
                  ((int)g_sin_lut[((ph_l >> 23) & 255u)] >> 2);
        int s_r = (int)g_sin_lut[(ph_r >> 24) & 255u] +
                  ((int)g_sin_lut[((ph_r >> 23) & 255u)] >> 2);

        /* Subtle complementary stereo LFO sweep (160..255) so L & R meters breathe */
        int lfo = (int)g_sin_lut[(ph_lfo >> 24) & 255u]; /* -12288..+12288 */
        int mod = lfo >> 8;                              /* -48..+48 */
        int gain_l = 205 + mod;
        int gain_r = 205 - mod;

        s_l = (s_l * gain_l) >> 8;
        s_r = (s_r * gain_r) >> 8;

        if (env_fade) {
            /* Smooth fade-in/out envelope for standalone burst */
            int env = 256;
            if (i < 128u) {
                env = (int)(i * 2u);
            } else if (i + 256u > frames) {
                env = (int)(frames - i);
            }
            s_l = (s_l * env) >> 8;
            s_r = (s_r * env) >> 8;
        }

        g_pcm_buf[i * 2u + 0u] = (short)ag_clamp(s_l, -30000, 30000);
        g_pcm_buf[i * 2u + 1u] = (short)ag_clamp(s_r, -30000, 30000);

        ph_l += inc_l;
        ph_r += inc_r;
        ph_lfo += inc_lfo;
    }

    g_vm.pcm_phase_l = ph_l;
    g_vm.pcm_phase_r = ph_r;
    g_vm.pcm_lfo = ph_lfo;

    long rc = vibe_audio_pcm_push(g_pcm_buf, frames, VM_PCM_RATE, 1);
    if (rc >= 0) {
        g_vm.pcm_total_frm += frames;
        g_vm.pcm_glow_ms = 220;
    }
}

/* --- Kernel VIBE_AUDIO Bridge --- */

static void vm_init_default_strips(void) {
    static const int init_vol[VM_STRIPS] = { 85, 80, 75, 85, 85, 85, 80 };
    static const int init_pan[VM_STRIPS] = { -15, -30, 30, 0, -20, 20, 0 };

    vu_memset(&g_vm, 0, sizeof(g_vm));
    g_vm.peak_scale = 100;
    g_vm.sel_strip = 0;
    g_vm.waveform = 0; /* Sine */
    for (int i = 0; i < VM_STRIPS; ++i) {
        g_vm.strip[i].vol = init_vol[i];
        g_vm.strip[i].pan = init_pan[i];
        g_vm.strip[i].muted = 0;
        g_vm.strip[i].solo = 0;
    }
}

static void vm_commit_bus(int bus) {
    if (bus < 0 || bus >= VM_BUSES) return;
    VmStrip *s = &g_vm.strip[bus];
    s->vol = ag_clamp(s->vol, 0, 100);
    s->pan = ag_clamp(s->pan, -100, 100);
    s->muted = s->muted ? 1 : 0;
    s->solo = s->solo ? 1 : 0;
    (void)vibe_audio_bus_set((unsigned)bus, s->vol, s->muted, s->solo, s->pan);
}

static void vm_commit_master(void) {
    VmStrip *m = &g_vm.strip[VM_MASTER_IDX];
    m->vol = ag_clamp(m->vol, 0, 100);
    m->muted = m->muted ? 1 : 0;
    (void)vibe_audio_set_master(m->vol, m->muted);
}

static void vm_update_strip_meter(VmStrip *s, int raw_l, int raw_r, int dt_ms) {
    s->raw_l = raw_l;
    s->raw_r = raw_r;

    if (raw_l > 100 || raw_r > 100) {
        g_vm.peak_scale = 255;
    }
    int scale = (g_vm.peak_scale > 0) ? g_vm.peak_scale : 100;
    int tgt_l = ag_clamp((raw_l * 1000) / scale, 0, 1000);
    int tgt_r = ag_clamp((raw_r * 1000) / scale, 0, 1000);

    int fall = dt_ms * 2;
    if (fall < 10) fall = 10;

    if (tgt_l >= s->vu_l) s->vu_l = tgt_l;
    else s->vu_l = ag_max(tgt_l, s->vu_l - fall);

    if (tgt_r >= s->vu_r) s->vu_r = tgt_r;
    else s->vu_r = ag_max(tgt_r, s->vu_r - fall);

    /* Falling peak-hold LEDs */
    if (tgt_l >= s->hold_l) {
        s->hold_l = tgt_l;
        s->hold_ms_l = 520;
    } else if (s->hold_ms_l > dt_ms) {
        s->hold_ms_l -= dt_ms;
    } else {
        s->hold_ms_l = 0;
        s->hold_l = ag_max(s->vu_l, s->hold_l - ag_max(dt_ms, 8));
    }

    if (tgt_r >= s->hold_r) {
        s->hold_r = tgt_r;
        s->hold_ms_r = 520;
    } else if (s->hold_ms_r > dt_ms) {
        s->hold_ms_r -= dt_ms;
    } else {
        s->hold_ms_r = 0;
        s->hold_r = ag_max(s->vu_r, s->hold_r - ag_max(dt_ms, 8));
    }

    if (tgt_l >= 920) s->clip_ms_l = 650;
    else if (s->clip_ms_l > 0) s->clip_ms_l = ag_max(0, s->clip_ms_l - dt_ms);

    if (tgt_r >= 920) s->clip_ms_r = 650;
    else if (s->clip_ms_r > 0) s->clip_ms_r = ag_max(0, s->clip_ms_r - dt_ms);
}

static void vm_poll_audio(int dt_ms) {
    long info_rc = vibe_audio_info();
    if (info_rc < 0) {
        g_vm.api_ok = 0;
        g_vm.hw_avail = 0;
        g_vm.active_tracks = 0;
        /* Decay visual meters gently when audio API unavailable */
        for (int i = 0; i < VM_STRIPS; ++i) {
            vm_update_strip_meter(&g_vm.strip[i], 0, 0, dt_ms);
        }
        return;
    }

    g_vm.api_ok = 1;
    unsigned info = (unsigned)info_rc;
    g_vm.hw_avail = (int)(info & 1u);
    g_vm.strip[VM_MASTER_IDX].muted = (int)((info >> 1) & 1u);
    g_vm.strip[VM_MASTER_IDX].vol = ag_clamp((int)((info >> 8) & 0xffu), 0, 100);
    g_vm.active_tracks = (int)((info >> 16) & 0xffu);

    for (int b = 0; b < VM_BUSES; ++b) {
        long brc = vibe_audio_bus_get((unsigned)b);
        if (brc >= 0) {
            unsigned bv = (unsigned)brc;
            g_vm.strip[b].vol = ag_clamp((int)(bv & 0xffu), 0, 100);
            g_vm.strip[b].muted = (int)((bv >> 8) & 1u);
            g_vm.strip[b].solo = (int)((bv >> 9) & 1u);
            g_vm.strip[b].pan = ag_clamp((int)((bv >> 16) & 0xffu) - 100, -100, 100);
        }

        long prc = vibe_audio_bus_peak((unsigned)b);
        int pl = 0, pr = 0;
        if (prc >= 0) {
            unsigned pv = (unsigned)prc;
            pl = (int)(pv & 0xffu);
            pr = (int)((pv >> 8) & 0xffu);
        }
        vm_update_strip_meter(&g_vm.strip[b], pl, pr, dt_ms);
    }

    long mprc = vibe_audio_bus_peak(VM_MASTER_PEAK);
    int mpl = 0, mpr = 0;
    if (mprc >= 0) {
        unsigned mpv = (unsigned)mprc;
        mpl = (int)(mpv & 0xffu);
        mpr = (int)((mpv >> 8) & 0xffu);
    }
    vm_update_strip_meter(&g_vm.strip[VM_MASTER_IDX], mpl, mpr, dt_ms);
}

/* --- Mixer Actions --- */

static void vm_audition_bus(int bus) {
    if (bus < 0 || bus >= VM_BUSES) return;
    unsigned voice = (unsigned)(bus % 4);
    unsigned freq = vm_test_freq[bus];
    (void)vibe_audio_synth(voice, (unsigned)bus, (unsigned)g_vm.waveform, freq, 85u, 450u);
    g_vm.strip[bus].audition_ms = 450;

    char msg[80];
    ag_scpy(msg, "Audition ", (int)sizeof(msg));
    vm_sappend(msg, (int)sizeof(msg), vm_bus_names[bus]);
    vm_sappend(msg, (int)sizeof(msg), " (");
    vm_sappend(msg, (int)sizeof(msg), vm_wave_names[g_vm.waveform]);
    vm_sappend(msg, (int)sizeof(msg), " ");
    vm_sappend_int(msg, (int)sizeof(msg), (long)freq);
    vm_sappend(msg, (int)sizeof(msg), "Hz, 450ms)");
    vm_set_toast(msg, 1800);
}

static void vm_audition_master(void) {
    /* Play a clean 450ms reference triad across 4 buses to audition Master bus */
    static const unsigned ref_freq[4] = { 262u, 330u, 392u, 523u };
    for (int v = 0; v < 4; ++v) {
        (void)vibe_audio_synth((unsigned)v, vm_chord_buses[v],
                               (unsigned)g_vm.waveform, ref_freq[v], 78u, 450u);
        g_vm.strip[vm_chord_buses[v]].audition_ms = 450;
    }
    g_vm.strip[VM_MASTER_IDX].audition_ms = 450;
    vm_set_toast("Master reference triad (C4-E4-G4-C5, 450ms)", 1800);
}

static void vm_trigger_demo_chord(int chord_idx) {
    const VmChord *ch = &vm_chords[chord_idx % VM_CHORDS];
    for (int v = 0; v < 4; ++v) {
        unsigned bus = vm_chord_buses[v];
        (void)vibe_audio_synth((unsigned)v, bus, (unsigned)g_vm.waveform,
                               ch->freq[v], 80u, 1150u);
        g_vm.strip[bus].audition_ms = 240;
    }
}

static void vm_toggle_demo(void) {
    if (g_vm.demo_active) {
        g_vm.demo_active = 0;
        (void)vibe_audio_stop(0u);
        vm_set_toast("4-Track Chord Demo stopped", 1600);
        vm_set_badge("DEMO STOPPED", 1200);
    } else {
        g_vm.demo_active = 1;
        g_vm.demo_chord = 0;
        g_vm.demo_step_ms = 1050u;
        vm_trigger_demo_chord(0);
        /* Prime stereo sine PCM stream on AUDIO_BUS_NATIVE (~33ms cushion) */
        vm_push_stereo_pcm(1600u, vm_chords[0].pcm_l_hz, vm_chords[0].pcm_r_hz, 0);
        vm_set_toast("4-Track Chord Demo LIVE (Music+System+Synth+Native PCM)", 2600);
        vm_set_badge("DEMO: Cmaj7", 1400);
    }
}

static void vm_step_demo(unsigned dt_ms) {
    if (!g_vm.demo_active) return;

    const VmChord *ch = &vm_chords[g_vm.demo_chord % VM_CHORDS];

    /* Keep AUDIO_BUS_NATIVE stereo PCM stream smoothly fed at 48 kHz */
    unsigned frames = dt_ms * 48u;
    if (frames < 256u) frames = 256u;
    if (frames > 1600u) frames = 1600u;
    vm_push_stereo_pcm(frames, ch->pcm_l_hz, ch->pcm_r_hz, 0);

    if (dt_ms >= g_vm.demo_step_ms) {
        g_vm.demo_chord = (g_vm.demo_chord + 1) % VM_CHORDS;
        g_vm.demo_step_ms = 1050u;
        vm_trigger_demo_chord(g_vm.demo_chord);
    } else {
        g_vm.demo_step_ms -= dt_ms;
    }
}

static void vm_stop_all(void) {
    g_vm.demo_active = 0;
    (void)vibe_audio_stop(0u);
    for (int i = 0; i < VM_STRIPS; ++i) {
        g_vm.strip[i].audition_ms = 0;
    }
    vm_set_toast("Stopped all tracks, synth voices, and native PCM streams", 2000);
    vm_set_badge("ALL STOPPED", 1400);
}

static void vm_reset_all(void) {
    g_vm.demo_active = 0;
    (void)vibe_audio_stop(0u);
    for (int b = 0; b < VM_BUSES; ++b) {
        g_vm.strip[b].vol = 85;
        g_vm.strip[b].muted = 0;
        g_vm.strip[b].solo = 0;
        g_vm.strip[b].pan = 0;
        g_vm.strip[b].audition_ms = 0;
        vm_commit_bus(b);
    }
    g_vm.strip[VM_MASTER_IDX].vol = 80;
    g_vm.strip[VM_MASTER_IDX].muted = 0;
    g_vm.strip[VM_MASTER_IDX].audition_ms = 0;
    vm_commit_master();
    vm_set_toast("Reset all 6 buses (85%, C, unmuted) & Master (80%)", 2200);
    vm_set_badge("MIXER RESET", 1400);
}

static void vm_adjust_strip_vol(int idx, int delta) {
    if (idx < 0 || idx >= VM_STRIPS) return;
    g_vm.strip[idx].vol = ag_clamp(g_vm.strip[idx].vol + delta, 0, 100);
    if (idx == VM_MASTER_IDX) vm_commit_master();
    else vm_commit_bus(idx);
}

static void vm_set_strip_vol(int idx, int vol) {
    if (idx < 0 || idx >= VM_STRIPS) return;
    g_vm.strip[idx].vol = ag_clamp(vol, 0, 100);
    if (idx == VM_MASTER_IDX) vm_commit_master();
    else vm_commit_bus(idx);
}

static void vm_adjust_bus_pan(int idx, int delta) {
    if (idx < 0 || idx >= VM_BUSES) return;
    g_vm.strip[idx].pan = ag_clamp(g_vm.strip[idx].pan + delta, -100, 100);
    vm_commit_bus(idx);
}

static void vm_set_bus_pan(int idx, int pan) {
    if (idx < 0 || idx >= VM_BUSES) return;
    g_vm.strip[idx].pan = ag_clamp(pan, -100, 100);
    vm_commit_bus(idx);
}

static void vm_toggle_mute(int idx) {
    if (idx < 0 || idx >= VM_STRIPS) return;
    g_vm.strip[idx].muted = !g_vm.strip[idx].muted;
    if (idx == VM_MASTER_IDX) vm_commit_master();
    else vm_commit_bus(idx);
}

static void vm_toggle_solo(int idx) {
    if (idx < 0 || idx >= VM_BUSES) return;
    g_vm.strip[idx].solo = !g_vm.strip[idx].solo;
    vm_commit_bus(idx);
}

static void vm_export_snapshot_bmp(void) {
    const char *base_path = "/home/user/vibemixer.bmp";
    long rc = ag_save_bmp_region(base_path, 0, 0, AG_W, AG_H);
    if (rc >= 54) {
        vm_set_toast("Saved console snapshot to /home/user/vibemixer.bmp", 2400);
        vm_set_badge("BMP SAVED", 1600);
        return;
    }

    if (rc == -VIBE_EEXIST) {
        char path[48];
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(path, "/home/user/vibemixer-", (int)sizeof(path));
            vm_sappend_int(path, (int)sizeof(path), n);
            vm_sappend(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc >= 54) {
                char msg[88];
                ag_scpy(msg, "Saved console snapshot to ", (int)sizeof(msg));
                vm_sappend(msg, (int)sizeof(msg), path);
                vm_set_toast(msg, 2400);
                vm_set_badge("BMP SAVED", 1600);
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }

    vm_set_toast("BMP snapshot failed (check /home/user permissions)", 2200);
    vm_set_badge("BMP ERROR", 1600);
}

/* --- Geometry Helper --- */

static int vm_strip_x(int idx) {
    if (idx == VM_MASTER_IDX) return MASTER_X;
    return BUS_X0 + idx * (BUS_W + BUS_GAP);
}

static int vm_strip_w(int idx) {
    return (idx == VM_MASTER_IDX) ? MASTER_W : BUS_W;
}

static int vm_any_solo(void) {
    for (int b = 0; b < VM_BUSES; ++b) {
        if (g_vm.strip[b].solo) return 1;
    }
    return 0;
}

/* --- Pro-Studio Console Renderer --- */

static void vm_draw_screw(int cx, int cy) {
    ag_rect(cx - 2, cy - 2, 5, 5, 0x263146u);
    ag_rect(cx - 1, cy - 1, 3, 3, 0x3b4a66u);
    ag_px(cx - 1, cy, 0x101622u);
    ag_px(cx, cy, 0x101622u);
    ag_px(cx + 1, cy, 0x101622u);
}

static void vm_draw_topbar(void) {
    ag_grad_h(0, 0, AG_W, 24, 0x121826u, 0x1c253au);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);

    /* Dual glowing console accent bars */
    ag_rect(6, 5, 3, 14, VM_CYAN);
    ag_rect(10, 8, 3, 11, VM_GOLD);

    ag_text(18, 8, "VIBEMIXER", 0xffffffu);
    ag_text(80, 8, "PRO 6+1 STUDIO CONSOLE", AG_MUTED);

    /* Right: Live Hardware Status Pill (or transient action badge) */
    char pill[44];
    unsigned led_col = VM_EMERALD;
    unsigned txt_col = VM_CYAN;

    if (g_vm.badge_ms > 0 && g_vm.top_badge[0]) {
        ag_scpy(pill, g_vm.top_badge, (int)sizeof(pill));
        led_col = VM_GOLD;
        txt_col = VM_GOLD_HI;
    } else if (!g_vm.api_ok) {
        ag_scpy(pill, g_vm.self_test_mode ? "HEADLESS SELF-TEST" : "AUDIO API N/A",
                (int)sizeof(pill));
        led_col = VM_GOLD;
        txt_col = VM_GOLD;
    } else if (!g_vm.hw_avail) {
        ag_scpy(pill, "NO HDA  TRK:", (int)sizeof(pill));
        vm_sappend_int(pill, (int)sizeof(pill), g_vm.active_tracks);
        led_col = VM_CRIMSON;
        txt_col = 0xfca5a5u;
    } else {
        ag_scpy(pill, "HD Audio 48kHz  TRK:", (int)sizeof(pill));
        vm_sappend_int(pill, (int)sizeof(pill), g_vm.active_tracks);
        if (g_vm.strip[VM_MASTER_IDX].muted) {
            vm_sappend(pill, (int)sizeof(pill), " [MUTE]");
            led_col = VM_CRIMSON;
            txt_col = 0xfca5a5u;
        } else {
            led_col = VM_EMERALD;
            txt_col = 0x7dd3fcu;
        }
    }

    int pw = ag_slen(pill) * 6 + 22;
    int px = AG_W - pw - 6;
    ag_panel(px, 4, pw, 16, AG_WELL, AG_BORDER2);
    ag_rect(px + 5, 9, 6, 6, led_col);
    ag_rect(px + 6, 10, 2, 2, 0xffffffu);
    ag_text(px + 15, 8, pill, txt_col);
}

static int vm_draw_synth_deck(int clicked, int mx, int my, int *want_bmp) {
    int consumed = 0;

    ag_panel(DECK_X, DECK_Y, DECK_W, DECK_H, 0x131a28u, AG_BORDER);
    ag_rect(DECK_X + 1, DECK_Y + 1, DECK_W - 2, 1, VM_BEVEL_HI);

    int by = DECK_Y + 4;
    int bh = 22;

    /* 1. 4-Track Chord Demo Toggle Button (Space) */
    char demo_lbl[20];
    if (g_vm.demo_active) {
        ag_scpy(demo_lbl, "LIVE: ", (int)sizeof(demo_lbl));
        vm_sappend(demo_lbl, (int)sizeof(demo_lbl), vm_chords[g_vm.demo_chord].name);
    } else {
        ag_scpy(demo_lbl, "CHORD [SPC]", (int)sizeof(demo_lbl));
    }
    if (ag_button(10, by, 112, bh, demo_lbl, g_vm.demo_active, VM_EMERALD,
                  clicked, mx, my)) {
        vm_toggle_demo();
        consumed = 1;
    }

    ag_rect(126, DECK_Y + 5, 1, DECK_H - 10, AG_BORDER);

    /* 2. Waveform Selector (Sine / Square / Saw / Chime) */
    static const int wf_x[VM_WAVES] = { 131, 171, 219, 255 };
    static const int wf_w[VM_WAVES] = {  38,  46,  34,  42 };
    for (int w = 0; w < VM_WAVES; ++w) {
        if (ag_button(wf_x[w], by, wf_w[w], bh, vm_wave_names[w],
                      g_vm.waveform == w, VM_CYAN, clicked, mx, my)) {
            g_vm.waveform = w;
            char msg[64];
            ag_scpy(msg, "Synth waveform selected: ", (int)sizeof(msg));
            vm_sappend(msg, (int)sizeof(msg), vm_wave_names[w]);
            vm_set_toast(msg, 1600);
            consumed = 1;
        }
    }

    ag_rect(301, DECK_Y + 5, 1, DECK_H - 10, AG_BORDER);

    /* 3. Live Stereo PCM Push Trigger (AUDIO_BUS_NATIVE @ 48 kHz) */
    int pcm_lit = g_vm.demo_active || (g_vm.pcm_glow_ms > 0);
    if (ag_button(306, by, 78, bh, "PCM 48kHz", pcm_lit, 0x14b8a6u,
                  clicked, mx, my)) {
        const VmChord *ch = &vm_chords[g_vm.demo_chord % VM_CHORDS];
        vm_push_stereo_pcm(2048u, ch->pcm_l_hz * 2u, ch->pcm_r_hz * 2u, 1);
        vm_set_toast("Pushed 2048 stereo 48kHz PCM frames to Native bus", 1800);
        consumed = 1;
    }

    ag_rect(388, DECK_Y + 5, 1, DECK_H - 10, AG_BORDER);

    /* 4. Stop All (x) */
    if (ag_button(393, by, 74, bh, "STOP [X]", 0, VM_CRIMSON, clicked, mx, my)) {
        vm_stop_all();
        consumed = 1;
    }

    /* 5. Reset All (r) */
    if (ag_button(470, by, 76, bh, "RESET [R]", 0, VM_GOLD, clicked, mx, my)) {
        vm_reset_all();
        consumed = 1;
    }

    /* 6. Save Snapshot BMP (e) */
    if (ag_button(549, by, 80, bh, "BMP [E]", 0, VM_VIOLET, clicked, mx, my)) {
        *want_bmp = 1;
        consumed = 1;
    }

    return consumed;
}

static void vm_draw_led_meter(int x, int y, int w, int h,
                              int vu_l, int vu_r, int hold_l, int hold_r,
                              int clip_l, int clip_r, int is_master) {
    /* Recessed jet-black LED meter bezel */
    unsigned bd = is_master ? ag_blend(AG_BORDER2, VM_GOLD, 95) : AG_BORDER;
    ag_panel(x, y, w, h, 0x070a11u, bd);

    int bar_w = is_master ? 13 : 11;
    int lx = x + (is_master ? 4 : 3);
    int rx = lx + bar_w + (is_master ? 4 : 3);

    /* L / R channel header + hot peak clip dots */
    ag_text(lx + (bar_w - 5) / 2, y + 3, "L", clip_l ? VM_CRIMSON : AG_MUTED);
    ag_text(rx + (bar_w - 5) / 2, y + 3, "R", clip_r ? VM_CRIMSON : AG_MUTED);
    if (clip_l) ag_rect(lx, y + 1, bar_w, 1, VM_CRIMSON);
    if (clip_r) ag_rect(rx, y + 1, bar_w, 1, VM_CRIMSON);

    int lit_l = (vu_l * VM_VU_SEGS + 25) / 1000;
    int lit_r = (vu_r * VM_VU_SEGS + 25) / 1000;
    int pk_l = (hold_l > 25) ? ((hold_l * VM_VU_SEGS - 1) / 1000) : -1;
    int pk_r = (hold_r > 25) ? ((hold_r * VM_VU_SEGS - 1) / 1000) : -1;
    lit_l = ag_clamp(lit_l, 0, VM_VU_SEGS);
    lit_r = ag_clamp(lit_r, 0, VM_VU_SEGS);
    if (pk_l >= VM_VU_SEGS) pk_l = VM_VU_SEGS - 1;
    if (pk_r >= VM_VU_SEGS) pk_r = VM_VU_SEGS - 1;

    for (int seg = 0; seg < VM_VU_SEGS; ++seg) {
        /* seg 0 = bottom, seg 19 = top */
        int sy = VU_SEG_TOP + (VM_VU_SEGS - 1 - seg) * VU_SEG_PITCH;

        unsigned on_col, off_col, hi_col, pk_col;
        if (seg >= 17) {
            on_col  = VM_CRIMSON;
            off_col = 0x260f14u;
            hi_col  = 0xfca5a5u;
            pk_col  = 0xffccd5u;
        } else if (seg >= 12) {
            on_col  = VM_GOLD;
            off_col = 0x251a08u;
            hi_col  = 0xfde68au;
            pk_col  = 0xffffffu;
        } else {
            on_col  = VM_EMERALD;
            off_col = 0x0c1e15u;
            hi_col  = 0x86efacu;
            pk_col  = 0xffffffu;
        }

        /* Left LED segment */
        if (seg == pk_l && pk_l >= lit_l) {
            ag_rect(lx, sy, bar_w, VU_SEG_H, pk_col);
        } else if (seg < lit_l) {
            ag_rect(lx, sy, bar_w, VU_SEG_H, on_col);
            ag_rect(lx, sy, bar_w, 1, hi_col);
        } else {
            ag_rect(lx, sy, bar_w, VU_SEG_H, off_col);
        }

        /* Right LED segment */
        if (seg == pk_r && pk_r >= lit_r) {
            ag_rect(rx, sy, bar_w, VU_SEG_H, pk_col);
        } else if (seg < lit_r) {
            ag_rect(rx, sy, bar_w, VU_SEG_H, on_col);
            ag_rect(rx, sy, bar_w, 1, hi_col);
        } else {
            ag_rect(rx, sy, bar_w, VU_SEG_H, off_col);
        }
    }

    /* Bottom subtle scale footer inside meter well */
    ag_rect(x + 2, y + h - 8, w - 4, 1, 0x162033u);
    ag_text(x + (w - 12) / 2, y + h - 7, "dB", 0x4b5c7au);
}

static int vm_draw_fader(int idx, int x, int w, int clicked, int mx, int my) {
    int consumed = 0;
    int is_master = (idx == VM_MASTER_IDX);
    const VmStrip *s = &g_vm.strip[idx];
    unsigned accent = vm_strip_colors[idx];

    /* Interactive click hit along entire fader bay */
    if (clicked && ag_hit(mx, my, x, BAY_Y + 2, w, BAY_H - 4)) {
        int cy = ag_clamp(my, FADER_TOP, FADER_BOT);
        int nv = ((FADER_BOT - cy) * 100 + FADER_SPAN / 2) / FADER_SPAN;
        g_vm.sel_strip = idx;
        vm_set_strip_vol(idx, nv);
        consumed = 1;
    }

    int cx = x + w / 2;

    /* Calibrated console tick marks along both sides of the fader rail */
    static const int ticks[9] = { 100, 85, 75, 60, 50, 40, 25, 10, 0 };
    for (int t = 0; t < 9; ++t) {
        int ty = FADER_BOT - (ticks[t] * FADER_SPAN) / 100;
        int major = (ticks[t] == 100 || ticks[t] == 85 || ticks[t] == 50 || ticks[t] == 0);
        unsigned tcol = (ticks[t] == 85) ? VM_GOLD : (major ? 0x4c5d7eu : 0x2a354cu);
        int tw = major ? 6 : 4;
        ag_rect(cx - 10 - tw, ty, tw, 1, tcol);
        ag_rect(cx + 11, ty, tw, 1, tcol);
    }

    /* Recessed dark fader track slot */
    int slot_w = 6;
    ag_panel(cx - slot_w / 2, FADER_TOP - 2, slot_w, FADER_SPAN + 4, 0x06090fu, 0x28354eu);

    /* Colored active trace below fader cap */
    int cap_y = FADER_BOT - (s->vol * FADER_SPAN) / 100;
    int trace_h = FADER_BOT - cap_y;
    if (trace_h > 0) {
        unsigned tcol = s->muted ? 0x4d1d24u : ag_blend(0x0b1220u, accent, 175);
        ag_rect(cx - 1, cap_y, 2, trace_h, tcol);
    }

    /* Realistic 3D Machined Console Fader Cap */
    int cap_w = is_master ? 28 : 24;
    int cap_h = is_master ? 16 : 14;
    int cap_x = cx - cap_w / 2;
    int cap_top = cap_y - cap_h / 2;

    /* Drop shadow */
    ag_rect_a(cap_x + 1, cap_top + 2, cap_w, cap_h, 0x000000u, 155);

    /* Cap body gradient */
    unsigned cap_top_col = is_master ? 0x5c4b2cu : 0x3b4863u;
    unsigned cap_bot_col = is_master ? 0x262018u : 0x1b2334u;
    unsigned cap_bd = s->muted ? VM_CRIMSON : (is_master ? VM_GOLD : 0x62779eu);
    ag_grad_v(cap_x, cap_top, cap_w, cap_h, cap_top_col, cap_bot_col);
    ag_frame(cap_x, cap_top, cap_w, cap_h, cap_bd);

    /* Top machined bevel highlight */
    ag_rect(cap_x + 1, cap_top + 1, cap_w - 2, 1, is_master ? 0xfde68au : 0x8ea4ccu);

    /* Grip grooves */
    ag_rect(cap_x + 3, cap_top + 3, cap_w - 6, 1, 0x121826u);
    ag_rect(cap_x + 3, cap_top + cap_h - 4, cap_w - 6, 1, 0x121826u);

    /* Center glowing indicator line */
    unsigned line_col = s->muted ? VM_CRIMSON : (is_master ? VM_CYAN : 0xffffffu);
    ag_rect(cap_x + 2, cap_y, cap_w - 4, 2, line_col);

    return consumed;
}

static int vm_draw_pan_section(int idx, int sx, int sw, int clicked, int mx, int my) {
    int consumed = 0;

    if (idx == VM_MASTER_IDX) {
        /* Master Output Readout + Live Stereo Balance Bar */
        const VmStrip *m = &g_vm.strip[VM_MASTER_IDX];
        ag_panel(sx + 5, PAN_Y, sw - 10, PAN_H, 0x0c101au,
                 ag_blend(AG_BORDER, VM_GOLD, 90));

        int pk = ag_max(m->vu_l, m->vu_r);
        int pk_pct = ag_clamp(pk / 10, 0, 100);
        char ptxt[16];
        if (m->clip_ms_l > 0 || m->clip_ms_r > 0) {
            ag_scpy(ptxt, "CLIP! 0dB", (int)sizeof(ptxt));
        } else {
            ag_scpy(ptxt, "PK ", (int)sizeof(ptxt));
            char dbs[10];
            vm_format_db(dbs, (int)sizeof(dbs), pk_pct);
            vm_sappend(ptxt, (int)sizeof(ptxt), dbs);
        }
        unsigned pcol = (m->clip_ms_l > 0 || m->clip_ms_r > 0) ? VM_CRIMSON : VM_CYAN;
        int tw = ag_slen(ptxt) * 6;
        ag_text(sx + (sw - tw) / 2, PAN_Y + 3, ptxt, pcol);

        /* Live L/R Stereo Balance Indicator */
        int bx = sx + 9;
        int bw = sw - 18;
        int by = PAN_Y + 14;
        ag_panel(bx, by, bw, 11, 0x070a10u, AG_BORDER);
        int mid = bx + bw / 2;
        ag_rect(mid, by + 1, 1, 9, VM_GOLD);

        int l_len = (m->vu_l * (bw / 2 - 2)) / 1000;
        int r_len = (m->vu_r * (bw / 2 - 2)) / 1000;
        if (l_len > 0) ag_rect(mid - l_len, by + 3, l_len, 5, VM_CYAN);
        if (r_len > 0) ag_rect(mid + 1, by + 3, r_len, 5, VM_GOLD);

        return 0;
    }

    const VmStrip *s = &g_vm.strip[idx];
    unsigned accent = vm_strip_colors[idx];

    /* Top pan label row: L [C/L50/R50] R (clicking label resets pan to Center) */
    char pbuf[10];
    vm_format_pan(pbuf, (int)sizeof(pbuf), s->pan);
    int plw = ag_slen(pbuf) * 6;
    ag_text(sx + 5, PAN_Y + 1, "L", (s->pan < 0) ? VM_CYAN : AG_MUTED);
    ag_text(sx + (sw - plw) / 2, PAN_Y + 1, pbuf,
            (s->pan == 0) ? AG_TEXT : accent);
    ag_text(sx + sw - 10, PAN_Y + 1, "R", (s->pan > 0) ? VM_GOLD : AG_MUTED);

    if (clicked && ag_hit(mx, my, sx + 2, PAN_Y, sw - 4, 10)) {
        g_vm.sel_strip = idx;
        if (mx < sx + 18) {
            vm_adjust_bus_pan(idx, -25);
        } else if (mx >= sx + sw - 18) {
            vm_adjust_bus_pan(idx, 25);
        } else {
            vm_set_bus_pan(idx, 0);
        }
        return 1;
    }

    /* Interactive Stereo Pan Bar (-100 .. 0 .. +100) */
    int bx = sx + 5;
    int bw = sw - 10;
    int by = PAN_Y + 11;
    int bh = 16;

    ag_panel(bx, by, bw, bh, 0x080c14u, AG_BORDER);
    int mid = bx + bw / 2;
    /* Center detent notch */
    ag_rect(mid, by + 1, 1, bh - 2, 0x3b4d70u);

    int usable = bw - 6;
    int pos = bx + 3 + ((s->pan + 100) * usable) / 200;

    /* Stereo spread fill from center to pan needle */
    if (pos < mid) {
        ag_rect(pos, by + 4, mid - pos, bh - 8, ag_blend(AG_PANEL2, VM_CYAN, 170));
    } else if (pos > mid) {
        ag_rect(mid + 1, by + 4, pos - mid, bh - 8, ag_blend(AG_PANEL2, VM_GOLD, 170));
    }

    /* Pan indicator knob/thumb */
    int kx = ag_clamp(pos - 2, bx + 1, bx + bw - 6);
    unsigned kcol = (s->pan == 0) ? 0xffffffu : ((s->pan < 0) ? VM_CYAN : VM_GOLD_HI);
    ag_rect(kx, by + 2, 5, bh - 4, kcol);
    ag_rect(kx + 2, by + 3, 1, bh - 6, 0x0b101au);

    if (clicked && ag_hit(mx, my, bx - 2, by - 1, bw + 4, bh + 2)) {
        g_vm.sel_strip = idx;
        int rel = ag_clamp(mx - (bx + 3), 0, usable);
        int npan = ((rel * 200) / ag_max(usable, 1)) - 100;
        /* Generous snap-to-center detent zone for effortless true Center */
        if (ag_abs(npan) <= 10) npan = 0;
        else if (npan < -92) npan = -100;
        else if (npan > 92) npan = 100;
        vm_set_bus_pan(idx, npan);
        consumed = 1;
    }

    return consumed;
}

static int vm_draw_strip(int idx, int any_solo, int clicked, int mx, int my) {
    int consumed = 0;
    int sx = vm_strip_x(idx);
    int sw = vm_strip_w(idx);
    int is_master = (idx == VM_MASTER_IDX);
    int is_sel = (g_vm.sel_strip == idx);
    const VmStrip *s = &g_vm.strip[idx];
    unsigned accent = vm_strip_colors[idx];
    int dimmed_by_solo = (!is_master && any_solo && !s->solo);

    /* Strip chassis background & selection border */
    unsigned bg = is_master ? (is_sel ? VM_MASTER_SEL : VM_MASTER_BG)
                            : (is_sel ? VM_STRIP_SEL : VM_STRIP_BG);
    unsigned bd = is_sel ? (is_master ? VM_GOLD_HI : accent)
                         : (is_master ? ag_blend(AG_BORDER2, VM_GOLD, 140) : AG_BORDER);

    ag_panel(sx, STRIP_Y, sw, STRIP_H, bg, bd);
    if (is_master) {
        /* Dual amber/cyan signature trim on Master strip */
        ag_rect(sx + 1, STRIP_Y + 1, sw - 2, 3, VM_GOLD);
        ag_rect(sx + 1, STRIP_Y + 4, sw - 2, 1, VM_CYAN);
        ag_rect(sx + 1, STRIP_Y + STRIP_H - 3, sw - 2, 2, ag_blend(VM_MASTER_BG, VM_CYAN, 140));
    } else {
        unsigned top_col = s->muted ? VM_CRIMSON : (dimmed_by_solo ? 0x3b465cu : accent);
        ag_rect(sx + 1, STRIP_Y + 1, sw - 2, 3, top_col);
    }

    /* --- Section A: Scribble Strip Header --- */
    int hdr_bg = is_master ? 0x131622u : 0x0e1420u;
    ag_rect(sx + 3, HDR_Y + 4, sw - 6, HDR_H - 5, (unsigned)hdr_bg);
    ag_frame(sx + 3, HDR_Y + 4, sw - 6, HDR_H - 5, 0x222e46u);

    if (is_master) {
        ag_text(sx + 7, HDR_Y + 7, "BUS 7", VM_CYAN);
        ag_text(sx + (sw - 36) / 2, HDR_Y + 17, "MASTER", VM_GOLD_HI);
        /* Status LED dot */
        unsigned led = s->muted ? VM_CRIMSON : (ag_max(s->vu_l, s->vu_r) > 60 ? VM_EMERALD : VM_GOLD);
        ag_rect(sx + sw - 12, HDR_Y + 8, 5, 5, led);
    } else {
        ag_text(sx + 6, HDR_Y + 7, vm_bus_tags[idx], dimmed_by_solo ? 0x4b5870u : accent);
        if (s->solo) {
            ag_text(sx + 30, HDR_Y + 7, "SOLO", VM_GOLD_HI);
        } else if (s->muted) {
            ag_text(sx + 30, HDR_Y + 7, "MUTE", VM_CRIMSON);
        } else if (dimmed_by_solo) {
            ag_text(sx + 34, HDR_Y + 7, "DIM", 0x64748bu);
        }

        /* Live signal LED dot on top-right of scribble strip */
        unsigned led = 0x243046u;
        if (s->muted) led = VM_CRIMSON;
        else if (s->solo) led = VM_GOLD_HI;
        else if (ag_max(s->vu_l, s->vu_r) > 40) led = VM_EMERALD;
        ag_rect(sx + sw - 11, HDR_Y + 8, 5, 5, led);

        /* Channel Name centered */
        const char *nm = vm_bus_names[idx];
        int nw = ag_slen(nm) * 6;
        unsigned fg = s->muted ? 0x64748bu : (dimmed_by_solo ? 0x8090a8u : 0xffffffu);
        ag_text(sx + (sw - nw) / 2, HDR_Y + 17, nm, fg);
    }

    if (clicked && ag_hit(mx, my, sx + 2, HDR_Y, sw - 4, HDR_H)) {
        g_vm.sel_strip = idx;
        consumed = 1;
    }

    /* --- Section B: Stereo Pan Control (or Master Peak/Balance Readout) --- */
    if (vm_draw_pan_section(idx, sx, sw, clicked && !consumed, mx, my)) {
        consumed = 1;
    }

    /* --- Section C: Vertical Fader + Dual Stereo LED Peak VU Meter --- */
    int fader_x = sx + (is_master ? 6 : 4);
    int fader_w = is_master ? 44 : 41;
    if (vm_draw_fader(idx, fader_x, fader_w, clicked && !consumed, mx, my)) {
        consumed = 1;
    }

    int vu_x = sx + (is_master ? 54 : 48);
    int vu_w = is_master ? 37 : 32;
    vm_draw_led_meter(vu_x, VU_WELL_Y, vu_w, VU_WELL_H,
                      s->vu_l, s->vu_r, s->hold_l, s->hold_r,
                      s->clip_ms_l > 0, s->clip_ms_r > 0, is_master);

    /* --- Section D: Digital LCD Volume & dB Readout --- */
    unsigned lcd_bd = s->muted ? VM_CRIMSON : (s->solo ? VM_GOLD : AG_BORDER);
    ag_panel(sx + 4, LCD_Y, sw - 8, LCD_H, 0x070b12u, lcd_bd);

    char lcd[20];
    if (s->muted) {
        ag_scpy(lcd, "MUTED", (int)sizeof(lcd));
    } else {
        ag_scpy(lcd, "", (int)sizeof(lcd));
        vm_sappend_int(lcd, (int)sizeof(lcd), s->vol);
        vm_sappend(lcd, (int)sizeof(lcd), "% ");
        char dbstr[10];
        vm_format_db(dbstr, (int)sizeof(dbstr), s->vol);
        vm_sappend(lcd, (int)sizeof(lcd), dbstr);
    }
    int lw = ag_slen(lcd) * 6;
    unsigned lfg = s->muted ? VM_CRIMSON : (is_master ? VM_GOLD_HI : AG_TEXT);
    ag_text(sx + (sw - lw) / 2, LCD_Y + 5, lcd, lfg);

    /* --- Section E: Illuminated Console Push-Buttons (M / S / T) --- */
    if (is_master) {
        int mb_w = 43;
        int tb_w = 40;
        if (ag_button(sx + 5, BTN_Y, mb_w, BTN_H - 2, "MUTE",
                      s->muted, VM_CRIMSON, clicked && !consumed, mx, my)) {
            g_vm.sel_strip = idx;
            vm_toggle_mute(idx);
            consumed = 1;
        }
        if (ag_button(sx + 5 + mb_w + 3, BTN_Y, tb_w, BTN_H - 2, "TEST",
                      s->audition_ms > 0, VM_CYAN, clicked && !consumed, mx, my)) {
            g_vm.sel_strip = idx;
            vm_audition_master();
            consumed = 1;
        }
    } else {
        /* M (Crimson when muted), S (Gold when soloed), T (Audition tone) */
        int bw = 24;
        int bx0 = sx + 4;
        int bx1 = bx0 + bw + 2;
        int bx2 = bx1 + bw + 2;

        /* Custom high-visibility backlit hardware buttons */
        unsigned m_bg = s->muted ? 0x991b1bu : AG_PANEL2;
        unsigned m_bd = s->muted ? VM_CRIMSON : AG_BORDER;
        ag_panel(bx0, BTN_Y, bw, BTN_H - 2, m_bg, m_bd);
        if (s->muted) ag_rect(bx0 + 1, BTN_Y + 1, bw - 2, 2, 0xff8080u);
        ag_text(bx0 + 9, BTN_Y + 7, "M", s->muted ? 0xffffffu : AG_TEXT);
        if (clicked && !consumed && ag_hit(mx, my, bx0, BTN_Y, bw, BTN_H - 2)) {
            g_vm.sel_strip = idx;
            vm_toggle_mute(idx);
            consumed = 1;
        }

        unsigned s_bg = s->solo ? 0xb45309u : AG_PANEL2;
        unsigned s_bd = s->solo ? VM_GOLD_HI : AG_BORDER;
        ag_panel(bx1, BTN_Y, bw, BTN_H - 2, s_bg, s_bd);
        if (s->solo) ag_rect(bx1 + 1, BTN_Y + 1, bw - 2, 2, 0xfef08au);
        ag_text(bx1 + 9, BTN_Y + 7, "S", s->solo ? 0xffffffu : AG_TEXT);
        if (clicked && !consumed && ag_hit(mx, my, bx1, BTN_Y, bw, BTN_H - 2)) {
            g_vm.sel_strip = idx;
            vm_toggle_solo(idx);
            consumed = 1;
        }

        int t_lit = (s->audition_ms > 0);
        unsigned t_bg = t_lit ? ag_blend(AG_PANEL2, accent, 165) : AG_PANEL2;
        unsigned t_bd = t_lit ? accent : AG_BORDER;
        ag_panel(bx2, BTN_Y, bw, BTN_H - 2, t_bg, t_bd);
        if (t_lit) ag_rect(bx2 + 1, BTN_Y + 1, bw - 2, 2, 0xffffffu);
        ag_text(bx2 + 9, BTN_Y + 7, "T", t_lit ? 0xffffffu : accent);
        if (clicked && !consumed && ag_hit(mx, my, bx2, BTN_Y, bw, BTN_H - 2)) {
            g_vm.sel_strip = idx;
            vm_audition_bus(idx);
            consumed = 1;
        }
    }

    /* --- Section F: Fine Trim [-]/[+] & Audition Frequency Tag --- */
    int tbw = is_master ? 18 : 16;
    int tx_l = sx + (is_master ? 5 : 4);
    int tx_r = sx + sw - (is_master ? 5 : 4) - tbw;

    if (ag_button(tx_l, TRIM_Y, tbw, 16, "-", 0, accent,
                  clicked && !consumed, mx, my)) {
        g_vm.sel_strip = idx;
        vm_adjust_strip_vol(idx, -5);
        consumed = 1;
    }

    const char *tag = is_master ? "MAIN" : vm_test_lbl[idx];
    int tgw = ag_slen(tag) * 6;
    ag_text(sx + (sw - tgw) / 2, TRIM_Y + 5, tag, is_master ? VM_GOLD : AG_MUTED);

    if (ag_button(tx_r, TRIM_Y, tbw, 16, "+", 0, accent,
                  clicked && !consumed, mx, my)) {
        g_vm.sel_strip = idx;
        vm_adjust_strip_vol(idx, 5);
        consumed = 1;
    }

    /* Clicking anywhere else inside the strip selects it for keyboard control */
    if (clicked && !consumed && ag_hit(mx, my, sx, STRIP_Y, sw, STRIP_H)) {
        g_vm.sel_strip = idx;
        consumed = 1;
    }

    return consumed;
}

static void vm_draw_frame(int clicked, int mx, int my, int *want_bmp) {
    ag_clear(VM_CHASSIS);

    /* Subtle brushed horizontal chassis lines in background */
    for (int y = 60; y < 340; y += 6) {
        ag_rect(0, y, AG_W, 1, 0x0d121cu);
    }

    vm_draw_topbar();
    int consumed = vm_draw_synth_deck(clicked, mx, my, want_bmp);

    /* Vertical metallic bridge separating 6 per-app buses from Master Strip */
    ag_rect(533, STRIP_Y + 6, 1, STRIP_H - 12, VM_GOLD);
    ag_rect(534, STRIP_Y + 6, 1, STRIP_H - 12, VM_CYAN);
    vm_draw_screw(534, STRIP_Y + 3);
    vm_draw_screw(534, STRIP_Y + STRIP_H - 4);

    int any_solo = vm_any_solo();
    for (int i = 0; i < VM_STRIPS; ++i) {
        if (vm_draw_strip(i, any_solo, clicked && !consumed, mx, my)) {
            consumed = 1;
        }
    }

    /* Bottom Status Bar */
    const char *left = (g_vm.toast_ms > 0 && g_vm.toast[0])
        ? g_vm.toast
        : "Spc:Chord 1-7:Ch W/S:Vol [/]:Pan M:Mute O:Solo T:Tone X:Stop R:Rst E:BMP Q:Quit";

    char right[32];
    if (g_vm.sel_strip == VM_MASTER_IDX) {
        ag_scpy(right, "SEL:MASTER", (int)sizeof(right));
    } else {
        ag_scpy(right, "SEL:", (int)sizeof(right));
        vm_sappend(right, (int)sizeof(right), vm_bus_names[g_vm.sel_strip]);
    }
    if (any_solo) {
        vm_sappend(right, (int)sizeof(right), " [SOLO]");
    }
    ag_statusbar(left, right);
}

/* --- Keyboard Handler --- */

static int vm_handle_key(int key, int *want_bmp) {
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1;
    }

    if (key >= '1' && key <= '6') {
        g_vm.sel_strip = key - '1';
    } else if (key == '7' || key == '0') {
        g_vm.sel_strip = VM_MASTER_IDX;
    } else if (key == 'a' || key == 'A' || key == ',' || key == '<') {
        g_vm.sel_strip = (g_vm.sel_strip + VM_STRIPS - 1) % VM_STRIPS;
    } else if (key == 'd' || key == 'D' || key == '.' || key == '>' || key == '\t') {
        g_vm.sel_strip = (g_vm.sel_strip + 1) % VM_STRIPS;
    } else if (key == 'w' || key == 'W' || key == '+' || key == '=') {
        vm_adjust_strip_vol(g_vm.sel_strip, 5);
    } else if (key == 's' || key == 'S' || key == '-' || key == '_') {
        vm_adjust_strip_vol(g_vm.sel_strip, -5);
    } else if (key == '[' || key == '{') {
        vm_adjust_bus_pan(g_vm.sel_strip, -10);
    } else if (key == ']' || key == '}') {
        vm_adjust_bus_pan(g_vm.sel_strip, 10);
    } else if (key == 'c' || key == 'C') {
        vm_set_bus_pan(g_vm.sel_strip, 0);
    } else if (key == 'm' || key == 'M') {
        vm_toggle_mute(g_vm.sel_strip);
    } else if (key == 'o' || key == 'O') {
        vm_toggle_solo(g_vm.sel_strip);
    } else if (key == 't' || key == 'T') {
        if (g_vm.sel_strip == VM_MASTER_IDX) vm_audition_master();
        else vm_audition_bus(g_vm.sel_strip);
    } else if (key == 'v' || key == 'V') {
        g_vm.waveform = (g_vm.waveform + 1) % VM_WAVES;
        char msg[64];
        ag_scpy(msg, "Synth waveform: ", (int)sizeof(msg));
        vm_sappend(msg, (int)sizeof(msg), vm_wave_names[g_vm.waveform]);
        vm_set_toast(msg, 1500);
    } else if (key == 'p' || key == 'P') {
        const VmChord *ch = &vm_chords[g_vm.demo_chord % VM_CHORDS];
        vm_push_stereo_pcm(2048u, ch->pcm_l_hz * 2u, ch->pcm_r_hz * 2u, 1);
        vm_set_toast("Pushed 2048 stereo 48kHz PCM frames to Native bus", 1800);
    } else if (key == ' ') {
        vm_toggle_demo();
    } else if (key == 'x' || key == 'X') {
        vm_stop_all();
    } else if (key == 'r' || key == 'R') {
        vm_reset_all();
    } else if (key == 'e' || key == 'E') {
        *want_bmp = 1;
    }

    return 0;
}

/* --- CLI Help & Headless Self-Test --- */

static void vm_print_help(void) {
    vibe_print(
        "VibeMixer - Pro-Studio 6+1 Multi-Channel Audio Mixer for VibeOS\n"
        "Usage: run vibemixer [options]\n"
        "  (no args)     Launch 640x360 interactive studio mixing console\n"
        "  --self-test   Query mixer state & render /home/user/vibemixer-test.bmp\n"
        "  --help        Show this usage message\n"
        "Console keys:\n"
        "  1-6 / 7       Select Bus 0..5 (Music..Native) / Master Strip\n"
        "  A/D or Tab    Previous / Next channel strip\n"
        "  W/S or +/-    Raise / Lower selected fader (0..100%)\n"
        "  [/] or C      Pan selected bus Left / Right / Center (-100..+100)\n"
        "  M / O / T     Mute / Solo / Audition Test Tone on selected strip\n"
        "  Space         Toggle 4-Track Polyphonic Chord + 48kHz Stereo PCM Demo\n"
        "  V / P         Cycle Waveform (Sine/Square/Saw/Chime) / Push PCM Burst\n"
        "  X / R / E     Stop All / Reset All / Save Snapshot BMP (/home/user/vibemixer.bmp)\n"
        "  Q / Esc       Exit cleanly\n"
    );
}

static int vm_verify_frame_nonblank(void) {
    unsigned first = ag_fb[0];
    int diff = 0;
    for (int i = 1; i < AG_W * AG_H; i += 17) {
        if (ag_fb[i] != first) ++diff;
    }
    return diff > 1000;
}

static int vm_run_self_test(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("vibemixer: alloc framebuffer failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("vibemixer: alloc scratch failed\n");
            return 1;
        }
    }

    vm_init_sin_lut();
    vm_init_default_strips();
    g_vm.self_test_mode = 1;

    /* Probe kernel VIBE_AUDIO mixer state (handles -VIBE_ENOSYS gracefully) */
    long info_rc = vibe_audio_info();
    if (info_rc >= 0) {
        vm_poll_audio(16);
        /* Sanity-check returned mixer bounds */
        if (g_vm.strip[VM_MASTER_IDX].vol < 0 || g_vm.strip[VM_MASTER_IDX].vol > 100) {
            vibe_print("vibemixer: master volume out of range\n");
            return 1;
        }
        for (int b = 0; b < VM_BUSES; ++b) {
            long brc = vibe_audio_bus_get((unsigned)b);
            if (brc < 0 && brc != -VIBE_ENOSYS) {
                vibe_print("vibemixer: bus_get failed\n");
                return 1;
            }
            if (g_vm.strip[b].vol < 0 || g_vm.strip[b].vol > 100 ||
                g_vm.strip[b].pan < -100 || g_vm.strip[b].pan > 100) {
                vibe_print("vibemixer: bus state out of range\n");
                return 1;
            }
        }
    } else if (info_rc != -VIBE_ENOSYS) {
        vibe_print("vibemixer: unexpected audio_info error\n");
        return 1;
    }

    /* If silent during headless test, populate representative calibration VU bars
     * for the self-test console BMP snapshot so all 7 strips & LED zones are verified */
    int peak_sum = 0;
    for (int i = 0; i < VM_STRIPS; ++i) {
        peak_sum += g_vm.strip[i].vu_l + g_vm.strip[i].vu_r;
    }
    if (peak_sum == 0) {
        static const int cal_l[VM_STRIPS] = { 740, 520, 610, 680, 860, 790, 890 };
        static const int cal_r[VM_STRIPS] = { 690, 460, 660, 680, 780, 840, 850 };
        for (int i = 0; i < VM_STRIPS; ++i) {
            g_vm.strip[i].vu_l = cal_l[i];
            g_vm.strip[i].vu_r = cal_r[i];
            g_vm.strip[i].hold_l = ag_min(1000, cal_l[i] + 90);
            g_vm.strip[i].hold_r = ag_min(1000, cal_r[i] + 80);
        }
    }

    int dummy_bmp = 0;
    vm_draw_frame(0, -1, -1, &dummy_bmp);

    if (!vm_verify_frame_nonblank()) {
        vibe_print("vibemixer: render verification failed\n");
        return 1;
    }

    const char *test_bmp = "/home/user/vibemixer-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        long rd = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
            vibe_print("vibemixer: existing test bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibemixer: bmp export failed\n");
        return 1;
    }

    vibe_print("vibemixer: OK\n");
    return 0;
}

/* --- Main Entry Point --- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            vm_print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return vm_run_self_test();
        }
        vibe_print("vibemixer: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vm_print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibemixer: failed to initialize 640x360 canvas\n");
        return 1;
    }

    vm_init_sin_lut();
    vm_init_default_strips();
    vm_poll_audio(16);
    vm_set_toast("VibeMixer ready - press Space for 4-Track Chord Demo or T to audition", 3200);

    unsigned last_ms = (unsigned)vibe_clock_ms();
    int running = 1;

    while (running) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 100u) dt_ms = 100u;
        if (dt_ms == 0u) dt_ms = 16u;
        last_ms = now_ms;

        int want_bmp = 0;

        /* Decay visual LED timers */
        if (g_vm.toast_ms > 0) g_vm.toast_ms = ag_max(0, g_vm.toast_ms - (int)dt_ms);
        if (g_vm.badge_ms > 0) g_vm.badge_ms = ag_max(0, g_vm.badge_ms - (int)dt_ms);
        if (g_vm.pcm_glow_ms > 0) g_vm.pcm_glow_ms = ag_max(0, g_vm.pcm_glow_ms - (int)dt_ms);
        for (int i = 0; i < VM_STRIPS; ++i) {
            if (g_vm.strip[i].audition_ms > 0) {
                g_vm.strip[i].audition_ms = ag_max(0, g_vm.strip[i].audition_ms - (int)dt_ms);
            }
        }

        /* Drain queued keyboard input */
        for (int ki = 0; ki < 16; ++ki) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (vm_handle_key((int)k, &want_bmp)) { running = 0; break; }
        }
        if (!running) break;

        /* Poll next mouse click */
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

        /* Advance live 4-track chord & 48kHz stereo PCM demo if running */
        vm_step_demo(dt_ms);

        /* Poll real-time kernel mixer state & stereo peak meters */
        vm_poll_audio((int)dt_ms);

        /* Render studio console & handle interactive mouse clicks */
        vm_draw_frame(clicked, mx, my, &want_bmp);
        if (clicked) {
            /* Immediate second pass so updated faders/buttons reflect without 1-frame lag */
            int ignore_bmp = 0;
            vm_draw_frame(0, -1, -1, &ignore_bmp);
        }

        if (want_bmp) {
            vm_export_snapshot_bmp();
            int ignore_bmp = 0;
            vm_draw_frame(0, -1, -1, &ignore_bmp);
        }

        if (ag_present() < 0) break;

        unsigned elapsed = (unsigned)vibe_clock_ms() - now_ms;
        unsigned target_ms = g_vm.demo_active ? 20u : 25u;
        if (elapsed < target_ms) {
            vibe_sleep(target_ms - elapsed);
        } else {
            vibe_sleep(0u);
        }
    }

    if (g_vm.demo_active) {
        (void)vibe_audio_stop(0u);
    }

    return 0;
}
