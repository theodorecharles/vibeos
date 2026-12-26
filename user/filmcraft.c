/* FilmCraft: Multi-Track Non-Linear Video & Storyboard Timeline Editor
 * Native x86-64 ELF64 graphical application for VibeOS (640x360).
 *
 * Pure integer math, freestanding C99/C11, zero host libc.
 * Features:
 *   - 288x162 (16:9) live Program Monitor with 5 procedural video generators,
 *     real-time transitions (Cut, Crossfade, Wipe Left, Slide Up),
 *     8 color grades with intensity control, and V2 title/lower-third overlays.
 *   - Clip Inspector & Effects panel with live title editing, presets,
 *     duration slider, transition controls, color grade swatches, V2 overlay
 *     selector, and live A1 stereo audio cue VU meter.
 *   - Multi-track NLE Timeline (V2 Overlays, V1 Video, A1 Audio Cues with
 *     procedural waveforms), timecode ruler (00:00.0), red Playhead scrubber,
 *     and full editing: Play/Pause, Step, Split, Add, Delete, Reorder.
 *   - Real VibeFS project Save/Load (.film) and 24-bit BMP frame export.
 *   - CLI modes: --help, --self-test, or optional <project.film> path.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants, Enums & Layout Geometry (640x360)
 * ========================================================================= */

#define FC_FPS           24
#define FC_FRAME_MS      42
#define FC_MAX_CLIPS     16
#define FC_MIN_DUR       12
#define FC_MAX_DUR       240
#define FC_TITLE_CAP     32
#define FC_SUB_CAP       40

/* Program Monitor 16:9 viewport (exact 288x162 -> BMP scales cleanly to 160x90) */
#define MON_W            288
#define MON_H            162
#define MON_PANEL_X      6
#define MON_PANEL_Y      26
#define MON_PANEL_W      302
#define MON_PANEL_H      186
#define MON_X            13
#define MON_Y            40

/* Clip Inspector & Effects panel */
#define INSP_X           312
#define INSP_Y           26
#define INSP_W           322
#define INSP_H           186
#define INSP_IX          318
#define INSP_IW          310

/* Transport & Timeline Toolbar */
#define TOOL_X           6
#define TOOL_Y           215
#define TOOL_W           628
#define TOOL_H           20

/* Multi-Track NLE Timeline */
#define TL_PANEL_X       6
#define TL_PANEL_Y       238
#define TL_PANEL_W       628
#define TL_PANEL_H       102
#define TL_HDR_X         7
#define TL_HDR_W         60
#define TL_X             68
#define TL_W             564

#define RULER_Y          239
#define RULER_H          16
#define V2_Y             256
#define V2_H             26
#define V1_Y             283
#define V1_H             31
#define A1_Y             315
#define A1_H             24

enum {
    GEN_INTRO = 0,
    GEN_SUNRISE = 1,
    GEN_STARWARP = 2,
    GEN_GEOPULSE = 3,
    GEN_CREDITS = 4,
    GEN_COUNT = 5
};

enum {
    TRANS_CUT = 0,
    TRANS_CROSSFADE = 1,
    TRANS_WIPE_LEFT = 2,
    TRANS_SLIDE_UP = 3,
    TRANS_COUNT = 4
};

enum {
    GRADE_NEUTRAL = 0,
    GRADE_WARM = 1,
    GRADE_TEAL = 2,
    GRADE_CYBER = 3,
    GRADE_SUNSET = 4,
    GRADE_EMERALD = 5,
    GRADE_MONO = 6,
    GRADE_SEPIA = 7,
    GRADE_COUNT = 8
};

enum {
    OVL_NONE = 0,
    OVL_LOWER3RD = 1,
    OVL_TITLEBAR = 2,
    OVL_TICKER = 3,
    OVL_COUNT = 4
};

enum {
    CUE_NONE = 0,
    CUE_SYNTH_PAD = 1,
    CUE_DAWN_CHIME = 2,
    CUE_WARP_WHOOSH = 3,
    CUE_PULSE_BEAT = 4,
    CUE_OUTRO_HARP = 5,
    CUE_COUNT = 6
};

static const char *const gen_full_names[GEN_COUNT] = {
    "Intro Title Card",
    "Sunrise Horizon",
    "Star Warp",
    "Geometric Pulse",
    "Credits Roll"
};

static const char *const gen_short_names[GEN_COUNT] = {
    "Intro",
    "Sunrise",
    "StarWarp",
    "GeoPulse",
    "Credits"
};

static const unsigned gen_colors[GEN_COUNT] = {
    0x0ea5e9u, /* Intro: Sky Cyan */
    0xf59e0bu, /* Sunrise: Warm Amber */
    0x8b5cf6u, /* StarWarp: Electric Violet */
    0xec4899u, /* GeoPulse: Neon Magenta */
    0x14b8a6u  /* Credits: Studio Teal */
};

static const char *const trans_names[TRANS_COUNT] = {
    "Cut",
    "Crossfade",
    "Wipe Left",
    "Slide Up"
};

static const char *const trans_tags[TRANS_COUNT] = {
    "CUT",
    "XF",
    "WL",
    "SU"
};

static const char *const grade_names[GRADE_COUNT] = {
    "Neutral",
    "Warm Gold",
    "Teal Noir",
    "Cyber Neon",
    "Sunset Rose",
    "Emerald",
    "Noir Mono",
    "Sepia"
};

static const unsigned grade_swatches[GRADE_COUNT] = {
    0x94a3b8u, /* Neutral */
    0xf59e0bu, /* Warm Gold */
    0x06b6d4u, /* Teal Noir */
    0xc026d3u, /* Cyber Neon */
    0xf43f5eu, /* Sunset Rose */
    0x10b981u, /* Emerald */
    0xe2e8f0u, /* Noir Mono */
    0xb48352u  /* Sepia */
};

static const char *const ovl_names[OVL_COUNT] = {
    "Off",
    "Lower 3rd",
    "Title Bar",
    "Ticker"
};

static const char *const ovl_tags[OVL_COUNT] = {
    "OFF",
    "L3RD",
    "BAR",
    "TICK"
};

static const char *const cue_names[CUE_COUNT] = {
    "Muted",
    "Synth Pad",
    "Dawn Chime",
    "Warp Whoosh",
    "Pulse Beat",
    "Outro Harp"
};

/* =========================================================================
 * Data Structures & Global State
 * ========================================================================= */

typedef struct {
    char title[FC_TITLE_CAP];
    char subtitle[FC_SUB_CAP];
    int generator;
    int duration;
    int transition;
    int trans_len;
    int grade;
    int grade_amt;
    int overlay_mode;
    int audio_cue;
    int trim_in;
} Clip;

typedef struct {
    Clip clips[FC_MAX_CLIPS];
    int clip_count;
    int selected;
    int playhead;
    int playing;
    int loop;
    int v2_enabled;
    int a1_enabled;
} Project;

static unsigned *mon_a = (unsigned *)0;
static unsigned *mon_b = (unsigned *)0;
static unsigned *mon_out = (unsigned *)0;

static Project g_proj;
static char g_status_msg[96];
static unsigned long g_status_until_ms = 0;
static char g_active_project_path[128];
static int g_title_edit = 0;
static int g_preset_cycle = 0;
static int g_add_seq = 0;

/* Current rendered transition info for Monitor HUD */
static int g_hud_in_trans = 0;
static int g_hud_trans_type = TRANS_CUT;
static int g_hud_trans_pct = 0;
static int g_hud_clip_idx = 0;
static int g_hud_local_f = 0;

/* =========================================================================
 * String & Formatting Utilities (Zero libc)
 * ========================================================================= */

typedef struct {
    char *buf;
    int cap;
    int len;
} StrBuf;

static void sb_init(StrBuf *sb, char *buf, int cap) {
    sb->buf = buf;
    sb->cap = cap;
    sb->len = 0;
    if (cap > 0) buf[0] = '\0';
}

static void sb_char(StrBuf *sb, char c) {
    if (sb->len + 1 < sb->cap) {
        sb->buf[sb->len++] = c;
        sb->buf[sb->len] = '\0';
    }
}

static void sb_str(StrBuf *sb, const char *s) {
    if (!s) return;
    while (*s && sb->len + 1 < sb->cap) {
        sb->buf[sb->len++] = *s++;
    }
    if (sb->cap > 0) sb->buf[sb->len] = '\0';
}

static void sb_int(StrBuf *sb, long v) {
    char num[24];
    ag_int_str(num, v);
    sb_str(sb, num);
}

static void sb_clean_field(StrBuf *sb, const char *s) {
    if (!s) return;
    while (*s && sb->len + 1 < sb->cap) {
        char c = *s++;
        if (c == '|' || c == '\r' || c == '\n') c = ' ';
        if ((unsigned char)c < 32 || (unsigned char)c > 126) c = ' ';
        sb->buf[sb->len++] = c;
    }
    if (sb->cap > 0) sb->buf[sb->len] = '\0';
}

static void format_timecode(char *out, int frame) {
    if (frame < 0) frame = 0;
    int total_secs = frame / FC_FPS;
    int rem = frame % FC_FPS;
    int tenths = (rem * 10) / FC_FPS;
    int mins = total_secs / 60;
    int secs = total_secs % 60;
    if (mins > 99) mins = 99;
    out[0] = (char)('0' + (mins / 10));
    out[1] = (char)('0' + (mins % 10));
    out[2] = ':';
    out[3] = (char)('0' + (secs / 10));
    out[4] = (char)('0' + (secs % 10));
    out[5] = '.';
    out[6] = (char)('0' + tenths);
    out[7] = '\0';
}

static void format_sec_short(char *out, int frames) {
    if (frames < 0) frames = 0;
    int tenths_total = (frames * 10 + FC_FPS / 2) / FC_FPS;
    int secs = tenths_total / 10;
    int tenth = tenths_total % 10;
    StrBuf sb;
    sb_init(&sb, out, 16);
    sb_int(&sb, secs);
    sb_char(&sb, '.');
    sb_char(&sb, (char)('0' + tenth));
    sb_char(&sb, 's');
}

static void set_status(const char *msg, unsigned long now_ms) {
    ag_scpy(g_status_msg, msg, (int)sizeof(g_status_msg));
    g_status_until_ms = now_ms + 3200ul;
}

/* =========================================================================
 * Project Model & Timeline Helpers
 * ========================================================================= */

static int project_total_frames(const Project *p) {
    int total = 0;
    for (int i = 0; i < p->clip_count; ++i) {
        total += p->clips[i].duration;
    }
    return total > 0 ? total : 1;
}

static int clip_start_frame(const Project *p, int idx) {
    int s = 0;
    for (int i = 0; i < idx && i < p->clip_count; ++i) {
        s += p->clips[i].duration;
    }
    return s;
}

static int find_clip_at_frame(const Project *p, int frame, int *local_out) {
    if (p->clip_count <= 0) {
        if (local_out) *local_out = 0;
        return 0;
    }
    int acc = 0;
    for (int i = 0; i < p->clip_count; ++i) {
        int end = acc + p->clips[i].duration;
        if (frame < end || i == p->clip_count - 1) {
            if (local_out) {
                int lf = frame - acc;
                if (lf < 0) lf = 0;
                if (lf >= p->clips[i].duration) lf = p->clips[i].duration - 1;
                *local_out = lf;
            }
            return i;
        }
        acc = end;
    }
    if (local_out) *local_out = 0;
    return 0;
}

static int effective_trans_len(const Project *p, int clip_idx) {
    if (clip_idx <= 0 || clip_idx >= p->clip_count) return 0;
    const Clip *c = &p->clips[clip_idx];
    if (c->transition == TRANS_CUT) return 0;
    int tlen = c->trans_len;
    if (tlen <= 0) tlen = 18;
    int max_here = c->duration / 2;
    int max_prev = p->clips[clip_idx - 1].duration / 2;
    int lim = ag_min(max_here, max_prev);
    if (lim < 2) return 0;
    return ag_clamp(tlen, 2, lim);
}

static void clamp_project_state(Project *p) {
    if (p->clip_count < 1) p->clip_count = 1;
    if (p->clip_count > FC_MAX_CLIPS) p->clip_count = FC_MAX_CLIPS;
    for (int i = 0; i < p->clip_count; ++i) {
        Clip *c = &p->clips[i];
        c->generator = ag_clamp(c->generator, 0, GEN_COUNT - 1);
        c->duration = ag_clamp(c->duration, FC_MIN_DUR, FC_MAX_DUR);
        c->transition = ag_clamp(c->transition, 0, TRANS_COUNT - 1);
        c->trans_len = ag_clamp(c->trans_len, 0, 60);
        c->grade = ag_clamp(c->grade, 0, GRADE_COUNT - 1);
        c->grade_amt = ag_clamp(c->grade_amt, 0, 100);
        c->overlay_mode = ag_clamp(c->overlay_mode, 0, OVL_COUNT - 1);
        c->audio_cue = ag_clamp(c->audio_cue, 0, CUE_COUNT - 1);
        if (c->trim_in < 0) c->trim_in = 0;
        if (c->trim_in > 10000) c->trim_in = 10000;
        c->title[FC_TITLE_CAP - 1] = '\0';
        c->subtitle[FC_SUB_CAP - 1] = '\0';
        if (!c->title[0]) ag_scpy(c->title, "UNTITLED CLIP", FC_TITLE_CAP);
    }
    p->selected = ag_clamp(p->selected, 0, p->clip_count - 1);
    int total = project_total_frames(p);
    p->playhead = ag_clamp(p->playhead, 0, total - 1);
}

static void init_clip(Clip *c, const char *title, const char *sub,
                      int gen, int dur, int trans, int tlen,
                      int grade, int gamt, int ovl, int cue) {
    vu_memset(c, 0, sizeof(*c));
    ag_scpy(c->title, title, FC_TITLE_CAP);
    ag_scpy(c->subtitle, sub, FC_SUB_CAP);
    c->generator = gen;
    c->duration = dur;
    c->transition = trans;
    c->trans_len = tlen;
    c->grade = grade;
    c->grade_amt = gamt;
    c->overlay_mode = ovl;
    c->audio_cue = cue;
    c->trim_in = 0;
}

/* Preloaded cohesive 4-clip "VibeOS Launch Reel" (240 frames = 10.0s @ 24fps).
 * Midpoint frame 120 falls inside Clip 2's live Wipe Left transition! */
static void init_starter_project(Project *p) {
    vu_memset(p, 0, sizeof(*p));
    p->clip_count = 4;
    p->selected = 0;
    p->playhead = 0;
    p->playing = 1;
    p->loop = 1;
    p->v2_enabled = 1;
    p->a1_enabled = 1;

    init_clip(&p->clips[0], "VIBEOS LAUNCH", "NATIVE 64-BIT CREATIVE OS",
              GEN_INTRO, 54, TRANS_CUT, 0,
              GRADE_TEAL, 25, OVL_TITLEBAR, CUE_SYNTH_PAD);

    init_clip(&p->clips[1], "NEW HORIZON", "PURE METAL PERFORMANCE",
              GEN_SUNRISE, 60, TRANS_CROSSFADE, 18,
              GRADE_WARM, 35, OVL_LOWER3RD, CUE_DAWN_CHIME);

    init_clip(&p->clips[2], "WARP ENGINE", "RING-3 ELF64 MOTION CORE",
              GEN_STARWARP, 66, TRANS_WIPE_LEFT, 18,
              GRADE_CYBER, 30, OVL_LOWER3RD, CUE_WARP_WHOOSH);

    init_clip(&p->clips[3], "VIBEOS REEL", "FILMCRAFT NLE // 2026",
              GEN_CREDITS, 60, TRANS_SLIDE_UP, 18,
              GRADE_NEUTRAL, 0, OVL_TICKER, CUE_OUTRO_HARP);

    clamp_project_state(p);
}

/* =========================================================================
 * Procedural Audio Cue Envelope (Deterministic Integer Math)
 * ========================================================================= */

static int audio_cue_level(int cue, int local_frame, int clip_dur, int channel) {
    if (cue <= CUE_NONE || cue >= CUE_COUNT || clip_dur <= 0) return 0;
    if (local_frame < 0) local_frame = 0;
    if (local_frame >= clip_dur) local_frame = clip_dur - 1;
    int ch_off = channel ? 11 : 0;
    int env = 256;
    if (local_frame < 8) env = (local_frame + 1) * 32;
    else if (clip_dur - local_frame < 10) env = (clip_dur - local_frame) * 25;
    if (env > 256) env = 256;

    int raw = 0;
    switch (cue) {
    case CUE_SYNTH_PAD: {
        int s1 = ag_sin256(local_frame * 9 + ch_off * 3);
        int s2 = ag_cos256(local_frame * 5 + 40);
        raw = 54 + ((s1 * 20) >> 8) + ((s2 * 14) >> 8);
        break;
    }
    case CUE_DAWN_CHIME: {
        int phase = (local_frame + (channel ? 2 : 0)) % 18;
        int decay = 92 - phase * 4;
        if (decay < 14) decay = 14;
        int shimmer = (ag_sin256(local_frame * 27 + ch_off) * 10) >> 8;
        raw = decay + shimmer;
        break;
    }
    case CUE_WARP_WHOOSH: {
        int prog = (local_frame * 100) / ag_max(clip_dur, 1);
        int swell = prog < 72 ? (22 + prog) : (94 - (prog - 72) * 2);
        int flutter = (ag_sin256(local_frame * 33 + ch_off * 7) * 14) >> 8;
        raw = swell + flutter;
        break;
    }
    case CUE_PULSE_BEAT: {
        int beat = (local_frame + (channel ? 1 : 0)) % 12;
        if (beat == 0) raw = 96;
        else if (beat == 1) raw = 82;
        else if (beat == 6) raw = 70;
        else raw = 30 + ((ag_abs(ag_sin256(local_frame * 30 + ch_off)) * 24) >> 8);
        break;
    }
    case CUE_OUTRO_HARP: {
        int arp = (local_frame * 2 + channel) % 10;
        int wave = 64 - arp * 4;
        int lfo = (ag_sin256(local_frame * 13 + ch_off) * 16) >> 8;
        raw = wave + lfo;
        break;
    }
    default:
        raw = 0;
        break;
    }
    int level = (raw * env) >> 8;
    return ag_clamp(level, 0, 100);
}

/* =========================================================================
 * Offscreen 288x162 Monitor Buffer Drawing Primitives
 * ========================================================================= */

static inline void mb_px(unsigned *buf, int x, int y, unsigned rgb) {
    if ((unsigned)x < (unsigned)MON_W && (unsigned)y < (unsigned)MON_H)
        buf[y * MON_W + x] = rgb & 0xffffffu;
}

static inline void mb_px_a(unsigned *buf, int x, int y, unsigned rgb, int a) {
    if ((unsigned)x < (unsigned)MON_W && (unsigned)y < (unsigned)MON_H) {
        unsigned *p = &buf[y * MON_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void mb_rect(unsigned *buf, int x, int y, int w, int h, unsigned rgb) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, 0), y0 = ag_max(y, 0);
    int x1 = ag_min(x + w, MON_W), y1 = ag_min(y + h, MON_H);
    if (x0 >= x1 || y0 >= y1) return;
    rgb &= 0xffffffu;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = buf + j * MON_W;
        for (int i = x0; i < x1; ++i) row[i] = rgb;
    }
}

static void mb_rect_a(unsigned *buf, int x, int y, int w, int h, unsigned rgb, int a) {
    if (w <= 0 || h <= 0 || a <= 0) return;
    if (a >= 255) { mb_rect(buf, x, y, w, h, rgb); return; }
    int x0 = ag_max(x, 0), y0 = ag_max(y, 0);
    int x1 = ag_min(x + w, MON_W), y1 = ag_min(y + h, MON_H);
    if (x0 >= x1 || y0 >= y1) return;
    for (int j = y0; j < y1; ++j) {
        unsigned *row = buf + j * MON_W;
        for (int i = x0; i < x1; ++i) row[i] = ag_blend(row[i], rgb, a);
    }
}

static void mb_grad_v(unsigned *buf, int x, int y, int w, int h, unsigned c0, unsigned c1) {
    if (w <= 0 || h <= 0) return;
    int x0 = ag_max(x, 0), x1 = ag_min(x + w, MON_W);
    if (x0 >= x1) return;
    for (int j = 0; j < h; ++j) {
        int py = y + j;
        if ((unsigned)py >= (unsigned)MON_H) continue;
        int a = h > 1 ? (j * 255) / (h - 1) : 0;
        unsigned col = ag_blend(c0, c1, a);
        unsigned *row = buf + py * MON_W;
        for (int i = x0; i < x1; ++i) row[i] = col;
    }
}

static void mb_line(unsigned *buf, int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        mb_px(buf, x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void mb_line_a(unsigned *buf, int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        mb_px_a(buf, x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void mb_fill_circle_a(unsigned *buf, int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int py = cy + dy;
        if ((unsigned)py >= (unsigned)MON_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, MON_W - 1);
        unsigned *row = buf + py * MON_W;
        if (a >= 255) {
            unsigned c = rgb & 0xffffffu;
            for (int x = x0; x <= x1; ++x) row[x] = c;
        } else {
            for (int x = x0; x <= x1; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

static void mb_circle_a(unsigned *buf, int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        mb_px_a(buf, cx + x, cy + y, rgb, a); mb_px_a(buf, cx + y, cy + x, rgb, a);
        mb_px_a(buf, cx - y, cy + x, rgb, a); mb_px_a(buf, cx - x, cy + y, rgb, a);
        mb_px_a(buf, cx - x, cy - y, rgb, a); mb_px_a(buf, cx - y, cy - x, rgb, a);
        mb_px_a(buf, cx + y, cy - x, rgb, a); mb_px_a(buf, cx + x, cy - y, rgb, a);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

static void mb_char_a(unsigned *buf, int x, int y, char ch, unsigned rgb, int scale, int a) {
    unsigned char c = (unsigned char)ch;
    if (c < 32 || c > 126 || scale < 1 || a <= 0) return;
    const unsigned char *col = ag_font5x7[c - 32];
    for (int i = 0; i < 5; ++i) {
        unsigned char bits = col[i];
        for (int j = 0; j < 7; ++j) {
            if (bits & (1u << j)) {
                if (scale == 1) mb_px_a(buf, x + i, y + j, rgb, a);
                else mb_rect_a(buf, x + i * scale, y + j * scale, scale, scale, rgb, a);
            }
        }
    }
}

static void mb_text_a(unsigned *buf, int x, int y, const char *s, unsigned rgb, int scale, int a) {
    if (!s || scale < 1 || a <= 0) return;
    int step = 6 * scale;
    while (*s) {
        mb_char_a(buf, x, y, *s++, rgb, scale, a);
        x += step;
    }
}

static void mb_text_center_a(unsigned *buf, int cx, int y, const char *s,
                             unsigned rgb, int scale, int a) {
    int len = ag_slen(s);
    if (len <= 0) return;
    int tw = len * 6 * scale - scale;
    mb_text_a(buf, cx - tw / 2, y, s, rgb, scale, a);
}

static void mb_blit_to_fb(const unsigned *buf, int dx, int dy) {
    for (int y = 0; y < MON_H; ++y) {
        int py = dy + y;
        if ((unsigned)py >= (unsigned)AG_H) continue;
        unsigned *dst = ag_fb + py * AG_W + dx;
        const unsigned *src = buf + y * MON_W;
        for (int x = 0; x < MON_W; ++x) dst[x] = src[x];
    }
}

/* =========================================================================
 * 5 Procedural Video Clip Generators
 * ========================================================================= */

/* 0: Intro Title Card — animated light sweep, framing reticles, bold 2x title */
static void gen_intro_card(unsigned *buf, const Clip *clip, int frame) {
    mb_grad_v(buf, 0, 0, MON_W, MON_H, 0x091124u, 0x162544u);

    /* Soft layered radial glow behind title */
    int pulse = (ag_sin256(frame * 7) * 10) >> 8;
    mb_fill_circle_a(buf, MON_W / 2, MON_H / 2 - 4, 88 + pulse, 0x1e3a8au, 42);
    mb_fill_circle_a(buf, MON_W / 2, MON_H / 2 - 4, 56 + pulse / 2, 0x0ea5e9u, 36);
    mb_fill_circle_a(buf, MON_W / 2, MON_H / 2 - 4, 30, 0x38bdf8u, 28);

    /* Animated diagonal studio lens sweep */
    int sweep_x = ((frame * 7) % (MON_W + 140)) - 70;
    for (int k = -18; k <= 18; k += 2) {
        int a = 32 - ag_abs(k);
        if (a > 0) {
            mb_line_a(buf, sweep_x + k, 0, sweep_x + k - 68, MON_H - 1, 0x7dd3fcu, a);
        }
    }

    /* Subtle technical grid dots */
    for (int gy = 18; gy < MON_H - 12; gy += 24) {
        for (int gx = 18; gx < MON_W - 12; gx += 24) {
            mb_px_a(buf, gx, gy, 0x64748bu, 70);
        }
    }

    /* Animated corner framing brackets converging smoothly */
    int inset = ag_max(0, 22 - frame);
    int bx0 = 18 + inset, by0 = 20 + inset / 2;
    int bx1 = MON_W - 19 - inset, by1 = MON_H - 21 - inset / 2;
    int bl = 18;
    unsigned bc = 0x38bdf8u;
    mb_rect(buf, bx0, by0, bl, 2, bc); mb_rect(buf, bx0, by0, 2, bl, bc);
    mb_rect(buf, bx1 - bl, by0, bl + 1, 2, bc); mb_rect(buf, bx1 - 1, by0, 2, bl, bc);
    mb_rect(buf, bx0, by1 - 1, bl, 2, bc); mb_rect(buf, bx0, by1 - bl, 2, bl + 1, bc);
    mb_rect(buf, bx1 - bl, by1 - 1, bl + 1, 2, bc); mb_rect(buf, bx1 - 1, by1 - bl, 2, bl + 1, bc);

    /* Centered title + animated divider + subtitle */
    int fade = ag_clamp(frame * 22 + 35, 0, 255);
    int scale = ag_slen(clip->title) <= 18 ? 2 : 1;
    int ty = scale == 2 ? 58 : 66;
    mb_text_center_a(buf, MON_W / 2 + 2, ty + 2, clip->title, 0x040812u, scale, (fade * 180) >> 8);
    mb_text_center_a(buf, MON_W / 2, ty, clip->title, 0xf8fafcu, scale, fade);

    int bar_w = ag_clamp(frame * 10, 8, 156);
    mb_rect_a(buf, MON_W / 2 - bar_w / 2, 82, bar_w, 2, 0x38bdf8u, fade);
    mb_rect_a(buf, MON_W / 2 - bar_w / 4, 82, bar_w / 2, 2, 0xe0f2feu, fade);

    int sub_off = ag_max(0, 12 - frame);
    int sub_a = ag_clamp((frame - 4) * 24, 0, 255);
    mb_text_center_a(buf, MON_W / 2, 94 + sub_off, clip->subtitle, 0x93c5fdu, 1, sub_a);
}

/* 1: Sunrise Horizon — rising sun, glowing sky, parallax mountains, shimmering water */
static void gen_sunrise(unsigned *buf, const Clip *clip, int frame) {
    (void)clip;
    int horizon = 104;
    int climb = ag_clamp(frame * 2 / 3, 0, 48);
    int sun_x = MON_W / 2 + ((ag_sin256(frame * 2) * 14) >> 8);
    int sun_y = horizon + 12 - climb;

    /* Dynamic sky colors warming as sun climbs */
    unsigned sky_top = ag_blend(0x131638u, 0x1d4ed8u, ag_clamp(climb * 4, 0, 190));
    unsigned sky_mid = ag_blend(0x4c1d95u, 0xea580cu, ag_clamp(climb * 5, 0, 235));
    unsigned sky_low = ag_blend(0x9a3412u, 0xfbbf24u, ag_clamp(climb * 5 + 30, 0, 255));
    mb_grad_v(buf, 0, 0, MON_W, 54, sky_top, sky_mid);
    mb_grad_v(buf, 0, 54, MON_W, horizon - 54, sky_mid, sky_low);

    /* Subtle drifting high clouds */
    for (int i = 0; i < 4; ++i) {
        int cx = ((i * 84 + frame + i * 17) % (MON_W + 70)) - 35;
        int cy = 18 + i * 13;
        int cw = 36 + (i & 1) * 22;
        mb_rect_a(buf, cx, cy, cw, 4, 0xfde68au, 55);
        mb_rect_a(buf, cx + 6, cy - 2, cw - 12, 3, 0xfef3c7u, 45);
    }

    /* Sun atmospheric glow & bright core (clipped above horizon) */
    mb_fill_circle_a(buf, sun_x, sun_y, 44, 0xfb923cu, 50);
    mb_fill_circle_a(buf, sun_x, sun_y, 30, 0xfbbf24u, 95);
    mb_fill_circle_a(buf, sun_x, sun_y, 19, 0xfef08au, 220);
    mb_fill_circle_a(buf, sun_x, sun_y, 14, 0xfffbebu, 255);

    /* Two parallax mountain ridges */
    for (int x = 0; x < MON_W; ++x) {
        int h_far = 16 + ((ag_sin256(x * 3 + 20) * 11) >> 8)
                       + ((ag_cos256(x * 7 + 90) * 5) >> 8);
        int h_near = 10 + ((ag_sin256(x * 4 + 140) * 9) >> 8)
                        + ((ag_sin256(x * 11 + 30) * 4) >> 8);
        if (h_far < 4) h_far = 4;
        if (h_near < 3) h_near = 3;
        int y_far = horizon - h_far;
        int y_near = horizon - h_near;
        for (int y = y_far; y < horizon; ++y) {
            buf[y * MON_W + x] = 0x3b1f4au;
        }
        for (int y = y_near; y < horizon; ++y) {
            buf[y * MON_W + x] = 0x1e132eu;
        }
    }

    /* Ocean water base gradient */
    mb_grad_v(buf, 0, horizon, MON_W, MON_H - horizon, 0x312e81u, 0x0b1120u);

    /* Animated golden sun reflection shimmer on water */
    for (int y = horizon + 1; y < MON_H; ++y) {
        int depth = y - horizon;
        int half_w = 10 + (depth * 2) / 3 + ((ag_sin256(y * 19 + frame * 16) * 7) >> 8);
        if (half_w < 3) half_w = 3;
        int wave_shift = (ag_sin256(y * 23 - frame * 14) * 5) >> 8;
        int rx = sun_x + wave_shift - half_w;
        int rw = half_w * 2;
        int alpha = ag_clamp(210 - depth * 3, 30, 210);
        unsigned rcol = (depth < 18) ? 0xfef08au : 0xf59e0bu;
        mb_rect_a(buf, rx, y, rw, 1, rcol, alpha);
        if ((y + frame) % 3 == 0) {
            mb_rect_a(buf, sun_x + wave_shift - half_w / 3, y, ag_max(half_w * 2 / 3, 2), 1,
                      0xfffbebu, alpha);
        }
    }

    /* Distant birds crossing sky */
    for (int b = 0; b < 3; ++b) {
        int bx = 42 + b * 24 + (frame * (2 + (b & 1))) / 2;
        int by = 34 + b * 7 + ((ag_sin256(frame * 18 + b * 90) * 3) >> 8);
        int wing = (ag_sin256(frame * 28 + b * 60) * 3) >> 8;
        mb_line(buf, bx - 4, by - wing, bx, by, 0x1e1b4bu);
        mb_line(buf, bx, by, bx + 4, by - wing, 0x1e1b4bu);
    }
}

/* 2: Star Warp — 3D starfield motion streaks, glowing warp rings, nebula core */
static void gen_starwarp(unsigned *buf, const Clip *clip, int frame) {
    (void)clip;
    mb_grad_v(buf, 0, 0, MON_W, MON_H, 0x050814u, 0x0f102au);

    int cx = MON_W / 2 + ((ag_sin256(frame * 4) * 12) >> 8);
    int cy = MON_H / 2 + ((ag_cos256(frame * 3) * 8) >> 8);

    /* Nebula central glow */
    mb_fill_circle_a(buf, cx, cy, 66, 0x4c1d95u, 45);
    mb_fill_circle_a(buf, cx, cy, 42, 0x0284c7u, 52);
    mb_fill_circle_a(buf, cx, cy, 20, 0x38bdf8u, 48);

    /* Expanding hyperspace warp rings */
    for (int r = 0; r < 4; ++r) {
        int phase = (frame * 5 + r * 36) % 144;
        int rad = 8 + (phase * phase) / 145;
        int alpha = ag_clamp(180 - phase, 20, 175);
        unsigned rc = (r & 1) ? 0x38bdf8u : 0xa855f7u;
        mb_circle_a(buf, cx, cy, rad, rc, alpha);
    }

    /* 72 deterministic 3D perspective stars with motion warp streaks */
    for (int i = 0; i < 72; ++i) {
        int ang = (i * 47 + 13) % 360;
        int rad_dir = 24 + ((i * 29 + 11) % 92);
        int sx = (ag_cos256(ang) * rad_dir) >> 8;
        int sy = (ag_sin256(ang) * rad_dir) >> 8;
        if (sx == 0 && sy == 0) sx = 18;

        int z_phase = (i * 19 + 7 + frame * 3) & 127;
        int z = 128 - z_phase;          /* 1..128 (smaller = closer) */
        int z_prev = z + 10;
        if (z_prev > 136) z_prev = 136;

        int x1 = cx + (sx * 115) / z;
        int y1 = cy + (sy * 115) / z;
        int x0 = cx + (sx * 115) / z_prev;
        int y0 = cy + (sy * 115) / z_prev;

        int bright = ag_clamp(260 - z * 2, 48, 255);
        unsigned col;
        if (i % 5 == 0) col = ag_blend(0x38bdf8u, 0xffffffu, bright);
        else if (i % 5 == 1) col = ag_blend(0xc084fcu, 0xffffffu, bright);
        else col = ag_rgb(bright, bright, ag_min(255, bright + 24));

        mb_line(buf, x0, y0, x1, y1, col);
        if (z < 38) {
            mb_px(buf, x1 + 1, y1, col);
            mb_px(buf, x1, y1 + 1, col);
        }
    }
}

/* 3: Geometric Pulse — rotating pulsing polygons, neon nodes, equalizer */
static void gen_geopulse(unsigned *buf, const Clip *clip, int frame) {
    (void)clip;
    mb_grad_v(buf, 0, 0, MON_W, MON_H, 0x0b0c1eu, 0x1e1136u);

    int cx = MON_W / 2;
    int cy = MON_H / 2 - 4;
    int beat = ag_abs(ag_sin256(frame * 15)); /* 0..256 rhythmic pulse */

    /* Subtle synthwave horizon grid lines */
    int gy0 = 114;
    for (int r = 0; r < 6; ++r) {
        int y = gy0 + r * r * 2 + ((frame * 2) % 8);
        if (y < MON_H) mb_rect_a(buf, 0, y, MON_W, 1, 0xec4899u, 45);
    }
    for (int g = -6; g <= 6; ++g) {
        mb_line_a(buf, cx + g * 18, gy0, cx + g * 58, MON_H - 1, 0x8b5cf6u, 42);
    }

    /* Central beat halo */
    int halo_r = 26 + ((beat * 26) >> 8);
    mb_fill_circle_a(buf, cx, cy, halo_r + 16, 0xec4899u, 36);
    mb_fill_circle_a(buf, cx, cy, halo_r, 0x38bdf8u, 44);

    /* 4 concentric counter-rotating polygons (hexagons & squares) */
    for (int layer = 0; layer < 4; ++layer) {
        int sides = (layer & 1) ? 6 : 4;
        int base_r = 18 + layer * 16 + ((beat * (6 + layer * 2)) >> 8);
        int rot = (layer & 1) ? (frame * (3 + layer)) : -(frame * (4 + layer));
        unsigned col = (layer == 0) ? 0xfef08au :
                       (layer == 1) ? 0x38bdf8u :
                       (layer == 2) ? 0xec4899u : 0xa855f7u;
        int px0 = 0, py0 = 0, fx = 0, fy = 0;
        for (int s = 0; s <= sides; ++s) {
            int ang = rot + (s * 360) / sides;
            int vx = cx + ((ag_cos256(ang) * base_r) >> 8);
            int vy = cy + ((ag_sin256(ang) * base_r) >> 8);
            if (s == 0) { fx = vx; fy = vy; }
            else mb_line(buf, px0, py0, vx, vy, col);
            if (s < sides && layer == 2) {
                mb_fill_circle_a(buf, vx, vy, 3, 0xffffffu, 220);
                mb_line_a(buf, cx, cy, vx, vy, 0x38bdf8u, 65);
            }
            px0 = vx; py0 = vy;
        }
        (void)fx; (void)fy;
    }

    /* Bottom rhythmic spectrum equalizer bars */
    for (int b = 0; b < 18; ++b) {
        int bw = 12;
        int bx = 18 + b * 14;
        int wave = ag_abs(ag_sin256(frame * 14 + b * 29));
        int bh = 5 + ((wave * 24) >> 8) + ((beat * 8) >> 8);
        unsigned bcol = ag_hsv((190 + b * 9) % 360, 220, 240);
        mb_rect_a(buf, bx, MON_H - 4 - bh, bw, bh, bcol, 165);
        mb_rect(buf, bx, MON_H - 5 - bh, bw, 2, 0xffffffu);
    }
}

/* 4: Credits Roll — smooth cinematic upward scroll with edge fade */
static void gen_credits(unsigned *buf, const Clip *clip, int frame) {
    mb_grad_v(buf, 0, 0, MON_W, MON_H, 0x090d16u, 0x131c30u);

    /* Subtle starlight dust & cinema letterbox side rails */
    for (int i = 0; i < 28; ++i) {
        int sx = (i * 53 + 17) % MON_W;
        int sy = (i * 37 + 9 - (frame / 3)) % MON_H;
        if (sy < 0) sy += MON_H;
        mb_px_a(buf, sx, sy, 0x64748bu, 90);
    }
    mb_rect(buf, 0, 0, MON_W, 8, 0x05070du);
    mb_rect(buf, 0, MON_H - 8, MON_W, 8, 0x05070du);
    mb_rect_a(buf, 22, 12, 1, MON_H - 24, 0x334155u, 110);
    mb_rect_a(buf, MON_W - 23, 12, 1, MON_H - 24, 0x334155u, 110);

    static const char *const credit_lines[8] = {
        "DIRECTED ON VIBEOS",
        "ARCHITECTURE   X86-64 RING-3",
        "VIDEO ENGINE   PURE INTEGER",
        "TRANSITIONS    REAL-TIME 2D",
        "COLOR PIPELINE 8 STUDIO GRADES",
        "AUDIO TRACK    PROCEDURAL CUES",
        "ARTCRAFT SUITE FILMCRAFT NLE",
        "THANK YOU FOR WATCHING"
    };

    /* Base scroll offset moves upward steadily across a 60-frame clip */
    int base_y = 92 - frame * 2;

    /* Helper lambda-style fade near top/bottom edges */
    int hdr_y = base_y;
    if (hdr_y > -16 && hdr_y < MON_H) {
        int a = 255;
        if (hdr_y < 26) a = ag_clamp((hdr_y - 6) * 12, 0, 255);
        else if (hdr_y > MON_H - 30) a = ag_clamp((MON_H - 10 - hdr_y) * 12, 0, 255);
        int sc = ag_slen(clip->title) <= 18 ? 2 : 1;
        mb_text_center_a(buf, MON_W / 2, hdr_y, clip->title, 0x38bdf8u, sc, a);
        mb_rect_a(buf, MON_W / 2 - 54, hdr_y + 18, 108, 1, 0x475569u, a);
        mb_text_center_a(buf, MON_W / 2, hdr_y + 24, clip->subtitle, 0xe2e8f0u, 1, a);
    }

    for (int i = 0; i < 8; ++i) {
        int ly = base_y + 44 + i * 16;
        if (ly < 6 || ly > MON_H - 12) continue;
        int a = 255;
        if (ly < 28) a = ag_clamp((ly - 8) * 12, 0, 255);
        else if (ly > MON_H - 28) a = ag_clamp((MON_H - 10 - ly) * 12, 0, 255);
        unsigned col = (i == 7) ? 0xfbbf24u : ((i & 1) ? 0xcbd5e1u : 0x94a3b8u);
        mb_text_center_a(buf, MON_W / 2, ly, credit_lines[i], col, 1, a);
    }
}

/* =========================================================================
 * Color Grading Pass & V2 Overlay Renderer
 * ========================================================================= */

static void apply_color_grade(unsigned *buf, int grade, int amt) {
    if (grade <= GRADE_NEUTRAL || grade >= GRADE_COUNT || amt <= 0) return;
    int a = (ag_clamp(amt, 0, 100) * 255) / 100;
    int ia = 255 - a;
    int n = MON_W * MON_H;
    for (int i = 0; i < n; ++i) {
        unsigned px = buf[i];
        int r = (int)((px >> 16) & 255u);
        int g = (int)((px >> 8) & 255u);
        int b = (int)(px & 255u);
        int tr = r, tg = g, tb = b;
        switch (grade) {
        case GRADE_WARM:
            tr = r + 38; tg = g + 14; tb = b - 28;
            break;
        case GRADE_TEAL:
            tr = r - 24; tg = g + 18; tb = b + 34;
            break;
        case GRADE_CYBER:
            tr = r + 32; tg = g - 16; tb = b + 42;
            break;
        case GRADE_SUNSET:
            tr = r + 44; tg = g - 8; tb = b + 12;
            break;
        case GRADE_EMERALD:
            tr = r - 28; tg = g + 34; tb = b - 10;
            break;
        case GRADE_MONO: {
            int l = (77 * r + 150 * g + 29 * b) >> 8;
            l = ((l - 128) * 300) / 256 + 128;
            tr = tg = tb = l;
            break;
        }
        case GRADE_SEPIA: {
            int l = (77 * r + 150 * g + 29 * b) >> 8;
            tr = l + 38; tg = l + 14; tb = l - 26;
            break;
        }
        default:
            break;
        }
        tr = ag_clamp(tr, 0, 255);
        tg = ag_clamp(tg, 0, 255);
        tb = ag_clamp(tb, 0, 255);
        int nr = (r * ia + tr * a) >> 8;
        int ng = (g * ia + tg * a) >> 8;
        int nb = (b * ia + tb * a) >> 8;
        buf[i] = ((unsigned)nr << 16) | ((unsigned)ng << 8) | (unsigned)nb;
    }
}

static void render_v2_overlay(unsigned *buf, const Clip *clip, int local_frame, int abs_frame) {
    if (clip->overlay_mode == OVL_NONE) return;
    unsigned accent = gen_colors[clip->generator % GEN_COUNT];

    /* Smooth edge fade for overlays */
    int alpha = 255;
    if (local_frame < 6) alpha = ag_clamp((local_frame + 1) * 42, 0, 255);
    else if (clip->duration - local_frame < 6)
        alpha = ag_clamp((clip->duration - local_frame) * 42, 0, 255);

    if (clip->overlay_mode == OVL_LOWER3RD) {
        int slide = local_frame < 8 ? (8 - local_frame) * 14 : 0;
        int bx = 10 - slide;
        int by = MON_H - 36;
        int bw = 186;
        int bh = 26;
        mb_rect_a(buf, bx, by, bw, bh, 0x090e18u, (alpha * 205) >> 8);
        mb_rect_a(buf, bx, by, 4, bh, accent, alpha);
        mb_rect_a(buf, bx, by, bw, 1, accent, (alpha * 140) >> 8);
        mb_text_a(buf, bx + 10, by + 5, clip->title, 0xf8fafcu, 1, alpha);
        mb_text_a(buf, bx + 10, by + 15, clip->subtitle, 0x93c5fdu, 1, alpha);
    } else if (clip->overlay_mode == OVL_TITLEBAR) {
        char tc[12];
        format_timecode(tc, abs_frame);
        mb_rect_a(buf, 8, 7, MON_W - 16, 15, 0x090e18u, (alpha * 190) >> 8);
        mb_rect_a(buf, 8, 21, MON_W - 16, 1, accent, (alpha * 160) >> 8);
        /* Live indicator dot */
        unsigned dot = ((abs_frame / 8) & 1) ? 0xef4444u : 0x7f1d1du;
        mb_fill_circle_a(buf, 16, 14, 2, dot, alpha);
        mb_text_a(buf, 24, 11, clip->title, 0xf8fafcu, 1, alpha);
        mb_text_a(buf, MON_W - 56, 11, tc, 0x38bdf8u, 1, alpha);
    } else if (clip->overlay_mode == OVL_TICKER) {
        int by = MON_H - 16;
        mb_rect_a(buf, 0, by, MON_W, 16, 0x090e18u, (alpha * 215) >> 8);
        mb_rect_a(buf, 0, by, MON_W, 1, accent, alpha);
        char ticker[128];
        StrBuf sb;
        sb_init(&sb, ticker, (int)sizeof(ticker));
        sb_str(&sb, clip->title);
        sb_str(&sb, "  //  ");
        sb_str(&sb, clip->subtitle);
        sb_str(&sb, "  //  VIBEOS FILMCRAFT STUDIO  //  ");
        int tw = ag_slen(ticker) * 6;
        if (tw < 60) tw = 60;
        int off = (abs_frame * 2) % tw;
        mb_text_a(buf, MON_W - off, by + 5, ticker, 0xe2e8f0u, 1, alpha);
        mb_text_a(buf, MON_W - off + tw, by + 5, ticker, 0xe2e8f0u, 1, alpha);
        mb_text_a(buf, MON_W - off - tw, by + 5, ticker, 0xe2e8f0u, 1, alpha);
    }
}

static void render_clip_frame(unsigned *buf, const Clip *clip, int source_frame) {
    switch (clip->generator) {
    case GEN_INTRO:    gen_intro_card(buf, clip, source_frame); break;
    case GEN_SUNRISE:  gen_sunrise(buf, clip, source_frame); break;
    case GEN_STARWARP: gen_starwarp(buf, clip, source_frame); break;
    case GEN_GEOPULSE: gen_geopulse(buf, clip, source_frame); break;
    case GEN_CREDITS:  gen_credits(buf, clip, source_frame); break;
    default:           gen_intro_card(buf, clip, source_frame); break;
    }
    apply_color_grade(buf, clip->grade, clip->grade_amt);
}

/* Real-time Program Monitor composer with Cut / Crossfade / Wipe Left / Slide Up */
static void render_program_monitor(const Project *p) {
    int local_f = 0;
    int ci = find_clip_at_frame(p, p->playhead, &local_f);
    const Clip *cur = &p->clips[ci];
    int eff_t = effective_trans_len(p, ci);

    g_hud_clip_idx = ci;
    g_hud_local_f = local_f;
    g_hud_in_trans = 0;
    g_hud_trans_type = TRANS_CUT;
    g_hud_trans_pct = 0;

    if (ci > 0 && eff_t > 0 && local_f < eff_t) {
        const Clip *prev = &p->clips[ci - 1];
        /* Outgoing clip continues animating smoothly through transition */
        int prev_src_f = prev->trim_in + prev->duration + local_f;
        int cur_src_f = cur->trim_in + local_f;
        render_clip_frame(mon_a, prev, prev_src_f);
        render_clip_frame(mon_b, cur, cur_src_f);

        /* Cubic Hermite smoothstep in 0..256 pure integer math */
        int lin = ((local_f + 1) * 256) / (eff_t + 1);
        int sp = (lin * lin * (768 - 2 * lin)) >> 16;
        sp = ag_clamp(sp, 0, 256);

        g_hud_in_trans = 1;
        g_hud_trans_type = cur->transition;
        g_hud_trans_pct = (lin * 100) >> 8;

        if (cur->transition == TRANS_CROSSFADE) {
            int a = ag_clamp(sp, 0, 255);
            int total = MON_W * MON_H;
            for (int i = 0; i < total; ++i) {
                mon_out[i] = ag_blend(mon_a[i], mon_b[i], a);
            }
        } else if (cur->transition == TRANS_WIPE_LEFT) {
            int edge = MON_W - ((MON_W * sp) >> 8);
            for (int y = 0; y < MON_H; ++y) {
                unsigned *dst = mon_out + y * MON_W;
                const unsigned *sa = mon_a + y * MON_W;
                const unsigned *sb = mon_b + y * MON_W;
                for (int x = 0; x < MON_W; ++x) {
                    int d = x - edge;
                    if (d < -3) dst[x] = sa[x];
                    else if (d > 3) dst[x] = sb[x];
                    else {
                        int blend_a = ((d + 3) * 255) / 6;
                        unsigned m = ag_blend(sa[x], sb[x], blend_a);
                        int glow = (3 - ag_abs(d)) * 55;
                        dst[x] = ag_blend(m, 0x7dd3fcu, glow);
                    }
                }
            }
        } else if (cur->transition == TRANS_SLIDE_UP) {
            int shift = (MON_H * sp) >> 8;
            int split_y = MON_H - shift;
            for (int y = 0; y < MON_H; ++y) {
                unsigned *dst = mon_out + y * MON_W;
                if (y < split_y) {
                    int sy = ag_clamp(y + shift, 0, MON_H - 1);
                    const unsigned *sa = mon_a + sy * MON_W;
                    for (int x = 0; x < MON_W; ++x) dst[x] = sa[x];
                } else {
                    int sy = ag_clamp(y - split_y, 0, MON_H - 1);
                    const unsigned *sb = mon_b + sy * MON_W;
                    for (int x = 0; x < MON_W; ++x) dst[x] = sb[x];
                }
            }
            if (split_y > 0 && split_y < MON_H) {
                mb_rect_a(mon_out, 0, split_y - 1, MON_W, 2, 0x38bdf8u, 180);
            }
        } else {
            vu_memcpy(mon_out, mon_b, (unsigned long)(MON_W * MON_H * 4));
        }
    } else {
        render_clip_frame(mon_out, cur, cur->trim_in + local_f);
    }

    if (p->v2_enabled) {
        render_v2_overlay(mon_out, cur, local_f, p->playhead);
    }
}

/* =========================================================================
 * Project Save / Load (.film format) & BMP Export
 * ========================================================================= */

static int serialize_project(const Project *p, char *out, int cap) {
    StrBuf sb;
    sb_init(&sb, out, cap);
    sb_str(&sb, "FILMCRAFT 1\n");
    sb_str(&sb, "FPS 24\n");
    sb_str(&sb, "LOOP "); sb_int(&sb, p->loop ? 1 : 0); sb_char(&sb, '\n');
    sb_str(&sb, "TRACKS "); sb_int(&sb, p->v2_enabled ? 1 : 0);
    sb_char(&sb, ' '); sb_int(&sb, p->a1_enabled ? 1 : 0); sb_char(&sb, '\n');
    sb_str(&sb, "PLAYHEAD "); sb_int(&sb, p->playhead); sb_char(&sb, '\n');
    sb_str(&sb, "SELECTED "); sb_int(&sb, p->selected); sb_char(&sb, '\n');
    for (int i = 0; i < p->clip_count; ++i) {
        const Clip *c = &p->clips[i];
        sb_str(&sb, "CLIP|");
        sb_int(&sb, c->generator); sb_char(&sb, '|');
        sb_int(&sb, c->duration); sb_char(&sb, '|');
        sb_int(&sb, c->transition); sb_char(&sb, '|');
        sb_int(&sb, c->trans_len); sb_char(&sb, '|');
        sb_int(&sb, c->grade); sb_char(&sb, '|');
        sb_int(&sb, c->grade_amt); sb_char(&sb, '|');
        sb_int(&sb, c->overlay_mode); sb_char(&sb, '|');
        sb_int(&sb, c->audio_cue); sb_char(&sb, '|');
        sb_int(&sb, c->trim_in); sb_char(&sb, '|');
        sb_clean_field(&sb, c->title); sb_char(&sb, '|');
        sb_clean_field(&sb, c->subtitle); sb_char(&sb, '\n');
    }
    sb_str(&sb, "END\n");
    return sb.len;
}

static int parse_int_token(const char *s, int *out) {
    vu_i64 v = 0;
    if (!vu_parse_i64(s, &v)) return 0;
    *out = (int)v;
    return 1;
}

static int parse_project(Project *dst, const char *text, int len) {
    Project tmp;
    vu_memset(&tmp, 0, sizeof(tmp));
    tmp.loop = 1;
    tmp.v2_enabled = 1;
    tmp.a1_enabled = 1;

    int pos = 0;
    int saw_header = 0;
    char line[256];

    while (pos < len) {
        int llen = 0;
        while (pos < len && text[pos] != '\n') {
            char ch = text[pos++];
            if (ch != '\r' && llen + 1 < (int)sizeof(line)) {
                line[llen++] = ch;
            }
        }
        if (pos < len && text[pos] == '\n') ++pos;
        line[llen] = '\0';
        if (llen == 0) continue;

        if (!saw_header) {
            if (ag_streq(line, "FILMCRAFT 1")) {
                saw_header = 1;
                continue;
            }
            return -VIBE_EINVAL;
        }

        if (ag_streq(line, "END")) break;

        if (vu_strncmp(line, "LOOP ", 5) == 0) {
            int v = 1;
            if (parse_int_token(line + 5, &v)) tmp.loop = v ? 1 : 0;
        } else if (vu_strncmp(line, "PLAYHEAD ", 9) == 0) {
            int v = 0;
            if (parse_int_token(line + 9, &v)) tmp.playhead = v;
        } else if (vu_strncmp(line, "SELECTED ", 9) == 0) {
            int v = 0;
            if (parse_int_token(line + 9, &v)) tmp.selected = v;
        } else if (vu_strncmp(line, "TRACKS ", 7) == 0) {
            const char *p = line + 7;
            if (p[0] == '0' || p[0] == '1') tmp.v2_enabled = (p[0] == '1');
            if (p[1] == ' ' && (p[2] == '0' || p[2] == '1')) tmp.a1_enabled = (p[2] == '1');
        } else if (vu_strncmp(line, "CLIP|", 5) == 0 && tmp.clip_count < FC_MAX_CLIPS) {
            /* Split 11 pipe-separated fields after "CLIP|" */
            char *fields[11];
            int nf = 0;
            char *cur = line + 5;
            fields[nf++] = cur;
            for (char *q = cur; *q && nf < 11; ++q) {
                if (*q == '|') {
                    *q = '\0';
                    fields[nf++] = q + 1;
                }
            }
            if (nf >= 11) {
                Clip *c = &tmp.clips[tmp.clip_count];
                vu_memset(c, 0, sizeof(*c));
                int ok = 1;
                ok &= parse_int_token(fields[0], &c->generator);
                ok &= parse_int_token(fields[1], &c->duration);
                ok &= parse_int_token(fields[2], &c->transition);
                ok &= parse_int_token(fields[3], &c->trans_len);
                ok &= parse_int_token(fields[4], &c->grade);
                ok &= parse_int_token(fields[5], &c->grade_amt);
                ok &= parse_int_token(fields[6], &c->overlay_mode);
                ok &= parse_int_token(fields[7], &c->audio_cue);
                ok &= parse_int_token(fields[8], &c->trim_in);
                if (ok) {
                    ag_scpy(c->title, fields[9], FC_TITLE_CAP);
                    ag_scpy(c->subtitle, fields[10], FC_SUB_CAP);
                    tmp.clip_count++;
                }
            }
        }
    }

    if (!saw_header || tmp.clip_count <= 0) return -VIBE_EINVAL;
    clamp_project_state(&tmp);
    vu_memcpy(dst, &tmp, sizeof(Project));
    return 0;
}

static long save_project_exact(const Project *p, const char *path) {
    if (!ag_io_scratch) return -VIBE_ENOMEM;
    int len = serialize_project(p, (char *)ag_io_scratch, 65536);
    if (len <= 0) return -VIBE_EINVAL;
    return vibe_save_file(path, ag_io_scratch, (unsigned)len);
}

static long load_project_path(Project *p, const char *path) {
    if (!ag_io_scratch) return -VIBE_ENOMEM;
    long n = vibe_read_file(path, ag_io_scratch, 65535u);
    if (n < 0) return n;
    ag_io_scratch[n] = 0;
    return parse_project(p, (const char *)ag_io_scratch, (int)n);
}

/* Interactive save: tries base path first; if VibeFS returns -VIBE_EEXIST,
 * automatically finds a fresh numbered path (e.g. project-2.film). */
static long save_project_interactive(const Project *p, char *saved_path, int path_cap) {
    long rc = save_project_exact(p, "/home/user/project.film");
    if (rc >= 0) {
        ag_scpy(saved_path, "/home/user/project.film", path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;
    for (int n = 2; n <= 99; ++n) {
        StrBuf sb;
        sb_init(&sb, saved_path, path_cap);
        sb_str(&sb, "/home/user/project-");
        sb_int(&sb, n);
        sb_str(&sb, ".film");
        rc = save_project_exact(p, saved_path);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long export_bmp_interactive(char *saved_path, int path_cap) {
    long rc = ag_save_bmp_region("/home/user/filmcraft.bmp", MON_X, MON_Y, MON_W, MON_H);
    if (rc >= 0) {
        ag_scpy(saved_path, "/home/user/filmcraft.bmp", path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;
    for (int n = 2; n <= 99; ++n) {
        StrBuf sb;
        sb_init(&sb, saved_path, path_cap);
        sb_str(&sb, "/home/user/filmcraft-");
        sb_int(&sb, n);
        sb_str(&sb, ".bmp");
        rc = ag_save_bmp_region(saved_path, MON_X, MON_Y, MON_W, MON_H);
        if (rc >= 0) return rc;
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* =========================================================================
 * Timeline Editing Operations
 * ========================================================================= */

static void seek_to_clip_if_paused(Project *p, int idx) {
    if (p->playing) return;
    idx = ag_clamp(idx, 0, p->clip_count - 1);
    int start = clip_start_frame(p, idx);
    int dur = p->clips[idx].duration;
    int off = dur > 16 ? 12 : dur / 2;
    p->playhead = ag_clamp(start + off, 0, project_total_frames(p) - 1);
}

static void action_add_clip(Project *p, unsigned long now_ms) {
    if (p->clip_count >= FC_MAX_CLIPS) {
        set_status("Max 16 clips reached on timeline", now_ms);
        return;
    }
    static const int add_gens[5] = {
        GEN_GEOPULSE, GEN_SUNRISE, GEN_STARWARP, GEN_INTRO, GEN_CREDITS
    };
    static const char *const add_titles[5] = {
        "PULSE MATRIX", "GOLDEN DAWN", "HYPER JUMP", "CHAPTER CARD", "FINALE ROLL"
    };
    static const char *const add_subs[5] = {
        "REAL-TIME MOTION GRAPHICS", "CINEMATIC ATMOSPHERE", "DEEP SPACE TRAJECTORY",
        "STORYBOARD TITLE PLATE", "PRODUCED ON VIBEOS"
    };
    static const int add_trans[5] = {
        TRANS_CROSSFADE, TRANS_WIPE_LEFT, TRANS_SLIDE_UP, TRANS_CROSSFADE, TRANS_SLIDE_UP
    };
    static const int add_cues[5] = {
        CUE_PULSE_BEAT, CUE_DAWN_CHIME, CUE_WARP_WHOOSH, CUE_SYNTH_PAD, CUE_OUTRO_HARP
    };

    int k = g_add_seq % 5;
    g_add_seq++;

    int ins = p->selected + 1;
    for (int i = p->clip_count; i > ins; --i) {
        vu_memcpy(&p->clips[i], &p->clips[i - 1], sizeof(Clip));
    }
    init_clip(&p->clips[ins], add_titles[k], add_subs[k],
              add_gens[k], 60, add_trans[k], 18,
              (k + 1) % GRADE_COUNT, 28, OVL_LOWER3RD, add_cues[k]);
    p->clip_count++;
    p->selected = ins;
    clamp_project_state(p);
    seek_to_clip_if_paused(p, ins);

    char msg[80];
    StrBuf sb;
    sb_init(&sb, msg, (int)sizeof(msg));
    sb_str(&sb, "Added clip ");
    sb_int(&sb, ins + 1);
    sb_str(&sb, ": ");
    sb_str(&sb, p->clips[ins].title);
    set_status(msg, now_ms);
}

static void action_split_clip(Project *p, unsigned long now_ms) {
    if (p->clip_count >= FC_MAX_CLIPS) {
        set_status("Cannot split: max 16 clips reached", now_ms);
        return;
    }
    int lf = 0;
    int ci = find_clip_at_frame(p, p->playhead, &lf);
    int split_at = lf;
    int used_mid = 0;

    /* If playhead is too close to the edge, try splitting selected clip at midpoint */
    if (split_at < 6 || p->clips[ci].duration - split_at < 6) {
        ci = p->selected;
        if (p->clips[ci].duration >= 12) {
            split_at = p->clips[ci].duration / 2;
            used_mid = 1;
        } else {
            set_status("Clip too short to split (<12 frames)", now_ms);
            return;
        }
    }

    int orig_dur = p->clips[ci].duration;
    for (int i = p->clip_count; i > ci + 1; --i) {
        vu_memcpy(&p->clips[i], &p->clips[i - 1], sizeof(Clip));
    }
    vu_memcpy(&p->clips[ci + 1], &p->clips[ci], sizeof(Clip));

    p->clips[ci].duration = split_at;
    p->clips[ci + 1].duration = orig_dur - split_at;
    p->clips[ci + 1].trim_in = p->clips[ci].trim_in + split_at;
    p->clips[ci + 1].transition = TRANS_CUT;
    p->clips[ci + 1].trans_len = 0;

    int tlen = ag_slen(p->clips[ci + 1].title);
    if (tlen + 2 < FC_TITLE_CAP &&
        !(tlen >= 2 && p->clips[ci + 1].title[tlen - 2] == ' ' &&
          p->clips[ci + 1].title[tlen - 1] == 'B')) {
        p->clips[ci + 1].title[tlen] = ' ';
        p->clips[ci + 1].title[tlen + 1] = 'B';
        p->clips[ci + 1].title[tlen + 2] = '\0';
    }

    p->clip_count++;
    p->selected = ci + 1;
    clamp_project_state(p);

    char msg[80];
    StrBuf sb;
    sb_init(&sb, msg, (int)sizeof(msg));
    sb_str(&sb, used_mid ? "Split selected clip at midpoint (" : "Split clip at playhead (");
    sb_int(&sb, split_at);
    sb_str(&sb, "F + ");
    sb_int(&sb, orig_dur - split_at);
    sb_str(&sb, "F)");
    set_status(msg, now_ms);
}

static void action_delete_clip(Project *p, unsigned long now_ms) {
    if (p->clip_count <= 1) {
        set_status("Cannot delete the last remaining clip", now_ms);
        return;
    }
    int idx = p->selected;
    char deleted_name[FC_TITLE_CAP];
    ag_scpy(deleted_name, p->clips[idx].title, FC_TITLE_CAP);
    for (int i = idx; i + 1 < p->clip_count; ++i) {
        vu_memcpy(&p->clips[i], &p->clips[i + 1], sizeof(Clip));
    }
    p->clip_count--;
    if (p->selected >= p->clip_count) p->selected = p->clip_count - 1;
    clamp_project_state(p);

    char msg[80];
    StrBuf sb;
    sb_init(&sb, msg, (int)sizeof(msg));
    sb_str(&sb, "Deleted clip: ");
    sb_str(&sb, deleted_name);
    set_status(msg, now_ms);
}

static void action_reorder_clip(Project *p, int dir, unsigned long now_ms) {
    int a = p->selected;
    int b = a + dir;
    if (b < 0 || b >= p->clip_count) {
        set_status(dir < 0 ? "Clip is already first" : "Clip is already last", now_ms);
        return;
    }
    Clip tmp;
    vu_memcpy(&tmp, &p->clips[a], sizeof(Clip));
    vu_memcpy(&p->clips[a], &p->clips[b], sizeof(Clip));
    vu_memcpy(&p->clips[b], &tmp, sizeof(Clip));
    p->selected = b;
    clamp_project_state(p);
    seek_to_clip_if_paused(p, b);

    char msg[80];
    StrBuf sb;
    sb_init(&sb, msg, (int)sizeof(msg));
    sb_str(&sb, "Moved clip to slot ");
    sb_int(&sb, b + 1);
    sb_char(&sb, '/');
    sb_int(&sb, p->clip_count);
    set_status(msg, now_ms);
}

static void action_cycle_preset_title(Project *p, unsigned long now_ms) {
    static const char *const preset_t[6] = {
        "VIBEOS LAUNCH", "NEW HORIZON", "WARP ENGINE",
        "PULSE MATRIX", "STORYBOARD CUT", "STUDIO FINALE"
    };
    static const char *const preset_s[6] = {
        "NATIVE 64-BIT CREATIVE OS", "PURE METAL PERFORMANCE", "RING-3 ELF64 MOTION CORE",
        "REAL-TIME MOTION GRAPHICS", "MULTI-TRACK NLE SEQUENCE", "FILMCRAFT STUDIO // 2026"
    };
    Clip *c = &p->clips[p->selected];
    int idx = g_preset_cycle % 6;
    g_preset_cycle++;
    ag_scpy(c->title, preset_t[idx], FC_TITLE_CAP);
    ag_scpy(c->subtitle, preset_s[idx], FC_SUB_CAP);
    set_status("Applied clip title preset", now_ms);
}

static void action_save(Project *p, unsigned long now_ms) {
    char saved_path[128];
    saved_path[0] = '\0';
    long rc = save_project_interactive(p, saved_path, (int)sizeof(saved_path));
    if (rc >= 0) {
        ag_scpy(g_active_project_path, saved_path, (int)sizeof(g_active_project_path));
        char msg[96];
        StrBuf sb;
        sb_init(&sb, msg, (int)sizeof(msg));
        sb_str(&sb, "Saved ");
        sb_str(&sb, saved_path);
        sb_str(&sb, " (");
        sb_int(&sb, p->clip_count);
        sb_str(&sb, " clips)");
        set_status(msg, now_ms);
    } else {
        set_status("Save failed (VibeFS error)", now_ms);
    }
}

static void action_load(Project *p, unsigned long now_ms) {
    long rc = load_project_path(p, g_active_project_path);
    if (rc == 0) {
        p->playing = 0;
        g_title_edit = 0;
        char msg[96];
        StrBuf sb;
        sb_init(&sb, msg, (int)sizeof(msg));
        sb_str(&sb, "Loaded ");
        sb_str(&sb, g_active_project_path);
        sb_str(&sb, " (");
        sb_int(&sb, p->clip_count);
        sb_str(&sb, " clips)");
        set_status(msg, now_ms);
    } else if (rc == -VIBE_ENOENT) {
        set_status("No saved project yet - press s to save", now_ms);
    } else {
        set_status("Load failed: invalid .film file", now_ms);
    }
}

static void action_export_bmp(const Project *p, unsigned long now_ms) {
    /* Ensure current frame is rendered into ag_fb at monitor coordinates first */
    render_program_monitor(p);
    mb_blit_to_fb(mon_out, MON_X, MON_Y);

    char saved_path[128];
    saved_path[0] = '\0';
    long rc = export_bmp_interactive(saved_path, (int)sizeof(saved_path));
    if (rc >= 0) {
        char msg[96];
        StrBuf sb;
        sb_init(&sb, msg, (int)sizeof(msg));
        sb_str(&sb, "Exported BMP ");
        sb_str(&sb, saved_path);
        set_status(msg, now_ms);
    } else {
        set_status("BMP export failed (VibeFS error)", now_ms);
    }
}

/* =========================================================================
 * Timeline Coordinate Mapping
 * ========================================================================= */

static int frame_to_x(int frame, int total_frames) {
    if (total_frames <= 1) return TL_X;
    if (frame < 0) frame = 0;
    if (frame > total_frames) frame = total_frames;
    return TL_X + (int)(((long)frame * (long)(TL_W - 1)) / (long)total_frames);
}

static int x_to_frame(int mx, int total_frames) {
    if (total_frames <= 1) return 0;
    int rel = ag_clamp(mx - TL_X, 0, TL_W - 1);
    int f = (int)(((long)rel * (long)total_frames) / (long)(TL_W - 1));
    return ag_clamp(f, 0, total_frames - 1);
}

/* =========================================================================
 * Studio UI Rendering & Click Handling (640x360)
 * ========================================================================= */

static int draw_program_monitor_panel(const Project *p) {
    ag_panel(MON_PANEL_X, MON_PANEL_Y, MON_PANEL_W, MON_PANEL_H, AG_PANEL, AG_BORDER);

    /* Header: label + live play indicator + timecode & frame counter */
    ag_rect(MON_PANEL_X + 1, MON_PANEL_Y + 1, MON_PANEL_W - 2, 12, AG_PANEL2);
    unsigned dot_col = p->playing ? AG_OK : AG_WARN;
    ag_fill_circle(MON_PANEL_X + 9, MON_PANEL_Y + 7, 3, dot_col);
    ag_text(MON_PANEL_X + 16, MON_PANEL_Y + 4, "PROGRAM 16:9", AG_TEXT);

    char tc[12];
    format_timecode(tc, p->playhead);
    int total = project_total_frames(p);
    char hdr_r[32];
    StrBuf sb;
    sb_init(&sb, hdr_r, (int)sizeof(hdr_r));
    sb_str(&sb, tc);
    sb_str(&sb, " F:");
    sb_int(&sb, p->playhead);
    sb_char(&sb, '/');
    sb_int(&sb, total);
    int rw = ag_slen(hdr_r) * 6;
    ag_text(MON_PANEL_X + MON_PANEL_W - rw - 6, MON_PANEL_Y + 4, hdr_r, AG_ACCENT);

    /* Crisp dark frame around 288x162 canvas + blit rendered monitor output */
    ag_frame(MON_X - 1, MON_Y - 1, MON_W + 2, MON_H + 2, AG_BORDER2);
    mb_blit_to_fb(mon_out, MON_X, MON_Y);

    /* Under-monitor HUD strip */
    int hy = MON_Y + MON_H + 2;
    const Clip *act = &p->clips[g_hud_clip_idx];
    if (g_hud_in_trans) {
        char tb[40];
        sb_init(&sb, tb, (int)sizeof(tb));
        sb_str(&sb, "TRANS: ");
        sb_str(&sb, trans_names[g_hud_trans_type]);
        sb_char(&sb, ' ');
        sb_int(&sb, g_hud_trans_pct);
        sb_char(&sb, '%');
        ag_text_clip(MON_X, hy, 180, tb, AG_WARN);
        /* Transition progress bar */
        int bx = MON_X + 186, bw = 102;
        ag_panel(bx, hy + 1, bw, 5, AG_WELL, AG_BORDER);
        int pw = ((bw - 2) * ag_clamp(g_hud_trans_pct, 0, 100)) / 100;
        if (pw > 0) ag_rect(bx + 1, hy + 2, pw, 3, AG_WARN);
    } else {
        char info[56];
        sb_init(&sb, info, (int)sizeof(info));
        sb_str(&sb, act->title);
        sb_str(&sb, " | ");
        sb_str(&sb, gen_short_names[act->generator]);
        sb_str(&sb, " | ");
        sb_str(&sb, grade_names[act->grade]);
        ag_text_clip(MON_X, hy, MON_W, info, AG_MUTED);
    }
    return 0;
}

static int draw_inspector_panel(Project *p, int clicked, int mx, int my, unsigned long now_ms) {
    int dirty = 0;
    Clip *c = &p->clips[p->selected];

    ag_panel(INSP_X, INSP_Y, INSP_W, INSP_H, AG_PANEL, AG_BORDER);
    ag_rect(INSP_X + 1, INSP_Y + 1, INSP_W - 2, 12, AG_PANEL2);
    ag_rect(INSP_X + 4, INSP_Y + 3, 3, 8, gen_colors[c->generator]);
    ag_text(INSP_X + 11, INSP_Y + 4, "CLIP INSPECTOR", AG_TEXT);

    /* Clip index & Prev/Next selector in inspector header */
    char cbadge[20];
    StrBuf sb;
    sb_init(&sb, cbadge, (int)sizeof(cbadge));
    sb_str(&sb, "CLIP ");
    sb_int(&sb, p->selected + 1);
    sb_char(&sb, '/');
    sb_int(&sb, p->clip_count);
    ag_text(INSP_X + 180, INSP_Y + 4, cbadge, AG_ACCENT);

    if (ag_button(INSP_X + 258, INSP_Y + 1, 28, 12, "<", 0, AG_ACCENT, clicked, mx, my)) {
        if (p->selected > 0) {
            p->selected--;
            g_title_edit = 0;
            seek_to_clip_if_paused(p, p->selected);
            dirty = 1;
        }
    }
    if (ag_button(INSP_X + 289, INSP_Y + 1, 28, 12, ">", 0, AG_ACCENT, clicked, mx, my)) {
        if (p->selected + 1 < p->clip_count) {
            p->selected++;
            g_title_edit = 0;
            seek_to_clip_if_paused(p, p->selected);
            dirty = 1;
        }
    }

    /* Row 1: Editable Clip Title + Preset button */
    int y = 41;
    ag_text(INSP_IX, y + 4, "TITLE", AG_MUTED);
    int tx = INSP_IX + 34, tw = 228, th = 15;
    unsigned tbg = g_title_edit ? 0x0f1b2eu : AG_WELL;
    unsigned tbd = g_title_edit ? AG_ACCENT : AG_BORDER;
    ag_panel(tx, y, tw, th, tbg, tbd);
    if (clicked && ag_hit(mx, my, tx, y, tw, th)) {
        g_title_edit = !g_title_edit;
        if (g_title_edit) set_status("Type title, Enter to finish", now_ms);
    } else if (clicked && g_title_edit) {
        g_title_edit = 0;
    }
    char tdisp[FC_TITLE_CAP + 2];
    ag_scpy(tdisp, c->title, FC_TITLE_CAP);
    if (g_title_edit && ((now_ms / 350ul) & 1ul)) {
        int tl = ag_slen(tdisp);
        if (tl + 1 < (int)sizeof(tdisp)) { tdisp[tl] = '_'; tdisp[tl + 1] = '\0'; }
    }
    ag_text_clip(tx + 5, y + 4, tw - 10, tdisp, g_title_edit ? 0xffffffu : AG_TEXT);

    if (ag_button(tx + tw + 4, y, 44, th, "Preset", 0, AG_ACCENT2, clicked, mx, my)) {
        action_cycle_preset_title(p, now_ms);
        dirty = 1;
    }

    /* Row 2: Visual Generator selector (5 buttons) */
    y = 60;
    ag_text(INSP_IX, y, "GENERATOR:", AG_MUTED);
    ag_text(INSP_IX + 68, y, gen_full_names[c->generator], gen_colors[c->generator]);
    y = 69;
    for (int g = 0; g < GEN_COUNT; ++g) {
        int bx = INSP_IX + g * 62;
        if (ag_button(bx, y, 60, 15, gen_short_names[g],
                      c->generator == g, gen_colors[g], clicked, mx, my)) {
            c->generator = g;
            dirty = 1;
        }
    }

    /* Row 3: Duration slider + step buttons + seconds readout */
    y = 88;
    if (ag_button(INSP_IX, y, 16, 15, "-", 0, AG_ACCENT, clicked, mx, my)) {
        c->duration = ag_clamp(c->duration - 6, FC_MIN_DUR, FC_MAX_DUR);
        clamp_project_state(p);
        dirty = 1;
    }
    if (ag_slider(INSP_IX + 18, y, 222, 15, "DURATION (F)",
                  &c->duration, FC_MIN_DUR, FC_MAX_DUR, clicked, mx, my)) {
        clamp_project_state(p);
        dirty = 1;
    }
    if (ag_button(INSP_IX + 242, y, 16, 15, "+", 0, AG_ACCENT, clicked, mx, my)) {
        c->duration = ag_clamp(c->duration + 6, FC_MIN_DUR, FC_MAX_DUR);
        clamp_project_state(p);
        dirty = 1;
    }
    char sec_buf[16];
    format_sec_short(sec_buf, c->duration);
    ag_panel(INSP_IX + 262, y, 48, 15, AG_WELL, AG_BORDER);
    ag_text(INSP_IX + 268, y + 4, sec_buf, AG_TEXT);

    /* Row 4: Transition Type & Length */
    y = 107;
    ag_text(INSP_IX, y, "TRANSITION IN:", AG_MUTED);
    if (p->selected == 0) {
        ag_text(INSP_IX + 92, y, "(CLIP 1 START)", AG_MUTED);
    } else if (c->transition != TRANS_CUT) {
        char tlen_str[16];
        sb_init(&sb, tlen_str, (int)sizeof(tlen_str));
        sb_str(&sb, "LEN:");
        sb_int(&sb, c->trans_len > 0 ? c->trans_len : 18);
        sb_char(&sb, 'F');
        if (ag_button(INSP_IX + 246, y - 3, 64, 11, tlen_str, 0, AG_WARN, clicked, mx, my)) {
            if (c->trans_len < 15) c->trans_len = 18;
            else if (c->trans_len < 22) c->trans_len = 24;
            else c->trans_len = 12;
            dirty = 1;
        }
    }
    y = 116;
    for (int t = 0; t < TRANS_COUNT; ++t) {
        int bx = INSP_IX + t * 78;
        if (ag_button(bx, y, 76, 16, trans_names[t],
                      c->transition == t, AG_WARN, clicked, mx, my)) {
            c->transition = t;
            if (t != TRANS_CUT && c->trans_len < 6) c->trans_len = 18;
            dirty = 1;
        }
    }

    /* Row 5: Color Grade Swatches + Intensity Slider */
    y = 136;
    ag_text(INSP_IX, y, "COLOR GRADE:", AG_MUTED);
    ag_text(INSP_IX + 78, y, grade_names[c->grade], grade_swatches[c->grade]);
    y = 146;
    for (int g = 0; g < GRADE_COUNT; ++g) {
        if (ag_swatch(INSP_IX + g * 18, y, 15, grade_swatches[g],
                      c->grade == g, clicked, mx, my)) {
            c->grade = g;
            if (g == GRADE_NEUTRAL) c->grade_amt = 0;
            else if (c->grade_amt < 15) c->grade_amt = 40;
            dirty = 1;
        }
    }
    if (ag_slider(INSP_IX + 148, y, 162, 15, "TINT %",
                  &c->grade_amt, 0, 100, clicked, mx, my)) {
        dirty = 1;
    }

    /* Row 6: V2 Overlay Mode selector */
    y = 165;
    ag_text(INSP_IX, y + 4, "V2 OVL", AG_MUTED);
    for (int o = 0; o < OVL_COUNT; ++o) {
        int bx = INSP_IX + 44 + o * 67;
        if (ag_button(bx, y, 65, 16, ovl_names[o],
                      c->overlay_mode == o, AG_ACCENT2, clicked, mx, my)) {
            c->overlay_mode = o;
            dirty = 1;
        }
    }

    /* Row 7: A1 Audio Cue Selector + Live Stereo VU Meter */
    y = 185;
    char cue_lbl[28];
    sb_init(&sb, cue_lbl, (int)sizeof(cue_lbl));
    sb_str(&sb, "A1: ");
    sb_str(&sb, cue_names[c->audio_cue]);
    if (ag_button(INSP_IX, y, 138, 21, cue_lbl,
                  c->audio_cue != CUE_NONE && p->a1_enabled, AG_OK, clicked, mx, my)) {
        c->audio_cue = (c->audio_cue + 1) % CUE_COUNT;
        dirty = 1;
    }

    /* Live stereo VU meter synced to playhead clip audio cue */
    int vx = INSP_IX + 144, vw = 166, vh = 21;
    ag_panel(vx, y, vw, vh, AG_WELL, AG_BORDER);
    const Clip *play_clip = &p->clips[g_hud_clip_idx];
    int lvl_l = p->a1_enabled ? audio_cue_level(play_clip->audio_cue, g_hud_local_f,
                                                play_clip->duration, 0) : 0;
    int lvl_r = p->a1_enabled ? audio_cue_level(play_clip->audio_cue, g_hud_local_f,
                                                play_clip->duration, 1) : 0;
    ag_text(vx + 5, y + 3, "L", AG_MUTED);
    ag_text(vx + 5, y + 12, "R", AG_MUTED);
    int segs = 22;
    for (int s = 0; s < segs; ++s) {
        int thresh = ((s + 1) * 100) / segs;
        unsigned sc = (s < 14) ? AG_OK : (s < 19 ? AG_WARN : AG_DANGER);
        unsigned off_c = 0x162032u;
        int sx = vx + 15 + s * 6;
        ag_rect(sx, y + 4, 4, 5, (lvl_l >= thresh) ? sc : off_c);
        ag_rect(sx, y + 13, 4, 5, (lvl_r >= thresh) ? sc : off_c);
    }
    if (!p->a1_enabled || play_clip->audio_cue == CUE_NONE) {
        ag_text(vx + 150, y + 7, "M", AG_DANGER);
    }

    return dirty;
}

static int draw_toolbar(Project *p, int clicked, int mx, int my, unsigned long now_ms) {
    int dirty = 0;
    ag_panel(TOOL_X, TOOL_Y, TOOL_W, TOOL_H, AG_PANEL, AG_BORDER);

    int y = TOOL_Y + 2, h = 16;
    if (ag_button(8, y, 54, h, p->playing ? "Pause" : "Play",
                  p->playing, p->playing ? AG_OK : AG_ACCENT, clicked, mx, my)) {
        p->playing = !p->playing;
        dirty = 1;
    }
    if (ag_button(65, y, 24, h, "|<", 0, AG_ACCENT, clicked, mx, my)) {
        p->playhead = 0;
        p->playing = 0;
        dirty = 1;
    }
    if (ag_button(92, y, 26, h, "[<", 0, AG_ACCENT, clicked, mx, my)) {
        p->playing = 0;
        if (p->playhead > 0) p->playhead--;
        dirty = 1;
    }
    if (ag_button(121, y, 26, h, ">]", 0, AG_ACCENT, clicked, mx, my)) {
        int tot = project_total_frames(p);
        p->playing = 0;
        if (p->playhead + 1 < tot) p->playhead++;
        dirty = 1;
    }

    ag_rect(151, TOOL_Y + 3, 1, TOOL_H - 6, AG_BORDER2);

    if (ag_button(156, y, 48, h, "+Add", 0, AG_OK, clicked, mx, my)) {
        action_add_clip(p, now_ms);
        dirty = 1;
    }
    if (ag_button(207, y, 48, h, "Split", 0, AG_WARN, clicked, mx, my)) {
        action_split_clip(p, now_ms);
        dirty = 1;
    }
    if (ag_button(258, y, 42, h, "Del", 0, AG_DANGER, clicked, mx, my)) {
        action_delete_clip(p, now_ms);
        dirty = 1;
    }
    if (ag_button(303, y, 44, h, "<Mov", 0, AG_ACCENT, clicked, mx, my)) {
        action_reorder_clip(p, -1, now_ms);
        dirty = 1;
    }
    if (ag_button(350, y, 44, h, "Mov>", 0, AG_ACCENT, clicked, mx, my)) {
        action_reorder_clip(p, +1, now_ms);
        dirty = 1;
    }

    ag_rect(398, TOOL_Y + 3, 1, TOOL_H - 6, AG_BORDER2);

    if (ag_button(403, y, 46, h, "Save", 0, AG_ACCENT, clicked, mx, my)) {
        action_save(p, now_ms);
    }
    if (ag_button(452, y, 46, h, "Load", 0, AG_ACCENT, clicked, mx, my)) {
        action_load(p, now_ms);
        dirty = 1;
    }
    if (ag_button(501, y, 48, h, "BMP", 0, AG_ACCENT2, clicked, mx, my)) {
        action_export_bmp(p, now_ms);
    }

    ag_rect(552, TOOL_Y + 3, 1, TOOL_H - 6, AG_BORDER2);

    if (ag_button(557, y, 74, h, p->loop ? "Loop:ON" : "Loop:OFF",
                  p->loop, AG_OK, clicked, mx, my)) {
        p->loop = !p->loop;
    }
    return dirty;
}

static int draw_timeline_panel(Project *p, int clicked, int mx, int my) {
    int dirty = 0;
    int total = project_total_frames(p);

    ag_panel(TL_PANEL_X, TL_PANEL_Y, TL_PANEL_W, TL_PANEL_H, AG_PANEL, AG_BORDER);

    /* Left Track Header Column */
    ag_rect(TL_HDR_X, RULER_Y, TL_HDR_W, RULER_H, AG_PANEL2);
    ag_text(TL_HDR_X + 6, RULER_Y + 4, "TC 24FPS", AG_MUTED);
    ag_rect(TL_HDR_X + TL_HDR_W, RULER_Y, 1, TL_PANEL_H - 2, AG_BORDER);

    /* V2 Track Header (clickable mute/visibility toggle) */
    ag_rect(TL_HDR_X, V2_Y, TL_HDR_W, V2_H, 0x161c2au);
    ag_rect(TL_HDR_X + 3, V2_Y + 5, 16, 14, p->v2_enabled ? AG_ACCENT2 : 0x334155u);
    ag_text(TL_HDR_X + 5, V2_Y + 8, "V2", 0xffffffu);
    ag_text(TL_HDR_X + 22, V2_Y + 4, "TITLE", p->v2_enabled ? AG_TEXT : AG_MUTED);
    ag_text(TL_HDR_X + 22, V2_Y + 14, p->v2_enabled ? "SHOW" : "MUTE",
            p->v2_enabled ? AG_ACCENT2 : AG_DANGER);
    if (clicked && ag_hit(mx, my, TL_HDR_X, V2_Y, TL_HDR_W, V2_H)) {
        p->v2_enabled = !p->v2_enabled;
        dirty = 1;
    }

    /* V1 Track Header */
    ag_rect(TL_HDR_X, V1_Y, TL_HDR_W, V1_H, 0x141b28u);
    ag_rect(TL_HDR_X + 3, V1_Y + 8, 16, 14, AG_ACCENT);
    ag_text(TL_HDR_X + 5, V1_Y + 11, "V1", 0x050b14u);
    ag_text(TL_HDR_X + 22, V1_Y + 6, "VIDEO", AG_TEXT);
    char cl_cnt[12];
    StrBuf sb;
    sb_init(&sb, cl_cnt, (int)sizeof(cl_cnt));
    sb_int(&sb, p->clip_count);
    sb_str(&sb, " CLP");
    ag_text(TL_HDR_X + 22, V1_Y + 17, cl_cnt, AG_MUTED);

    /* A1 Track Header (clickable mute toggle) */
    ag_rect(TL_HDR_X, A1_Y, TL_HDR_W, A1_H, 0x121a26u);
    ag_rect(TL_HDR_X + 3, A1_Y + 5, 16, 14, p->a1_enabled ? AG_OK : 0x334155u);
    ag_text(TL_HDR_X + 5, A1_Y + 8, "A1", 0x05140au);
    ag_text(TL_HDR_X + 22, A1_Y + 3, "AUDIO", p->a1_enabled ? AG_TEXT : AG_MUTED);
    ag_text(TL_HDR_X + 22, A1_Y + 13, p->a1_enabled ? "LIVE" : "MUTE",
            p->a1_enabled ? AG_OK : AG_DANGER);
    if (clicked && ag_hit(mx, my, TL_HDR_X, A1_Y, TL_HDR_W, A1_H)) {
        p->a1_enabled = !p->a1_enabled;
        dirty = 1;
    }

    /* Track Lane Backgrounds & Separators */
    ag_rect(TL_X, RULER_Y, TL_W, RULER_H, 0x0e1420u);
    ag_rect(TL_X, V2_Y, TL_W, V2_H, AG_WELL);
    ag_rect(TL_X, V1_Y, TL_W, V1_H, 0x0a0e16u);
    ag_rect(TL_X, A1_Y, TL_W, A1_H, AG_WELL);

    ag_rect(TL_HDR_X, V2_Y - 1, TL_HDR_W + TL_W + 1, 1, AG_BORDER);
    ag_rect(TL_HDR_X, V1_Y - 1, TL_HDR_W + TL_W + 1, 1, AG_BORDER);
    ag_rect(TL_HDR_X, A1_Y - 1, TL_HDR_W + TL_W + 1, 1, AG_BORDER);

    /* Timecode Ruler Ticks & Labels (00:00.0 scale) */
    int total_secs = (total + FC_FPS - 1) / FC_FPS;
    int sec_step = 1;
    if (total_secs > 12) sec_step = 2;
    if (total_secs > 28) sec_step = 5;
    if (total_secs > 60) sec_step = 10;

    for (int s = 0; s * FC_FPS <= total; s += sec_step) {
        int tx = frame_to_x(s * FC_FPS, total);
        ag_rect(tx, RULER_Y + 10, 1, 6, AG_BORDER2);
        ag_rect(tx, V2_Y, 1, TL_PANEL_H - RULER_H - 3, 0x151d2du);
        if (tx + 34 < TL_X + TL_W) {
            char tc[12];
            format_timecode(tc, s * FC_FPS);
            ag_text(tx + 2, RULER_Y + 2, tc, AG_MUTED);
        }
        /* Half-step minor tick */
        int mid_f = s * FC_FPS + (sec_step * FC_FPS) / 2;
        if (mid_f < total) {
            int mx_tick = frame_to_x(mid_f, total);
            ag_rect(mx_tick, RULER_Y + 12, 1, 4, AG_BORDER);
        }
    }

    /* Click on Timecode Ruler scrubs Playhead immediately */
    if (clicked && ag_hit(mx, my, TL_X, RULER_Y, TL_W, RULER_H)) {
        p->playhead = x_to_frame(mx, total);
        dirty = 1;
    }

    /* Render Clip Blocks across V2, V1, and A1 */
    int acc = 0;
    for (int i = 0; i < p->clip_count; ++i) {
        const Clip *c = &p->clips[i];
        int x0 = frame_to_x(acc, total);
        int x1 = frame_to_x(acc + c->duration, total);
        if (i == p->clip_count - 1) x1 = TL_X + TL_W;
        int bw = x1 - x0;
        if (bw < 3) bw = 3;
        int sel = (i == p->selected);

        /* --- Track V2: Overlay / Title Block --- */
        if (c->overlay_mode != OVL_NONE) {
            unsigned v2_hdr = p->v2_enabled ? AG_ACCENT2 : 0x475569u;
            unsigned v2_bg = p->v2_enabled ? 0x261a3du : 0x161b26u;
            ag_rect(x0 + 1, V2_Y + 2, bw - 2, V2_H - 4, v2_bg);
            ag_rect(x0 + 1, V2_Y + 2, bw - 2, 4, v2_hdr);
            ag_frame(x0 + 1, V2_Y + 2, bw - 2, V2_H - 4, sel ? 0xf5d0feu : 0x4c1d95u);
            if (bw >= 26) {
                char v2_lbl[48];
                sb_init(&sb, v2_lbl, (int)sizeof(v2_lbl));
                sb_str(&sb, ovl_tags[c->overlay_mode]);
                sb_char(&sb, ':');
                sb_str(&sb, c->title);
                ag_text_clip(x0 + 4, V2_Y + 10, bw - 8, v2_lbl,
                             p->v2_enabled ? 0xf3e8ffu : AG_MUTED);
            }
        }

        /* --- Track V1: Video Clip Block --- */
        unsigned v1_hdr = gen_colors[c->generator];
        unsigned v1_bg = ag_blend(0x131b2bu, v1_hdr, sel ? 58 : 28);
        ag_rect(x0 + 1, V1_Y + 2, bw - 2, V1_H - 4, v1_bg);
        ag_rect(x0 + 1, V1_Y + 2, bw - 2, 7, v1_hdr);
        ag_frame(x0 + 1, V1_Y + 2, bw - 2, V1_H - 4, sel ? 0xffffffu : AG_BORDER2);
        if (sel && bw > 6) {
            ag_frame(x0 + 2, V1_Y + 3, bw - 4, V1_H - 6, AG_ACCENT);
        }

        /* Incoming transition visual marker on V1 junction */
        int eff_t = effective_trans_len(p, i);
        int trans_w = 0;
        if (i > 0 && eff_t > 0) {
            int tw = frame_to_x(acc + eff_t, total) - x0;
            if (tw < 14) tw = 14;
            if (tw > bw - 3) tw = bw - 3;
            ag_rect_a(x0 + 1, V1_Y + 9, tw, V1_H - 11, AG_WARN, 85);
            ag_line(x0 + 1, V1_Y + V1_H - 3, x0 + tw, V1_Y + 9, 0xfef08au);
            if (tw >= 14) {
                ag_text_clip(x0 + 3, V1_Y + 12, tw - 3, trans_tags[c->transition], 0x050a14u);
            }
            trans_w = tw + 2;
        }

        /* Header tag & clip title inside V1 block (offset past transition badge) */
        if (bw >= 18) {
            char htag[24];
            sb_init(&sb, htag, (int)sizeof(htag));
            sb_int(&sb, i + 1);
            sb_char(&sb, ':');
            sb_str(&sb, gen_short_names[c->generator]);
            ag_text_clip(x0 + 4, V1_Y + 2, bw - 8, htag, 0x050a14u);
        }
        int text_x = x0 + 4 + trans_w;
        int text_w = bw - 14 - trans_w;
        if (text_w >= 12) {
            ag_text_clip(text_x, V1_Y + 12, text_w, c->title, 0xffffffu);
        }
        /* Small color grade swatch indicator at bottom-right of clip */
        if (bw >= 24 && c->grade != GRADE_NEUTRAL) {
            ag_rect(x0 + bw - 9, V1_Y + V1_H - 9, 5, 5, grade_swatches[c->grade]);
        }
        if (text_w >= 26) {
            char dsec[12];
            format_sec_short(dsec, c->duration);
            ag_text_clip(text_x, V1_Y + 21, text_w, dsec, AG_MUTED);
        }

        /* --- Track A1: Audio Cue Block with Procedural Waveform --- */
        if (c->audio_cue != CUE_NONE) {
            unsigned a1_hdr = p->a1_enabled ? AG_OK : 0x475569u;
            unsigned a1_bg = p->a1_enabled ? 0x0d261eu : 0x141b24u;
            unsigned wf_col = p->a1_enabled ? 0x34d399u : 0x475569u;
            ag_rect(x0 + 1, A1_Y + 2, bw - 2, A1_H - 4, a1_bg);
            ag_rect(x0 + 1, A1_Y + 2, bw - 2, 3, a1_hdr);
            ag_frame(x0 + 1, A1_Y + 2, bw - 2, A1_H - 4, sel ? 0x86efacu : 0x14532du);

            /* Procedural waveform visualization sampled across clip width */
            int mid_y = A1_Y + 13;
            int inner_w = bw - 6;
            for (int wx = 0; wx < inner_w; wx += 2) {
                int lf = (wx * c->duration) / ag_max(inner_w, 1);
                int lv = audio_cue_level(c->audio_cue, lf, c->duration, (wx >> 1) & 1);
                int hh = (lv * 7) / 100;
                if (hh < 1) hh = 1;
                ag_rect(x0 + 3 + wx, mid_y - hh, 1, hh * 2 + 1, wf_col);
            }
            if (bw >= 30) {
                ag_text_clip(x0 + 4, A1_Y + 6, bw - 8, cue_names[c->audio_cue], 0xd1fae5u);
            }
        }

        /* Clicking a clip block across V2, V1, or A1 selects it and seeks playhead */
        if (clicked && ag_hit(mx, my, x0, V2_Y, bw, (A1_Y + A1_H) - V2_Y)) {
            p->selected = i;
            p->playhead = x_to_frame(mx, total);
            g_title_edit = 0;
            dirty = 1;
        }

        acc += c->duration;
    }

    /* Red Playhead Scrubber (always drawn crisp on top of all tracks) */
    int px = frame_to_x(p->playhead, total);
    px = ag_clamp(px, TL_X, TL_X + TL_W - 1);

    /* Subtle translucent vertical highlight + bright red core needle */
    ag_rect_a(px - 1, RULER_Y + 8, 3, (A1_Y + A1_H) - (RULER_Y + 8), AG_DANGER, 70);
    ag_rect(px, RULER_Y + 6, 1, (A1_Y + A1_H) - (RULER_Y + 6), 0xff4444u);

    /* Red Playhead top handle (pentagon cap) */
    ag_rect(px - 4, RULER_Y, 9, 6, AG_DANGER);
    ag_tri(px - 4, RULER_Y + 6, px + 4, RULER_Y + 6, px, RULER_Y + 11, AG_DANGER);
    ag_rect(px - 2, RULER_Y + 2, 5, 1, 0xfecacau);

    return dirty;
}

static int draw_full_ui(Project *p, int clicked, int mx, int my, unsigned long now_ms) {
    ag_clear(AG_BG);

    /* Top Studio Chrome */
    char badge[32];
    StrBuf sb;
    sb_init(&sb, badge, (int)sizeof(badge));
    sb_str(&sb, p->playing ? "PLAY 24FPS" : "PAUSE 24FPS");
    if (g_title_edit) ag_scpy(badge, "EDIT TITLE", (int)sizeof(badge));
    ag_topbar("FILMCRAFT", "Multi-Track Storyboard & Motion NLE", badge);

    int dirty = 0;
    draw_program_monitor_panel(p);
    dirty |= draw_inspector_panel(p, clicked, mx, my, now_ms);
    dirty |= draw_toolbar(p, clicked, mx, my, now_ms);
    dirty |= draw_timeline_panel(p, clicked, mx, my);

    /* Bottom Status Bar */
    const char *left = (now_ms < g_status_until_ms && g_status_msg[0])
        ? g_status_msg
        : "Space:Play [/]:Step x:Split +:Add d:Del </>:Move s:Save o:Load e:BMP q:Quit";

    char tc_now[12], tc_tot[12], right[40];
    int total = project_total_frames(p);
    format_timecode(tc_now, p->playhead);
    format_timecode(tc_tot, total);
    sb_init(&sb, right, (int)sizeof(right));
    sb_str(&sb, tc_now);
    sb_str(&sb, " / ");
    sb_str(&sb, tc_tot);
    ag_statusbar(left, right);

    return dirty;
}

/* =========================================================================
 * Keyboard Input Handling
 * ========================================================================= */

static int handle_key(Project *p, int k, unsigned long now_ms, int *running_out) {
    if (k <= 0) return 0;

    if (g_title_edit) {
        Clip *c = &p->clips[p->selected];
        int len = ag_slen(c->title);
        if (k == '\n' || k == '\r' || k == '\t') {
            if (!c->title[0]) ag_scpy(c->title, "UNTITLED", FC_TITLE_CAP);
            g_title_edit = 0;
            set_status("Updated clip title", now_ms);
            return 1;
        }
        if (k == '\b' || k == 127) {
            if (len > 0) c->title[len - 1] = '\0';
            return 1;
        }
        if (k >= 32 && k <= 126 && k != '|') {
            if (len + 1 < 26) {
                c->title[len] = (char)k;
                c->title[len + 1] = '\0';
            }
            return 1;
        }
        return 0;
    }

    if (k == 'q' || k == 'Q' || k == 27) {
        *running_out = 0;
        return 0;
    }

    int total = project_total_frames(p);
    Clip *c = &p->clips[p->selected];

    switch (k) {
    case ' ':
        p->playing = !p->playing;
        return 1;
    case '[':
        p->playing = 0;
        if (p->playhead > 0) p->playhead--;
        return 1;
    case ']':
        p->playing = 0;
        if (p->playhead + 1 < total) p->playhead++;
        return 1;
    case '0':
        p->playhead = 0;
        return 1;
    case 'x':
    case 'X':
        action_split_clip(p, now_ms);
        return 1;
    case '+':
    case '=':
        action_add_clip(p, now_ms);
        return 1;
    case 'd':
    case 'D':
        action_delete_clip(p, now_ms);
        return 1;
    case '<':
        action_reorder_clip(p, -1, now_ms);
        return 1;
    case '>':
        action_reorder_clip(p, +1, now_ms);
        return 1;
    case 's':
    case 'S':
        action_save(p, now_ms);
        return 0;
    case 'o':
    case 'O':
        action_load(p, now_ms);
        return 1;
    case 'e':
    case 'E':
        action_export_bmp(p, now_ms);
        return 0;
    case 'l':
    case 'L':
        p->loop = !p->loop;
        set_status(p->loop ? "Loop playback enabled" : "Loop playback disabled", now_ms);
        return 1;
    case '\t':
        p->selected = (p->selected + 1) % p->clip_count;
        seek_to_clip_if_paused(p, p->selected);
        return 1;
    case 'g':
    case 'G':
        c->generator = (c->generator + 1) % GEN_COUNT;
        return 1;
    case 't':
    case 'T':
        c->transition = (c->transition + 1) % TRANS_COUNT;
        if (c->transition != TRANS_CUT && c->trans_len < 6) c->trans_len = 18;
        return 1;
    case 'c':
    case 'C':
        c->grade = (c->grade + 1) % GRADE_COUNT;
        if (c->grade == GRADE_NEUTRAL) c->grade_amt = 0;
        else if (c->grade_amt < 15) c->grade_amt = 40;
        return 1;
    case 'v':
    case 'V':
        c->overlay_mode = (c->overlay_mode + 1) % OVL_COUNT;
        return 1;
    case 'a':
    case 'A':
        c->audio_cue = (c->audio_cue + 1) % CUE_COUNT;
        return 1;
    default:
        return 0;
    }
}

/* =========================================================================
 * Buffer Initialization, CLI Modes & Entry Point
 * ========================================================================= */

static int alloc_render_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    unsigned mon_bytes = (unsigned)(MON_W * MON_H * 4);
    if (!mon_a) {
        mon_a = (unsigned *)vibe_alloc(mon_bytes);
        if (!mon_a) return -VIBE_ENOMEM;
    }
    if (!mon_b) {
        mon_b = (unsigned *)vibe_alloc(mon_bytes);
        if (!mon_b) return -VIBE_ENOMEM;
    }
    if (!mon_out) {
        mon_out = (unsigned *)vibe_alloc(mon_bytes);
        if (!mon_out) return -VIBE_ENOMEM;
    }
    return 0;
}

static void print_usage(void) {
    vibe_print("FilmCraft - Multi-Track Non-Linear Video & Storyboard Editor (640x360)\n");
    vibe_print("Usage: filmcraft [--help | --self-test | <project.film>]\n\n");
    vibe_print("Options:\n");
    vibe_print("  --help       Show this usage message and exit\n");
    vibe_print("  --self-test  Save/reload starter project and render midpoint BMP\n");
    vibe_print("  <file.film>  Open an existing .film timeline project\n\n");
    vibe_print("Interactive Shortcuts:\n");
    vibe_print("  Space        Play / Pause (24 fps)\n");
    vibe_print("  [ / ]        Step backward / forward 1 frame\n");
    vibe_print("  x            Split clip at playhead\n");
    vibe_print("  +            Add new clip\n");
    vibe_print("  d            Delete selected clip\n");
    vibe_print("  < / >        Reorder selected clip earlier / later\n");
    vibe_print("  g/t/c/v/a    Cycle generator / transition / grade / overlay / audio\n");
    vibe_print("  s / o / e    Save project / Load project / Export current frame BMP\n");
    vibe_print("  q / Esc      Exit FilmCraft\n");
}

static int run_self_test(void) {
    if (alloc_render_buffers() < 0) {
        vibe_print("filmcraft: alloc failed\n");
        return 1;
    }

    Project starter;
    init_starter_project(&starter);

    const char *proj_path = "/home/user/filmcraft-test.film";
    const char *bmp_path = "/home/user/filmcraft-test.bmp";

    long rc = save_project_exact(&starter, proj_path);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("filmcraft: failed to save test project\n");
        return 1;
    }

    Project reloaded;
    vu_memset(&reloaded, 0, sizeof(reloaded));
    rc = load_project_path(&reloaded, proj_path);
    if (rc < 0) {
        vibe_print("filmcraft: failed to reload test project\n");
        return 1;
    }
    if (reloaded.clip_count != 4) {
        vibe_print("filmcraft: unexpected clip count after reload\n");
        return 1;
    }

    int total = project_total_frames(&reloaded);
    if (total < 48) {
        vibe_print("filmcraft: invalid project duration\n");
        return 1;
    }

    reloaded.playhead = total / 2;
    reloaded.playing = 0;

    render_program_monitor(&reloaded);
    ag_clear(AG_BG);
    mb_blit_to_fb(mon_out, MON_X, MON_Y);

    rc = ag_save_bmp_region(bmp_path, MON_X, MON_Y, MON_W, MON_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("filmcraft: failed to export midpoint BMP\n");
        return 1;
    }
    if (vibe_file_size(bmp_path) <= 54) {
        vibe_print("filmcraft: invalid exported BMP size\n");
        return 1;
    }

    vibe_print("filmcraft: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    ag_scpy(g_active_project_path, "/home/user/project.film",
            (int)sizeof(g_active_project_path));

    const char *startup_file = (const char *)0;
    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        if (argv[1][0] == '-') {
            vibe_print("filmcraft: unknown option: ");
            vibe_print(argv[1]);
            vibe_print("\n");
            print_usage();
            return 1;
        }
        startup_file = argv[1];
    }

    if (alloc_render_buffers() < 0) {
        vibe_print("filmcraft: out of memory\n");
        return 1;
    }

    init_starter_project(&g_proj);
    if (startup_file) {
        ag_scpy(g_active_project_path, startup_file, (int)sizeof(g_active_project_path));
        if (load_project_path(&g_proj, startup_file) == 0) {
            set_status("Loaded startup project", (unsigned long)vibe_clock_ms());
        } else {
            set_status("Startup file not found - loaded VibeOS Launch Reel",
                       (unsigned long)vibe_clock_ms());
        }
    } else {
        set_status("VibeOS Launch Reel ready (4 clips, 24fps)", (unsigned long)vibe_clock_ms());
    }

    if (ag_init() < 0) {
        vibe_print("filmcraft: unable to open 640x360 canvas\n");
        return 1;
    }

    unsigned long last_ms = (unsigned long)vibe_clock_ms();
    unsigned long accum_ms = 0;
    int running = 1;

    while (running) {
        unsigned long now_ms = (unsigned long)vibe_clock_ms();
        unsigned long dt = now_ms - last_ms;
        last_ms = now_ms;
        if (dt > 200ul) dt = 200ul;

        /* Advance playhead smoothly at 24 FPS when playing */
        if (g_proj.playing) {
            accum_ms += dt;
            int total = project_total_frames(&g_proj);
            while (accum_ms >= (unsigned long)FC_FRAME_MS) {
                accum_ms -= (unsigned long)FC_FRAME_MS;
                g_proj.playhead++;
                if (g_proj.playhead >= total) {
                    if (g_proj.loop) {
                        g_proj.playhead = 0;
                    } else {
                        g_proj.playhead = total - 1;
                        g_proj.playing = 0;
                        accum_ms = 0;
                        break;
                    }
                }
            }
        } else {
            accum_ms = 0;
        }

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k <= 0) break;
            handle_key(&g_proj, (int)k, now_ms, &running);
            if (!running) break;
        }
        if (!running) break;

        /* Consume one mouse click per frame in sync with immediate-mode UI */
        int clicked = 0, mx = 0, my = 0;
        if (vibe_click() > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
        }

        render_program_monitor(&g_proj);
        int dirty = draw_full_ui(&g_proj, clicked, mx, my, now_ms);
        if (dirty) {
            /* Immediate same-frame refresh after click edits or playhead scrub */
            render_program_monitor(&g_proj);
            draw_full_ui(&g_proj, 0, mx, my, now_ms);
        }

        if (ag_present() < 0) break;
        vibe_sleep(20);
    }

    return 0;
}
