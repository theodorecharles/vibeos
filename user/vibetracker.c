/* VibeTracker — 4-Channel Retro Chiptune Music Tracker DAW for VibeOS.
 * Native freestanding x86-64 ELF64 graphical studio application (640x360).
 *
 * Features:
 *  - 32-row (00..1F) x 4-channel scrolling pattern table:
 *      CH1 Pulse 25% | CH2 Saw Lead | CH3 Triangle Bass | CH4 Noise/Kick Drums
 *  - Real tracker effects: ARP (50Hz chiptune arpeggio / drum flam),
 *    VIB (ag_sin256 LFO vibrato), CUT (staccato / note-off cut).
 *  - 3 musical built-in chiptune songs:
 *      1: VibeOS Boot Theme   2: Neon Cyber Run   3: 8-Bit Boss Battle
 *  - Pure integer 4-channel chiptune DSP synthesizer (11025 Hz / 8000 Hz,
 *    <= 65492 samples) with live oscilloscope & 4-channel animated VU meters.
 *  - Real VibeFS file I/O: Save/Load .trk pattern files (/home/user/song.trk)
 *    and Render 8-bit mono PCM WAV (/home/user/tracker.wav). */

#include "vibe_util.h"
#include "art_gfx.h"

#define VT_ROWS          32
#define VT_CHANS         4
#define VT_SONGS         3
#define VT_VIS_ROWS      14
#define VT_BPM_MIN       80
#define VT_BPM_MAX       180
#define VT_RATE_HI       11025u
#define VT_RATE_LO       8000u
#define VT_MAX_SAMPLES   65492u /* 65536 - 44 byte WAV header */
#define VT_VU_SLICES     128    /* 4 slices per row across 32 rows */
#define VT_MEL_NOTES     60     /* C-2 (1) .. B-6 (60) */
#define VT_DRUM_NOTES    6      /* KIK, SNR, HAT, OHH, TOM, ZAP */

enum {
    CH_PULSE = 0,
    CH_SAW   = 1,
    CH_TRI   = 2,
    CH_DRUM  = 3
};

enum {
    FX_NONE = 0,
    FX_ARP  = 1,
    FX_VIB  = 2,
    FX_CUT  = 3,
    FX_COUNT = 4
};

/* Note numbers: 0 = empty, 1..60 = C-2..B-6 */
#define N_OFF  0
#define N_C2   1
#define N_CS2  2
#define N_D2   3
#define N_DS2  4
#define N_E2   5
#define N_F2   6
#define N_FS2  7
#define N_G2   8
#define N_GS2  9
#define N_A2   10
#define N_AS2  11
#define N_B2   12
#define N_C3   13
#define N_CS3  14
#define N_D3   15
#define N_DS3  16
#define N_E3   17
#define N_F3   18
#define N_FS3  19
#define N_G3   20
#define N_GS3  21
#define N_A3   22
#define N_AS3  23
#define N_B3   24
#define N_C4   25
#define N_CS4  26
#define N_D4   27
#define N_DS4  28
#define N_E4   29
#define N_F4   30
#define N_FS4  31
#define N_G4   32
#define N_GS4  33
#define N_A4   34
#define N_AS4  35
#define N_B4   36
#define N_C5   37
#define N_CS5  38
#define N_D5   39
#define N_DS5  40
#define N_E5   41
#define N_F5   42
#define N_FS5  43
#define N_G5   44
#define N_GS5  45
#define N_A5   46
#define N_AS5  47
#define N_B5   48
#define N_C6   49
#define N_CS6  50
#define N_D6   51

/* Drum note identifiers on CH4 */
#define D_KIK  1
#define D_SNR  2
#define D_HAT  3
#define D_OHH  4
#define D_TOM  5
#define D_ZAP  6

/* 640x360 Studio Layout Constants */
#define SCOPE_X      8
#define SCOPE_Y      26
#define SCOPE_W      398
#define SCOPE_H      70

#define VU_X         410
#define VU_Y         26
#define VU_W         222
#define VU_H         70

#define CTRL_X       8
#define CTRL_Y       98
#define CTRL_W       624
#define CTRL_H       47

#define PAT_X        8
#define PAT_Y        147
#define PAT_W        624
#define PAT_H        193

#define CH_HDR_Y     150
#define CH_HDR_H     19
#define SUB_HDR_Y    170
#define SUB_HDR_H    10
#define GRID_Y0      182
#define GRID_ROW_H   11

#define HEX_COL_X    12
#define HEX_COL_W    28
#define CH_COL_X0    42
#define CH_COL_W     143
#define CH_COL_STEP  145
#define SB_X         622
#define SB_W         8
#define SB_H         (VT_VIS_ROWS * GRID_ROW_H)

/* Equal-temperament frequencies * 16 (Hz * 16) for C-2..B-6 (A4 = 440 Hz) */
static const unsigned vt_freq_x16[VT_MEL_NOTES] = {
    /* Octave 2: C-2 .. B-2 */
    1047u, 1109u, 1175u, 1245u, 1319u, 1397u, 1480u, 1568u, 1661u, 1760u, 1865u, 1976u,
    /* Octave 3: C-3 .. B-3 */
    2093u, 2217u, 2349u, 2489u, 2637u, 2794u, 2960u, 3136u, 3322u, 3520u, 3729u, 3951u,
    /* Octave 4: C-4 .. B-4 */
    4186u, 4435u, 4699u, 4978u, 5274u, 5588u, 5920u, 6272u, 6645u, 7040u, 7459u, 7902u,
    /* Octave 5: C-5 .. B-5 */
    8372u, 8870u, 9397u, 9956u, 10548u, 11175u, 11840u, 12544u, 13290u, 14080u, 14917u, 15804u,
    /* Octave 6: C-6 .. B-6 */
    16744u, 17740u, 18795u, 19912u, 21096u, 22351u, 23680u, 25088u, 26580u, 28160u, 29834u, 31609u
};

static const char *const vt_semi_str[12] = {
    "C-", "C#", "D-", "D#", "E-", "F-", "F#", "G-", "G#", "A-", "A#", "B-"
};

static const char *const vt_drum_names[VT_DRUM_NOTES + 1] = {
    "---", "KIK", "SNR", "HAT", "OHH", "TOM", "ZAP"
};

static const char *const vt_fx_names[FX_COUNT] = {
    "---", "ARP", "VIB", "CUT"
};

static const unsigned vt_fx_colors[FX_COUNT] = {
    0x4b5b78u, /* ---: Slate */
    0x67e8f9u, /* ARP: Bright Cyan */
    0xd8b4feu, /* VIB: Bright Violet */
    0xfb7185u  /* CUT: Coral Rose */
};

static const unsigned vt_ch_colors[VT_CHANS] = {
    0x38bdf8u, /* CH1 Pulse 25%: Cyan */
    0xc084fcu, /* CH2 Saw Lead:  Violet */
    0x22c55eu, /* CH3 Tri Bass:  Emerald */
    0xf59e0bu  /* CH4 Drums:     Amber */
};

static const char *const vt_ch_headers[VT_CHANS] = {
    "CH1 PULSE 25%", "CH2 SAW LEAD", "CH3 TRI BASS", "CH4 NOISE/KICK"
};

static const char *const vt_ch_short[VT_CHANS] = {
    "CH1 PLS", "CH2 SAW", "CH3 TRI", "CH4 DRM"
};

static const char *const vt_song_titles[VT_SONGS] = {
    "VibeOS Boot Theme",
    "Neon Cyber Run",
    "8-Bit Boss Battle"
};

typedef struct {
    unsigned char note;  /* 0=empty, 1..60 melodic or 1..6 drum */
    unsigned char inst;  /* 0=none, 1..4 channel instrument */
    unsigned char fx;    /* FX_NONE..FX_CUT */
    unsigned char param; /* ARP intervals (hi/lo nibble), e.g. 0x47 maj / 0x37 min */
} VtCell;

typedef struct {
    VtCell grid[VT_ROWS][VT_CHANS];
    unsigned char mute[VT_CHANS];
    int bpm;
    unsigned sample_rate;
    int song_idx;
    char title[40];

    int playing;
    int follow;
    int sel_row;
    int sel_ch;
    int scroll_row;
    unsigned char brush_note[VT_CHANS];

    unsigned samples_per_row;
    unsigned total_samples;
    unsigned play_sample;
    unsigned play_frac;

    int ch_vu[VT_CHANS];
    int ch_peak[VT_CHANS];
    unsigned char vu_map[VT_CHANS][VT_VU_SLICES];

    int dirty_synth;
    char last_trk_path[64];
    char status_msg[96];
    char top_badge[24];
    unsigned badge_until_ms;
} VibeTracker;

static VibeTracker g_vt;
static int *g_mix_buf = (int *)0;
static unsigned char *g_pcm_buf = (unsigned char *)0;

/* --- Freestanding String & Formatting Helpers --- */

static void vt_str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void vt_str_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vt_str_append(dst, cap, tmp);
}

static void vt_hex2(char out[3], unsigned val) {
    static const char hx[] = "0123456789ABCDEF";
    out[0] = hx[(val >> 4) & 15u];
    out[1] = hx[val & 15u];
    out[2] = 0;
}

static void vt_dec2(char out[3], unsigned val) {
    if (val > 99u) val = 99u;
    out[0] = (char)('0' + (val / 10u));
    out[1] = (char)('0' + (val % 10u));
    out[2] = 0;
}

static void vt_note_str(int ch, unsigned char note, char out[4]) {
    if (note == 0) {
        out[0] = '-'; out[1] = '-'; out[2] = '-'; out[3] = 0;
        return;
    }
    if (ch == CH_DRUM) {
        if (note > VT_DRUM_NOTES) note = 1;
        const char *dn = vt_drum_names[note];
        out[0] = dn[0]; out[1] = dn[1]; out[2] = dn[2]; out[3] = 0;
        return;
    }
    if (note > VT_MEL_NOTES) note = VT_MEL_NOTES;
    int idx = (int)note - 1;
    int semi = idx % 12;
    int oct = 2 + idx / 12;
    out[0] = vt_semi_str[semi][0];
    out[1] = vt_semi_str[semi][1];
    out[2] = (char)('0' + oct);
    out[3] = 0;
}

static int vt_hex_digit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    return -1;
}

/* --- Pattern Editing Helpers --- */

static void vt_clear_grid(void) {
    for (int r = 0; r < VT_ROWS; ++r) {
        for (int c = 0; c < VT_CHANS; ++c) {
            g_vt.grid[r][c].note = 0;
            g_vt.grid[r][c].inst = 0;
            g_vt.grid[r][c].fx = FX_NONE;
            g_vt.grid[r][c].param = 0;
        }
    }
    g_vt.dirty_synth = 1;
}

static void vt_set(int r, int ch, unsigned char note, unsigned char fx, unsigned char param) {
    if (r < 0 || r >= VT_ROWS || ch < 0 || ch >= VT_CHANS) return;
    VtCell *cell = &g_vt.grid[r][ch];
    cell->note = note;
    cell->inst = note ? (unsigned char)(ch + 1) : 0;
    cell->fx = fx;
    cell->param = param;
}

static void vt_ensure_sel_visible(void) {
    if (g_vt.sel_row < g_vt.scroll_row) {
        g_vt.scroll_row = g_vt.sel_row;
    } else if (g_vt.sel_row >= g_vt.scroll_row + VT_VIS_ROWS) {
        g_vt.scroll_row = g_vt.sel_row - VT_VIS_ROWS + 1;
    }
    g_vt.scroll_row = ag_clamp(g_vt.scroll_row, 0, VT_ROWS - VT_VIS_ROWS);
}

/* --- 3 Built-In Musical Chiptune Songs --- */

static void vt_load_song(int idx) {
    idx = ag_clamp(idx, 0, VT_SONGS - 1);
    vt_clear_grid();
    for (int c = 0; c < VT_CHANS; ++c) g_vt.mute[c] = 0;
    g_vt.song_idx = idx;
    ag_scpy(g_vt.title, vt_song_titles[idx], (int)sizeof(g_vt.title));

    if (idx == 0) {
        /* Song 1: VibeOS Boot Theme (128 BPM, C Major uplifting retro fanfare) */
        g_vt.bpm = 128;

        /* CH1: Pulse 25% bright boot chime & melodic arpeggios */
        vt_set(0,  CH_PULSE, N_C5, FX_ARP, 0x47);
        vt_set(2,  CH_PULSE, N_E5, FX_NONE, 0);
        vt_set(4,  CH_PULSE, N_G5, FX_VIB, 0);
        vt_set(6,  CH_PULSE, N_C6, FX_ARP, 0x47);
        vt_set(8,  CH_PULSE, N_A5, FX_VIB, 0);
        vt_set(10, CH_PULSE, N_G5, FX_NONE, 0);
        vt_set(12, CH_PULSE, N_E5, FX_ARP, 0x37);
        vt_set(14, CH_PULSE, N_C5, FX_CUT, 0);
        vt_set(16, CH_PULSE, N_F5, FX_ARP, 0x47);
        vt_set(18, CH_PULSE, N_A5, FX_NONE, 0);
        vt_set(20, CH_PULSE, N_C6, FX_VIB, 0);
        vt_set(22, CH_PULSE, N_A5, FX_NONE, 0);
        vt_set(24, CH_PULSE, N_G5, FX_ARP, 0x47);
        vt_set(26, CH_PULSE, N_B5, FX_NONE, 0);
        vt_set(28, CH_PULSE, N_D6, FX_VIB, 0);
        vt_set(30, CH_PULSE, N_C6, FX_VIB, 0);

        /* CH2: Saw Lead warm harmony & rhythmic chords */
        vt_set(0,  CH_SAW, N_E4, FX_NONE, 0);
        vt_set(4,  CH_SAW, N_G4, FX_VIB, 0);
        vt_set(7,  CH_SAW, N_OFF, FX_CUT, 0);
        vt_set(8,  CH_SAW, N_C4, FX_NONE, 0);
        vt_set(12, CH_SAW, N_E4, FX_VIB, 0);
        vt_set(15, CH_SAW, N_OFF, FX_CUT, 0);
        vt_set(16, CH_SAW, N_A3, FX_NONE, 0);
        vt_set(20, CH_SAW, N_C4, FX_VIB, 0);
        vt_set(23, CH_SAW, N_OFF, FX_CUT, 0);
        vt_set(24, CH_SAW, N_B3, FX_NONE, 0);
        vt_set(28, CH_SAW, N_D4, FX_ARP, 0x47);
        vt_set(30, CH_SAW, N_E4, FX_VIB, 0);

        /* CH3: Triangle Bass bouncy octave NES line */
        vt_set(0,  CH_TRI, N_C2, FX_NONE, 0);
        vt_set(2,  CH_TRI, N_C3, FX_CUT, 0);
        vt_set(4,  CH_TRI, N_C2, FX_NONE, 0);
        vt_set(6,  CH_TRI, N_G2, FX_NONE, 0);
        vt_set(8,  CH_TRI, N_A2, FX_NONE, 0);
        vt_set(10, CH_TRI, N_A3, FX_CUT, 0);
        vt_set(12, CH_TRI, N_A2, FX_NONE, 0);
        vt_set(14, CH_TRI, N_E2, FX_NONE, 0);
        vt_set(16, CH_TRI, N_F2, FX_NONE, 0);
        vt_set(18, CH_TRI, N_F3, FX_CUT, 0);
        vt_set(20, CH_TRI, N_F2, FX_NONE, 0);
        vt_set(22, CH_TRI, N_C3, FX_NONE, 0);
        vt_set(24, CH_TRI, N_G2, FX_NONE, 0);
        vt_set(26, CH_TRI, N_G3, FX_CUT, 0);
        vt_set(28, CH_TRI, N_G2, FX_NONE, 0);
        vt_set(30, CH_TRI, N_B2, FX_NONE, 0);

        /* CH4: Noise/Kick Drums crisp retro pop groove */
        vt_set(0,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(2,  CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(4,  CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(6,  CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(7,  CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(8,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(10, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(12, CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(14, CH_DRUM, D_OHH, FX_NONE, 0);
        vt_set(15, CH_DRUM, N_OFF, FX_CUT, 0);
        vt_set(16, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(18, CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(20, CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(22, CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(23, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(24, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(26, CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(28, CH_DRUM, D_TOM, FX_NONE, 0);
        vt_set(29, CH_DRUM, D_TOM, FX_NONE, 0);
        vt_set(30, CH_DRUM, D_SNR, FX_ARP, 0);
        vt_set(31, CH_DRUM, D_ZAP, FX_NONE, 0);
    } else if (idx == 1) {
        /* Song 2: Neon Cyber Run (148 BPM, A Minor driving cyberpunk chiptune) */
        g_vt.bpm = 148;

        /* CH1: Pulse 25% rapid synth-arp engine */
        vt_set(0,  CH_PULSE, N_A4, FX_ARP, 0x37);
        vt_set(2,  CH_PULSE, N_E5, FX_CUT, 0);
        vt_set(3,  CH_PULSE, N_C5, FX_NONE, 0);
        vt_set(4,  CH_PULSE, N_A4, FX_ARP, 0x37);
        vt_set(6,  CH_PULSE, N_G5, FX_CUT, 0);
        vt_set(7,  CH_PULSE, N_E5, FX_NONE, 0);
        vt_set(8,  CH_PULSE, N_F4, FX_ARP, 0x47);
        vt_set(10, CH_PULSE, N_C5, FX_CUT, 0);
        vt_set(11, CH_PULSE, N_A4, FX_NONE, 0);
        vt_set(12, CH_PULSE, N_F4, FX_ARP, 0x47);
        vt_set(14, CH_PULSE, N_E5, FX_CUT, 0);
        vt_set(15, CH_PULSE, N_C5, FX_NONE, 0);
        vt_set(16, CH_PULSE, N_C5, FX_ARP, 0x47);
        vt_set(18, CH_PULSE, N_G5, FX_CUT, 0);
        vt_set(19, CH_PULSE, N_E5, FX_NONE, 0);
        vt_set(20, CH_PULSE, N_C5, FX_ARP, 0x47);
        vt_set(22, CH_PULSE, N_D5, FX_CUT, 0);
        vt_set(23, CH_PULSE, N_E5, FX_NONE, 0);
        vt_set(24, CH_PULSE, N_G4, FX_ARP, 0x47);
        vt_set(26, CH_PULSE, N_D5, FX_CUT, 0);
        vt_set(27, CH_PULSE, N_B4, FX_NONE, 0);
        vt_set(28, CH_PULSE, N_G4, FX_ARP, 0x47);
        vt_set(30, CH_PULSE, N_B4, FX_NONE, 0);
        vt_set(31, CH_PULSE, N_D5, FX_NONE, 0);

        /* CH2: Saw Lead soaring cyber hook */
        vt_set(0,  CH_SAW, N_A4, FX_VIB, 0);
        vt_set(4,  CH_SAW, N_C5, FX_VIB, 0);
        vt_set(6,  CH_SAW, N_B4, FX_NONE, 0);
        vt_set(8,  CH_SAW, N_A4, FX_VIB, 0);
        vt_set(12, CH_SAW, N_F4, FX_NONE, 0);
        vt_set(14, CH_SAW, N_G4, FX_NONE, 0);
        vt_set(16, CH_SAW, N_E4, FX_VIB, 0);
        vt_set(20, CH_SAW, N_G4, FX_VIB, 0);
        vt_set(22, CH_SAW, N_A4, FX_NONE, 0);
        vt_set(24, CH_SAW, N_G4, FX_VIB, 0);
        vt_set(28, CH_SAW, N_D4, FX_NONE, 0);
        vt_set(30, CH_SAW, N_E4, FX_VIB, 0);

        /* CH3: Triangle Bass 16th-note octave cyber pump */
        static const unsigned char b2[32] = {
            N_A2, N_A3, N_A2, N_A2, N_A3, N_A2, N_G2, N_A2,
            N_F2, N_F3, N_F2, N_F2, N_F3, N_F2, N_E2, N_F2,
            N_C2, N_C3, N_C2, N_C2, N_C3, N_C2, N_B2, N_C3,
            N_G2, N_G3, N_G2, N_G2, N_G3, N_G2, N_FS2, N_G2
        };
        for (int r = 0; r < VT_ROWS; ++r) {
            unsigned char fx = ((r & 7) == 1 || (r & 7) == 4) ? FX_CUT : FX_NONE;
            vt_set(r, CH_TRI, b2[r], fx, 0);
        }

        /* CH4: Four-on-the-floor neon drums + laser zap */
        vt_set(0,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(2,  CH_DRUM, D_OHH, FX_NONE, 0);
        vt_set(3,  CH_DRUM, N_OFF, FX_CUT, 0);
        vt_set(4,  CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(6,  CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(7,  CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(8,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(10, CH_DRUM, D_OHH, FX_NONE, 0);
        vt_set(11, CH_DRUM, N_OFF, FX_CUT, 0);
        vt_set(12, CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(14, CH_DRUM, D_ZAP, FX_NONE, 0);
        vt_set(15, CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(16, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(18, CH_DRUM, D_OHH, FX_NONE, 0);
        vt_set(19, CH_DRUM, N_OFF, FX_CUT, 0);
        vt_set(20, CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(22, CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(23, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(24, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(26, CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(28, CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(29, CH_DRUM, D_TOM, FX_NONE, 0);
        vt_set(30, CH_DRUM, D_SNR, FX_ARP, 0);
        vt_set(31, CH_DRUM, D_KIK, FX_NONE, 0);
    } else {
        /* Song 3: 8-Bit Boss Battle (166 BPM, E Minor / Phrygian intense theme) */
        g_vt.bpm = 166;

        /* CH1: Pulse 25% blistering boss lead */
        vt_set(0,  CH_PULSE, N_E5,  FX_ARP, 0x37);
        vt_set(2,  CH_PULSE, N_G5,  FX_NONE, 0);
        vt_set(3,  CH_PULSE, N_FS5, FX_NONE, 0);
        vt_set(4,  CH_PULSE, N_E5,  FX_VIB, 0);
        vt_set(6,  CH_PULSE, N_B4,  FX_NONE, 0);
        vt_set(7,  CH_PULSE, N_E5,  FX_NONE, 0);
        vt_set(8,  CH_PULSE, N_F5,  FX_ARP, 0x47);
        vt_set(10, CH_PULSE, N_A5,  FX_NONE, 0);
        vt_set(11, CH_PULSE, N_G5,  FX_NONE, 0);
        vt_set(12, CH_PULSE, N_F5,  FX_VIB, 0);
        vt_set(14, CH_PULSE, N_E5,  FX_NONE, 0);
        vt_set(15, CH_PULSE, N_C5,  FX_NONE, 0);
        vt_set(16, CH_PULSE, N_G5,  FX_ARP, 0x47);
        vt_set(18, CH_PULSE, N_B5,  FX_NONE, 0);
        vt_set(19, CH_PULSE, N_A5,  FX_NONE, 0);
        vt_set(20, CH_PULSE, N_G5,  FX_VIB, 0);
        vt_set(22, CH_PULSE, N_FS5, FX_NONE, 0);
        vt_set(23, CH_PULSE, N_E5,  FX_NONE, 0);
        vt_set(24, CH_PULSE, N_DS5, FX_ARP, 0x36); /* diminished tension over B7 */
        vt_set(26, CH_PULSE, N_FS5, FX_NONE, 0);
        vt_set(27, CH_PULSE, N_B5,  FX_VIB, 0);
        vt_set(29, CH_PULSE, N_A5,  FX_NONE, 0);
        vt_set(30, CH_PULSE, N_G5,  FX_NONE, 0);
        vt_set(31, CH_PULSE, N_FS5, FX_NONE, 0);

        /* CH2: Saw Lead aggressive staccato chug */
        vt_set(0,  CH_SAW, N_E4,  FX_CUT, 0);
        vt_set(2,  CH_SAW, N_E4,  FX_CUT, 0);
        vt_set(4,  CH_SAW, N_B3,  FX_VIB, 0);
        vt_set(6,  CH_SAW, N_G3,  FX_NONE, 0);
        vt_set(8,  CH_SAW, N_F4,  FX_CUT, 0);
        vt_set(10, CH_SAW, N_F4,  FX_CUT, 0);
        vt_set(12, CH_SAW, N_C4,  FX_VIB, 0);
        vt_set(14, CH_SAW, N_A3,  FX_NONE, 0);
        vt_set(16, CH_SAW, N_G4,  FX_CUT, 0);
        vt_set(18, CH_SAW, N_G4,  FX_CUT, 0);
        vt_set(20, CH_SAW, N_D4,  FX_VIB, 0);
        vt_set(22, CH_SAW, N_B3,  FX_NONE, 0);
        vt_set(24, CH_SAW, N_B3,  FX_ARP, 0x47);
        vt_set(26, CH_SAW, N_DS4, FX_NONE, 0);
        vt_set(28, CH_SAW, N_FS4, FX_VIB, 0);
        vt_set(30, CH_SAW, N_B4,  FX_CUT, 0);

        /* CH3: Triangle Bass galloping Castlevania-style boss bass */
        vt_set(0,  CH_TRI, N_E2,  FX_NONE, 0);
        vt_set(1,  CH_TRI, N_E2,  FX_CUT, 0);
        vt_set(2,  CH_TRI, N_E3,  FX_NONE, 0);
        vt_set(4,  CH_TRI, N_E2,  FX_NONE, 0);
        vt_set(5,  CH_TRI, N_E2,  FX_CUT, 0);
        vt_set(6,  CH_TRI, N_G2,  FX_NONE, 0);
        vt_set(7,  CH_TRI, N_B2,  FX_NONE, 0);
        vt_set(8,  CH_TRI, N_F2,  FX_NONE, 0);
        vt_set(9,  CH_TRI, N_F2,  FX_CUT, 0);
        vt_set(10, CH_TRI, N_F3,  FX_NONE, 0);
        vt_set(12, CH_TRI, N_F2,  FX_NONE, 0);
        vt_set(13, CH_TRI, N_F2,  FX_CUT, 0);
        vt_set(14, CH_TRI, N_A2,  FX_NONE, 0);
        vt_set(15, CH_TRI, N_C3,  FX_NONE, 0);
        vt_set(16, CH_TRI, N_G2,  FX_NONE, 0);
        vt_set(17, CH_TRI, N_G2,  FX_CUT, 0);
        vt_set(18, CH_TRI, N_G3,  FX_NONE, 0);
        vt_set(20, CH_TRI, N_G2,  FX_NONE, 0);
        vt_set(21, CH_TRI, N_G2,  FX_CUT, 0);
        vt_set(22, CH_TRI, N_B2,  FX_NONE, 0);
        vt_set(23, CH_TRI, N_D3,  FX_NONE, 0);
        vt_set(24, CH_TRI, N_B2,  FX_NONE, 0);
        vt_set(25, CH_TRI, N_B2,  FX_CUT, 0);
        vt_set(26, CH_TRI, N_B3,  FX_NONE, 0);
        vt_set(28, CH_TRI, N_A2,  FX_NONE, 0);
        vt_set(29, CH_TRI, N_G2,  FX_NONE, 0);
        vt_set(30, CH_TRI, N_FS2, FX_NONE, 0);
        vt_set(31, CH_TRI, N_DS2, FX_NONE, 0);

        /* CH4: Double-kick metal boss drums */
        vt_set(0,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(1,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(2,  CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(4,  CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(6,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(7,  CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(8,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(9,  CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(10, CH_DRUM, D_OHH, FX_NONE, 0);
        vt_set(12, CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(14, CH_DRUM, D_TOM, FX_NONE, 0);
        vt_set(15, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(16, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(17, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(18, CH_DRUM, D_HAT, FX_NONE, 0);
        vt_set(20, CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(22, CH_DRUM, D_ZAP, FX_NONE, 0);
        vt_set(23, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(24, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(26, CH_DRUM, D_SNR, FX_NONE, 0);
        vt_set(27, CH_DRUM, D_KIK, FX_NONE, 0);
        vt_set(28, CH_DRUM, D_TOM, FX_NONE, 0);
        vt_set(29, CH_DRUM, D_TOM, FX_NONE, 0);
        vt_set(30, CH_DRUM, D_SNR, FX_ARP, 0);
        vt_set(31, CH_DRUM, D_SNR, FX_ARP, 0);
    }

    g_vt.brush_note[CH_PULSE] = N_C5;
    g_vt.brush_note[CH_SAW]   = N_C4;
    g_vt.brush_note[CH_TRI]   = N_C2;
    g_vt.brush_note[CH_DRUM]  = D_KIK;
    g_vt.dirty_synth = 1;
}

/* --- Audio Buffers & Pure Integer 4-Channel Chiptune DSP --- */

static int vt_alloc_buffers(void) {
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!g_mix_buf) {
        g_mix_buf = (int *)vibe_alloc(VT_MAX_SAMPLES * (unsigned)sizeof(int));
        if (!g_mix_buf) return -VIBE_ENOMEM;
    }
    if (!g_pcm_buf) {
        g_pcm_buf = (unsigned char *)vibe_alloc(VT_MAX_SAMPLES);
        if (!g_pcm_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

static inline unsigned vt_phase_inc(unsigned freq_x16, unsigned sr) {
    unsigned long long num = ((unsigned long long)freq_x16) << 28;
    return (unsigned)(num / (unsigned long long)sr);
}

/* Smooth linearly interpolated sine wave (-256..+256) from 32-bit phase via ag_sin256 */
static inline int vt_sine_phase(unsigned phase) {
    unsigned scaled = (phase >> 16) * 360u;
    int deg = (int)(scaled >> 16);
    int frac = (int)(scaled & 0xffffu);
    int s0 = ag_sin256(deg);
    int s1 = ag_sin256(deg + 1);
    return s0 + (((s1 - s0) * frac) >> 16);
}

/* Soft saturating clipper: linear up to +-104, gentle knee up to +-126 */
static inline int vt_soft_clip(int v) {
    int av = ag_abs(v);
    if (av <= 104) return v;
    int excess = av - 104;
    int comp = 104 + (excess * 22) / (excess + 48);
    if (comp > 126) comp = 126;
    return v < 0 ? -comp : comp;
}

typedef struct {
    int active;
    unsigned char note;
    unsigned char fx;
    unsigned char param;
    unsigned phase;
    unsigned vib_phase;
    unsigned age;        /* samples since note trigger */
    unsigned row_age;    /* samples since current row start */
    int cut_at;          /* sample index within row to cut (-1 = none) */
    int env;             /* 0..256 envelope level */
    int lp;              /* 1-pole integer lowpass state for Saw warmth */
    unsigned lfsr;       /* 15-bit NES LFSR for CH4 noise */
    int prev_noise;      /* 1-sample HPF diff for crisp hi-hat */
    unsigned noise_div;  /* LFSR divider for crunchy snare */
    int noise_val;
} VtVoice;

static void vt_synthesize(void) {
    unsigned sr = (g_vt.sample_rate == VT_RATE_LO) ? VT_RATE_LO : VT_RATE_HI;
    int bpm = ag_clamp(g_vt.bpm, VT_BPM_MIN, VT_BPM_MAX);
    unsigned spr = (15u * sr) / (unsigned)bpm;
    if (spr < 200u) spr = 200u;
    if (spr > VT_MAX_SAMPLES / VT_ROWS) spr = VT_MAX_SAMPLES / VT_ROWS;

    g_vt.samples_per_row = spr;
    unsigned total = spr * VT_ROWS;
    g_vt.total_samples = total;

    for (unsigned i = 0; i < total; ++i) g_mix_buf[i] = 0;

    unsigned slice_peaks[VT_CHANS][VT_VU_SLICES];
    for (int c = 0; c < VT_CHANS; ++c) {
        for (int s = 0; s < VT_VU_SLICES; ++s) slice_peaks[c][s] = 0;
    }

    VtVoice v[VT_CHANS];
    vu_memset(v, 0, sizeof(v));
    for (int c = 0; c < VT_CHANS; ++c) {
        v[c].cut_at = -1;
        v[c].lfsr = 0x7fffu;
    }

    unsigned arp_tick = sr / 50u;
    if (arp_tick < 64u) arp_tick = 64u;
    /* ~6.5 Hz vibrato LFO phase increment */
    unsigned vib_inc = (unsigned)((65ULL << 28) / (10ULL * (unsigned long long)sr));

    for (int row = 0; row < VT_ROWS; ++row) {
        /* Apply row events for all 4 channels */
        for (int c = 0; c < VT_CHANS; ++c) {
            const VtCell *cell = &g_vt.grid[row][c];
            v[c].row_age = 0;
            v[c].cut_at = -1;

            if (cell->note != 0) {
                v[c].active = 1;
                v[c].note = cell->note;
                v[c].fx = cell->fx;
                v[c].param = cell->param;
                v[c].age = 0;
                v[c].env = 256;
                if (c == CH_DRUM) {
                    v[c].phase = 0;
                    v[c].lfsr = 0x7fffu ^ ((unsigned)row * 257u);
                    if ((v[c].lfsr & 0x7fffu) == 0) v[c].lfsr = 0x5555u;
                    v[c].prev_noise = 0;
                    v[c].noise_div = 0;
                    v[c].noise_val = 200;
                }
                if (cell->fx == FX_CUT) {
                    v[c].cut_at = (int)((spr * 45u) / 100u);
                }
            } else {
                if (cell->fx == FX_CUT) {
                    v[c].cut_at = 0; /* immediate note-off */
                    v[c].fx = FX_CUT;
                } else if (cell->fx == FX_ARP || cell->fx == FX_VIB) {
                    v[c].fx = cell->fx;
                    if (cell->param) v[c].param = cell->param;
                } else if (c == CH_DRUM) {
                    v[c].fx = FX_NONE;
                }
            }
        }

        unsigned row_base = (unsigned)row * spr;

        for (unsigned k = 0; k < spr; ++k) {
            unsigned gidx = row_base + k;
            unsigned slice = (unsigned)(row * 4) + (k * 4u) / spr;
            if (slice >= VT_VU_SLICES) slice = VT_VU_SLICES - 1u;
            int mix = 0;

            for (int c = 0; c < VT_CHANS; ++c) {
                VtVoice *vc = &v[c];
                int ch_sig = 0;

                if (vc->active) {
                    if (vc->cut_at >= 0 && (int)k >= vc->cut_at) {
                        /* Fast 16-sample anti-click release */
                        if (vc->env > 16) vc->env -= 16;
                        else { vc->env = 0; vc->active = 0; }
                    }

                    if (vc->active && c != CH_DRUM) {
                        /* Melodic channels CH1..CH3 */
                        int base_n = ag_clamp((int)vc->note, 1, VT_MEL_NOTES) - 1;
                        int play_n = base_n;

                        if (vc->fx == FX_ARP) {
                            unsigned st = (vc->row_age / arp_tick) % 3u;
                            int off1 = (vc->param >> 4) & 0x0f;
                            int off2 = vc->param & 0x0f;
                            if (off1 == 0 && off2 == 0) { off1 = 4; off2 = 7; }
                            if (st == 1u) play_n += off1;
                            else if (st == 2u) play_n += off2;
                            play_n = ag_clamp(play_n, 0, VT_MEL_NOTES - 1);
                        }

                        unsigned fx16 = vt_freq_x16[play_n];
                        if (vc->fx == FX_VIB) {
                            vc->vib_phase += vib_inc;
                            int lfo = vt_sine_phase(vc->vib_phase); /* -256..+256 */
                            int delta = ((int)fx16 * lfo) / 11500;
                            int mod = (int)fx16 + delta;
                            if (mod < 128) mod = 128;
                            fx16 = (unsigned)mod;
                        }

                        vc->phase += vt_phase_inc(fx16, sr);

                        int raw = 0;
                        int env_gain = vc->env;

                        if (c == CH_PULSE) {
                            /* CH1: DC-balanced 25% duty cycle NES Pulse wave */
                            raw = (vc->phase < 0x40000000u) ? 240 : -80;
                            /* Snappy 24-sample attack + musical sustain decay */
                            if (vc->age < 24u) {
                                env_gain = (env_gain * (int)(vc->age + 1u)) / 24;
                            } else {
                                unsigned ms = (vc->age * 1000u) / sr;
                                int dec = 256 - (int)(ms / 3u);
                                if (dec < 72) dec = 72;
                                env_gain = (env_gain * dec) >> 8;
                            }
                            ch_sig = (raw * env_gain * 84) >> 16;
                        } else if (c == CH_SAW) {
                            /* CH2: Warm chiptune Saw Lead with 1-pole integer LPF */
                            int saw = (int)(vc->phase >> 23) - 256;
                            vc->lp += ((saw - vc->lp) * 185) >> 8;
                            raw = vc->lp;
                            if (vc->age < 36u) {
                                env_gain = (env_gain * (int)(vc->age + 1u)) / 36;
                            } else {
                                unsigned ms = (vc->age * 1000u) / sr;
                                int dec = 256 - (int)(ms / 4u);
                                if (dec < 88) dec = 88;
                                env_gain = (env_gain * dec) >> 8;
                            }
                            ch_sig = (raw * env_gain * 78) >> 16;
                        } else {
                            /* CH3: Classic NES 4-bit quantized Triangle Bass */
                            unsigned step5 = vc->phase >> 27; /* 0..31 */
                            int tri = (step5 < 16u) ? (int)step5 : (int)(31u - step5);
                            raw = tri * 34 - 255; /* -255..+255, zero DC */
                            if (vc->age < 20u) {
                                env_gain = (env_gain * (int)(vc->age + 1u)) / 20;
                            } else {
                                unsigned ms = (vc->age * 1000u) / sr;
                                int dec = 256 - (int)(ms / 5u);
                                if (dec < 110) dec = 110;
                                env_gain = (env_gain * dec) >> 8;
                            }
                            ch_sig = (raw * env_gain * 116) >> 16;
                        }
                    } else if (vc->active && c == CH_DRUM) {
                        /* CH4: Noise / Kick / Snare / Hat / Tom / Zap Drums */
                        /* ARP effect on CH4 triggers a crisp 32nd-note double hit / roll */
                        if (vc->fx == FX_ARP && k == spr / 2u) {
                            vc->age = 0;
                            vc->phase = 0;
                            vc->env = 256;
                        }

                        unsigned ms = (vc->age * 1000u) / sr;
                        int raw = 0;
                        int env_gain = vc->env;

                        if (vc->note == D_KIK) {
                            /* Punchy pitch-drop 8-bit kick: 190 Hz -> 45 Hz via ag_sin256 */
                            if (ms > 160u) {
                                vc->active = 0;
                            } else {
                                int drop = (ms < 55u) ? (int)(145u * (55u - ms) / 55u) : 0;
                                unsigned freq_x16 = (unsigned)(45 + drop) * 16u;
                                vc->phase += vt_phase_inc(freq_x16, sr);
                                int body = vt_sine_phase(vc->phase);
                                int click = (ms < 7u) ? ((int)(7u - ms) * 28) : 0;
                                int amp = (int)((160u - ms) * 256u / 160u);
                                raw = body + ((vc->phase < 0x80000000u) ? click : -click);
                                env_gain = (env_gain * amp) >> 8;
                                ch_sig = (raw * env_gain * 124) >> 16;
                            }
                        } else if (vc->note == D_SNR) {
                            /* 8-bit snare: 195->120 Hz sine body + clocked 15-bit LFSR noise */
                            if (ms > 135u) {
                                vc->active = 0;
                            } else {
                                if ((vc->noise_div++ & 1u) == 0u) {
                                    unsigned bit = (vc->lfsr ^ (vc->lfsr >> 1)) & 1u;
                                    vc->lfsr = (vc->lfsr >> 1) | (bit << 14);
                                    vc->noise_val = (vc->lfsr & 1u) ? 230 : -230;
                                }
                                int drop = (ms < 40u) ? (int)(75u * (40u - ms) / 40u) : 0;
                                vc->phase += vt_phase_inc((unsigned)(120 + drop) * 16u, sr);
                                int body = (ms < 60u)
                                    ? (vt_sine_phase(vc->phase) * (int)(60u - ms)) / 60
                                    : 0;
                                int n_amp = (int)((135u - ms) * 256u / 135u);
                                raw = (body * 3 + ((vc->noise_val * n_amp) >> 8) * 5) >> 3;
                                ch_sig = (raw * env_gain * 112) >> 16;
                            }
                        } else if (vc->note == D_HAT || vc->note == D_OHH) {
                            /* Metallic NES LFSR hi-hat (tight closed or open shimmer) */
                            unsigned dur = (vc->note == D_OHH) ? 145u : 38u;
                            if (ms > dur) {
                                vc->active = 0;
                            } else {
                                unsigned bit = (vc->lfsr ^ (vc->lfsr >> 6)) & 1u;
                                vc->lfsr = (vc->lfsr >> 1) | (bit << 14);
                                int ncur = (vc->lfsr & 1u) ? 200 : -200;
                                int hp = (ncur - vc->prev_noise) >> 1;
                                vc->prev_noise = ncur;
                                int amp = (int)((dur - ms) * 256u / dur);
                                amp = (amp * amp) >> 8; /* exponential-like crisp decay */
                                raw = hp;
                                env_gain = (env_gain * amp) >> 8;
                                ch_sig = (raw * env_gain * 92) >> 16;
                            }
                        } else if (vc->note == D_TOM) {
                            /* Retro 8-bit tom-tom pitch sweep 265 -> 95 Hz */
                            if (ms > 125u) {
                                vc->active = 0;
                            } else {
                                int drop = (ms < 75u) ? (int)(170u * (75u - ms) / 75u) : 0;
                                vc->phase += vt_phase_inc((unsigned)(95 + drop) * 16u, sr);
                                raw = vt_sine_phase(vc->phase);
                                int amp = (int)((125u - ms) * 256u / 125u);
                                env_gain = (env_gain * amp) >> 8;
                                ch_sig = (raw * env_gain * 110) >> 16;
                            }
                        } else {
                            /* D_ZAP: arcade synth laser sweep 880 -> 140 Hz pulse */
                            if (ms > 105u) {
                                vc->active = 0;
                            } else {
                                int drop = (int)(740u * (105u - ms) / 105u);
                                unsigned freq = (unsigned)(140 + drop);
                                if (vc->fx == FX_VIB) {
                                    vc->vib_phase += vib_inc * 2u;
                                    freq = (unsigned)ag_max(80, (int)freq + (vt_sine_phase(vc->vib_phase) >> 2));
                                }
                                vc->phase += vt_phase_inc(freq * 16u, sr);
                                raw = (vc->phase < 0x40000000u) ? 220 : -80;
                                int amp = (int)((105u - ms) * 256u / 105u);
                                env_gain = (env_gain * amp) >> 8;
                                ch_sig = (raw * env_gain * 96) >> 16;
                            }
                        }
                    }

                    vc->age++;
                    vc->row_age++;
                }

                if (g_vt.mute[c]) ch_sig = 0;

                unsigned mag = (unsigned)ag_abs(ch_sig);
                if (mag > slice_peaks[c][slice]) slice_peaks[c][slice] = mag;
                mix += ch_sig;
            }

            g_mix_buf[gidx] = mix;
        }
    }

    /* Final soft-clipping & 8-bit unsigned PCM conversion */
    for (unsigned i = 0; i < total; ++i) {
        int s = vt_soft_clip((g_mix_buf[i] * 5) >> 2);
        g_pcm_buf[i] = (unsigned char)ag_clamp(s + 128, 0, 255);
    }

    /* Normalize per-channel VU maps to 0..255 */
    for (int c = 0; c < VT_CHANS; ++c) {
        for (int s = 0; s < VT_VU_SLICES; ++s) {
            unsigned vlev = (slice_peaks[c][s] * 255u) / 96u;
            if (vlev > 255u) vlev = 255u;
            g_vt.vu_map[c][s] = (unsigned char)vlev;
        }
    }

    if (total > 0) g_vt.play_sample %= total;
    g_vt.dirty_synth = 0;
}

/* --- .TRK Pattern Serialization & Deserialization --- */

static unsigned vt_serialize_trk(char *buf, unsigned cap) {
    unsigned pos = 0;
    if (!buf || cap < 256u) return 0;

    char line[128];
    ag_scpy(line, "VTRK 1\nTITLE ", (int)sizeof(line));
    vt_str_append(line, (int)sizeof(line), g_vt.title[0] ? g_vt.title : "Untitled");
    vt_str_append(line, (int)sizeof(line), "\nBPM ");
    vt_str_append_int(line, (int)sizeof(line), g_vt.bpm);
    vt_str_append(line, (int)sizeof(line), "\nMUTE ");
    for (int c = 0; c < VT_CHANS; ++c) {
        vt_str_append_int(line, (int)sizeof(line), g_vt.mute[c] ? 1 : 0);
        vt_str_append(line, (int)sizeof(line), c < VT_CHANS - 1 ? " " : "\n");
    }

    int hlen = ag_slen(line);
    if (pos + (unsigned)hlen >= cap) return 0;
    vu_memcpy(buf + pos, line, (unsigned long)hlen);
    pos += (unsigned)hlen;

    for (int r = 0; r < VT_ROWS; ++r) {
        char rh[3];
        vt_hex2(rh, (unsigned)r);
        ag_scpy(line, rh, (int)sizeof(line));

        for (int c = 0; c < VT_CHANS; ++c) {
            const VtCell *cell = &g_vt.grid[r][c];
            char ns[4], ins[3], ph[3];
            vt_note_str(c, cell->note, ns);
            vt_dec2(ins, cell->inst);
            vt_hex2(ph, cell->param);

            vt_str_append(line, (int)sizeof(line), c == 0 ? " " : " | ");
            vt_str_append(line, (int)sizeof(line), ns);
            vt_str_append(line, (int)sizeof(line), " ");
            vt_str_append(line, (int)sizeof(line), ins);
            vt_str_append(line, (int)sizeof(line), " ");
            vt_str_append(line, (int)sizeof(line), vt_fx_names[cell->fx % FX_COUNT]);
            vt_str_append(line, (int)sizeof(line), " ");
            vt_str_append(line, (int)sizeof(line), ph);
        }
        vt_str_append(line, (int)sizeof(line), "\n");

        int llen = ag_slen(line);
        if (pos + (unsigned)llen >= cap) return 0;
        vu_memcpy(buf + pos, line, (unsigned long)llen);
        pos += (unsigned)llen;
    }

    buf[pos] = 0;
    return pos;
}

static const char *vt_skip_ws(const char *p) {
    while (*p == ' ' || *p == '\t' || *p == '|') ++p;
    return p;
}

static int vt_read_tok(const char **pp, char *out, int cap) {
    const char *p = vt_skip_ws(*pp);
    int n = 0;
    while (*p && *p != ' ' && *p != '\t' && *p != '\r' && *p != '\n' && *p != '|') {
        if (n < cap - 1) out[n++] = *p;
        ++p;
    }
    out[n] = 0;
    *pp = p;
    return n;
}

static unsigned char vt_parse_note_tok(int ch, const char *tok) {
    if (!tok || tok[0] == '-' || ag_slen(tok) != 3) return 0;
    if (ch == CH_DRUM) {
        for (int d = 1; d <= VT_DRUM_NOTES; ++d) {
            if (ag_streq(tok, vt_drum_names[d])) return (unsigned char)d;
        }
        return 0;
    }
    int oct = tok[2] - '0';
    if (oct < 2 || oct > 6) return 0;
    for (int s = 0; s < 12; ++s) {
        if (tok[0] == vt_semi_str[s][0] && tok[1] == vt_semi_str[s][1]) {
            int n = (oct - 2) * 12 + s + 1;
            if (n >= 1 && n <= VT_MEL_NOTES) return (unsigned char)n;
        }
    }
    return 0;
}

static unsigned char vt_parse_fx_tok(const char *tok) {
    for (int f = 0; f < FX_COUNT; ++f) {
        if (ag_streq(tok, vt_fx_names[f])) return (unsigned char)f;
    }
    return FX_NONE;
}

static int vt_parse_trk(const char *text, unsigned len) {
    if (!text || len < 16u) return -VIBE_EINVAL;

    VtCell parsed[VT_ROWS][VT_CHANS];
    vu_memset(parsed, 0, sizeof(parsed));
    unsigned char parsed_mute[VT_CHANS] = { 0, 0, 0, 0 };
    int parsed_bpm = 128;
    char parsed_title[40];
    ag_scpy(parsed_title, "Loaded Pattern", (int)sizeof(parsed_title));

    int saw_magic = 0;
    int rows_read = 0;
    const char *p = text;
    const char *end = text + len;

    while (p < end) {
        const char *line_start = p;
        while (p < end && *p != '\n' && *p != '\r') ++p;
        unsigned llen = (unsigned)(p - line_start);
        while (p < end && (*p == '\n' || *p == '\r')) ++p;
        if (llen == 0) continue;

        char line[160];
        if (llen >= sizeof(line)) llen = (unsigned)sizeof(line) - 1u;
        vu_memcpy(line, line_start, llen);
        line[llen] = 0;

        const char *lp = line;
        char tok[32];
        if (vt_read_tok(&lp, tok, (int)sizeof(tok)) == 0) continue;

        if (ag_streq(tok, "VTRK")) {
            saw_magic = 1;
        } else if (ag_streq(tok, "TITLE")) {
            lp = vt_skip_ws(lp);
            if (*lp) ag_scpy(parsed_title, lp, (int)sizeof(parsed_title));
        } else if (ag_streq(tok, "BPM")) {
            if (vt_read_tok(&lp, tok, (int)sizeof(tok)) > 0) {
                vu_i64 v = 0;
                if (vu_parse_i64(tok, &v)) {
                    parsed_bpm = ag_clamp((int)v, VT_BPM_MIN, VT_BPM_MAX);
                }
            }
        } else if (ag_streq(tok, "MUTE")) {
            for (int c = 0; c < VT_CHANS; ++c) {
                if (vt_read_tok(&lp, tok, (int)sizeof(tok)) > 0) {
                    parsed_mute[c] = (tok[0] == '1') ? 1 : 0;
                }
            }
        } else if (ag_slen(tok) == 2) {
            int h0 = vt_hex_digit(tok[0]);
            int h1 = vt_hex_digit(tok[1]);
            if (h0 < 0 || h1 < 0) continue;
            int row = (h0 << 4) | h1;
            if (row < 0 || row >= VT_ROWS) continue;

            for (int c = 0; c < VT_CHANS; ++c) {
                char nt[16], it[16], ft[16], pt[16];
                if (vt_read_tok(&lp, nt, (int)sizeof(nt)) == 0) break;
                if (vt_read_tok(&lp, it, (int)sizeof(it)) == 0) break;
                if (vt_read_tok(&lp, ft, (int)sizeof(ft)) == 0) break;
                if (vt_read_tok(&lp, pt, (int)sizeof(pt)) == 0) break;

                unsigned char note = vt_parse_note_tok(c, nt);
                vu_i64 iv = 0;
                unsigned char inst = 0;
                if (vu_parse_i64(it, &iv) && iv >= 0 && iv <= 9) inst = (unsigned char)iv;
                if (note && inst == 0) inst = (unsigned char)(c + 1);
                unsigned char fx = vt_parse_fx_tok(ft);
                unsigned char param = 0;
                if (ag_slen(pt) == 2) {
                    int p0 = vt_hex_digit(pt[0]);
                    int p1 = vt_hex_digit(pt[1]);
                    if (p0 >= 0 && p1 >= 0) param = (unsigned char)((p0 << 4) | p1);
                }

                parsed[row][c].note = note;
                parsed[row][c].inst = inst;
                parsed[row][c].fx = fx;
                parsed[row][c].param = param;
            }
            rows_read++;
        }
    }

    if (!saw_magic || rows_read < 1) return -VIBE_EINVAL;

    vu_memcpy(g_vt.grid, parsed, sizeof(parsed));
    for (int c = 0; c < VT_CHANS; ++c) g_vt.mute[c] = parsed_mute[c];
    g_vt.bpm = parsed_bpm;
    ag_scpy(g_vt.title, parsed_title, (int)sizeof(g_vt.title));
    g_vt.dirty_synth = 1;
    return rows_read;
}

/* --- File I/O Actions (.TRK Save/Load and WAV Render) --- */

static void vt_flash_badge(const char *msg, unsigned now_ms) {
    ag_scpy(g_vt.top_badge, msg, (int)sizeof(g_vt.top_badge));
    g_vt.badge_until_ms = now_ms + 2600u;
}

static long vt_save_trk_interactive(unsigned now_ms) {
    char *buf = (char *)ag_io_scratch;
    unsigned len = vt_serialize_trk(buf, 65000u);
    if (len == 0) return -VIBE_EINVAL;

    char path[64];
    ag_scpy(path, "/home/user/song.trk", (int)sizeof(path));
    long rc = vibe_save_file(path, buf, len);
    if (rc == -VIBE_EEXIST) {
        /* VibeFS never overwrites existing files: pick next numbered slot */
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(path, "/home/user/song-", (int)sizeof(path));
            vt_str_append_int(path, (int)sizeof(path), n);
            vt_str_append(path, (int)sizeof(path), ".trk");
            rc = vibe_save_file(path, buf, len);
            if (rc != -VIBE_EEXIST) break;
        }
    }

    if (rc > 0) {
        ag_scpy(g_vt.last_trk_path, path, (int)sizeof(g_vt.last_trk_path));
        ag_scpy(g_vt.status_msg, "Saved pattern: ", (int)sizeof(g_vt.status_msg));
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), path);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), " (");
        vt_str_append_int(g_vt.status_msg, (int)sizeof(g_vt.status_msg), rc);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), " B)");
        vt_flash_badge("SAVED .TRK!", now_ms);
    } else {
        ag_scpy(g_vt.status_msg, "Save .trk failed (err ", (int)sizeof(g_vt.status_msg));
        vt_str_append_int(g_vt.status_msg, (int)sizeof(g_vt.status_msg), rc);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), ")");
        vt_flash_badge("SAVE ERR", now_ms);
    }
    return rc;
}

static long vt_load_trk_interactive(unsigned now_ms) {
    const char *path = g_vt.last_trk_path[0] ? g_vt.last_trk_path : "/home/user/song.trk";
    long n = vibe_read_file(path, ag_io_scratch, 65000u);
    if (n <= 0 && g_vt.last_trk_path[0]) {
        path = "/home/user/song.trk";
        n = vibe_read_file(path, ag_io_scratch, 65000u);
    }
    if (n <= 0) {
        ag_scpy(g_vt.status_msg, "No saved pattern at ", (int)sizeof(g_vt.status_msg));
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), path);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), " (press O to save first)");
        vt_flash_badge("NO .TRK", now_ms);
        return n;
    }

    ag_io_scratch[n] = 0;
    int rows = vt_parse_trk((const char *)ag_io_scratch, (unsigned)n);
    if (rows > 0) {
        ag_scpy(g_vt.status_msg, "Loaded ", (int)sizeof(g_vt.status_msg));
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), path);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), " (");
        vt_str_append_int(g_vt.status_msg, (int)sizeof(g_vt.status_msg), rows);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), " rows, ");
        vt_str_append_int(g_vt.status_msg, (int)sizeof(g_vt.status_msg), g_vt.bpm);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), " BPM)");
        vt_flash_badge("LOADED .TRK!", now_ms);
        return rows;
    }

    ag_scpy(g_vt.status_msg, "Invalid .trk format in ", (int)sizeof(g_vt.status_msg));
    vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), path);
    vt_flash_badge("PARSE ERR", now_ms);
    return -VIBE_EINVAL;
}

static long vt_render_wav_interactive(unsigned now_ms) {
    if (g_vt.dirty_synth) vt_synthesize();

    char path[64];
    ag_scpy(path, "/home/user/tracker.wav", (int)sizeof(path));
    long rc = ag_save_wav_u8(path, g_pcm_buf, g_vt.total_samples, g_vt.sample_rate);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(path, "/home/user/tracker-", (int)sizeof(path));
            vt_str_append_int(path, (int)sizeof(path), n);
            vt_str_append(path, (int)sizeof(path), ".wav");
            rc = ag_save_wav_u8(path, g_pcm_buf, g_vt.total_samples, g_vt.sample_rate);
            if (rc != -VIBE_EEXIST) break;
        }
    }

    if (rc > 44) {
        ag_scpy(g_vt.status_msg, "Rendered ", (int)sizeof(g_vt.status_msg));
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), path);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), " (");
        vt_str_append_int(g_vt.status_msg, (int)sizeof(g_vt.status_msg), rc);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), " B) - play ");
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), path);
        vt_flash_badge("WAV RENDERED!", now_ms);
    } else {
        ag_scpy(g_vt.status_msg, "WAV render failed (err ", (int)sizeof(g_vt.status_msg));
        vt_str_append_int(g_vt.status_msg, (int)sizeof(g_vt.status_msg), rc);
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), ")");
        vt_flash_badge("WAV ERROR", now_ms);
    }
    return rc;
}

/* --- Cell Note / Effect Editing --- */

static void vt_step_note(int delta) {
    VtCell *cell = &g_vt.grid[g_vt.sel_row][g_vt.sel_ch];
    int max_n = (g_vt.sel_ch == CH_DRUM) ? VT_DRUM_NOTES : VT_MEL_NOTES;

    if (cell->note == 0) {
        unsigned char bn = g_vt.brush_note[g_vt.sel_ch];
        if (bn < 1 || bn > (unsigned char)max_n) bn = (g_vt.sel_ch == CH_DRUM) ? D_KIK : N_C4;
        cell->note = bn;
        cell->inst = (unsigned char)(g_vt.sel_ch + 1);
    } else {
        int nn = (int)cell->note + delta;
        if (g_vt.sel_ch == CH_DRUM) {
            if (nn < 1) nn = max_n;
            if (nn > max_n) nn = 1;
        } else {
            nn = ag_clamp(nn, 1, max_n);
        }
        cell->note = (unsigned char)nn;
        cell->inst = (unsigned char)(g_vt.sel_ch + 1);
    }
    g_vt.brush_note[g_vt.sel_ch] = cell->note;
    g_vt.dirty_synth = 1;
}

static void vt_clear_cell(void) {
    VtCell *cell = &g_vt.grid[g_vt.sel_row][g_vt.sel_ch];
    cell->note = 0;
    cell->inst = 0;
    cell->fx = FX_NONE;
    cell->param = 0;
    g_vt.dirty_synth = 1;
}

static void vt_set_cell_fx(unsigned char fx) {
    VtCell *cell = &g_vt.grid[g_vt.sel_row][g_vt.sel_ch];
    cell->fx = fx % FX_COUNT;
    if (cell->fx == FX_ARP && cell->param == 0) {
        cell->param = (g_vt.song_idx == 0) ? 0x47 : 0x37;
    } else if (cell->fx != FX_ARP) {
        cell->param = 0;
    }
    g_vt.dirty_synth = 1;
}

/* --- Analyzer & Playback Position --- */

static unsigned vt_view_sample(void) {
    if (g_vt.total_samples == 0) return 0;
    if (g_vt.playing) return g_vt.play_sample % g_vt.total_samples;
    return ((unsigned)g_vt.sel_row * g_vt.samples_per_row) % g_vt.total_samples;
}

static int vt_play_row(void) {
    if (g_vt.samples_per_row == 0) return 0;
    return (int)((g_vt.play_sample / g_vt.samples_per_row) % VT_ROWS);
}

static void vt_update_vu(void) {
    unsigned total = g_vt.total_samples;
    if (total == 0) return;

    unsigned pos = vt_view_sample();
    unsigned slice = (pos * VT_VU_SLICES) / total;
    if (slice >= VT_VU_SLICES) slice = VT_VU_SLICES - 1u;

    for (int c = 0; c < VT_CHANS; ++c) {
        int target = g_vt.mute[c] ? 0 : (int)g_vt.vu_map[c][slice];
        if (!g_vt.playing) target = (target * 2) / 3;

        if (target >= g_vt.ch_vu[c]) {
            g_vt.ch_vu[c] = target;
        } else {
            g_vt.ch_vu[c] = (g_vt.ch_vu[c] * 3 + target) >> 2;
        }

        if (g_vt.ch_vu[c] > g_vt.ch_peak[c]) {
            g_vt.ch_peak[c] = g_vt.ch_vu[c];
        } else if (g_vt.ch_peak[c] > 4) {
            g_vt.ch_peak[c] -= 4;
        } else {
            g_vt.ch_peak[c] = 0;
        }
    }
}

/* --- Rendering --- */

static void vt_draw_oscilloscope(void) {
    ag_panel(SCOPE_X, SCOPE_Y, SCOPE_W, SCOPE_H, AG_WELL, AG_BORDER);

    int ix = SCOPE_X + 4;
    int iy = SCOPE_Y + 14;
    int iw = SCOPE_W - 8;  /* 390 */
    int ih = SCOPE_H - 18; /* 52 */
    int cy = iy + ih / 2;

    /* Subtle CRT graticule */
    for (int gx = ix + 48; gx < ix + iw; gx += 48) {
        ag_rect(gx, iy, 1, ih, 0x141d2eu);
    }
    ag_rect(ix, iy + ih / 4, iw, 1, 0x141d2eu);
    ag_rect(ix, iy + (ih * 3) / 4, iw, 1, 0x141d2eu);
    ag_rect(ix, cy, iw, 1, 0x22304au);

    /* Header HUD */
    ag_text(SCOPE_X + 6, SCOPE_Y + 4, "OSCILLOSCOPE", AG_MUTED);

    int cur_row = g_vt.playing ? vt_play_row() : g_vt.sel_row;
    char rbuf[16], rh[3];
    vt_hex2(rh, (unsigned)cur_row);
    ag_scpy(rbuf, "ROW ", (int)sizeof(rbuf));
    vt_str_append(rbuf, (int)sizeof(rbuf), rh);
    vt_str_append(rbuf, (int)sizeof(rbuf), "/1F");
    ag_text(SCOPE_X + 150, SCOPE_Y + 4, rbuf, g_vt.playing ? AG_OK : AG_ACCENT);

    const char *rate_str = (g_vt.sample_rate == VT_RATE_LO) ? "8kHz 8B PCM" : "11kHz 8B PCM";
    int rw = ag_slen(rate_str) * 6;
    ag_text(SCOPE_X + SCOPE_W - rw - 6, SCOPE_Y + 4, rate_str, AG_ACCENT);

    unsigned total = g_vt.total_samples;
    if (total == 0) return;

    /* Rising zero-crossing trigger stabilization within +-96 samples */
    unsigned base = vt_view_sample();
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
    unsigned wave_col = g_vt.playing ? AG_ACCENT : ag_blend(AG_ACCENT, AG_ACCENT2, 110);
    unsigned fill_col = ag_blend(AG_WELL, wave_col, 55);

    for (int x = 0; x < iw; ++x) {
        unsigned idx = (trig + (unsigned)x) % total;
        int s = (int)g_pcm_buf[idx] - 128; /* -128..+127 */
        int y = cy - (s * (ih / 2 - 2)) / 128;
        y = ag_clamp(y, iy + 1, iy + ih - 2);

        if (y < cy) ag_rect(ix + x, y, 1, cy - y, fill_col);
        else if (y > cy) ag_rect(ix + x, cy + 1, 1, y - cy, fill_col);

        if (x > 0) ag_line(ix + x - 1, prev_y, ix + x, y, wave_col);
        ag_px(ix + x, y, 0xe0f6ffu);
        prev_y = y;
    }
}

static void vt_draw_vu_meters(int clicked, int mx, int my) {
    ag_panel(VU_X, VU_Y, VU_W, VU_H, AG_WELL, AG_BORDER);
    ag_text(VU_X + 6, VU_Y + 4, "4-CH LIVE VU", AG_MUTED);
    ag_text(VU_X + VU_W - 34, VU_Y + 4, "MUTE", AG_MUTED);

    int bar_x = VU_X + 52;
    int segs = 33;
    int bar_w = 134; /* 1px border + 33*4 - 1 + 1px border */

    for (int c = 0; c < VT_CHANS; ++c) {
        int ry = VU_Y + 15 + c * 13;
        int muted = (int)g_vt.mute[c];
        unsigned col = vt_ch_colors[c];

        ag_text(VU_X + 6, ry + 1, vt_ch_short[c], muted ? AG_MUTED : col);

        /* Meter trough */
        ag_rect(bar_x, ry, bar_w, 9, 0x070a10u);
        ag_frame(bar_x, ry, bar_w, 9, 0x1b2436u);

        int lit = (g_vt.ch_vu[c] * segs) / 255;
        int pk = (g_vt.ch_peak[c] * segs) / 255;

        for (int s = 0; s < segs; ++s) {
            int sx = bar_x + 1 + s * 4;
            if (s < lit && !muted) {
                unsigned sc = col;
                if (s >= segs - 5) sc = AG_DANGER;
                else if (s >= segs - 10) sc = AG_WARN;
                ag_rect(sx, ry + 1, 3, 7, sc);
            } else {
                ag_rect(sx, ry + 2, 3, 5, 0x111827u);
            }
        }

        if (pk > 1 && !muted) {
            int ps = ag_clamp(pk - 1, 0, segs - 1);
            ag_rect(bar_x + 1 + ps * 4, ry + 1, 3, 7, 0xffffffu);
        }

        /* Quick mute toggle pill */
        if (ag_button(VU_X + VU_W - 28, ry - 1, 23, 11, muted ? "MT" : "ON",
                      muted, AG_DANGER, clicked, mx, my)) {
            g_vt.mute[c] = (unsigned char)!g_vt.mute[c];
            g_vt.dirty_synth = 1;
        }
    }
}

static void vt_draw_controls(int clicked, int mx, int my, unsigned now_ms) {
    ag_panel(CTRL_X, CTRL_Y, CTRL_W, CTRL_H, AG_PANEL, AG_BORDER);

    /* --- Row 1: Transport, BPM, Songs 1..3, Save/Load .trk, Render WAV, Rate --- */
    int r1y = CTRL_Y + 4;
    if (ag_button(12, r1y, 50, 18, g_vt.playing ? "PAUSE" : "PLAY",
                  g_vt.playing, AG_OK, clicked, mx, my)) {
        g_vt.playing = !g_vt.playing;
    }

    if (ag_slider(65, r1y, 114, 18, "BPM", &g_vt.bpm, VT_BPM_MIN, VT_BPM_MAX,
                  clicked, mx, my)) {
        g_vt.dirty_synth = 1;
    }

    static const char *const song_btn_lbl[VT_SONGS] = { "1 BOOT", "2 CYBER", "3 BOSS" };
    static const int song_btn_x[VT_SONGS] = { 183, 240, 303 };
    static const int song_btn_w[VT_SONGS] = { 54, 60, 54 };
    for (int s = 0; s < VT_SONGS; ++s) {
        if (ag_button(song_btn_x[s], r1y, song_btn_w[s], 18, song_btn_lbl[s],
                      g_vt.song_idx == s, AG_ACCENT2, clicked, mx, my)) {
            vt_load_song(s);
            ag_scpy(g_vt.status_msg, "Loaded song: ", (int)sizeof(g_vt.status_msg));
            vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), vt_song_titles[s]);
        }
    }

    if (ag_button(362, r1y, 62, 18, "SAVE TRK", 0, AG_ACCENT, clicked, mx, my)) {
        vt_save_trk_interactive(now_ms);
    }
    if (ag_button(427, r1y, 62, 18, "LOAD TRK", 0, AG_ACCENT, clicked, mx, my)) {
        vt_load_trk_interactive(now_ms);
    }
    if (ag_button(492, r1y, 78, 18, "RENDER WAV", 0, AG_OK, clicked, mx, my)) {
        vt_render_wav_interactive(now_ms);
    }
    if (ag_button(573, r1y, 55, 18,
                  (g_vt.sample_rate == VT_RATE_LO) ? "8000Hz" : "11kHz",
                  g_vt.sample_rate == VT_RATE_HI, AG_ACCENT, clicked, mx, my)) {
        g_vt.sample_rate = (g_vt.sample_rate == VT_RATE_HI) ? VT_RATE_LO : VT_RATE_HI;
        g_vt.dirty_synth = 1;
        ag_scpy(g_vt.status_msg,
                (g_vt.sample_rate == VT_RATE_HI) ? "DSP sample rate: 11025 Hz"
                                                 : "DSP sample rate: 8000 Hz",
                (int)sizeof(g_vt.status_msg));
    }

    /* --- Row 2: Selected Cell Inspector & Interactive Pattern Edit Bar --- */
    int r2y = CTRL_Y + 25;
    const VtCell *sel = &g_vt.grid[g_vt.sel_row][g_vt.sel_ch];
    unsigned ccol = vt_ch_colors[g_vt.sel_ch];

    char badge[24], rh[3], ns[4];
    vt_hex2(rh, (unsigned)g_vt.sel_row);
    vt_note_str(g_vt.sel_ch, sel->note, ns);
    ag_scpy(badge, "R", (int)sizeof(badge));
    vt_str_append(badge, (int)sizeof(badge), rh);
    vt_str_append(badge, (int)sizeof(badge), " C");
    vt_str_append_int(badge, (int)sizeof(badge), g_vt.sel_ch + 1);
    vt_str_append(badge, (int)sizeof(badge), " ");
    vt_str_append(badge, (int)sizeof(badge), ns);

    ag_panel(12, r2y, 88, 18, AG_WELL, ccol);
    ag_rect(13, r2y + 1, 3, 16, ccol);
    ag_text(19, r2y + 6, badge, 0xffffffu);

    if (ag_button(104, r2y, 38, 18, "N -", 0, ccol, clicked, mx, my)) {
        vt_step_note(-1);
    }
    if (ag_button(144, r2y, 38, 18, "N +", 0, ccol, clicked, mx, my)) {
        vt_step_note(1);
    }
    if (ag_button(185, r2y, 38, 18, "OCT-", 0, ccol, clicked, mx, my)) {
        vt_step_note(g_vt.sel_ch == CH_DRUM ? -1 : -12);
    }
    if (ag_button(225, r2y, 38, 18, "OCT+", 0, ccol, clicked, mx, my)) {
        vt_step_note(g_vt.sel_ch == CH_DRUM ? 1 : 12);
    }
    if (ag_button(266, r2y, 38, 18, "CLR", 0, AG_DANGER, clicked, mx, my)) {
        vt_clear_cell();
    }

    ag_text(309, r2y + 6, "FX:", AG_MUTED);
    for (int f = 0; f < FX_COUNT; ++f) {
        int fx_x = 329 + f * 32;
        if (ag_button(fx_x, r2y, 30, 18, vt_fx_names[f],
                      sel->fx == (unsigned char)f, vt_fx_colors[f], clicked, mx, my)) {
            vt_set_cell_fx((unsigned char)f);
        }
    }

    if (ag_button(460, r2y, 48, 18, "MUTE",
                  g_vt.mute[g_vt.sel_ch], AG_DANGER, clicked, mx, my)) {
        g_vt.mute[g_vt.sel_ch] = (unsigned char)!g_vt.mute[g_vt.sel_ch];
        g_vt.dirty_synth = 1;
    }

    if (ag_button(511, r2y, 54, 18, "FOLLOW",
                  g_vt.follow, AG_ACCENT, clicked, mx, my)) {
        g_vt.follow = !g_vt.follow;
    }

    if (ag_button(568, r2y, 28, 18, "UP", 0, AG_ACCENT, clicked, mx, my)) {
        g_vt.follow = 0;
        g_vt.scroll_row = ag_clamp(g_vt.scroll_row - 4, 0, VT_ROWS - VT_VIS_ROWS);
    }
    if (ag_button(599, r2y, 29, 18, "DN", 0, AG_ACCENT, clicked, mx, my)) {
        g_vt.follow = 0;
        g_vt.scroll_row = ag_clamp(g_vt.scroll_row + 4, 0, VT_ROWS - VT_VIS_ROWS);
    }
}

static void vt_draw_pattern_grid(int clicked, int mx, int my) {
    ag_panel(PAT_X, PAT_Y, PAT_W, PAT_H, AG_PANEL, AG_BORDER);

    int play_row = vt_play_row();
    if (g_vt.playing && g_vt.follow) {
        /* Center the playing row smoothly inside the 14-row window */
        g_vt.scroll_row = ag_clamp(play_row - VT_VIS_ROWS / 2 + 1, 0, VT_ROWS - VT_VIS_ROWS);
    }

    /* Channel Header Row */
    ag_panel(HEX_COL_X, CH_HDR_Y, HEX_COL_W, CH_HDR_H, AG_WELL, AG_BORDER);
    ag_text(HEX_COL_X + 5, CH_HDR_Y + 6, "ROW", AG_MUTED);

    for (int c = 0; c < VT_CHANS; ++c) {
        int cx = CH_COL_X0 + c * CH_COL_STEP;
        int muted = (int)g_vt.mute[c];
        int ch_sel = (g_vt.sel_ch == c);
        unsigned col = vt_ch_colors[c];

        unsigned hbg = ch_sel ? ag_blend(AG_PANEL2, col, 36) : AG_WELL;
        unsigned hbd = ch_sel ? col : AG_BORDER;
        ag_panel(cx, CH_HDR_Y, CH_COL_W, CH_HDR_H, hbg, hbd);
        ag_rect(cx + 1, CH_HDR_Y + 1, CH_COL_W - 2, 2, muted ? AG_BORDER2 : col);
        ag_text_clip(cx + 6, CH_HDR_Y + 6, CH_COL_W - 28,
                     vt_ch_headers[c], muted ? AG_MUTED : AG_TEXT);

        int mx_btn = cx + CH_COL_W - 21;
        int my_btn = CH_HDR_Y + 3;
        if (ag_button(mx_btn, my_btn, 18, 13, "M", muted, AG_DANGER, clicked, mx, my)) {
            g_vt.mute[c] = (unsigned char)!g_vt.mute[c];
            g_vt.dirty_synth = 1;
        } else if (clicked && ag_hit(mx, my, cx, CH_HDR_Y, CH_COL_W, CH_HDR_H)) {
            g_vt.sel_ch = c;
        }
    }

    /* Column Sub-Header Legend */
    ag_rect(HEX_COL_X, SUB_HDR_Y, 608, SUB_HDR_H, 0x0d121du);
    ag_text(HEX_COL_X + 5, SUB_HDR_Y + 2, "HEX", AG_MUTED);
    for (int c = 0; c < VT_CHANS; ++c) {
        int cx = CH_COL_X0 + c * CH_COL_STEP;
        ag_rect(cx - 1, SUB_HDR_Y, 1, SUB_HDR_H, AG_BORDER);
        ag_text(cx + 8,  SUB_HDR_Y + 2, "NOTE",  AG_MUTED);
        ag_text(cx + 38, SUB_HDR_Y + 2, "IN",    AG_MUTED);
        ag_text(cx + 58, SUB_HDR_Y + 2, "FX",    AG_MUTED);
        ag_text(cx + 86, SUB_HDR_Y + 2, "PITCH", AG_MUTED);
    }

    /* 14 Visible Scrolling Pattern Rows */
    for (int v = 0; v < VT_VIS_ROWS; ++v) {
        int row = g_vt.scroll_row + v;
        int ry = GRID_Y0 + v * GRID_ROW_H;
        int is_play = g_vt.playing && (row == play_row);
        int is_beat = ((row & 3) == 0);
        int is_bar  = ((row & 15) == 0);

        unsigned row_bg;
        if (is_play) row_bg = 0x163244u;
        else if (is_bar) row_bg = 0x172033u;
        else if (is_beat) row_bg = 0x131a29u;
        else row_bg = AG_WELL;

        /* Row Hex Cell */
        unsigned hex_bg = is_play ? AG_OK : (is_beat ? 0x1a2338u : 0x0e131fu);
        unsigned hex_fg = is_play ? 0x041509u : (row == g_vt.sel_row ? AG_ACCENT
                                                : (is_beat ? AG_TEXT : AG_MUTED));
        ag_rect(HEX_COL_X, ry, HEX_COL_W, GRID_ROW_H - 1, hex_bg);
        char rh[3];
        vt_hex2(rh, (unsigned)row);
        if (is_play) {
            ag_text(HEX_COL_X + 2, ry + 2, ">", 0x041509u);
            ag_text(HEX_COL_X + 10, ry + 2, rh, hex_fg);
        } else {
            ag_text(HEX_COL_X + 8, ry + 2, rh, hex_fg);
        }

        if (clicked && ag_hit(mx, my, HEX_COL_X, ry, HEX_COL_W, GRID_ROW_H)) {
            g_vt.sel_row = row;
            if (g_vt.total_samples > 0) {
                g_vt.play_sample = ((unsigned)row * g_vt.samples_per_row) % g_vt.total_samples;
            }
        }

        /* 4 Channel Cells */
        for (int c = 0; c < VT_CHANS; ++c) {
            int cx = CH_COL_X0 + c * CH_COL_STEP;
            const VtCell *cell = &g_vt.grid[row][c];
            int is_sel = (row == g_vt.sel_row && c == g_vt.sel_ch);
            int muted = (int)g_vt.mute[c];
            unsigned col = vt_ch_colors[c];

            unsigned cbg = row_bg;
            if (is_sel) {
                cbg = ag_blend(AG_PANEL2, col, 82);
            } else if (is_play && cell->note && !muted) {
                cbg = ag_blend(row_bg, col, 64);
            }
            ag_rect(cx, ry, CH_COL_W, GRID_ROW_H - 1, cbg);
            ag_rect(cx - 1, ry, 1, GRID_ROW_H, AG_BORDER);

            /* Note string */
            char ns[4];
            vt_note_str(c, cell->note, ns);
            unsigned note_fg;
            if (cell->note == 0) {
                note_fg = is_sel ? AG_MUTED : 0x334155u;
            } else if (muted) {
                note_fg = AG_MUTED;
            } else if (is_play || is_sel) {
                note_fg = 0xffffffu;
            } else {
                note_fg = ag_blend(0xffffffu, col, 90);
            }
            ag_text(cx + 8, ry + 2, ns, note_fg);

            /* Instrument 2-digit string */
            char ins[3];
            if (cell->inst) vt_dec2(ins, cell->inst);
            else { ins[0] = '-'; ins[1] = '-'; ins[2] = 0; }
            unsigned ins_fg = cell->inst ? (muted ? AG_MUTED : 0x93c5fdu) : 0x2a3548u;
            ag_text(cx + 38, ry + 2, ins, ins_fg);

            /* Effect 3-char string */
            unsigned fidx = cell->fx % FX_COUNT;
            unsigned fx_fg = (fidx == FX_NONE) ? 0x2e3a52u
                                               : (muted ? AG_MUTED : vt_fx_colors[fidx]);
            ag_text(cx + 58, ry + 2, vt_fx_names[fidx], fx_fg);

            /* Mini pitch / drum visual bar */
            int bx = cx + 86;
            int bw = 50;
            ag_rect(bx, ry + 3, bw, 4, 0x090d16u);
            if (cell->note) {
                int max_n = (c == CH_DRUM) ? VT_DRUM_NOTES : VT_MEL_NOTES;
                int pw = 6 + (((int)cell->note - 1) * (bw - 6)) / ag_max(max_n - 1, 1);
                pw = ag_clamp(pw, 6, bw);
                unsigned bcol = muted ? AG_BORDER2
                                      : (is_play ? 0xffffffu : ag_blend(AG_PANEL, col, 185));
                ag_rect(bx, ry + 3, pw, 4, bcol);
            }

            if (is_sel) {
                ag_frame(cx, ry, CH_COL_W, GRID_ROW_H - 1, 0xffffffu);
            }

            /* Click cell to select; clicking already-selected FX cycles effect,
             * clicking already-selected empty note inserts brush note */
            if (clicked && ag_hit(mx, my, cx, ry, CH_COL_W, GRID_ROW_H)) {
                int was_sel = is_sel;
                g_vt.sel_row = row;
                g_vt.sel_ch = c;
                g_vt.follow = 0;
                if (was_sel) {
                    if (mx >= cx + 54 && mx < cx + 84) {
                        vt_set_cell_fx((unsigned char)((cell->fx + 1u) % FX_COUNT));
                    } else if (cell->note == 0) {
                        vt_step_note(0);
                    }
                }
            }
        }

        /* Crisp divider on beat boundaries */
        if (((row + 1) & 3) == 0 && v < VT_VIS_ROWS - 1) {
            ag_rect(HEX_COL_X, ry + GRID_ROW_H - 1, 608, 1, 0x24314au);
        }
    }

    /* Clickable Vertical Scrollbar */
    ag_panel(SB_X, GRID_Y0, SB_W, SB_H, AG_WELL, AG_BORDER);
    int thumb_h = (VT_VIS_ROWS * (SB_H - 4)) / VT_ROWS;
    if (thumb_h < 18) thumb_h = 18;
    int max_scroll = VT_ROWS - VT_VIS_ROWS;
    int thumb_y = GRID_Y0 + 2 + (g_vt.scroll_row * (SB_H - 4 - thumb_h)) / ag_max(max_scroll, 1);
    ag_rect(SB_X + 2, thumb_y, SB_W - 4, thumb_h, g_vt.follow ? AG_OK : AG_ACCENT);

    if (clicked && ag_hit(mx, my, SB_X - 2, GRID_Y0, SB_W + 4, SB_H)) {
        g_vt.follow = 0;
        int rel = ag_clamp(my - GRID_Y0, 0, SB_H - 1);
        g_vt.scroll_row = ag_clamp((rel * max_scroll) / ag_max(SB_H - 1, 1), 0, max_scroll);
    }
}

static void vt_draw_frame(int clicked, int mx, int my, unsigned now_ms) {
    ag_clear(AG_BG);

    /* Top bar with song title & live BPM/action pill */
    char pill[32];
    if (g_vt.top_badge[0] && (int)(g_vt.badge_until_ms - now_ms) > 0) {
        ag_scpy(pill, g_vt.top_badge, (int)sizeof(pill));
    } else {
        ag_scpy(pill, g_vt.playing ? "PLAY " : "STOP ", (int)sizeof(pill));
        vt_str_append_int(pill, (int)sizeof(pill), g_vt.bpm);
        vt_str_append(pill, (int)sizeof(pill), " BPM");
    }
    ag_topbar("VIBETRACKER", g_vt.title, pill);

    vt_draw_oscilloscope();
    vt_draw_vu_meters(clicked, mx, my);
    vt_draw_controls(clicked, mx, my, now_ms);
    vt_draw_pattern_grid(clicked, mx, my);

    /* Right status bar stats */
    char right[44];
    unsigned sr = (g_vt.sample_rate > 0) ? g_vt.sample_rate : VT_RATE_HI;
    unsigned tenths = (g_vt.total_samples * 10u + sr / 2u) / sr;
    ag_scpy(right, "", (int)sizeof(right));
    vt_str_append_int(right, (int)sizeof(right), (long)g_vt.total_samples);
    vt_str_append(right, (int)sizeof(right), " smp ");
    vt_str_append_int(right, (int)sizeof(right), (long)(tenths / 10u));
    vt_str_append(right, (int)sizeof(right), ".");
    vt_str_append_int(right, (int)sizeof(right), (long)(tenths % 10u));
    vt_str_append(right, (int)sizeof(right), "s");

    ag_statusbar(g_vt.status_msg, right);
}

/* --- Keyboard Handler --- */

static int vt_handle_key(int key, unsigned now_ms) {
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1; /* Quit cleanly */
    }
    switch (key) {
    case ' ':
        g_vt.playing = !g_vt.playing;
        break;
    case 'w': case 'W': case 'k': case 'K':
        g_vt.follow = 0;
        g_vt.sel_row = (g_vt.sel_row + VT_ROWS - 1) % VT_ROWS;
        vt_ensure_sel_visible();
        break;
    case 'j': case 'J': case '\n':
        g_vt.follow = 0;
        g_vt.sel_row = (g_vt.sel_row + 1) % VT_ROWS;
        vt_ensure_sel_visible();
        break;
    case 'a': case 'A': case 'h': case 'H':
        g_vt.sel_ch = (g_vt.sel_ch + VT_CHANS - 1) % VT_CHANS;
        break;
    case 'd': case 'D': case '\t':
        g_vt.sel_ch = (g_vt.sel_ch + 1) % VT_CHANS;
        break;
    case '+': case '=':
        vt_step_note(1);
        break;
    case '-': case '_':
        vt_step_note(-1);
        break;
    case ',': case '<':
        vt_step_note(g_vt.sel_ch == CH_DRUM ? -1 : -12);
        break;
    case '.': case '>':
        vt_step_note(g_vt.sel_ch == CH_DRUM ? 1 : 12);
        break;
    case 'x': case 'X': case '\b':
        vt_clear_cell();
        break;
    case 'e': case 'E':
        vt_set_cell_fx((unsigned char)((g_vt.grid[g_vt.sel_row][g_vt.sel_ch].fx + 1u) % FX_COUNT));
        break;
    case 'm': case 'M':
        g_vt.mute[g_vt.sel_ch] = (unsigned char)!g_vt.mute[g_vt.sel_ch];
        g_vt.dirty_synth = 1;
        break;
    case '1': case '2': case '3': {
        int s = key - '1';
        vt_load_song(s);
        ag_scpy(g_vt.status_msg, "Loaded song: ", (int)sizeof(g_vt.status_msg));
        vt_str_append(g_vt.status_msg, (int)sizeof(g_vt.status_msg), vt_song_titles[s]);
        break;
    }
    case '[': case '{':
        g_vt.bpm = ag_clamp(g_vt.bpm - 4, VT_BPM_MIN, VT_BPM_MAX);
        g_vt.dirty_synth = 1;
        break;
    case ']': case '}':
        g_vt.bpm = ag_clamp(g_vt.bpm + 4, VT_BPM_MIN, VT_BPM_MAX);
        g_vt.dirty_synth = 1;
        break;
    case 'f': case 'F':
        g_vt.follow = !g_vt.follow;
        break;
    case 'c': case 'C':
        vt_clear_grid();
        ag_scpy(g_vt.status_msg, "Cleared pattern (press 1-3 to reload a built-in song)",
                (int)sizeof(g_vt.status_msg));
        break;
    case 'o': case 'O':
        vt_save_trk_interactive(now_ms);
        break;
    case 'l': case 'L':
        vt_load_trk_interactive(now_ms);
        break;
    case 's': case 'S':
        vt_render_wav_interactive(now_ms);
        break;
    default:
        break;
    }
    return 0;
}

/* --- CLI Help & Headless Self-Test --- */

static void vt_print_help(void) {
    vibe_print(
        "VibeTracker - 4-Channel Retro Chiptune Music Tracker DAW (640x360)\n"
        "Usage: run vibetracker [options]\n"
        "  (no args)     Launch interactive 4-channel chiptune tracker studio\n"
        "  --self-test   Synthesize Track #1 to /home/user/vibetracker-test.wav\n"
        "                and /home/user/vibetracker-test.trk, verify, exit 0\n"
        "  --help        Show this usage information\n"
        "Studio keys:\n"
        "  Space: Play/Pause     W/J/Enter: Row Up/Down   A/D/Tab: Channel L/R\n"
        "  +/-: Note pitch       ,/.: Octave -/+          X/Bksp: Clear cell\n"
        "  E: Cycle FX (ARP/VIB/CUT)   M: Mute channel    [/]: BPM (80-180)\n"
        "  1-3: Built-in songs   O: Save .trk  L: Load .trk  S: Render WAV\n"
        "  F: Auto-scroll follow C: Clear pattern         Q/Esc: Quit\n"
    );
}

static int vt_run_self_test(void) {
    if (vt_alloc_buffers() < 0) {
        vibe_print("vibetracker: alloc failed\n");
        return 1;
    }

    g_vt.sample_rate = VT_RATE_HI;
    vt_load_song(0); /* Track #1: VibeOS Boot Theme */
    vt_synthesize();

    if (g_vt.total_samples == 0 || g_vt.total_samples > VT_MAX_SAMPLES) {
        vibe_print("vibetracker: invalid sample count\n");
        return 1;
    }

    /* Verify genuine DSP waveform energy (not silence) */
    int lo = 255, hi = 0;
    for (unsigned i = 0; i < g_vt.total_samples; ++i) {
        int val = (int)g_pcm_buf[i];
        if (val < lo) lo = val;
        if (val > hi) hi = val;
    }
    if (hi - lo < 40) {
        vibe_print("vibetracker: silent audio output\n");
        return 1;
    }

    /* Verify all 4 channels generated real audio energy */
    for (int c = 0; c < VT_CHANS; ++c) {
        unsigned peak = 0;
        for (int s = 0; s < VT_VU_SLICES; ++s) {
            if (g_vt.vu_map[c][s] > peak) peak = g_vt.vu_map[c][s];
        }
        if (peak < 20u) {
            vibe_print("vibetracker: silent channel\n");
            return 1;
        }
    }

    /* Export Track #1 to /home/user/vibetracker-test.wav */
    const char *wav_path = "/home/user/vibetracker-test.wav";
    long wrc = ag_save_wav_u8(wav_path, g_pcm_buf, g_vt.total_samples, g_vt.sample_rate);
    if (wrc == -VIBE_EEXIST) {
        long sz = vibe_file_size(wav_path);
        if (sz <= 44) {
            vibe_print("vibetracker: existing test wav invalid\n");
            return 1;
        }
    } else if (wrc <= 44) {
        vibe_print("vibetracker: wav export failed\n");
        return 1;
    }

    /* Serialize Track #1 to .trk, save to /home/user/vibetracker-test.trk, and verify roundtrip */
    VtCell orig_grid[VT_ROWS][VT_CHANS];
    vu_memcpy(orig_grid, g_vt.grid, sizeof(orig_grid));
    int orig_bpm = g_vt.bpm;

    char *trk_buf = (char *)ag_io_scratch;
    unsigned trk_len = vt_serialize_trk(trk_buf, 65000u);
    if (trk_len < 64u) {
        vibe_print("vibetracker: trk serialize failed\n");
        return 1;
    }

    const char *trk_path = "/home/user/vibetracker-test.trk";
    long trc = vibe_save_file(trk_path, trk_buf, trk_len);
    if (trc == -VIBE_EEXIST) {
        long sz = vibe_file_size(trk_path);
        if (sz <= 0) {
            vibe_print("vibetracker: existing test trk invalid\n");
            return 1;
        }
    } else if (trc <= 0) {
        vibe_print("vibetracker: trk save failed\n");
        return 1;
    }

    /* Roundtrip parse verification */
    vt_clear_grid();
    g_vt.bpm = 90;
    int parsed_rows = vt_parse_trk(trk_buf, trk_len);
    if (parsed_rows != VT_ROWS || g_vt.bpm != orig_bpm ||
        vu_memcmp(g_vt.grid, orig_grid, sizeof(orig_grid)) != 0) {
        vibe_print("vibetracker: trk roundtrip mismatch\n");
        return 1;
    }

    vibe_print("vibetracker: OK\n");
    return 0;
}

/* --- Entry Point --- */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vt_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vt_run_self_test();
        }
        vibe_print("vibetracker: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vt_print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibetracker: canvas unavailable\n");
        return 1;
    }
    if (vt_alloc_buffers() < 0) {
        vibe_print("vibetracker: out of memory\n");
        return 1;
    }

    g_vt.sample_rate = VT_RATE_HI;
    g_vt.playing = 1;
    g_vt.follow = 1;
    g_vt.sel_row = 0;
    g_vt.sel_ch = CH_PULSE;
    g_vt.scroll_row = 0;
    vt_load_song(0);
    vt_synthesize();

    ag_scpy(g_vt.status_msg,
            "Space:Play  W/J/A/D:Move  +/-:Note  X:Clr  E:FX  M:Mute  O:Save  S:WAV  Q:Quit",
            (int)sizeof(g_vt.status_msg));

    unsigned last_ms = (unsigned)vibe_clock_ms();

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 200u) dt_ms = 200u;
        last_ms = now_ms;

        if (g_vt.playing && g_vt.total_samples > 0 && dt_ms > 0) {
            unsigned long long acc =
                (unsigned long long)dt_ms * (unsigned long long)g_vt.sample_rate +
                (unsigned long long)g_vt.play_frac;
            unsigned adv = (unsigned)(acc / 1000u);
            g_vt.play_frac = (unsigned)(acc % 1000u);
            g_vt.play_sample = (g_vt.play_sample + adv) % g_vt.total_samples;
        }

        /* Drain queued keyboard input */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (vt_handle_key((int)k, now_ms)) { quit = 1; break; }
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

        if (g_vt.dirty_synth) vt_synthesize();
        vt_update_vu();
        vt_draw_frame(clicked, mx, my, now_ms);

        /* Immediate visual refresh if click modified pattern or cursor */
        if (g_vt.dirty_synth) {
            vt_synthesize();
            vt_update_vu();
            vt_draw_frame(0, 0, 0, now_ms);
        } else if (clicked) {
            vt_update_vu();
            vt_draw_frame(0, 0, 0, now_ms);
        }

        if (ag_present() < 0) break;
        vibe_sleep(25);
    }

    return 0;
}
