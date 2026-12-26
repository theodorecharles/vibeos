/* VibeRadio — Interactive Morse Code (CW) Encoder/Decoder Studio,
 * Live Audio Keyer & Animated 60 FPS RF Spectrum Waterfall Explorer for VibeOS.
 *
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Pure integer math, zero host libc.
 *
 * Features:
 *   Tab 1: Complete ITU International Morse (A-Z, 0-9, 18 punctuation symbols),
 *          editable message box + presets (SOS, CQ, VIBEOS, PANGRAM), live
 *          dot/dash display, glowing amber signal lamp + sidetone waveform,
 *          smooth scrolling Morse timing tape, WPM (5..30) & Sidetone (400..1000 Hz)
 *          sliders, live vibe_audio_synth CW playback (gracefully ignoring
 *          -VIBE_ENOSYS), interactive Manual Tap Key (DOT/DASH -> live English
 *          decoder with Morse tree preview), clickable ITU reference chart, and
 *          8-bit mono PCM WAV export (/home/user/morse.wav).
 *   Tab 2: Live 60 FPS scrolling color RF Spectrogram Waterfall (PLASMA & VIRIDIS
 *          heat palettes), live FFT panadapter with peak-hold & dBm graticule,
 *          real-time ITU-keyed CW beacons, wideband FM carriers, AM carriers
 *          with modulated sidebands, OFDM/FHSS ISM signals, tunable continuous
 *          RF frequency dial across 7 ITU allocation bands (LF, MF, HF Shortwave,
 *          VHF FM, Aviation, UHF, 2.4GHz), live S-meter & integer wavelength.
 *   Export: BMP screenshot (/home/user/viberadio.bmp via 'e' or BMP button).
 *   CLI:    --help, --self-test.
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* -------------------------------------------------------------------------
 * Constants & Palette
 * ------------------------------------------------------------------------- */
#define VR_TEXT_MAX       64
#define VR_MORSE_MAX      512
#define VR_DECODED_MAX    120
#define VR_MAX_UNITS      2048
#define VR_MAX_PULSES     512
#define VR_WAV_MAX_SAMP   65492u

#define VR_WPM_MIN        5
#define VR_WPM_MAX        30
#define VR_FREQ_MIN       400
#define VR_FREQ_MAX       1000

#define VR_AUDIO_BUS_SYNTH  4u
#define VR_AUDIO_WAVE_SINE  0u

/* Tab 2 RF Waterfall dimensions */
#define WF_X              10
#define WF_Y              124
#define WF_W              412
#define WF_H              154
#define PAN_X             10
#define PAN_Y             30
#define PAN_W             412
#define PAN_H             86
#define WF_BAR_X          426
#define WF_BAR_W          8

#define VR_BAND_COUNT     7
#define VR_DIAL_MAX       699   /* 100 steps per band across 7 RF bands */

/* Radio Studio Accent Colors */
#define COL_AMBER         0xf59e0bu
#define COL_AMBER_HI      0xfde047u
#define COL_AMBER_CORE    0xfffbebu
#define COL_AMBER_DIM     0x452b08u
#define COL_CYAN          0x38bdf8u
#define COL_CYAN_HI       0xa5f3fcu
#define COL_GREEN         0x22c55eu
#define COL_RED           0xef4444u
#define COL_VIOLET        0xa855f7u
#define COL_DEEP          0x070b12u
#define COL_LCD           0x060b14u

enum {
    TAB_MORSE = 0,
    TAB_RF    = 1
};

enum {
    PAL_PLASMA  = 0,
    PAL_VIRIDIS = 1
};

enum {
    SIG_CW   = 0,
    SIG_FM   = 1,
    SIG_AM   = 2,
    SIG_OFDM = 3,
    SIG_FHSS = 4
};

/* -------------------------------------------------------------------------
 * Complete ITU-R M.1677-1 International Morse Table (54 unique symbols)
 * ------------------------------------------------------------------------- */
typedef struct {
    char ch;
    const char *code;
} MorseEntry;

static const MorseEntry g_itu_morse[] = {
    /* Letters A-Z (26) */
    { 'A', ".-"      }, { 'B', "-..."    }, { 'C', "-.-."    }, { 'D', "-.."     },
    { 'E', "."       }, { 'F', "..-."    }, { 'G', "--."     }, { 'H', "...."    },
    { 'I', ".."      }, { 'J', ".---"    }, { 'K', "-.-"     }, { 'L', ".-.."    },
    { 'M', "--"      }, { 'N', "-."      }, { 'O', "---"     }, { 'P', ".--."    },
    { 'Q', "--.-"    }, { 'R', ".-."     }, { 'S', "..."     }, { 'T', "-"       },
    { 'U', "..-"     }, { 'V', "...-"    }, { 'W', ".--"     }, { 'X', "-..-"    },
    { 'Y', "-.--"    }, { 'Z', "--.."    },
    /* Digits 0-9 (10) */
    { '0', "-----"   }, { '1', ".----"   }, { '2', "..---"   }, { '3', "...--"   },
    { '4', "....-"   }, { '5', "....."   }, { '6', "-...."   }, { '7', "--..."   },
    { '8', "---.."   }, { '9', "----."   },
    /* ITU Punctuation (18) */
    { '.', ".-.-.-"  }, { ',', "--..--"  }, { '?', "..--.."  }, { '\'', ".----." },
    { '!', "-.-.--"  }, { '/', "-..-."   }, { '(', "-.--."   }, { ')', "-.--.-"  },
    { '&', ".-..."   }, { ':', "---..."  }, { ';', "-.-.-."  }, { '=', "-...-"   },
    { '+', ".-.-."   }, { '-', "-....-"  }, { '_', "..--.-"  }, { '"', ".-..-."  },
    { '$', "...-..-" }, { '@', ".--.-."  }
};

#define ITU_MORSE_COUNT ((int)(sizeof(g_itu_morse) / sizeof(g_itu_morse[0])))

static const char *const g_presets[4] = {
    "SOS",
    "CQ CQ DE VIBE K",
    "VIBEOS CQ DE VIBE K",
    "THE QUICK BROWN FOX JUMPS OVER LAZY DOG"
};

/* -------------------------------------------------------------------------
 * RF Band Allocation & Simulated Transmitter Tables
 * ------------------------------------------------------------------------- */
typedef struct {
    const char *short_name;
    const char *full_name;
    const char *range_str;
    const char *mode_str;
    const char *prop_str;
    const char *alloc_line1;
    const char *alloc_line2;
    unsigned min_khz;
    unsigned max_khz;
    unsigned span_khz;
    int use_mhz;
    int decimals;
    unsigned accent;
} RfBand;

static const RfBand g_rf_bands[VR_BAND_COUNT] = {
    {
        "LF", "LF LONGWAVE", "30 - 300 kHz", "CW / NDB / AM",
        "Groundwave (1000+ km)",
        "Aero NDB CW Beacons & WWVB",
        "Time Signals, LW Broadcast",
        30u, 300u, 40u, 0, 1, 0x38bdf8u
    },
    {
        "MF", "MF MEDIUMWAVE", "500 - 1700 kHz", "AM / CW / NAV",
        "Ground + Night Skywave",
        "AM Broadcast & 500kHz SOS",
        "NAVTEX & 160m Amateur CW",
        500u, 1700u, 120u, 0, 0, 0x22c55eu
    },
    {
        "HF", "HF SHORTWAVE", "3.0 - 30.0 MHz", "CW / SSB / AM",
        "Ionospheric Skywave",
        "Ham CW/SSB (80m-10m) & WWV",
        "Intl Shortwave Broadcast",
        3000u, 30000u, 120u, 1, 3, 0xf59e0bu
    },
    {
        "VHF FM", "VHF FM BCST", "88.0 - 108.0 MHz", "WFM Stereo",
        "Line-of-Sight Troposphere",
        "Wideband FM Broadcast Radio",
        "19kHz Pilot & RDS Subcarrier",
        88000u, 108000u, 1200u, 1, 2, 0xa855f7u
    },
    {
        "AVIA", "VHF AVIATION", "108.0 - 137.0 MHz", "AM / VOR CW",
        "Air-to-Ground LOS",
        "VOR/ILS Nav Beacons (CW ID)",
        "AM Airband ATC & 121.5 Guard",
        108000u, 137000u, 400u, 1, 3, 0x06b6d4u
    },
    {
        "UHF", "UHF 70CM / SAT", "400.0 - 470.0 MHz", "CW / NBFM / SAT",
        "LOS & Orbital LEO Sat",
        "70cm Amateur & CubeSat CW",
        "FRS/GMRS, Weather & Trunking",
        400000u, 470000u, 600u, 1, 3, 0xf43f5eu
    },
    {
        "2.4GHz", "2.4 GHz ISM", "2400 - 2484 MHz", "OFDM / FHSS / CW",
        "Short-Range Local ISM",
        "Wi-Fi 802.11 Channels 1-13",
        "Bluetooth FHSS & RF Beacons",
        2400000u, 2484000u, 44000u, 1, 1, 0xec4899u
    }
};

typedef struct {
    int type;            /* SIG_CW, SIG_FM, SIG_AM, SIG_OFDM, SIG_FHSS */
    int offset_permil;   /* -460..+460 relative to band view center (panning offset) */
    int width_bins;      /* Half-width in FFT bins */
    int strength;        /* Peak amplitude 40..220 */
    int mod_rate;        /* Modulation speed parameter */
    const char *label;   /* Short callout tag on panadapter */
    const char *cw_msg;  /* Real ITU Morse message for CW beacons */
} RfEmitter;

#define VR_EMITTERS_PER_BAND 5

static const RfEmitter g_band_emitters[VR_BAND_COUNT][VR_EMITTERS_PER_BAND] = {
    /* 0: LF */
    {
        { SIG_CW,   -340,  2, 185, 16, "NDB VB",  "VVV VB" },
        { SIG_CW,   -110,  2, 210, 14, "WWVB CW", "VIBE 60K" },
        { SIG_AM,    130, 14, 175, 11, "LW AM",   "LW" },
        { SIG_CW,    310,  2, 160, 18, "2200M",   "CQ DE VIBE" },
        { SIG_AM,   -240, 10, 120,  9, "DGPS",    "DG" }
    },
    /* 1: MF */
    {
        { SIG_CW,   -350,  2, 205, 16, "500K SOS", "SOS DE VIBE" },
        { SIG_AM,   -140, 18, 210, 13, "AM BCST1", "AM" },
        { SIG_AM,    110, 20, 195, 17, "AM BCST2", "AM" },
        { SIG_CW,    280,  2, 175, 20, "160M CW",  "CQ 160M" },
        { SIG_FM,    390, 12, 135, 10, "NAVTEX",   "NX" }
    },
    /* 2: HF Shortwave — showcases CW beacons, AM sidebands & NBFM together */
    {
        { SIG_FM,   -360, 14, 155, 15, "NBFM RPT", "FM" },
        { SIG_CW,   -190,  2, 200, 16, "CQ DX",    "CQ DX DE VIBE" },
        { SIG_CW,      0,  2, 220, 18, "VIBEOS",   "VIBEOS 2026" },
        { SIG_AM,    210, 18, 205, 14, "SW AM",    "SW" },
        { SIG_CW,    380,  2, 170, 22, "WWV 14M",  "VVV TEST" }
    },
    /* 3: VHF FM */
    {
        { SIG_FM,   -340, 24, 210, 19, "FM 97.9",  "FM" },
        { SIG_FM,   -100, 26, 225, 15, "VIBE FM",  "FM" },
        { SIG_FM,    160, 24, 195, 23, "STEREO",   "FM" },
        { SIG_CW,    350,  2, 150, 18, "FM ID",    "DE VIBE" },
        { SIG_AM,   -230, 12, 115, 12, "SCA AUX",  "AM" }
    },
    /* 4: Aviation */
    {
        { SIG_CW,   -310,  2, 205, 15, "VOR ID",   "VBR VOR" },
        { SIG_AM,   -110, 15, 185, 16, "ATC TWR",  "AM" },
        { SIG_AM,     60, 16, 215, 12, "121.5 AM", "AM" },
        { SIG_CW,    240,  2, 190, 18, "ILS BCN",  "SOS GUARD" },
        { SIG_AM,    380, 13, 155, 19, "ATIS AM",  "AM" }
    },
    /* 5: UHF */
    {
        { SIG_CW,   -330,  2, 195, 20, "SAT CW",   "VIBE SAT 73" },
        { SIG_FM,   -130, 16, 205, 17, "70CM FM",  "FM" },
        { SIG_CW,     40,  2, 210, 16, "UHF BCN",  "VVV DE VIBE" },
        { SIG_AM,    200, 14, 165, 13, "NOAA APT", "AM" },
        { SIG_FM,    360, 18, 180, 21, "GMRS FM",  "FM" }
    },
    /* 6: 2.4GHz ISM */
    {
        { SIG_OFDM, -270, 36, 185, 14, "WIFI CH1", "WF" },
        { SIG_FHSS,  -80,  4, 215, 29, "BT FHSS",  "BT" },
        { SIG_OFDM,   30, 38, 205, 19, "WIFI CH6", "WF" },
        { SIG_CW,    230,  2, 190, 20, "ISM CW",   "VIBE 2G4" },
        { SIG_OFDM,  350, 34, 175, 16, "WIFI C11", "WF" }
    }
};

/* -------------------------------------------------------------------------
 * Timeline & Application State
 * ------------------------------------------------------------------------- */
typedef struct {
    int start_u;
    int len_u;
    int text_idx;
    int elem_idx;
    int is_dash;
} CwPulse;

typedef struct {
    int start_u;
    int end_u;
    int text_idx;
    char ch;
} CwCharSpan;

typedef struct {
    /* Navigation & shared UI */
    int active_tab;
    int editing_text;
    int quit_req;
    unsigned long start_ms;
    unsigned long last_frame_ms;

    /* Toast notification */
    char toast[96];
    unsigned toast_color;
    unsigned long toast_until_ms;

    /* Tab 1: Morse CW Studio */
    char text[VR_TEXT_MAX];
    char encoded[VR_MORSE_MAX];
    int wpm;
    int sidetone_hz;
    int playing;
    int loop_play;
    int audio_enabled;
    int audio_nosys;
    int play_pos_ms;
    int last_fired_pulse;
    int active_pulse_idx;
    int active_span_idx;
    int lamp_tx_on;
    int ref_page;          /* 0 = A-R, 1 = S-9, 2 = SYM */
    int ref_hl_idx;        /* Highlighted ITU index */
    unsigned long ref_hl_until_ms;

    /* CW timeline */
    unsigned char unit_map[VR_MAX_UNITS];
    CwPulse pulses[VR_MAX_PULSES];
    int pulse_count;
    CwCharSpan spans[VR_TEXT_MAX];
    int span_count;
    int total_units;
    int msg_units;         /* Excluding trailing loop silence */

    /* Audition mini-sequence when clicking ITU chart */
    char audition_code[10];
    int audition_pos;
    unsigned long audition_next_ms;
    unsigned long audition_lamp_until_ms;

    /* Manual Tap Key & Live Morse Decoder */
    char tap_buf[10];
    int tap_len;
    char decoded[VR_DECODED_MAX];
    int decoded_len;
    int tap_auto_commit;
    unsigned long tap_last_ms;
    unsigned long tap_lamp_until_ms;
    unsigned long tap_dot_flash_until;
    unsigned long tap_dash_flash_until;

    /* Tab 2: RF Spectrum Waterfall & Band Explorer */
    int dial_pos;          /* 0..699 continuous across 7 bands */
    int band_idx;          /* 0..6 derived from dial_pos */
    int vfo_bin;           /* Tuned bin inside panadapter/waterfall 0..WF_W-1 */
    int palette_idx;       /* PAL_PLASMA or PAL_VIRIDIS */
    int wf_running;        /* 1 = live 60 FPS scroll, 0 = frozen */
    int rf_gain;           /* 0..100 */
    int rf_squelch;        /* 0..100 */
    int rf_monitor;        /* 0/1 optional CW monitor tone */
    unsigned long rf_last_mon_ms;
    unsigned wf_head;      /* Ring buffer top row */
    unsigned wf_frame;     /* Frame counter for smooth physics */
    unsigned prng;         /* Fast xorshift32 PRNG */
    int smeter_val;        /* Smoothed 0..255 */
    int smeter_dbm;        /* -120..-10 dBm */
    unsigned char cur_row[WF_W];
    unsigned char peak_row[WF_W];
} VibeRadio;

static VibeRadio vr;
static unsigned char *g_pcm_buf = (unsigned char *)0;
static unsigned char *g_wf_hist = (unsigned char *)0;
static unsigned g_lut_plasma[256];
static unsigned g_lut_viridis[256];

/* -------------------------------------------------------------------------
 * Freestanding String & Math Helpers
 * ------------------------------------------------------------------------- */
static void vr_str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void vr_str_cat_ch(char *dst, int cap, char c) {
    int n = ag_slen(dst);
    if (n < cap - 1) {
        dst[n++] = c;
        dst[n] = 0;
    }
}

static void vr_str_cat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    vr_str_cat(dst, cap, num);
}

static void vr_set_toast(const char *msg, unsigned color, unsigned long now_ms) {
    ag_scpy(vr.toast, msg, (int)sizeof(vr.toast));
    vr.toast_color = color;
    vr.toast_until_ms = now_ms + 3600ul;
}

static unsigned vr_rand(void) {
    unsigned x = vr.prng;
    if (x == 0u) x = 0x51a7c39du;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    vr.prng = x;
    return x;
}

/* Safe audio synth wrapper — gracefully ignores -VIBE_ENOSYS or hardware errors */
static void vr_synth_tone(unsigned voice, unsigned freq_hz, unsigned vol, unsigned ms) {
    if (!vr.audio_enabled) return;
    if (freq_hz < 20u || ms == 0u) {
        (void)vibe_audio_synth(voice & 3u, VR_AUDIO_BUS_SYNTH, VR_AUDIO_WAVE_SINE, 0u, 0u, 0u);
        return;
    }
    if (ms > 4000u) ms = 4000u;
    long rc = vibe_audio_synth(voice & 3u, VR_AUDIO_BUS_SYNTH, VR_AUDIO_WAVE_SINE,
                               freq_hz, vol, ms);
    if (rc == -VIBE_ENOSYS) {
        vr.audio_nosys = 1;
    }
}

static void vr_synth_stop_all(void) {
    (void)vibe_audio_synth(0u, VR_AUDIO_BUS_SYNTH, VR_AUDIO_WAVE_SINE, 0u, 0u, 0u);
    (void)vibe_audio_synth(1u, VR_AUDIO_BUS_SYNTH, VR_AUDIO_WAVE_SINE, 0u, 0u, 0u);
}

/* -------------------------------------------------------------------------
 * ITU Morse Encoder / Decoder Engine
 * ------------------------------------------------------------------------- */
static int vr_morse_index_of_char(char c) {
    char u = vu_toupper(c);
    for (int i = 0; i < ITU_MORSE_COUNT; ++i) {
        if (g_itu_morse[i].ch == u) return i;
    }
    return -1;
}

static const char *vr_morse_lookup_char(char c) {
    int idx = vr_morse_index_of_char(c);
    return idx >= 0 ? g_itu_morse[idx].code : (const char *)0;
}

static char vr_morse_decode_sym(const char *sym) {
    if (!sym || !sym[0]) return 0;
    for (int i = 0; i < ITU_MORSE_COUNT; ++i) {
        if (ag_streq(g_itu_morse[i].code, sym)) return g_itu_morse[i].ch;
    }
    return 0;
}

static int vr_morse_encode(const char *plain, char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    if (!plain) return 0;

    int pos = 0;
    int need_space = 0;
    int need_word_sep = 0;

    for (int i = 0; plain[i]; ++i) {
        char c = plain[i];
        if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (pos > 0) need_word_sep = 1;
            continue;
        }
        const char *code = vr_morse_lookup_char(c);
        if (!code) continue;

        if (need_word_sep) {
            if (pos + 3 < cap) {
                out[pos++] = ' ';
                out[pos++] = '/';
                out[pos++] = ' ';
            }
            need_word_sep = 0;
            need_space = 0;
        } else if (need_space) {
            if (pos + 1 < cap) out[pos++] = ' ';
        }

        for (int k = 0; code[k] && pos + 1 < cap; ++k) {
            out[pos++] = code[k];
        }
        need_space = 1;
    }
    out[pos] = 0;
    return pos;
}

static int vr_morse_decode(const char *morse, char *out, int cap) {
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    if (!morse) return 0;

    int pos = 0;
    int i = 0;
    while (morse[i]) {
        int spaces = 0;
        while (morse[i] == ' ' || morse[i] == '\t' || morse[i] == '\n' || morse[i] == '\r') {
            ++spaces;
            ++i;
        }
        if (!morse[i]) break;

        if (spaces >= 2 && pos > 0 && out[pos - 1] != ' ' &&
            morse[i] != '/' && morse[i] != '|') {
            if (pos + 1 < cap) out[pos++] = ' ';
        }

        char tok[16];
        int tlen = 0;
        while (morse[i] && morse[i] != ' ' && morse[i] != '\t' &&
               morse[i] != '\n' && morse[i] != '\r') {
            if (tlen < 15) tok[tlen++] = morse[i];
            ++i;
        }
        tok[tlen] = 0;

        if (tlen == 1 && (tok[0] == '/' || tok[0] == '|')) {
            if (pos > 0 && out[pos - 1] != ' ' && pos + 1 < cap) {
                out[pos++] = ' ';
            }
        } else {
            char ch = vr_morse_decode_sym(tok);
            if (!ch) ch = '?';
            if (pos + 1 < cap) out[pos++] = ch;
        }
    }

    while (pos > 0 && out[pos - 1] == ' ') --pos;
    out[pos] = 0;
    return pos;
}

/* Rebuild CW unit timeline, pulses, and character spans whenever vr.text changes */
static void vr_rebuild_timeline(void) {
    vr_morse_encode(vr.text, vr.encoded, VR_MORSE_MAX);
    vu_memset(vr.unit_map, 0, sizeof(vr.unit_map));
    vr.pulse_count = 0;
    vr.span_count = 0;

    int u = 0;
    int pending_word_gap = 0;
    int had_char = 0;

    for (int i = 0; vr.text[i]; ++i) {
        char c = vr.text[i];
        if (c == ' ' || c == '\t') {
            if (had_char) pending_word_gap = 1;
            continue;
        }
        const char *code = vr_morse_lookup_char(c);
        if (!code) continue;

        if (had_char) {
            u += pending_word_gap ? 7 : 3;
            pending_word_gap = 0;
        }

        int span_start = u;
        for (int e = 0; code[e]; ++e) {
            int is_dash = (code[e] == '-');
            int len = is_dash ? 3 : 1;
            if (u + len >= VR_MAX_UNITS - 8) break;

            if (vr.pulse_count < VR_MAX_PULSES) {
                CwPulse *p = &vr.pulses[vr.pulse_count++];
                p->start_u = u;
                p->len_u = len;
                p->text_idx = i;
                p->elem_idx = e;
                p->is_dash = is_dash;
            }
            for (int k = 0; k < len; ++k) {
                vr.unit_map[u + k] = (unsigned char)(is_dash ? 2 : 1);
            }
            u += len;
            if (code[e + 1]) u += 1; /* Intra-character 1-unit gap */
        }

        if (vr.span_count < VR_TEXT_MAX) {
            CwCharSpan *sp = &vr.spans[vr.span_count++];
            sp->start_u = span_start;
            sp->end_u = u;
            sp->text_idx = i;
            sp->ch = vu_toupper(c);
        }
        had_char = 1;
    }

    vr.msg_units = u;
    vr.total_units = (u > 0) ? (u + 6) : 8;
    if (vr.total_units > VR_MAX_UNITS) vr.total_units = VR_MAX_UNITS;

    int unit_ms = 1200 / ag_clamp(vr.wpm, VR_WPM_MIN, VR_WPM_MAX);
    int max_ms = vr.total_units * unit_ms;
    if (vr.play_pos_ms >= max_ms) {
        vr.play_pos_ms = 0;
        vr.last_fired_pulse = -1;
    }
}

/* -------------------------------------------------------------------------
 * Pure-Integer Enveloped CW WAV Synthesizer
 * ------------------------------------------------------------------------- */
static unsigned vr_synthesize_cw_wav(unsigned *sample_rate_out) {
    if (!g_pcm_buf) return 0u;
    int unit_ms = 1200 / ag_clamp(vr.wpm, VR_WPM_MIN, VR_WPM_MAX);
    unsigned sr = 8000u;
    unsigned spu = (sr * (unsigned)unit_ms) / 1000u;
    if (spu < 32u) spu = 32u;

    unsigned units = (unsigned)(vr.msg_units > 0 ? vr.msg_units + 3 : 8);
    unsigned total = units * spu;
    if (total > VR_WAV_MAX_SAMP) {
        sr = 4000u;
        spu = (sr * (unsigned)unit_ms) / 1000u;
        if (spu < 16u) spu = 16u;
        total = units * spu;
        if (total > VR_WAV_MAX_SAMP) total = VR_WAV_MAX_SAMP;
    }
    if (total < 400u) total = 400u;

    /* Fill midpoint silence */
    for (unsigned i = 0; i < total; ++i) g_pcm_buf[i] = 128u;

    /* 4 ms attack/release envelope avoids key-click transients */
    unsigned ramp = (sr * 4u) / 1000u;
    if (ramp < 4u) ramp = 4u;

    unsigned long phase_step = ((unsigned long)(unsigned)vr.sidetone_hz * (360ul << 16)) / (unsigned long)sr;

    for (int pi = 0; pi < vr.pulse_count; ++pi) {
        const CwPulse *p = &vr.pulses[pi];
        unsigned s0 = (unsigned)p->start_u * spu;
        unsigned s1 = (unsigned)(p->start_u + p->len_u) * spu;
        if (s0 >= total) break;
        if (s1 > total) s1 = total;
        unsigned len = s1 - s0;
        unsigned r = ramp;
        if (r * 2u > len) r = len / 2u;

        unsigned long phase = 0ul;
        for (unsigned k = 0; k < len; ++k) {
            int env = 256;
            if (r > 0u) {
                if (k < r) env = (int)((k * 256u) / r);
                else if (k >= len - r) env = (int)(((len - 1u - k) * 256u) / r);
            }
            int deg = (int)((phase >> 16) % 360ul);
            phase += phase_step;
            int s = ag_sin256(deg);
            int amp = (s * env) >> 8;        /* -256..+256 */
            int pcm = 128 + ((amp * 96) >> 8);
            g_pcm_buf[s0 + k] = (unsigned char)ag_clamp(pcm, 0, 255);
        }
    }

    if (sample_rate_out) *sample_rate_out = sr;
    return total;
}

static long vr_save_versioned_wav(const char *base, char *saved_path, int cap,
                                  unsigned count, unsigned sr) {
    ag_scpy(saved_path, base, cap);
    vr_str_cat(saved_path, cap, ".wav");
    long rc = ag_save_wav_u8(saved_path, g_pcm_buf, count, sr);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(saved_path, base, cap);
            vr_str_cat_ch(saved_path, cap, '-');
            vr_str_cat_int(saved_path, cap, n);
            vr_str_cat(saved_path, cap, ".wav");
            rc = ag_save_wav_u8(saved_path, g_pcm_buf, count, sr);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static long vr_save_versioned_bmp(const char *base, char *saved_path, int cap) {
    ag_scpy(saved_path, base, cap);
    vr_str_cat(saved_path, cap, ".bmp");
    long rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            ag_scpy(saved_path, base, cap);
            vr_str_cat_ch(saved_path, cap, '-');
            vr_str_cat_int(saved_path, cap, n);
            vr_str_cat(saved_path, cap, ".bmp");
            rc = ag_save_bmp_region(saved_path, 0, 0, AG_W, AG_H);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void vr_export_wav_action(unsigned long now_ms) {
    if (vr.pulse_count <= 0) {
        vr_set_toast("Nothing to synthesize - enter Morse text first", COL_AMBER, now_ms);
        return;
    }
    unsigned sr = 8000u;
    unsigned count = vr_synthesize_cw_wav(&sr);
    char path[80];
    long rc = vr_save_versioned_wav("/home/user/morse", path, (int)sizeof(path), count, sr);
    if (rc > 44) {
        char msg[96];
        msg[0] = 0;
        vr_str_cat(msg, (int)sizeof(msg), "Saved ");
        vr_str_cat(msg, (int)sizeof(msg), path);
        vr_str_cat(msg, (int)sizeof(msg), " (");
        vr_str_cat_int(msg, (int)sizeof(msg), rc);
        vr_str_cat(msg, (int)sizeof(msg), "B @");
        vr_str_cat_int(msg, (int)sizeof(msg), (long)sr);
        vr_str_cat(msg, (int)sizeof(msg), "Hz)");
        vr_set_toast(msg, COL_GREEN, now_ms);
    } else {
        vr_set_toast("WAV export failed (check /home/user)", COL_RED, now_ms);
    }
}

/* -------------------------------------------------------------------------
 * Manual Tap Key & Live Decoder Actions
 * ------------------------------------------------------------------------- */
static void vr_tap_commit(void) {
    if (vr.tap_len <= 0) return;
    vr.tap_buf[vr.tap_len] = 0;
    char ch = vr_morse_decode_sym(vr.tap_buf);
    if (!ch) ch = '?';

    if (vr.decoded_len >= VR_DECODED_MAX - 2) {
        /* Shift left cleanly to keep newest decoded letters visible */
        for (int i = 0; i < VR_DECODED_MAX - 16; ++i) {
            vr.decoded[i] = vr.decoded[i + 15];
        }
        vr.decoded_len -= 15;
    }
    vr.decoded[vr.decoded_len++] = ch;
    vr.decoded[vr.decoded_len] = 0;
    vr.tap_len = 0;
    vr.tap_buf[0] = 0;

    int idx = vr_morse_index_of_char(ch);
    if (idx >= 0) {
        vr.ref_hl_idx = idx;
        vr.ref_hl_until_ms = vr.last_frame_ms + 1200ul;
    }
}

static void vr_tap_input(int is_dash, unsigned long now_ms) {
    if (vr.tap_len >= 7) vr_tap_commit();
    vr.tap_buf[vr.tap_len++] = is_dash ? '-' : '.';
    vr.tap_buf[vr.tap_len] = 0;
    vr.tap_last_ms = now_ms;

    int unit_ms = 1200 / ag_clamp(vr.wpm, VR_WPM_MIN, VR_WPM_MAX);
    unsigned dur = (unsigned)(is_dash ? unit_ms * 3 : unit_ms);
    if (dur < 55u) dur = 55u;
    vr.tap_lamp_until_ms = now_ms + (unsigned long)dur;
    if (is_dash) vr.tap_dash_flash_until = now_ms + 180ul;
    else vr.tap_dot_flash_until = now_ms + 140ul;

    vr_synth_tone(1u, (unsigned)vr.sidetone_hz, 78u, dur);
}

static void vr_tap_space(void) {
    vr_tap_commit();
    if (vr.decoded_len > 0 && vr.decoded[vr.decoded_len - 1] != ' ' &&
        vr.decoded_len < VR_DECODED_MAX - 2) {
        vr.decoded[vr.decoded_len++] = ' ';
        vr.decoded[vr.decoded_len] = 0;
    }
}

static void vr_tap_backspace(void) {
    if (vr.tap_len > 0) {
        vr.tap_buf[--vr.tap_len] = 0;
    } else if (vr.decoded_len > 0) {
        vr.decoded[--vr.decoded_len] = 0;
    }
}

static void vr_start_audition(const char *code, int itu_idx, unsigned long now_ms) {
    if (!code || !code[0]) return;
    ag_scpy(vr.audition_code, code, (int)sizeof(vr.audition_code));
    vr.audition_pos = 0;
    vr.audition_next_ms = now_ms;
    vr.ref_hl_idx = itu_idx;
    vr.ref_hl_until_ms = now_ms + 1600ul;
}

/* -------------------------------------------------------------------------
 * Tab 2: Plasma & Viridis Palette Builders + RF Spectrum Physics
 * ------------------------------------------------------------------------- */
typedef struct {
    int pos;
    int r, g, b;
} PalStop;

static void vr_build_palette(unsigned *lut, const PalStop *stops, int count) {
    for (int i = 0; i < 256; ++i) {
        int s = 0;
        while (s < count - 2 && i > stops[s + 1].pos) ++s;
        int p0 = stops[s].pos, p1 = stops[s + 1].pos;
        int span = p1 - p0;
        if (span < 1) span = 1;
        int t = ag_clamp(i - p0, 0, span);
        int r = stops[s].r + ((stops[s + 1].r - stops[s].r) * t) / span;
        int g = stops[s].g + ((stops[s + 1].g - stops[s].g) * t) / span;
        int b = stops[s].b + ((stops[s + 1].b - stops[s].b) * t) / span;
        lut[i] = ag_rgb(r, g, b);
    }
}

static void vr_init_palettes(void) {
    static const PalStop plasma[7] = {
        {   0,   6,   6,  22 },
        {  24,  18,  10, 128 },
        {  72,  94,   5, 166 },
        { 126, 164,  28, 152 },
        { 176, 214,  78, 108 },
        { 222, 246, 146,  62 },
        { 255, 248, 250,  58 }
    };
    static const PalStop viridis[7] = {
        {   0,   8,   6,  20 },
        {  28,  52,  18,  88 },
        {  76,  56,  86, 140 },
        { 128,  32, 146, 140 },
        { 176,  62, 188, 114 },
        { 224, 156, 218,  58 },
        { 255, 253, 232,  42 }
    };
    vr_build_palette(g_lut_plasma, plasma, 7);
    vr_build_palette(g_lut_viridis, viridis, 7);
}

/* Evaluate live real-time ITU Morse keying state (0 or 1) for an RF CW beacon */
static int vr_rf_cw_key_state(const char *msg, unsigned frame, int wpm) {
    if (!msg || !msg[0]) return 1;
    int unit_frames = 72 / ag_clamp(wpm, 8, 28);
    if (unit_frames < 2) unit_frames = 2;

    /* Count total units in beacon message */
    int total = 0;
    int had = 0;
    for (int i = 0; msg[i]; ++i) {
        if (msg[i] == ' ') {
            if (had) total += 4; /* adds to 3 -> 7 */
            continue;
        }
        const char *code = vr_morse_lookup_char(msg[i]);
        if (!code) continue;
        if (had) total += 3;
        for (int e = 0; code[e]; ++e) {
            total += (code[e] == '-') ? 3 : 1;
            if (code[e + 1]) total += 1;
        }
        had = 1;
    }
    total += 8; /* Inter-transmission pause */
    if (total < 8) return 1;

    int cur_u = (int)((frame / (unsigned)unit_frames) % (unsigned)total);
    int u = 0;
    had = 0;
    int gap_extra = 0;
    for (int i = 0; msg[i]; ++i) {
        if (msg[i] == ' ') {
            if (had) gap_extra = 4;
            continue;
        }
        const char *code = vr_morse_lookup_char(msg[i]);
        if (!code) continue;
        if (had) {
            u += 3 + gap_extra;
            gap_extra = 0;
        }
        for (int e = 0; code[e]; ++e) {
            int len = (code[e] == '-') ? 3 : 1;
            if (cur_u >= u && cur_u < u + len) return 1;
            u += len;
            if (code[e + 1]) u += 1;
        }
        had = 1;
    }
    return 0;
}

/* Compute tuned band center frequency (kHz) from continuous dial_pos (0..699) */
static unsigned vr_rf_center_khz(void) {
    int b = ag_clamp(vr.dial_pos / 100, 0, VR_BAND_COUNT - 1);
    int frac = vr.dial_pos % 100; /* 0..99 */
    const RfBand *rb = &g_rf_bands[b];
    unsigned span = rb->max_khz - rb->min_khz;
    return rb->min_khz + (unsigned)(((unsigned long)span * (unsigned long)frac) / 99ul);
}

/* Compute exact tuned VFO frequency (kHz) including panadapter cursor offset */
static unsigned vr_rf_vfo_khz(void) {
    int b = ag_clamp(vr.dial_pos / 100, 0, VR_BAND_COUNT - 1);
    const RfBand *rb = &g_rf_bands[b];
    long center = (long)vr_rf_center_khz();
    long rel = ((long)(vr.vfo_bin - WF_W / 2) * (long)rb->span_khz) / (long)WF_W;
    long f = center + rel;
    if (f < 10l) f = 10l;
    return (unsigned)f;
}

static void vr_format_freq(char *out, int cap, unsigned freq_khz, int use_mhz, int decimals) {
    out[0] = 0;
    if (!use_mhz) {
        vr_str_cat_int(out, cap, (long)freq_khz);
        if (decimals > 0) vr_str_cat(out, cap, ".0");
        vr_str_cat(out, cap, " kHz");
        return;
    }
    unsigned mhz = freq_khz / 1000u;
    unsigned rem = freq_khz % 1000u;
    vr_str_cat_int(out, cap, (long)mhz);
    if (decimals > 0) {
        vr_str_cat_ch(out, cap, '.');
        if (decimals == 3) {
            vr_str_cat_ch(out, cap, (char)('0' + (rem / 100u) % 10u));
            vr_str_cat_ch(out, cap, (char)('0' + (rem / 10u) % 10u));
            vr_str_cat_ch(out, cap, (char)('0' + rem % 10u));
        } else if (decimals == 2) {
            unsigned d2 = rem / 10u;
            vr_str_cat_ch(out, cap, (char)('0' + (d2 / 10u) % 10u));
            vr_str_cat_ch(out, cap, (char)('0' + d2 % 10u));
        } else {
            vr_str_cat_ch(out, cap, (char)('0' + (rem / 100u) % 10u));
        }
    }
    vr_str_cat(out, cap, " MHz");
}

static void vr_format_wavelength(char *out, int cap, unsigned freq_khz) {
    out[0] = 0;
    if (freq_khz == 0u) freq_khz = 1u;
    /* c = 299,792,458 m/s => lambda_mm = 299792458 / freq_khz */
    unsigned long mm = 299792458ul / (unsigned long)freq_khz;
    if (mm >= 100000ul) {
        /* >= 100 m */
        vr_str_cat_int(out, cap, (long)(mm / 1000ul));
        vr_str_cat(out, cap, " m");
    } else if (mm >= 1000ul) {
        /* 1.00 .. 99.9 m */
        unsigned long m = mm / 1000ul;
        unsigned long tenths = (mm % 1000ul) / 100ul;
        vr_str_cat_int(out, cap, (long)m);
        vr_str_cat_ch(out, cap, '.');
        vr_str_cat_int(out, cap, (long)tenths);
        vr_str_cat(out, cap, " m");
    } else {
        /* cm */
        unsigned long cm = mm / 10ul;
        unsigned long tenths = mm % 10ul;
        vr_str_cat_int(out, cap, (long)cm);
        vr_str_cat_ch(out, cap, '.');
        vr_str_cat_int(out, cap, (long)tenths);
        vr_str_cat(out, cap, " cm");
    }
}

/* Compute exact horizontal bin position for an emitter as user slides dial_pos */
static int vr_emitter_bin(int band_idx, int em_idx) {
    const RfEmitter *em = &g_band_emitters[band_idx][em_idx];
    int frac = vr.dial_pos % 100; /* 0..99 */
    /* Tuning across band smoothly pans stations across the waterfall (wrap mod WF_W) */
    int base = (WF_W / 2) + (em->offset_permil * WF_W) / 1000;
    int pan = ((50 - frac) * 4);
    int pos = (base + pan) % (WF_W + 40);
    if (pos < -20) pos += (WF_W + 40);
    if (pos >= WF_W + 20) pos -= (WF_W + 40);
    return pos;
}

/* Generate one live RF spectrum line and advance waterfall ring buffer */
static void vr_rf_step_waterfall(unsigned long now_ms) {
    if (!g_wf_hist) return;
    vr.band_idx = ag_clamp(vr.dial_pos / 100, 0, VR_BAND_COUNT - 1);
    unsigned f = ++vr.wf_frame;

    int gain_mul = 50 + vr.rf_gain * 2;  /* 50..250 (~0.4x .. 2.0x) */
    int floor_base = 16 + (100 - vr.rf_squelch) / 3;
    int qrn_burst = ((vr_rand() & 63u) == 0u) ? 18 : 0; /* Occasional static burst */

    /* 1. Realistic RF noise floor + slight bandpass tilt */
    for (int x = 0; x < WF_W; ++x) {
        unsigned r1 = vr_rand() & 31u;
        unsigned r2 = vr_rand() & 15u;
        int edge = ag_abs(x - WF_W / 2) / 28;
        int v = floor_base + (int)((r1 + r2) >> 1) + qrn_burst - edge;
        vr.cur_row[x] = (unsigned char)ag_clamp(v, 4, 255);
    }

    /* 2. Inject simulated transmitters for active band */
    int cw_under_vfo = 0;
    for (int e = 0; e < VR_EMITTERS_PER_BAND; ++e) {
        const RfEmitter *em = &g_band_emitters[vr.band_idx][e];
        int cx = vr_emitter_bin(vr.band_idx, e);

        /* Slow ionospheric/path QSB fading (200..256 scale) */
        int qsb = 228 + (ag_sin256((int)(f * 2u + (unsigned)e * 73u)) >> 3);
        int amp = (em->strength * gain_mul * qsb) >> 16;
        amp = ag_clamp(amp, 12, 235);

        if (em->type == SIG_CW) {
            int key = vr_rf_cw_key_state(em->cw_msg, f, em->mod_rate);
            if (!key) continue;
            if (ag_abs(cx - vr.vfo_bin) <= 7) cw_under_vfo = 1;
            int rad = em->width_bins + 4;
            for (int dx = -rad; dx <= rad; ++dx) {
                int x = cx + dx;
                if ((unsigned)x >= (unsigned)WF_W) continue;
                int adx = ag_abs(dx);
                int val;
                if (adx <= 1) val = amp;
                else val = amp / (1 + adx * adx);
                int nv = (int)vr.cur_row[x] + val;
                vr.cur_row[x] = (unsigned char)ag_clamp(nv, 0, 255);
            }
        } else if (em->type == SIG_FM) {
            /* Wideband FM carrier deviating smoothly with audio modulation + 19kHz pilot */
            int d1 = ag_sin256((int)(f * (unsigned)em->mod_rate + (unsigned)e * 41u));
            int d2 = ag_sin256((int)(f * (unsigned)(em->mod_rate * 2 + 5) + 90u));
            int d3 = ag_sin256((int)(f * 7u + (unsigned)e * 113u));
            int dev = ((d1 * 5 + d2 * 3 + d3 * 2) * em->width_bins) / 2560;
            int inst_x = cx + dev;
            int bw = em->width_bins;

            for (int dx = -bw - 4; dx <= bw + 4; ++dx) {
                int x = cx + dx;
                if ((unsigned)x >= (unsigned)WF_W) continue;
                /* Instantaneous carrier peak at inst_x + FM shoulder floor */
                int dist_inst = ag_abs(x - inst_x);
                int dist_c = ag_abs(dx);
                int val = 0;
                if (dist_inst <= 4) {
                    val += (amp * (5 - dist_inst)) / 5;
                } else {
                    val += amp / (2 + dist_inst);
                }
                /* Broad FM energy bed inside deviation bandwidth */
                if (dist_c <= bw) {
                    int bed = (amp * (bw - dist_c + 4)) / (bw * 3 + 6);
                    int shimmer = (int)(vr_rand() & 15u);
                    val += bed + shimmer;
                }
                /* Stereo 19 kHz pilot ticks at +/- (bw * 3 / 4) */
                int pilot_off = (bw * 3) / 4;
                if (pilot_off >= 6 && (ag_abs(dist_c - pilot_off) <= 1)) {
                    val += amp / 5;
                }
                int nv = (int)vr.cur_row[x] + val;
                vr.cur_row[x] = (unsigned char)ag_clamp(nv, 0, 255);
            }
        } else if (em->type == SIG_AM) {
            /* Strong central carrier + symmetric audio-modulated LSB & USB sidebands */
            int mod1 = ag_abs(ag_sin256((int)(f * (unsigned)em->mod_rate + (unsigned)e * 37u)));
            int mod2 = ag_abs(ag_sin256((int)(f * (unsigned)(em->mod_rate + 9) + 120u)));
            int env_a = (mod1 + mod2) >> 1; /* 0..256 */
            int bw = em->width_bins;

            for (int dx = -bw; dx <= bw; ++dx) {
                int x = cx + dx;
                if ((unsigned)x >= (unsigned)WF_W) continue;
                int adx = ag_abs(dx);
                int val = 0;
                /* Strong steady AM carrier center */
                if (adx <= 1) {
                    val = amp;
                } else if (adx == 2) {
                    val = (amp * 2) / 3;
                } else {
                    /* Symmetric LSB & USB modulated voice/music sideband envelope */
                    int sb_shape = ag_sin256((adx * 180) / (bw + 1));
                    int ripple = 160 + (ag_sin256((int)(f * 13u + (unsigned)adx * 29u)) >> 2);
                    val = (((amp * 55) / 100) * env_a * sb_shape) >> 16;
                    val = (val * ripple) >> 8;
                    val += (int)(vr_rand() & 7u);
                }
                int nv = (int)vr.cur_row[x] + val;
                vr.cur_row[x] = (unsigned char)ag_clamp(nv, 0, 255);
            }
        } else if (em->type == SIG_OFDM) {
            /* Flat-topped wide Wi-Fi OFDM spectral mesa with subcarrier scintillation */
            int burst = ((f / 4u + (unsigned)e) % 5u != 0u) ? 256 : 110;
            int bw = em->width_bins;
            for (int dx = -bw - 4; dx <= bw + 4; ++dx) {
                int x = cx + dx;
                if ((unsigned)x >= (unsigned)WF_W) continue;
                int adx = ag_abs(dx);
                int shape = 256;
                if (adx > bw) shape = ag_max(0, 256 - (adx - bw) * 64);
                int sc = 200 + (int)(vr_rand() & 55u);
                int val = (amp * shape * burst) >> 16;
                val = (val * sc) >> 8;
                /* Slight center DC null notch typical of OFDM */
                if (adx == 0) val = (val * 2) / 3;
                int nv = (int)vr.cur_row[x] + val;
                vr.cur_row[x] = (unsigned char)ag_clamp(nv, 0, 255);
            }
        } else if (em->type == SIG_FHSS) {
            /* Bluetooth frequency-hopping bursts hopping across 79 ISM channels */
            unsigned hop_slot = (f / 3u) * 2654435761u;
            int hop_x = 18 + (int)((hop_slot >> 16) % (unsigned)(WF_W - 36));
            int rad = em->width_bins;
            for (int dx = -rad; dx <= rad; ++dx) {
                int x = hop_x + dx;
                if ((unsigned)x >= (unsigned)WF_W) continue;
                int val = amp - ag_abs(dx) * (amp / (rad + 2));
                int nv = (int)vr.cur_row[x] + val;
                vr.cur_row[x] = (unsigned char)ag_clamp(nv, 0, 255);
            }
        }
    }

    /* 3. Update peak-hold trace & ring buffer row */
    for (int x = 0; x < WF_W; ++x) {
        if (vr.cur_row[x] >= vr.peak_row[x]) {
            vr.peak_row[x] = vr.cur_row[x];
        } else if ((f & 1u) == 0u && vr.peak_row[x] > 2) {
            vr.peak_row[x] -= 2;
        }
    }

    vr.wf_head = (vr.wf_head + (unsigned)WF_H - 1u) % (unsigned)WF_H;
    vu_memcpy(g_wf_hist + vr.wf_head * (unsigned)WF_W, vr.cur_row, (unsigned long)WF_W);

    /* 4. Update S-meter from VFO passband (+/- 5 bins) */
    int peak_vfo = 0;
    for (int dx = -5; dx <= 5; ++dx) {
        int x = ag_clamp(vr.vfo_bin + dx, 0, WF_W - 1);
        if ((int)vr.cur_row[x] > peak_vfo) peak_vfo = (int)vr.cur_row[x];
    }
    vr.smeter_val = (vr.smeter_val * 3 + peak_vfo) / 4;
    vr.smeter_dbm = -120 + (vr.smeter_val * 95) / 255;

    /* 5. Optional RF CW monitor tone when tuned onto an active CW beacon */
    if (vr.rf_monitor && vr.active_tab == TAB_RF && cw_under_vfo &&
        now_ms >= vr.rf_last_mon_ms + 70ul) {
        vr.rf_last_mon_ms = now_ms;
        vr_synth_tone(0u, (unsigned)vr.sidetone_hz, 45u, 75u);
    }
}

/* -------------------------------------------------------------------------
 * Shared Drawing Primitives
 * ------------------------------------------------------------------------- */
static void vr_draw_glow_lamp(int cx, int cy, int r, int lit) {
    /* Metallic bezel */
    ag_fill_circle(cx, cy, r + 4, 0x263147u);
    ag_circle(cx, cy, r + 4, 0x4b5c7cu);
    ag_fill_circle(cx, cy, r + 1, 0x0b0e15u);

    if (lit) {
        /* Warm incandescent amber bloom */
        ag_fill_circle(cx, cy, r + 9, ag_blend(AG_PANEL, COL_AMBER, 38));
        ag_fill_circle(cx, cy, r + 4, ag_blend(0x263147u, COL_AMBER, 100));
        ag_fill_circle(cx, cy, r, COL_AMBER);
        ag_fill_circle(cx, cy, (r * 3) / 4, 0xfbbf24u);
        ag_fill_circle(cx - 2, cy - 2, r / 2, COL_AMBER_HI);
        ag_fill_circle(cx - 4, cy - 4, ag_max(r / 4, 3), COL_AMBER_CORE);
    } else {
        /* Unlit dark amber glass */
        ag_fill_circle(cx, cy, r, 0x291a07u);
        ag_fill_circle(cx, cy, (r * 3) / 4, 0x38240au);
        ag_fill_circle(cx - 5, cy - 5, ag_max(r / 4, 3), 0x5c3d16u);
    }
    ag_circle(cx, cy, r, lit ? COL_AMBER_HI : 0x4b3312u);
}

static void vr_draw_textbox(int x, int y, int w, int h, const char *text,
                            int focused, unsigned long now_ms,
                            int clicked, int mx, int my) {
    unsigned bg = focused ? 0x0d1726u : COL_DEEP;
    unsigned bd = focused ? COL_AMBER : AG_BORDER2;
    ag_panel(x, y, w, h, bg, bd);
    if (focused) ag_rect(x + 1, y + 1, w - 2, 1, COL_AMBER);

    int max_chars = (w - 10) / 6;
    if (max_chars < 1) max_chars = 1;
    int len = ag_slen(text);
    int start = 0;
    if (len > max_chars - (focused ? 1 : 0)) {
        start = len - (max_chars - (focused ? 1 : 0));
        if (start < 0) start = 0;
    }

    int ty = y + (h - 7) / 2;
    if (len == 0 && !focused) {
        ag_text_clip(x + 5, ty, w - 10, "<click to type Morse message>", AG_MUTED);
    } else {
        ag_text_clip(x + 5, ty, w - 10, text + start, AG_TEXT);
    }

    if (focused && ((now_ms / 420ul) & 1ul) == 0ul) {
        int vis = len - start;
        int cx = x + 5 + vis * 6;
        if (cx < x + w - 4) {
            ag_rect(cx, y + 3, 2, h - 6, COL_AMBER_HI);
        }
    }

    if (clicked) {
        if (ag_hit(mx, my, x, y, w, h)) {
            vr.editing_text = 1;
        }
    }
}

/* Custom radio slider with custom accent & unit suffix */
static int vr_radio_slider(int x, int y, int w, int h, const char *label,
                           const char *unit, int *val, int vmin, int vmax,
                           unsigned accent, int clicked, int mx, int my) {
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
    int fill_w = (vmax > vmin) ? ((v - vmin) * (w - 4)) / (vmax - vmin) : 0;
    ag_panel(x, y, w, h, COL_DEEP, AG_BORDER);
    if (fill_w > 0) {
        ag_rect(x + 2, y + 2, fill_w, h - 4, ag_blend(AG_PANEL2, accent, 145));
    }
    ag_rect(x + 2 + ag_clamp(fill_w - 1, 0, w - 6), y + 1, 3, h - 2, accent);

    int ty = y + (h - 7) / 2;
    if (label) ag_text_clip(x + 5, ty, w - 58, label, AG_TEXT);

    char num[24];
    ag_int_str(num, v);
    if (unit && unit[0]) vr_str_cat(num, (int)sizeof(num), unit);
    int nw = ag_slen(num) * 6;
    ag_text(x + w - nw - 4, ty, num, 0xffffffu);
    return changed;
}

/* -------------------------------------------------------------------------
 * Shared Chrome: Top Navigation Bar & Bottom Status Bar
 * ------------------------------------------------------------------------- */
static void vr_draw_chrome(int clicked, int mx, int my, unsigned long now_ms,
                           int *req_wav, int *req_bmp) {
    /* Top studio bar */
    ag_grad_h(0, 0, AG_W, 24, 0x121926u, 0x1e2942u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, COL_AMBER);
    ag_text(14, 8, "VIBERADIO", AG_TEXT);

    if (ag_button(78, 3, 114, 18, "1:MORSE CW", vr.active_tab == TAB_MORSE,
                  COL_AMBER, clicked, mx, my)) {
        vr.active_tab = TAB_MORSE;
        vr.editing_text = 0;
    }
    if (ag_button(196, 3, 134, 18, "2:RF WATERFALL", vr.active_tab == TAB_RF,
                  COL_CYAN, clicked, mx, my)) {
        vr.active_tab = TAB_RF;
        vr.editing_text = 0;
    }

    if (ag_button(338, 3, 46, 18, "WAV", 0, COL_GREEN, clicked, mx, my)) {
        *req_wav = 1;
    }
    if (ag_button(388, 3, 46, 18, "BMP", 0, COL_CYAN, clicked, mx, my)) {
        *req_bmp = 1;
    }
    if (ag_button(438, 3, 48, 18, "QUIT", 0, COL_RED, clicked, mx, my)) {
        vr.quit_req = 1;
    }

    /* Right status pill */
    char badge[32];
    badge[0] = 0;
    if (vr.active_tab == TAB_MORSE) {
        vr_str_cat(badge, (int)sizeof(badge), vr.playing ? "TX " : "CW ");
        vr_str_cat_int(badge, (int)sizeof(badge), vr.wpm);
        vr_str_cat(badge, (int)sizeof(badge), "WPM ");
        vr_str_cat_int(badge, (int)sizeof(badge), vr.sidetone_hz);
        vr_str_cat(badge, (int)sizeof(badge), "Hz");
    } else {
        const RfBand *rb = &g_rf_bands[vr.band_idx];
        vr_str_cat(badge, (int)sizeof(badge), rb->short_name);
        vr_str_cat_ch(badge, (int)sizeof(badge), ' ');
        char fbuf[20];
        vr_format_freq(fbuf, (int)sizeof(fbuf), vr_rf_vfo_khz(), rb->use_mhz, rb->decimals);
        vr_str_cat(badge, (int)sizeof(badge), fbuf);
    }
    ag_panel(492, 4, 142, 16, COL_DEEP, vr.playing ? COL_AMBER : AG_BORDER);
    ag_text_clip(497, 8, 134, badge, vr.playing ? COL_AMBER_HI : COL_CYAN);

    /* Bottom status bar */
    ag_rect(0, AG_H - 18, AG_W, 18, 0x0c111bu);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);

    if (vr.toast[0] && now_ms < vr.toast_until_ms) {
        ag_text_clip(8, AG_H - 12, 490, vr.toast, vr.toast_color);
    } else if (vr.active_tab == TAB_MORSE) {
        if (vr.editing_text) {
            ag_text_clip(8, AG_H - 12, 490,
                "EDIT MODE: Type A-Z 0-9 punct  BKSP:Del  ENTER/TAB:Done",
                COL_AMBER_HI);
        } else {
            ag_text_clip(8, AG_H - 12, 490,
                "SPACE:Play  S:WAV  E:BMP  ./-:Tap  TAB:RF  Click box to edit",
                AG_MUTED);
        }
    } else {
        ag_text_clip(8, AG_H - 12, 490,
            "1-7:Bands  </>:Tune  P:Palette  SPACE:Hold  E:BMP  TAB:Morse",
            AG_MUTED);
    }

    const char *rtag = "VibeRadio 640x360";
    unsigned rcol = AG_MUTED;
    if (vr.active_tab == TAB_MORSE) {
        int lamp_on = vr.lamp_tx_on || (now_ms < vr.tap_lamp_until_ms) ||
                      (now_ms < vr.audition_lamp_until_ms);
        if (lamp_on) { rtag = "CW KEY DOWN"; rcol = COL_AMBER_HI; }
        else if (vr.audio_nosys) { rtag = "AUDIO: VISUAL"; rcol = AG_MUTED; }
        else { rtag = "CW KEYER READY"; rcol = COL_GREEN; }
    } else {
        rtag = vr.wf_running ? "SDR 60FPS LIVE" : "SDR FROZEN";
        rcol = vr.wf_running ? COL_CYAN : COL_AMBER;
    }
    int rw = ag_slen(rtag) * 6;
    ag_text(AG_W - rw - 8, AG_H - 12, rtag, rcol);
}

/* -------------------------------------------------------------------------
 * Tab 1 Rendering — Morse Code Translator & Live CW Keyer
 * ------------------------------------------------------------------------- */
static void vr_draw_morse_strip(int x, int y, int w, int h) {
    ag_panel(x, y, w, h, COL_DEEP, AG_BORDER);

    /* Measure total visual pixel width up to active character to auto-scroll */
    int active_x = 0;
    int cur_x = 0;
    for (int s = 0; s < vr.span_count; ++s) {
        if (s > 0) {
            /* Check if word space occurred between spans */
            int gap = vr.spans[s].start_u - vr.spans[s - 1].end_u;
            cur_x += (gap >= 6) ? 16 : 8;
        }
        if (s == vr.active_span_idx) active_x = cur_x;
        const char *code = vr_morse_lookup_char(vr.spans[s].ch);
        if (code) {
            for (int e = 0; code[e]; ++e) {
                cur_x += (code[e] == '-') ? 12 : 6;
            }
        }
    }

    int scroll = 0;
    if (cur_x > w - 16 && vr.playing && vr.active_span_idx >= 0) {
        scroll = active_x - (w / 3);
        if (scroll < 0) scroll = 0;
        if (scroll > cur_x - (w - 20)) scroll = cur_x - (w - 20);
        if (scroll < 0) scroll = 0;
    }

    int px = x + 6 - scroll;
    int cy = y + h / 2;

    if (vr.span_count == 0) {
        ag_text_clip(x + 8, y + 5, w - 16, "(no Morse symbols)", AG_MUTED);
        return;
    }

    for (int s = 0; s < vr.span_count; ++s) {
        if (s > 0) {
            int gap = vr.spans[s].start_u - vr.spans[s - 1].end_u;
            if (gap >= 6) {
                /* Word slash separator */
                if (px + 4 >= x + 2 && px + 10 < x + w - 2) {
                    ag_char(px + 4, y + 5, '/', AG_MUTED, 1);
                }
                px += 16;
            } else {
                px += 8;
            }
        }
        int is_active_span = (vr.playing && s == vr.active_span_idx);
        const char *code = vr_morse_lookup_char(vr.spans[s].ch);
        if (!code) continue;

        int span_x0 = px;
        for (int e = 0; code[e]; ++e) {
            int is_dash = (code[e] == '-');
            int gw = is_dash ? 9 : 3;
            int step = is_dash ? 12 : 6;
            int is_active_el = 0;
            if (is_active_span && vr.active_pulse_idx >= 0 &&
                vr.active_pulse_idx < vr.pulse_count) {
                const CwPulse *ap = &vr.pulses[vr.active_pulse_idx];
                if (ap->text_idx == vr.spans[s].text_idx && ap->elem_idx == e) {
                    is_active_el = 1;
                }
            }
            unsigned col = is_active_el ? COL_AMBER_CORE :
                           (is_active_span ? COL_AMBER_HI : COL_CYAN);
            if (px + gw >= x + 2 && px < x + w - 2) {
                int rx0 = ag_max(px, x + 2);
                int rx1 = ag_min(px + gw, x + w - 2);
                if (rx1 > rx0) {
                    ag_rect(rx0, cy - 2, rx1 - rx0, 4, col);
                    if (is_active_el) {
                        ag_rect(rx0, cy - 3, rx1 - rx0, 1, COL_AMBER);
                        ag_rect(rx0, cy + 2, rx1 - rx0, 1, COL_AMBER);
                    }
                }
            }
            px += step;
        }
        if (is_active_span) {
            int ux0 = ag_max(span_x0 - 1, x + 2);
            int ux1 = ag_min(px - 2, x + w - 2);
            if (ux1 > ux0) ag_rect(ux0, y + h - 3, ux1 - ux0, 2, COL_AMBER);
        }
    }
}

static void vr_draw_timing_tape(int x, int y, int w, int h,
                                int clicked, int mx, int my) {
    ag_panel(x, y, w, h, COL_DEEP, AG_BORDER);

    int unit_ms = 1200 / ag_clamp(vr.wpm, VR_WPM_MIN, VR_WPM_MAX);
    int px_per_u = 8;
    int head_x = x + 112; /* Playhead position ~24% from left */

    /* Fixed-point playhead position in pixels (8 px per CW unit) */
    int play_px = (vr.play_pos_ms * px_per_u) / ag_max(unit_ms, 1);

    /* Allow clicking directly on tape to seek! */
    if (clicked && ag_hit(mx, my, x, y, w, h) && vr.total_units > 0) {
        int new_px = play_px + (mx - head_x);
        int max_px = vr.total_units * px_per_u;
        new_px = ag_clamp(new_px, 0, ag_max(max_px - 1, 0));
        vr.play_pos_ms = (new_px * unit_ms) / px_per_u;
        vr.last_fired_pulse = -1;
        play_px = new_px;
    }

    /* Subtle oscilloscope/ticker grid */
    int hi_y = y + 12;
    int lo_y = y + 38;
    ag_rect(x + 1, hi_y, w - 2, 1, 0x111a2au);
    ag_rect(x + 1, (hi_y + lo_y) / 2, w - 2, 1, 0x0f1726u);
    ag_rect(x + 1, lo_y, w - 2, 1, 0x18253bu);

    /* Vertical unit grid lines every 4 units */
    int u_vis_start = (play_px - (head_x - x)) / px_per_u - 2;
    if (u_vis_start < 0) u_vis_start = 0;
    int u_vis_end = u_vis_start + (w / px_per_u) + 6;
    for (int ug = (u_vis_start & ~3); ug <= u_vis_end; ug += 4) {
        int gx = head_x + (ug * px_per_u - play_px);
        if (gx > x + 1 && gx < x + w - 2) {
            ag_rect(gx, y + 2, 1, h - 18, 0x111b2bu);
        }
    }

    /* Draw continuous baseline */
    ag_rect(x + 2, lo_y, w - 4, 1, 0x26445fu);

    /* Draw raised dit/dah pulse blocks */
    for (int pi = 0; pi < vr.pulse_count; ++pi) {
        const CwPulse *p = &vr.pulses[pi];
        int rx0 = head_x + (p->start_u * px_per_u - play_px);
        int rx1 = rx0 + p->len_u * px_per_u - 1;
        if (rx1 < x + 2 || rx0 > x + w - 2) continue;

        int cx0 = ag_max(rx0, x + 2);
        int cx1 = ag_min(rx1, x + w - 2);
        if (cx1 <= cx0) continue;

        int active = (vr.playing && pi == vr.active_pulse_idx);
        int past = (rx1 < head_x);
        unsigned fill = active ? ag_blend(COL_AMBER, COL_AMBER_HI, 130) :
                        (past ? 0x13384cu : (p->is_dash ? 0x1e4c68u : 0x19425cu));
        unsigned edge = active ? COL_AMBER_CORE :
                        (past ? 0x2c7898u : (p->is_dash ? COL_AMBER : COL_CYAN));

        ag_rect(cx0, hi_y, cx1 - cx0, lo_y - hi_y, fill);
        ag_rect(cx0, hi_y, cx1 - cx0, 2, edge);
        if (rx0 >= x + 2 && rx0 < x + w - 2) {
            ag_rect(rx0, hi_y, 1, lo_y - hi_y + 1, edge);
        }
        if (rx1 >= x + 2 && rx1 < x + w - 2) {
            ag_rect(rx1, hi_y, 1, lo_y - hi_y + 1, edge);
        }
    }

    /* Draw aligned character labels underneath each letter group */
    int lbl_y = y + h - 13;
    ag_rect(x + 1, lbl_y - 3, w - 2, 1, 0x162033u);
    for (int s = 0; s < vr.span_count; ++s) {
        const CwCharSpan *sp = &vr.spans[s];
        int mid_u_px = ((sp->start_u + sp->end_u) * px_per_u) / 2;
        int lx = head_x + (mid_u_px - play_px) - 2;
        if (lx < x + 4 || lx > x + w - 10) continue;
        int active = (vr.playing && s == vr.active_span_idx);
        unsigned lcol = active ? COL_AMBER_HI : AG_MUTED;
        ag_char(lx, lbl_y, sp->ch, lcol, 1);
    }

    /* Glowing playhead needle */
    ag_rect_a(head_x - 2, y + 1, 5, h - 2, COL_AMBER, 42);
    ag_rect(head_x, y + 1, 1, h - 2, COL_AMBER_HI);
    ag_tri(head_x - 4, y + 1, head_x + 4, y + 1, head_x, y + 6, COL_AMBER_HI);
}

static void vr_draw_tab_morse(int clicked, int mx, int my, unsigned long now_ms,
                              int *req_wav) {
    /* 1. Top Input & Presets Strip (x=6, y=27, w=628, h=48) */
    ag_panel(6, 27, 628, 48, AG_PANEL, AG_BORDER);
    ag_text(12, 36, "MSG:", COL_AMBER);
    vr_draw_textbox(40, 31, 322, 18, vr.text, vr.editing_text, now_ms, clicked, mx, my);

    if (ag_button(366, 31, 40, 18, vr.editing_text ? "DONE" : "EDIT",
                  vr.editing_text, COL_AMBER, clicked, mx, my)) {
        vr.editing_text = !vr.editing_text;
    }
    if (ag_button(410, 31, 34, 18, "CLR", 0, COL_RED, clicked, mx, my)) {
        vr.text[0] = 0;
        vr.playing = 0;
        vr_synth_stop_all();
        vr_rebuild_timeline();
    }

    /* Presets: SOS, CQ, VIBEOS, PANGRAM */
    static const char *const preset_lbl[4] = { "SOS", "CQ", "VIBEOS", "PANGRAM" };
    static const int preset_x[4] = { 450, 487, 520, 573 };
    static const int preset_w[4] = {  34,  30,  50,  55 };
    for (int p = 0; p < 4; ++p) {
        int is_cur = ag_streq(vr.text, g_presets[p]);
        if (ag_button(preset_x[p], 31, preset_w[p], 18, preset_lbl[p],
                      is_cur, COL_CYAN, clicked, mx, my)) {
            ag_scpy(vr.text, g_presets[p], VR_TEXT_MAX);
            vr.editing_text = 0;
            vr.play_pos_ms = 0;
            vr.last_fired_pulse = -1;
            vr_rebuild_timeline();
            vr_set_toast("Loaded Morse preset", COL_CYAN, now_ms);
        }
    }

    /* Live Dot/Dash Symbol Strip */
    vr_draw_morse_strip(12, 53, 616, 18);

    /* 2. Middle-Left: Glowing Amber Signal Lamp & Live Sidetone Scope (x=6, y=79, w=146, h=126) */
    ag_panel(6, 79, 146, 126, AG_PANEL, AG_BORDER);
    ag_text(14, 84, "CW SIGNAL LAMP", AG_MUTED);

    int lamp_lit = vr.lamp_tx_on || (now_ms < vr.tap_lamp_until_ms) ||
                   (now_ms < vr.audition_lamp_until_ms);
    vr_draw_glow_lamp(79, 126, 22, lamp_lit);

    /* Active character & Morse badge */
    char lamp_lbl[28];
    lamp_lbl[0] = 0;
    if (vr.playing && vr.active_span_idx >= 0 && vr.active_span_idx < vr.span_count) {
        char ch = vr.spans[vr.active_span_idx].ch;
        const char *code = vr_morse_lookup_char(ch);
        vr_str_cat(lamp_lbl, (int)sizeof(lamp_lbl), "TX '");
        vr_str_cat_ch(lamp_lbl, (int)sizeof(lamp_lbl), ch);
        vr_str_cat(lamp_lbl, (int)sizeof(lamp_lbl), "' ");
        if (code) vr_str_cat(lamp_lbl, (int)sizeof(lamp_lbl), code);
    } else if (now_ms < vr.tap_lamp_until_ms) {
        vr_str_cat(lamp_lbl, (int)sizeof(lamp_lbl), "TAP: ");
        vr_str_cat(lamp_lbl, (int)sizeof(lamp_lbl), vr.tap_buf);
    } else if (lamp_lit) {
        vr_str_cat(lamp_lbl, (int)sizeof(lamp_lbl), "KEY: DOWN");
    } else {
        vr_str_cat(lamp_lbl, (int)sizeof(lamp_lbl), "KEY: STANDBY");
    }
    int llw = ag_slen(lamp_lbl) * 6;
    ag_text_clip(ag_max(12, 79 - llw / 2), 158, 134, lamp_lbl,
                 lamp_lit ? COL_AMBER_HI : AG_MUTED);

    /* Mini Live CW Sidetone Waveform Scope */
    int sx = 14, sy = 171, sw = 130, sh = 28;
    ag_panel(sx, sy, sw, sh, COL_DEEP, AG_BORDER);
    int mid_y = sy + sh / 2;
    ag_rect(sx + 2, mid_y, sw - 4, 1, 0x152236u);
    int phase_off = (int)((now_ms * 3ul) % 360ul);
    int freq_step = 4 + (vr.sidetone_hz - VR_FREQ_MIN) / 35;
    int prev_y = mid_y;
    for (int i = 0; i < sw - 4; ++i) {
        int wy = mid_y;
        if (lamp_lit) {
            int deg = (phase_off + i * freq_step) % 360;
            wy = mid_y - (ag_sin256(deg) * 9) / 256;
        }
        if (i > 0) {
            ag_line(sx + 2 + i - 1, prev_y, sx + 2 + i, wy,
                    lamp_lit ? COL_AMBER_HI : 0x224056u);
        }
        prev_y = wy;
    }

    /* 3. Middle-Right: Scrolling Morse Timing Tape & Keyer Controls (x=158, y=79, w=476, h=126) */
    ag_panel(158, 79, 476, 126, AG_PANEL, AG_BORDER);
    ag_text(166, 84, "MORSE TIMING TAPE", AG_MUTED);

    int unit_ms = 1200 / ag_clamp(vr.wpm, VR_WPM_MIN, VR_WPM_MAX);
    int cur_u = vr.play_pos_ms / ag_max(unit_ms, 1);
    char tinfo[48];
    tinfo[0] = 0;
    vr_str_cat(tinfo, (int)sizeof(tinfo), "DIT:");
    vr_str_cat_int(tinfo, (int)sizeof(tinfo), unit_ms);
    vr_str_cat(tinfo, (int)sizeof(tinfo), "ms  DAH:");
    vr_str_cat_int(tinfo, (int)sizeof(tinfo), unit_ms * 3);
    vr_str_cat(tinfo, (int)sizeof(tinfo), "ms  U:");
    vr_str_cat_int(tinfo, (int)sizeof(tinfo), cur_u);
    vr_str_cat_ch(tinfo, (int)sizeof(tinfo), '/');
    vr_str_cat_int(tinfo, (int)sizeof(tinfo), vr.msg_units);
    int tiw = ag_slen(tinfo) * 6;
    ag_text(628 - tiw, 84, tinfo, COL_CYAN);

    vr_draw_timing_tape(164, 95, 464, 64, clicked, mx, my);

    /* Playback control row (y=164, h=18) */
    if (ag_button(164, 164, 68, 18, vr.playing ? "STOP" : "PLAY",
                  vr.playing, vr.playing ? COL_AMBER : COL_GREEN, clicked, mx, my)) {
        vr.playing = !vr.playing;
        if (!vr.playing) {
            vr.lamp_tx_on = 0;
            vr_synth_stop_all();
        } else {
            vr.editing_text = 0;
            if (vr.play_pos_ms >= vr.msg_units * unit_ms) {
                vr.play_pos_ms = 0;
            }
            vr.last_fired_pulse = -1;
        }
    }
    if (ag_button(236, 164, 46, 18, "LOOP", vr.loop_play, COL_CYAN, clicked, mx, my)) {
        vr.loop_play = !vr.loop_play;
    }
    if (ag_button(286, 164, 72, 18, "SAVE WAV", 0, COL_GREEN, clicked, mx, my)) {
        *req_wav = 1;
    }
    if (ag_button(362, 164, 62, 18, vr.audio_enabled ? "TONE:ON" : "MUTED",
                  vr.audio_enabled, COL_AMBER, clicked, mx, my)) {
        vr.audio_enabled = !vr.audio_enabled;
        if (!vr.audio_enabled) vr_synth_stop_all();
    }
    if (ag_button(428, 164, 42, 18, "REW", 0, COL_CYAN, clicked, mx, my)) {
        vr.play_pos_ms = 0;
        vr.last_fired_pulse = -1;
    }

    /* Duration summary pill */
    int dur_ds = (vr.msg_units * unit_ms + 50) / 100; /* tenths of a second */
    char dpill[32];
    dpill[0] = 0;
    vr_str_cat(dpill, (int)sizeof(dpill), "MSG ");
    vr_str_cat_int(dpill, (int)sizeof(dpill), vr.span_count);
    vr_str_cat(dpill, (int)sizeof(dpill), "ch  ");
    vr_str_cat_int(dpill, (int)sizeof(dpill), dur_ds / 10);
    vr_str_cat_ch(dpill, (int)sizeof(dpill), '.');
    vr_str_cat_int(dpill, (int)sizeof(dpill), dur_ds % 10);
    vr_str_cat_ch(dpill, (int)sizeof(dpill), 's');
    ag_panel(474, 164, 154, 18, COL_DEEP, AG_BORDER);
    ag_text_clip(480, 170, 144, dpill, AG_MUTED);

    /* WPM (5..30) and Sidetone Frequency (400..1000 Hz) sliders (y=185, h=16) */
    if (vr_radio_slider(164, 185, 224, 16, "SPEED", " WPM",
                        &vr.wpm, VR_WPM_MIN, VR_WPM_MAX, COL_AMBER,
                        clicked, mx, my)) {
        vr.last_fired_pulse = -1;
    }
    (void)vr_radio_slider(396, 185, 232, 16, "SIDETONE", " Hz",
                          &vr.sidetone_hz, VR_FREQ_MIN, VR_FREQ_MAX, COL_CYAN,
                          clicked, mx, my);

    /* 4. Bottom-Left: Manual Tap Key & Live Morse Decoder (x=6, y=210, w=390, h=128) */
    ag_panel(6, 210, 390, 128, AG_PANEL, AG_BORDER);
    ag_text(14, 215, "MANUAL TAP KEYER & LIVE MORSE DECODER", COL_AMBER);

    /* Tactile DOT & DASH Paddle Buttons */
    int dot_lit = (now_ms < vr.tap_dot_flash_until);
    int dash_lit = (now_ms < vr.tap_dash_flash_until);
    if (ag_button(14, 227, 94, 36, ".  DOT  (.)", dot_lit, COL_CYAN, clicked, mx, my)) {
        vr.editing_text = 0;
        vr_tap_input(0, now_ms);
    }
    if (ag_button(114, 227, 110, 36, "--- DASH (-)", dash_lit, COL_AMBER, clicked, mx, my)) {
        vr.editing_text = 0;
        vr_tap_input(1, now_ms);
    }

    /* Live Tapped Symbol Buffer + Morse Binary Tree Preview (x=230, y=227, w=158, h=36) */
    ag_panel(230, 227, 158, 36, COL_DEEP, vr.tap_len > 0 ? COL_AMBER : AG_BORDER);
    if (vr.tap_len > 0) {
        char preview = vr_morse_decode_sym(vr.tap_buf);
        ag_text_s(236, 231, vr.tap_buf, COL_AMBER_HI, 2);
        char pbox[10];
        pbox[0] = '='; pbox[1] = '>'; pbox[2] = ' ';
        pbox[3] = preview ? preview : '?'; pbox[4] = 0;
        ag_text(354, 234, pbox, preview ? COL_GREEN : COL_RED);

        /* Morse tree next-element hint */
        char next_dot[10], next_dash[10];
        ag_scpy(next_dot, vr.tap_buf, (int)sizeof(next_dot));
        vr_str_cat_ch(next_dot, (int)sizeof(next_dot), '.');
        ag_scpy(next_dash, vr.tap_buf, (int)sizeof(next_dash));
        vr_str_cat_ch(next_dash, (int)sizeof(next_dash), '-');
        char cd = vr_morse_decode_sym(next_dot);
        char cda = vr_morse_decode_sym(next_dash);
        char hint[28];
        hint[0] = 0;
        vr_str_cat(hint, (int)sizeof(hint), "NEXT .:");
        vr_str_cat_ch(hint, (int)sizeof(hint), cd ? cd : ' ');
        vr_str_cat(hint, (int)sizeof(hint), "  -:");
        vr_str_cat_ch(hint, (int)sizeof(hint), cda ? cda : ' ');
        ag_text_clip(236, 249, 146, hint, AG_MUTED);

        /* Auto-commit timeout progress bar */
        if (vr.tap_auto_commit) {
            unsigned long auto_ms = (unsigned long)ag_clamp(unit_ms * 12, 750, 1400);
            unsigned long elapsed = (now_ms >= vr.tap_last_ms) ? (now_ms - vr.tap_last_ms) : 0ul;
            int rem_w = 154 - (int)((elapsed * 154ul) / auto_ms);
            if (rem_w > 0) {
                ag_rect(232, 260, ag_clamp(rem_w, 0, 154), 2, COL_AMBER);
            }
        }
    } else {
        ag_text(236, 233, "TAP DOT / DASH", AG_MUTED);
        ag_text(236, 247, "NEXT .:E  -:T", 0x556680u);
    }

    /* Manual Decoder Control Buttons (y=268, h=18) */
    if (ag_button(14, 268, 56, 18, "CHAR", 0, COL_GREEN, clicked, mx, my)) {
        vr_tap_commit();
    }
    if (ag_button(74, 268, 56, 18, "SPACE", 0, COL_CYAN, clicked, mx, my)) {
        vr_tap_space();
    }
    if (ag_button(134, 268, 48, 18, "BKSP", 0, COL_AMBER, clicked, mx, my)) {
        vr_tap_backspace();
    }
    if (ag_button(186, 268, 44, 18, "CLR", 0, COL_RED, clicked, mx, my)) {
        vr.tap_len = 0;
        vr.tap_buf[0] = 0;
        vr.decoded_len = 0;
        vr.decoded[0] = 0;
    }
    if (ag_button(234, 268, 72, 18, "USE -> TX", 0, COL_VIOLET, clicked, mx, my)) {
        vr_tap_commit();
        if (vr.decoded_len > 0) {
            ag_scpy(vr.text, vr.decoded, VR_TEXT_MAX);
            vr.play_pos_ms = 0;
            vr.last_fired_pulse = -1;
            vr_rebuild_timeline();
            vr_set_toast("Copied decoded Morse into TX box", COL_GREEN, now_ms);
        }
    }
    if (ag_button(310, 268, 78, 18, vr.tap_auto_commit ? "AUTO: ON" : "AUTO:MAN",
                  vr.tap_auto_commit, COL_CYAN, clicked, mx, my)) {
        vr.tap_auto_commit = !vr.tap_auto_commit;
    }

    /* Live Decoded English Text Readout Box (x=14, y=291, w=374, h=42) */
    ag_panel(14, 291, 374, 42, COL_LCD, AG_BORDER2);
    ag_text(20, 295, "DECODED:", COL_GREEN);
    if (vr.decoded_len == 0 && vr.tap_len == 0) {
        ag_text_clip(74, 295, 306, "Click DOT/DASH or press . and - to decode", AG_MUTED);
        ag_text_clip(20, 311, 360, "Example: ... = S   --- = O   ... = S", 0x4b5c78u);
    } else {
        /* Line 1 up to 48 chars after label, or full 2 lines */
        char line1[58];
        int l1 = 0;
        while (l1 < 50 && vr.decoded[l1]) {
            line1[l1] = vr.decoded[l1];
            ++l1;
        }
        line1[l1] = 0;
        ag_text_clip(74, 295, 308, line1, 0xffffffu);
        if (vr.decoded_len > 50) {
            ag_text_clip(20, 312, 362, vr.decoded + 50, 0xffffffu);
        } else {
            /* Show crisp live Morse encoding of decoded text on second line */
            char dec_morse[64];
            vr_morse_encode(vr.decoded, dec_morse, (int)sizeof(dec_morse));
            ag_text_clip(20, 313, 362, dec_morse, COL_CYAN);
        }
    }

    /* 5. Bottom-Right: Clickable ITU Morse Reference Chart (x=402, y=210, w=232, h=128) */
    ag_panel(402, 210, 232, 128, AG_PANEL, AG_BORDER);
    ag_text(409, 215, "ITU TABLE", COL_CYAN);

    static const char *const pg_lbl[3] = { "A-R", "S-9", "SYM" };
    for (int pg = 0; pg < 3; ++pg) {
        if (ag_button(504 + pg * 42, 212, 40, 14, pg_lbl[pg],
                      vr.ref_page == pg, COL_CYAN, clicked, mx, my)) {
            vr.ref_page = pg;
        }
    }

    /* 3 columns x 6 rows = 18 entries per page (covers all 54 ITU entries exactly!) */
    int base_idx = vr.ref_page * 18;
    int cell_w = 72, cell_h = 16;
    for (int r = 0; r < 6; ++r) {
        for (int c = 0; c < 3; ++c) {
            int idx = base_idx + r * 3 + c;
            if (idx >= ITU_MORSE_COUNT) continue;
            int cx = 408 + c * 74;
            int cy = 230 + r * 17;

            int active = 0;
            if (vr.playing && vr.active_span_idx >= 0 && vr.active_span_idx < vr.span_count &&
                vr.spans[vr.active_span_idx].ch == g_itu_morse[idx].ch) {
                active = 1;
            } else if (vr.ref_hl_idx == idx && now_ms < vr.ref_hl_until_ms) {
                active = 1;
            }

            unsigned bg = active ? ag_blend(AG_PANEL2, COL_AMBER, 100) : COL_DEEP;
            unsigned bd = active ? COL_AMBER : 0x222c42u;
            ag_panel(cx, cy, cell_w, cell_h, bg, bd);
            ag_char(cx + 4, cy + 5, g_itu_morse[idx].ch, active ? 0xffffffu : COL_AMBER_HI, 1);
            ag_text_clip(cx + 15, cy + 5, cell_w - 18, g_itu_morse[idx].code,
                         active ? 0xffffffu : COL_CYAN);

            if (clicked && ag_hit(mx, my, cx, cy, cell_w, cell_h)) {
                vr_start_audition(g_itu_morse[idx].code, idx, now_ms);
            }
        }
    }
}

/* -------------------------------------------------------------------------
 * Tab 2 Rendering — RF Spectrum Waterfall & Band Explorer
 * ------------------------------------------------------------------------- */
static void vr_draw_rf_panadapter(int clicked, int mx, int my) {
    const RfBand *rb = &g_rf_bands[vr.band_idx];
    ag_panel(6, PAN_Y - 2, 434, PAN_H + 4, AG_PANEL, AG_BORDER);
    ag_rect(PAN_X, PAN_Y, PAN_W, PAN_H, COL_DEEP);

    /* Horizontal dBm graticule (-30, -60, -90, -110 dBm) */
    static const char *const db_lbl[4] = { "-30", "-60", "-90", "-110" };
    for (int g = 0; g < 4; ++g) {
        int gy = PAN_Y + 12 + g * 20;
        ag_rect(PAN_X, gy, PAN_W, 1, 0x131d30u);
        ag_text(PAN_X + 3, gy - 8, db_lbl[g], 0x3b4d6cu);
    }

    /* Vertical division lines */
    for (int d = 1; d < 8; ++d) {
        int gx = PAN_X + (d * PAN_W) / 8;
        ag_rect(gx, PAN_Y, 1, PAN_H, 0x101828u);
    }

    /* Tuned VFO Passband Filter Shaded Overlay */
    int bw_px = (vr.band_idx == 3) ? 20 : ((vr.band_idx == 6) ? 24 : 10);
    int f0 = ag_clamp(PAN_X + vr.vfo_bin - bw_px, PAN_X, PAN_X + PAN_W - 1);
    int f1 = ag_clamp(PAN_X + vr.vfo_bin + bw_px, PAN_X, PAN_X + PAN_W - 1);
    ag_rect_a(f0, PAN_Y, f1 - f0 + 1, PAN_H, rb->accent, 34);

    /* Spectrum fill + crisp live trace + amber peak hold */
    const unsigned *lut = (vr.palette_idx == PAL_VIRIDIS) ? g_lut_viridis : g_lut_plasma;
    int prev_y = PAN_Y + PAN_H - 1;
    int prev_py = PAN_Y + PAN_H - 1;

    for (int x = 0; x < WF_W; ++x) {
        int v = (int)vr.cur_row[x];
        int pv = (int)vr.peak_row[x];
        int sy = PAN_Y + PAN_H - 2 - (v * (PAN_H - 12)) / 255;
        int py = PAN_Y + PAN_H - 2 - (pv * (PAN_H - 12)) / 255;
        sy = ag_clamp(sy, PAN_Y + 2, PAN_Y + PAN_H - 2);
        py = ag_clamp(py, PAN_Y + 2, PAN_Y + PAN_H - 2);

        unsigned col = lut[ag_clamp(v, 0, 255)];
        unsigned fill = ag_blend(COL_DEEP, col, 95);
        int fill_h = (PAN_Y + PAN_H - 1) - sy;
        if (fill_h > 0) ag_rect(PAN_X + x, sy, 1, fill_h, fill);

        if (x > 0) {
            ag_line(PAN_X + x - 1, prev_py, PAN_X + x, py, 0x5f4214u);
            ag_line(PAN_X + x - 1, prev_y, PAN_X + x, sy, COL_CYAN_HI);
        }
        prev_y = sy;
        prev_py = py;
    }

    /* VFO center reticle line */
    int vx = PAN_X + vr.vfo_bin;
    ag_rect(vx, PAN_Y, 1, PAN_H, COL_AMBER_HI);

    /* Pin live emitter callout badges above visible transmitters */
    for (int e = 0; e < VR_EMITTERS_PER_BAND; ++e) {
        const RfEmitter *em = &g_band_emitters[vr.band_idx][e];
        int ex = vr_emitter_bin(vr.band_idx, e);
        if (ex < 18 || ex > WF_W - 22) continue;
        int lw = ag_slen(em->label) * 6;
        int tx = ag_clamp(PAN_X + ex - lw / 2, PAN_X + 26, PAN_X + PAN_W - lw - 4);
        int ty = PAN_Y + 3 + (e & 1) * 9;
        unsigned tag_col = (em->type == SIG_CW) ? COL_AMBER_HI :
                           (em->type == SIG_FM) ? COL_VIOLET :
                           (em->type == SIG_AM) ? COL_GREEN : COL_CYAN;
        ag_text(tx, ty, em->label, tag_col);
    }

    /* Click panadapter to tune VFO cursor directly */
    if (clicked && ag_hit(mx, my, PAN_X, PAN_Y, PAN_W, PAN_H)) {
        vr.vfo_bin = ag_clamp(mx - PAN_X, 4, WF_W - 5);
    }

    /* Mini scale header inside right colorbar gap */
    ag_text(WF_BAR_X - 2, PAN_Y + 4, "dB", AG_MUTED);
    ag_text(WF_BAR_X - 2, PAN_Y + 18, "HI", COL_AMBER_HI);
    ag_text(WF_BAR_X - 2, PAN_Y + PAN_H - 12, "LO", 0x3b4d6cu);
}

static void vr_draw_rf_waterfall(int clicked, int mx, int my) {
    ag_panel(6, WF_Y - 2, 434, WF_H + 4, AG_PANEL, AG_BORDER);

    const unsigned *lut = (vr.palette_idx == PAL_VIRIDIS) ? g_lut_viridis : g_lut_plasma;

    if (g_wf_hist && ag_fb) {
        /* Ultra-fast ring-buffer direct blit into ag_fb for locked 60 FPS */
        for (int row = 0; row < WF_H; ++row) {
            unsigned ridx = (vr.wf_head + (unsigned)row) % (unsigned)WF_H;
            const unsigned char *src = g_wf_hist + ridx * (unsigned)WF_W;
            unsigned *dst = ag_fb + (WF_Y + row) * AG_W + WF_X;
            for (int col = 0; col < WF_W; ++col) {
                dst[col] = lut[src[col]];
            }
        }
    }

    /* Subtle dashed VFO center marker down waterfall */
    int vx = WF_X + vr.vfo_bin;
    for (int row = 0; row < WF_H; row += 4) {
        ag_px_a(vx, WF_Y + row, COL_AMBER_HI, 150);
        ag_px_a(vx, WF_Y + row + 1, COL_AMBER_HI, 110);
    }

    /* Live palette heat colorbar */
    for (int row = 0; row < WF_H; ++row) {
        int v = 255 - (row * 255) / (WF_H - 1);
        ag_rect(WF_BAR_X, WF_Y + row, WF_BAR_W, 1, lut[ag_clamp(v, 0, 255)]);
    }
    ag_frame(WF_BAR_X, WF_Y, WF_BAR_W, WF_H, AG_BORDER);

    /* Click waterfall to tune VFO cursor directly */
    if (clicked && ag_hit(mx, my, WF_X, WF_Y, WF_W, WF_H)) {
        vr.vfo_bin = ag_clamp(mx - WF_X, 4, WF_W - 5);
    }
}

static void vr_draw_tune_dial_bar(int clicked, int mx, int my) {
    ag_panel(6, 284, 434, 54, AG_PANEL, AG_BORDER);

    /* Continuous RF Band-Colored Tuning Dial Slider (x=12, y=289, w=422, h=19) */
    int dx = 12, dy = 289, dw = 422, dh = 19;
    if (clicked && ag_hit(mx, my, dx, dy, dw, dh)) {
        int rel = ag_clamp(mx - (dx + 2), 0, dw - 4);
        vr.dial_pos = (rel * VR_DIAL_MAX) / ag_max(dw - 4, 1);
        vr.band_idx = ag_clamp(vr.dial_pos / 100, 0, VR_BAND_COUNT - 1);
        vr.vfo_bin = WF_W / 2;
    }

    ag_panel(dx, dy, dw, dh, COL_DEEP, AG_BORDER2);
    /* Draw 7 colored RF band segments along dial track */
    for (int b = 0; b < VR_BAND_COUNT; ++b) {
        int bx0 = dx + 2 + (b * (dw - 4)) / VR_BAND_COUNT;
        int bx1 = dx + 2 + ((b + 1) * (dw - 4)) / VR_BAND_COUNT;
        int alpha = (b == vr.band_idx) ? 135 : 52;
        ag_rect(bx0, dy + 2, bx1 - bx0 - 1, dh - 4,
                ag_blend(COL_DEEP, g_rf_bands[b].accent, alpha));
        if (b > 0) ag_rect(bx0, dy + 2, 1, dh - 4, 0x0b0f17u);
    }
    /* Glowing VFO dial needle */
    int nx = dx + 2 + (vr.dial_pos * (dw - 6)) / VR_DIAL_MAX;
    ag_rect(nx - 1, dy + 1, 3, dh - 2, COL_AMBER_CORE);
    ag_rect(nx, dy, 1, dh, COL_AMBER);

    /* Dial overlay caption */
    const RfBand *rb = &g_rf_bands[vr.band_idx];
    char dcap[48];
    dcap[0] = 0;
    vr_str_cat(dcap, (int)sizeof(dcap), "TUNE DIAL: ");
    vr_str_cat(dcap, (int)sizeof(dcap), rb->full_name);
    ag_text_clip(dx + 6, dy + 6, 240, dcap, 0xffffffu);

    char fstr[24];
    vr_format_freq(fstr, (int)sizeof(fstr), vr_rf_vfo_khz(), rb->use_mhz, rb->decimals);
    int fw = ag_slen(fstr) * 6;
    ag_text(dx + dw - fw - 6, dy + 6, fstr, COL_AMBER_HI);

    /* 7 RF Band Quick-Select Buttons (y=313, h=20) */
    static const int bx_w[VR_BAND_COUNT] = { 46, 46, 54, 68, 58, 56, 70 };
    int bx = 12;
    for (int b = 0; b < VR_BAND_COUNT; ++b) {
        if (ag_button(bx, 313, bx_w[b], 20, g_rf_bands[b].short_name,
                      vr.band_idx == b, g_rf_bands[b].accent, clicked, mx, my)) {
            vr.band_idx = b;
            vr.dial_pos = b * 100 + 48;
            vr.vfo_bin = WF_W / 2;
        }
        bx += bx_w[b] + 4;
    }
}

static void vr_draw_rf_sidebar(int clicked, int mx, int my, unsigned long now_ms) {
    const RfBand *rb = &g_rf_bands[vr.band_idx];
    unsigned vfo_khz = vr_rf_vfo_khz();

    /* 1. Digital VFO Frequency Readout Card (x=446, y=28, w=188, h=76) */
    ag_panel(446, 28, 188, 76, AG_PANEL, AG_BORDER);
    ag_panel(452, 33, 176, 46, COL_LCD, rb->accent);

    /* Big digital frequency readout */
    char fstr[24];
    vr_format_freq(fstr, (int)sizeof(fstr), vfo_khz, rb->use_mhz, rb->decimals);
    /* Split number and unit for clean large display */
    char fnum[18], funit[8];
    int fi = 0;
    while (fstr[fi] && fstr[fi] != ' ' && fi < 16) {
        fnum[fi] = fstr[fi];
        ++fi;
    }
    fnum[fi] = 0;
    ag_scpy(funit, fstr[fi] ? fstr + fi + 1 : "", (int)sizeof(funit));

    int num_scale = (ag_slen(fnum) <= 7) ? 2 : 1;
    if (num_scale == 2) {
        ag_text_s(458, 39, fnum, COL_AMBER_HI, 2);
        ag_text(458 + ag_slen(fnum) * 12 + 4, 46, funit, rb->accent);
    } else {
        ag_text_s(458, 42, fnum, COL_AMBER_HI, 1);
        ag_text(458 + ag_slen(fnum) * 6 + 6, 42, funit, rb->accent);
    }

    /* Wavelength & Span sub-row */
    char wl[24], sub[36];
    vr_format_wavelength(wl, (int)sizeof(wl), vfo_khz);
    sub[0] = 0;
    vr_str_cat(sub, (int)sizeof(sub), "WL:");
    vr_str_cat(sub, (int)sizeof(sub), wl);
    vr_str_cat(sub, (int)sizeof(sub), "  SP:");
    if (rb->span_khz >= 1000u) {
        vr_str_cat_int(sub, (int)sizeof(sub), (long)(rb->span_khz / 1000u));
        vr_str_cat_ch(sub, (int)sizeof(sub), 'M');
    } else {
        vr_str_cat_int(sub, (int)sizeof(sub), (long)rb->span_khz);
        vr_str_cat_ch(sub, (int)sizeof(sub), 'k');
    }
    ag_text_clip(458, 63, 166, sub, COL_CYAN);

    /* Fine-tune nudge buttons (y=83, h=16) */
    static const char *const ft_lbl[4] = { "-10", "-1", "+1", "+10" };
    static const int ft_delta[4] = { -10, -1, 1, 10 };
    for (int i = 0; i < 4; ++i) {
        if (ag_button(452 + i * 45, 83, 41, 16, ft_lbl[i], 0, rb->accent,
                      clicked, mx, my)) {
            vr.dial_pos = ag_clamp(vr.dial_pos + ft_delta[i], 0, VR_DIAL_MAX);
            vr.band_idx = ag_clamp(vr.dial_pos / 100, 0, VR_BAND_COUNT - 1);
        }
    }

    /* 2. Live Segmented S-Meter Card (x=446, y=108, w=188, h=42) */
    ag_panel(446, 108, 188, 42, AG_PANEL, AG_BORDER);
    ag_text(452, 113, "S-METER", AG_MUTED);
    char sbuf[24];
    sbuf[0] = 0;
    vr_str_cat_int(sbuf, (int)sizeof(sbuf), vr.smeter_dbm);
    vr_str_cat(sbuf, (int)sizeof(sbuf), " dBm ");
    int s_units = ag_clamp((vr.smeter_val * 12) / 230 + 1, 1, 13);
    if (s_units <= 9) {
        vr_str_cat_ch(sbuf, (int)sizeof(sbuf), 'S');
        vr_str_cat_int(sbuf, (int)sizeof(sbuf), s_units);
    } else {
        vr_str_cat(sbuf, (int)sizeof(sbuf), "S9+");
        vr_str_cat_int(sbuf, (int)sizeof(sbuf), (s_units - 9) * 10);
    }
    int sbw = ag_slen(sbuf) * 6;
    ag_text(628 - sbw, 113, sbuf, s_units > 9 ? COL_AMBER_HI : COL_GREEN);

    /* 18 LED segments */
    ag_panel(452, 125, 176, 18, COL_DEEP, AG_BORDER);
    int lit_segs = (vr.smeter_val * 18) / 235;
    for (int s = 0; s < 18; ++s) {
        unsigned col = (s < 10) ? COL_GREEN : ((s < 14) ? COL_AMBER : COL_RED);
        unsigned c = (s < lit_segs) ? col : ag_blend(COL_DEEP, col, 28);
        ag_rect(456 + s * 9 + 1, 128, 7, 12, c);
    }

    /* 3. ITU Band Allocation Explorer Card (x=446, y=154, w=188, h=92) */
    ag_panel(446, 154, 188, 92, AG_PANEL, AG_BORDER);
    ag_rect(447, 155, 186, 15, ag_blend(AG_PANEL2, rb->accent, 55));
    ag_text_clip(452, 159, 178, rb->full_name, 0xffffffu);

    ag_text(452, 174, "BAND:", AG_MUTED);
    ag_text_clip(486, 174, 144, rb->range_str, COL_CYAN);

    ag_text(452, 186, "MODE:", AG_MUTED);
    ag_text_clip(486, 186, 144, rb->mode_str, COL_AMBER_HI);

    ag_text(452, 198, "PROP:", AG_MUTED);
    ag_text_clip(486, 198, 144, rb->prop_str, AG_TEXT);

    ag_rect(452, 210, 176, 1, AG_BORDER);
    ag_text_clip(452, 215, 178, rb->alloc_line1, AG_TEXT);
    ag_text_clip(452, 228, 178, rb->alloc_line2, AG_MUTED);

    /* 4. Waterfall & Receiver Controls Card (x=446, y=250, w=188, h=88) */
    ag_panel(446, 250, 188, 88, AG_PANEL, AG_BORDER);

    if (ag_button(452, 255, 86, 18, "PLASMA", vr.palette_idx == PAL_PLASMA,
                  COL_AMBER, clicked, mx, my)) {
        vr.palette_idx = PAL_PLASMA;
    }
    if (ag_button(542, 255, 86, 18, "VIRIDIS", vr.palette_idx == PAL_VIRIDIS,
                  COL_GREEN, clicked, mx, my)) {
        vr.palette_idx = PAL_VIRIDIS;
    }

    if (ag_button(452, 277, 86, 18, vr.wf_running ? "LIVE: ON" : "FROZEN",
                  vr.wf_running, COL_CYAN, clicked, mx, my)) {
        vr.wf_running = !vr.wf_running;
    }
    if (ag_button(542, 277, 86, 18, vr.rf_monitor ? "CW MON:ON" : "CW MON",
                  vr.rf_monitor, COL_VIOLET, clicked, mx, my)) {
        vr.rf_monitor = !vr.rf_monitor;
        if (!vr.rf_monitor) vr_synth_stop_all();
        else vr_set_toast("CW Monitor ON - align VFO onto a CW beacon", COL_VIOLET, now_ms);
    }

    (void)vr_radio_slider(452, 299, 176, 16, "RF GAIN", "%",
                          &vr.rf_gain, 0, 100, COL_CYAN, clicked, mx, my);
    (void)vr_radio_slider(452, 318, 176, 16, "SQUELCH", "%",
                          &vr.rf_squelch, 0, 100, COL_AMBER, clicked, mx, my);
}

static void vr_draw_tab_rf(int clicked, int mx, int my, unsigned long now_ms) {
    vr_draw_rf_panadapter(clicked, mx, my);
    vr_draw_rf_waterfall(clicked, mx, my);
    vr_draw_tune_dial_bar(clicked, mx, my);
    vr_draw_rf_sidebar(clicked, mx, my, now_ms);
}

/* -------------------------------------------------------------------------
 * Full Frame Render + Simulation Update
 * ------------------------------------------------------------------------- */
static void vr_render_frame(int clicked, int mx, int my, unsigned long now_ms,
                            int *req_wav, int *req_bmp) {
    ag_clear(AG_BG);
    vr_draw_chrome(clicked, mx, my, now_ms, req_wav, req_bmp);

    if (vr.active_tab == TAB_MORSE) {
        vr_draw_tab_morse(clicked, mx, my, now_ms, req_wav);
    } else {
        vr_draw_tab_rf(clicked, mx, my, now_ms);
    }
}

static void vr_update_sim(unsigned long now_ms) {
    unsigned long dt_ms = (now_ms >= vr.last_frame_ms) ? (now_ms - vr.last_frame_ms) : 16ul;
    if (dt_ms > 100ul) dt_ms = 100ul;
    vr.last_frame_ms = now_ms;

    int unit_ms = 1200 / ag_clamp(vr.wpm, VR_WPM_MIN, VR_WPM_MAX);

    /* 1. Automatic CW Keyer playback */
    vr.lamp_tx_on = 0;
    vr.active_pulse_idx = -1;
    vr.active_span_idx = -1;

    if (vr.playing && vr.pulse_count > 0) {
        vr.play_pos_ms += (int)dt_ms;
        int total_ms = vr.total_units * unit_ms;
        if (total_ms < unit_ms) total_ms = unit_ms;

        if (vr.play_pos_ms >= total_ms) {
            if (vr.loop_play) {
                vr.play_pos_ms %= total_ms;
                vr.last_fired_pulse = -1;
            } else {
                vr.playing = 0;
                vr.play_pos_ms = 0;
                vr.last_fired_pulse = -1;
                vr_synth_stop_all();
            }
        }

        if (vr.playing) {
            int cur_u = vr.play_pos_ms / ag_max(unit_ms, 1);
            for (int pi = 0; pi < vr.pulse_count; ++pi) {
                const CwPulse *p = &vr.pulses[pi];
                if (cur_u >= p->start_u && cur_u < p->start_u + p->len_u) {
                    vr.lamp_tx_on = 1;
                    vr.active_pulse_idx = pi;
                    if (pi != vr.last_fired_pulse) {
                        vr.last_fired_pulse = pi;
                        unsigned dur = (unsigned)(p->len_u * unit_ms);
                        vr_synth_tone(0u, (unsigned)vr.sidetone_hz, 75u, dur);
                    }
                    break;
                }
            }
            for (int s = 0; s < vr.span_count; ++s) {
                if (cur_u >= vr.spans[s].start_u && cur_u < vr.spans[s].end_u + 2) {
                    vr.active_span_idx = s;
                    break;
                }
            }
        }
    }

    /* 2. ITU Reference Table click audition */
    if (vr.audition_code[0] && now_ms >= vr.audition_next_ms) {
        char el = vr.audition_code[vr.audition_pos];
        if (el == '.' || el == '-') {
            unsigned dur = (unsigned)((el == '-') ? unit_ms * 3 : unit_ms);
            vr_synth_tone(1u, (unsigned)vr.sidetone_hz, 72u, dur);
            vr.audition_lamp_until_ms = now_ms + (unsigned long)dur;
            vr.audition_next_ms = now_ms + (unsigned long)(dur + (unsigned)unit_ms);
            vr.audition_pos++;
        } else {
            vr.audition_code[0] = 0;
            vr.audition_pos = 0;
        }
    }

    /* 3. Manual Tap Key auto-commit timeout */
    if (vr.tap_auto_commit && vr.tap_len > 0) {
        unsigned long auto_ms = (unsigned long)ag_clamp(unit_ms * 12, 750, 1400);
        if (now_ms >= vr.tap_last_ms + auto_ms) {
            vr_tap_commit();
        }
    }

    /* 4. Live 60 FPS RF Waterfall simulation step */
    if (vr.wf_running) {
        vr_rf_step_waterfall(now_ms);
    }
}

/* -------------------------------------------------------------------------
 * Keyboard Handling
 * ------------------------------------------------------------------------- */
static void vr_handle_key(int k, unsigned long now_ms, int *req_wav, int *req_bmp) {
    if (k == 27) {
        vr.quit_req = 1;
        return;
    }

    /* Editing text box mode on Tab 1 */
    if (vr.active_tab == TAB_MORSE && vr.editing_text) {
        if (k == '\n' || k == '\r' || k == '\t') {
            vr.editing_text = 0;
            return;
        }
        if (k == '\b' || k == 127) {
            int len = ag_slen(vr.text);
            if (len > 0) {
                vr.text[len - 1] = 0;
                vr_rebuild_timeline();
            }
            return;
        }
        if (k >= 32 && k <= 126) {
            int len = ag_slen(vr.text);
            if (len < VR_TEXT_MAX - 1) {
                vr.text[len] = vu_toupper((char)k);
                vr.text[len + 1] = 0;
                vr_rebuild_timeline();
            }
        }
        return;
    }

    /* Global shortcuts when not editing text */
    if (k == '\t') {
        vr.active_tab = (vr.active_tab == TAB_MORSE) ? TAB_RF : TAB_MORSE;
        return;
    }
    if (k == 'q' || k == 'Q') {
        vr.quit_req = 1;
        return;
    }
    if (k == 'e' || k == 'E') {
        *req_bmp = 1;
        return;
    }
    if (k == 's' || k == 'S') {
        *req_wav = 1;
        return;
    }

    if (vr.active_tab == TAB_MORSE) {
        if (k == ' ') {
            vr.playing = !vr.playing;
            if (!vr.playing) {
                vr.lamp_tx_on = 0;
                vr_synth_stop_all();
            } else {
                vr.last_fired_pulse = -1;
            }
        } else if (k == '.' || k == 'z' || k == 'Z') {
            vr_tap_input(0, now_ms);
        } else if (k == '-' || k == 'x' || k == 'X') {
            vr_tap_input(1, now_ms);
        } else if (k == '\n' || k == '\r') {
            if (vr.tap_len > 0) vr_tap_commit();
            else vr.editing_text = 1;
        } else if (k == '\b' || k == 127) {
            vr_tap_backspace();
        } else if (k == 'i' || k == 'I') {
            vr.editing_text = 1;
        } else if (k == '1') {
            vr.active_tab = TAB_MORSE;
        } else if (k == '2') {
            vr.active_tab = TAB_RF;
        } else if (k == '[') {
            vr.wpm = ag_clamp(vr.wpm - 1, VR_WPM_MIN, VR_WPM_MAX);
        } else if (k == ']') {
            vr.wpm = ag_clamp(vr.wpm + 1, VR_WPM_MIN, VR_WPM_MAX);
        } else if (k == ',') {
            vr.sidetone_hz = ag_clamp(vr.sidetone_hz - 25, VR_FREQ_MIN, VR_FREQ_MAX);
        } else if (k == ';') {
            vr.sidetone_hz = ag_clamp(vr.sidetone_hz + 25, VR_FREQ_MIN, VR_FREQ_MAX);
        }
    } else {
        /* Tab 2 RF Waterfall shortcuts */
        if (k >= '1' && k <= '7') {
            int b = k - '1';
            vr.band_idx = b;
            vr.dial_pos = b * 100 + 48;
            vr.vfo_bin = WF_W / 2;
        } else if (k == ' ') {
            vr.wf_running = !vr.wf_running;
        } else if (k == 'p' || k == 'P') {
            vr.palette_idx = (vr.palette_idx == PAL_PLASMA) ? PAL_VIRIDIS : PAL_PLASMA;
        } else if (k == 'm' || k == 'M') {
            vr.rf_monitor = !vr.rf_monitor;
            if (!vr.rf_monitor) vr_synth_stop_all();
        } else if (k == ',' || k == '<' || k == '[') {
            vr.dial_pos = ag_clamp(vr.dial_pos - 4, 0, VR_DIAL_MAX);
            vr.band_idx = ag_clamp(vr.dial_pos / 100, 0, VR_BAND_COUNT - 1);
        } else if (k == '.' || k == '>' || k == ']') {
            vr.dial_pos = ag_clamp(vr.dial_pos + 4, 0, VR_DIAL_MAX);
            vr.band_idx = ag_clamp(vr.dial_pos / 100, 0, VR_BAND_COUNT - 1);
        }
    }
}

/* -------------------------------------------------------------------------
 * Initialization
 * ------------------------------------------------------------------------- */
static int vr_alloc_buffers(void) {
    if (!g_pcm_buf) {
        g_pcm_buf = (unsigned char *)vibe_alloc(VR_WAV_MAX_SAMP);
        if (!g_pcm_buf) return -VIBE_ENOMEM;
    }
    if (!g_wf_hist) {
        g_wf_hist = (unsigned char *)vibe_alloc((unsigned)(WF_W * WF_H));
        if (!g_wf_hist) return -VIBE_ENOMEM;
    }
    return 0;
}

static void vr_init_state(unsigned long now_ms) {
    vu_memset(&vr, 0, sizeof(vr));
    vr.active_tab = TAB_MORSE;
    vr.start_ms = now_ms;
    vr.last_frame_ms = now_ms;

    ag_scpy(vr.text, "VIBEOS CQ DE VIBE K", VR_TEXT_MAX);
    vr.wpm = 18;
    vr.sidetone_hz = 700;
    vr.loop_play = 1;
    vr.audio_enabled = 1;
    vr.last_fired_pulse = -1;
    vr.active_pulse_idx = -1;
    vr.active_span_idx = -1;
    vr.ref_hl_idx = -1;
    vr.tap_auto_commit = 1;

    /* Start RF Explorer tuned to HF Shortwave 20m (~14.070 MHz) */
    vr.band_idx = 2;
    vr.dial_pos = 241;
    vr.vfo_bin = WF_W / 2;
    vr.palette_idx = PAL_PLASMA;
    vr.wf_running = 1;
    vr.rf_gain = 68;
    vr.rf_squelch = 45;
    vr.prng = 0x2026cafeu;
    vr.smeter_dbm = -95;

    vr_init_palettes();
    vr_rebuild_timeline();

    /* Pre-populate waterfall history so Tab 2 looks alive immediately on first view */
    for (int i = 0; i < 64; ++i) {
        vr_rf_step_waterfall(now_ms);
    }
}

/* -------------------------------------------------------------------------
 * CLI Modes: --help and --self-test
 * ------------------------------------------------------------------------- */
static void vr_print_help(void) {
    vibe_print(
        "VibeRadio - Morse CW Encoder/Decoder Studio & RF Spectrum Waterfall\n"
        "Usage: run viberadio [options]\n"
        "  (no args)     Launch 640x360 interactive CW & RF Waterfall studio\n"
        "  --self-test   Verify ITU Morse round-trip, export test WAV & BMP\n"
        "  --help        Show this usage message\n"
        "Studio keys:\n"
        "  Tab: Switch Tab (Morse CW / RF Waterfall)   Esc / Q: Quit\n"
        "  Space: Play/Pause CW (Tab 1) or Freeze Waterfall (Tab 2)\n"
        "  S: Export /home/user/morse.wav   E: Export /home/user/viberadio.bmp\n"
        "  . / - (or Z / X): Manual Tap Key DOT / DASH   I: Edit TX text\n"
        "  1-7: Select RF Band (Tab 2)   < / >: Tune Dial   P: Plasma/Viridis\n"
    );
}

static int vr_verify_roundtrip(const char *plain, const char *expected_morse) {
    char enc[VR_MORSE_MAX];
    char dec[VR_TEXT_MAX];
    vr_morse_encode(plain, enc, (int)sizeof(enc));
    if (expected_morse && !ag_streq(enc, expected_morse)) {
        vibe_print("viberadio: encode mismatch for ");
        vibe_print(plain);
        vibe_print("\n  got: ");
        vibe_print(enc);
        vibe_print("\n");
        return 0;
    }
    vr_morse_decode(enc, dec, (int)sizeof(dec));
    if (!ag_streq(dec, plain)) {
        vibe_print("viberadio: decode mismatch for ");
        vibe_print(plain);
        vibe_print("\n  got: ");
        vibe_print(dec);
        vibe_print("\n");
        return 0;
    }
    return 1;
}

static int vr_run_self_test(void) {
    /* Offscreen allocation only — never opens GUI canvas in --self-test */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) {
            vibe_print("viberadio: fb alloc failed\n");
            return 1;
        }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) {
            vibe_print("viberadio: scratch alloc failed\n");
            return 1;
        }
    }
    if (vr_alloc_buffers() < 0) {
        vibe_print("viberadio: buffer alloc failed\n");
        return 1;
    }

    vr_init_state(0ul);

    /* 1. Verify exact ITU Morse encode & decode round-trips */
    if (!vr_verify_roundtrip("SOS", "... --- ...")) return 1;
    if (!vr_verify_roundtrip("VIBEOS 2026",
            "...- .. -... . --- ... / ..--- ----- ..--- -....")) {
        return 1;
    }
    if (!vr_verify_roundtrip("CQ, DE VIBE/73?", (const char *)0)) return 1;

    /* 2. Verify every single entry in the 54-symbol ITU Morse table round-trips */
    for (int i = 0; i < ITU_MORSE_COUNT; ++i) {
        char got = vr_morse_decode_sym(g_itu_morse[i].code);
        if (got != g_itu_morse[i].ch) {
            vibe_print("viberadio: ITU table check failed\n");
            return 1;
        }
    }

    /* 2b. Verify interactive Manual Tap Key -> Live Decoder pipeline */
    vr.audio_enabled = 0;
    vr.tap_len = 0;
    vr.decoded_len = 0;
    vr.decoded[0] = 0;
    vr_tap_input(0, 100ul); vr_tap_input(0, 150ul); vr_tap_input(0, 200ul); vr_tap_commit();
    vr_tap_input(1, 300ul); vr_tap_input(1, 350ul); vr_tap_input(1, 400ul); vr_tap_commit();
    vr_tap_input(0, 500ul); vr_tap_input(0, 550ul); vr_tap_input(0, 600ul); vr_tap_commit();
    if (!ag_streq(vr.decoded, "SOS")) {
        vibe_print("viberadio: tap decoder check failed\n");
        return 1;
    }

    /* 3. Synthesize CW WAV for "VIBEOS 2026" and save /home/user/viberadio-test.wav */
    ag_scpy(vr.text, "VIBEOS 2026", VR_TEXT_MAX);
    vr.wpm = 20;
    vr.sidetone_hz = 700;
    vr_rebuild_timeline();

    unsigned sr = 8000u;
    unsigned samples = vr_synthesize_cw_wav(&sr);
    if (samples < 1000u) {
        vibe_print("viberadio: synthesized wav too short\n");
        return 1;
    }
    int min_s = 255, max_s = 0;
    for (unsigned i = 0; i < samples; ++i) {
        int v = (int)g_pcm_buf[i];
        if (v < min_s) min_s = v;
        if (v > max_s) max_s = v;
    }
    if (max_s - min_s < 64) {
        vibe_print("viberadio: silent cw wav output\n");
        return 1;
    }

    const char *wav_path = "/home/user/viberadio-test.wav";
    long wrc = ag_save_wav_u8(wav_path, g_pcm_buf, samples, sr);
    if (wrc == -VIBE_EEXIST) {
        long sz = vibe_file_size(wav_path);
        if (sz <= 44) {
            vibe_print("viberadio: existing test wav invalid\n");
            return 1;
        }
    } else if (wrc <= 44) {
        vibe_print("viberadio: failed to save test wav\n");
        return 1;
    }

    /* 4. Render both tabs offscreen and export /home/user/viberadio-test.bmp */
    int dummy_w = 0, dummy_b = 0;
    vr.active_tab = TAB_RF;
    for (int f = 0; f < 40; ++f) vr_rf_step_waterfall((unsigned long)f * 16ul);
    vr_render_frame(0, -1, -1, 640ul, &dummy_w, &dummy_b);

    vr.active_tab = TAB_MORSE;
    vr.lamp_tx_on = 1;
    vr_render_frame(0, -1, -1, 700ul, &dummy_w, &dummy_b);

    const char *bmp_path = "/home/user/viberadio-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        long sz = vibe_file_size(bmp_path);
        if (sz <= 54) {
            vibe_print("viberadio: existing test bmp invalid\n");
            return 1;
        }
    } else if (brc <= 54) {
        vibe_print("viberadio: failed to save test bmp\n");
        return 1;
    }

    vibe_print("viberadio: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Entry Point
 * ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            vr_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return vr_run_self_test();
        }
        vibe_print("viberadio: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\nUse --help for usage.\n");
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("viberadio: failed to open 640x360 canvas\n");
        return 1;
    }
    if (vr_alloc_buffers() < 0) {
        vibe_print("viberadio: out of memory\n");
        return 1;
    }

    unsigned long now_ms = (unsigned long)vibe_clock_ms();
    vr_init_state(now_ms);

    while (!vr.quit_req) {
        now_ms = (unsigned long)vibe_clock_ms();
        int req_wav = 0;
        int req_bmp = 0;

        /* Poll all queued keys */
        for (int n = 0; n < 16; ++n) {
            long k = vibe_key();
            if (k < 0) { vr.quit_req = 1; break; }
            if (k == 0) break;
            vr_handle_key((int)k, now_ms, &req_wav, &req_bmp);
            if (vr.quit_req) break;
        }
        if (vr.quit_req) break;

        /* Poll mouse click */
        int clicked = 0;
        int mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            /* Clicking outside textbox & EDIT/DONE button unfocuses edit mode */
            if (vr.editing_text && !ag_hit(mx, my, 40, 31, 322, 18) &&
                !ag_hit(mx, my, 366, 31, 40, 18)) {
                vr.editing_text = 0;
            }
        }

        /* Advance real-time CW keyer, tap decoder & 60 FPS RF waterfall */
        vr_update_sim(now_ms);

        /* Render interactive studio frame */
        vr_render_frame(clicked, mx, my, now_ms, &req_wav, &req_bmp);

        if (req_wav) {
            vr_export_wav_action(now_ms);
            int dw = 0, db = 0;
            vr_render_frame(0, -1, -1, now_ms, &dw, &db);
        }
        if (req_bmp) {
            int dw = 0, db = 0;
            vr_render_frame(0, -1, -1, now_ms, &dw, &db);
            char bpath[80];
            long rc = vr_save_versioned_bmp("/home/user/viberadio", bpath, (int)sizeof(bpath));
            if (rc > 54) {
                char msg[96];
                msg[0] = 0;
                vr_str_cat(msg, (int)sizeof(msg), "Saved ");
                vr_str_cat(msg, (int)sizeof(msg), bpath);
                vr_str_cat(msg, (int)sizeof(msg), " (");
                vr_str_cat_int(msg, (int)sizeof(msg), rc);
                vr_str_cat(msg, (int)sizeof(msg), "B)");
                vr_set_toast(msg, COL_GREEN, now_ms);
            } else {
                vr_set_toast("BMP export failed (check /home/user)", COL_RED, now_ms);
            }
            vr_render_frame(0, -1, -1, now_ms, &dw, &db);
        }

        if (vr.quit_req) break;
        if (ag_present() < 0) break;

        vibe_sleep(16u);
    }

    vr_synth_stop_all();
    return 0;
}
