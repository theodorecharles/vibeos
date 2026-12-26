/* VibeColor - Pro Color Science, WCAG 2.1 Accessibility Contrast Checker,
 * Color-Blindness Vision Simulator & 4-Corner Gradient Mesh Studio for VibeOS.
 *
 * Pure freestanding x86-64 C99, zero host libc, pure integer fixed-point math.
 * Uses user/art_gfx.h (640x360 framebuffer) and user/vibe_util.h.
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Bounded String & Numeric Formatting Helpers (Zero libc)
 * ========================================================================= */

static void sb_ch(char *buf, int *pos, int cap, char c) {
    if (*pos < cap - 1) {
        buf[*pos] = c;
        (*pos)++;
        buf[*pos] = 0;
    }
}

static void sb_str(char *buf, int *pos, int cap, const char *s) {
    if (!s) return;
    while (*s && *pos < cap - 1) {
        buf[*pos] = *s++;
        (*pos)++;
    }
    if (cap > 0) buf[*pos] = 0;
}

static void sb_uint(char *buf, int *pos, int cap, unsigned long v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ul));
        v /= 10ul;
    } while (v && n < 24);
    while (n > 0) sb_ch(buf, pos, cap, tmp[--n]);
}

static void sb_uint_pad(char *buf, int *pos, int cap, unsigned long v, int width, char pad) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10ul));
        v /= 10ul;
    } while (v && n < 24);
    while (n < width) {
        sb_ch(buf, pos, cap, pad);
        --width;
    }
    while (n > 0) sb_ch(buf, pos, cap, tmp[--n]);
}

static void sb_hex(char *buf, int *pos, int cap, unsigned v, int digits) {
    static const char HEX[] = "0123456789ABCDEF";
    for (int i = digits - 1; i >= 0; --i) {
        sb_ch(buf, pos, cap, HEX[(v >> (unsigned)(i * 4)) & 15u]);
    }
}

static void fmt_hex_rgb(char *out, int cap, unsigned rgb) {
    int p = 0;
    out[0] = 0;
    sb_ch(out, &p, cap, '#');
    sb_hex(out, &p, cap, rgb & 0xffffffu, 6);
}

static void fmt_contrast_ratio(char *out, int cap, unsigned cr_x100) {
    int p = 0;
    out[0] = 0;
    sb_uint(out, &p, cap, (unsigned long)(cr_x100 / 100u));
    sb_ch(out, &p, cap, '.');
    sb_uint_pad(out, &p, cap, (unsigned long)(cr_x100 % 100u), 2, '0');
    sb_str(out, &p, cap, ":1");
}

static void fmt_lum_01(char *out, int cap, unsigned lum_1e6) {
    unsigned lum_1e3 = (lum_1e6 + 500u) / 1000u;
    if (lum_1e3 > 1000u) lum_1e3 = 1000u;
    int p = 0;
    out[0] = 0;
    sb_uint(out, &p, cap, (unsigned long)(lum_1e3 / 1000u));
    sb_ch(out, &p, cap, '.');
    sb_uint_pad(out, &p, cap, (unsigned long)(lum_1e3 % 1000u), 3, '0');
}

static void sb_mat_coeff(char *buf, int *pos, int cap, int c10000) {
    int neg = 0;
    if (c10000 < 0) {
        neg = 1;
        c10000 = -c10000;
    }
    sb_ch(buf, pos, cap, neg ? '-' : ' ');
    sb_uint(buf, pos, cap, (unsigned long)(c10000 / 10000));
    sb_ch(buf, pos, cap, '.');
    sb_uint_pad(buf, pos, cap, (unsigned long)(c10000 % 10000), 4, '0');
}

/* =========================================================================
 * Exact Pure-Integer Color Science Engine (WCAG 2.1, RGB/HSV/CMYK/RGB565)
 * ========================================================================= */

/* Exact sRGB-to-Linear LUT (IEC 61966-2-1 / WCAG 2.1): 0..255 -> 0..1000000.
 * c = i / 255; c <= 0.04045 ? c / 12.92 : ((c + 0.055) / 1.055)^2.4 */
static const unsigned int SRGB_LIN_1E6[256] = {
          0u,     304u,     607u,     911u,    1214u,    1518u,    1821u,    2125u,
       2428u,    2732u,    3035u,    3347u,    3677u,    4025u,    4391u,    4777u,
       5182u,    5605u,    6049u,    6512u,    6995u,    7499u,    8023u,    8568u,
       9134u,    9721u,   10330u,   10960u,   11612u,   12286u,   12983u,   13702u,
      14444u,   15209u,   15996u,   16807u,   17642u,   18500u,   19382u,   20289u,
      21219u,   22174u,   23153u,   24158u,   25187u,   26241u,   27321u,   28426u,
      29557u,   30713u,   31896u,   33105u,   34340u,   35601u,   36889u,   38204u,
      39546u,   40915u,   42311u,   43735u,   45186u,   46665u,   48172u,   49707u,
      51269u,   52861u,   54480u,   56128u,   57805u,   59511u,   61246u,   63010u,
      64803u,   66626u,   68478u,   70360u,   72272u,   74214u,   76185u,   78187u,
      80220u,   82283u,   84376u,   86500u,   88656u,   90842u,   93059u,   95307u,
      97587u,   99899u,  102242u,  104616u,  107023u,  109462u,  111932u,  114435u,
     116971u,  119538u,  122139u,  124772u,  127438u,  130136u,  132868u,  135633u,
     138432u,  141263u,  144128u,  147027u,  149960u,  152926u,  155926u,  158961u,
     162029u,  165132u,  168269u,  171441u,  174647u,  177888u,  181164u,  184475u,
     187821u,  191202u,  194618u,  198069u,  201556u,  205079u,  208637u,  212231u,
     215861u,  219526u,  223228u,  226966u,  230740u,  234551u,  238398u,  242281u,
     246201u,  250158u,  254152u,  258183u,  262251u,  266356u,  270498u,  274677u,
     278894u,  283149u,  287441u,  291771u,  296138u,  300544u,  304987u,  309469u,
     313989u,  318547u,  323143u,  327778u,  332452u,  337164u,  341914u,  346704u,
     351533u,  356400u,  361307u,  366253u,  371238u,  376262u,  381326u,  386429u,
     391572u,  396755u,  401978u,  407240u,  412543u,  417885u,  423268u,  428690u,
     434154u,  439657u,  445201u,  450786u,  456411u,  462077u,  467784u,  473531u,
     479320u,  485150u,  491021u,  496933u,  502886u,  508881u,  514918u,  520996u,
     527115u,  533276u,  539479u,  545724u,  552011u,  558340u,  564712u,  571125u,
     577580u,  584078u,  590619u,  597202u,  603827u,  610496u,  617207u,  623960u,
     630757u,  637597u,  644480u,  651406u,  658375u,  665387u,  672443u,  679542u,
     686685u,  693872u,  701102u,  708376u,  715694u,  723055u,  730461u,  737910u,
     745404u,  752942u,  760525u,  768151u,  775822u,  783538u,  791298u,  799103u,
     806952u,  814847u,  822786u,  830770u,  838799u,  846873u,  854993u,  863157u,
     871367u,  879622u,  887923u,  896269u,  904661u,  913099u,  921582u,  930111u,
     938686u,  947307u,  955973u,  964686u,  973445u,  982251u,  991102u, 1000000u
};

/* Exact inverse sRGB transfer: linear [0..1000000] -> sRGB [0..255] */
static unsigned char lin_to_srgb_u8(int lin) {
    if (lin <= 0) return 0u;
    if (lin >= 1000000) return 255u;
    int lo = 0, hi = 255;
    while (lo < hi) {
        int mid = (lo + hi) >> 1;
        int thresh = (int)((SRGB_LIN_1E6[mid] + SRGB_LIN_1E6[mid + 1]) >> 1);
        if (lin > thresh) lo = mid + 1;
        else hi = mid;
    }
    return (unsigned char)lo;
}

static inline int rgb_r(unsigned c) { return (int)((c >> 16) & 255u); }
static inline int rgb_g(unsigned c) { return (int)((c >> 8) & 255u); }
static inline int rgb_b(unsigned c) { return (int)(c & 255u); }

/* WCAG 2.1 Relative Luminance scaled to [0 .. 1000000]:
 * L = 0.2126 * R_lin + 0.7152 * G_lin + 0.0722 * B_lin */
static unsigned wcag_luminance(unsigned rgb) {
    unsigned long long lr = SRGB_LIN_1E6[rgb_r(rgb)];
    unsigned long long lg = SRGB_LIN_1E6[rgb_g(rgb)];
    unsigned long long lb = SRGB_LIN_1E6[rgb_b(rgb)];
    return (unsigned)((2126ull * lr + 7152ull * lg + 722ull * lb + 5000ull) / 10000ull);
}

/* WCAG 2.1 Contrast Ratio in hundredths: 100 (= 1.00:1) .. 2100 (= 21.00:1) */
static unsigned wcag_contrast_x100(unsigned a, unsigned b) {
    unsigned la = wcag_luminance(a);
    unsigned lb = wcag_luminance(b);
    unsigned l1 = la >= lb ? la : lb;
    unsigned l2 = la >= lb ? lb : la;
    unsigned long long num = (unsigned long long)(l1 + 50000u) * 100ull;
    unsigned long long den = (unsigned long long)(l2 + 50000u);
    return (unsigned)((num + (den >> 1)) / den);
}

/* WCAG 2.1 Contrast Ratio in tenths: 10 (= 1.0:1) .. 210 (= 21.0:1) */
static unsigned wcag_contrast_x10(unsigned a, unsigned b) {
    unsigned la = wcag_luminance(a);
    unsigned lb = wcag_luminance(b);
    unsigned l1 = la >= lb ? la : lb;
    unsigned l2 = la >= lb ? lb : la;
    unsigned long long num = (unsigned long long)(l1 + 50000u) * 10ull;
    unsigned long long den = (unsigned long long)(l2 + 50000u);
    return (unsigned)((num + (den >> 1)) / den);
}

/* Exact cross-multiplied WCAG 2.1 compliance checks (zero rounding edge error) */
static int wcag_pass_aa_large(unsigned a, unsigned b) {
    unsigned la = wcag_luminance(a), lb = wcag_luminance(b);
    unsigned long long l1 = (la >= lb ? la : lb) + 50000u;
    unsigned long long l2 = (la >= lb ? lb : la) + 50000u;
    return l1 >= 3ull * l2;
}

static int wcag_pass_aa_normal(unsigned a, unsigned b) {
    unsigned la = wcag_luminance(a), lb = wcag_luminance(b);
    unsigned long long l1 = (la >= lb ? la : lb) + 50000u;
    unsigned long long l2 = (la >= lb ? lb : la) + 50000u;
    return 2ull * l1 >= 9ull * l2;
}

static int wcag_pass_aaa_normal(unsigned a, unsigned b) {
    unsigned la = wcag_luminance(a), lb = wcag_luminance(b);
    unsigned long long l1 = (la >= lb ? la : lb) + 50000u;
    unsigned long long l2 = (la >= lb ? lb : la) + 50000u;
    return l1 >= 7ull * l2;
}

/* Exact integer RGB (0..255) -> HSV (H: 0..359, S: 0..100, V: 0..100) */
static void rgb_to_hsv(unsigned rgb, int *h_out, int *s_out, int *v_out, int fallback_h) {
    int r = rgb_r(rgb), g = rgb_g(rgb), b = rgb_b(rgb);
    int cmax = ag_max(r, ag_max(g, b));
    int cmin = ag_min(r, ag_min(g, b));
    int delta = cmax - cmin;
    int v = (cmax * 100 + 127) / 255;
    int s = (cmax == 0) ? 0 : (delta * 100 + (cmax / 2)) / cmax;
    int h = fallback_h;
    if (delta > 0) {
        if (cmax == r) {
            int num = 60 * (g - b);
            h = (num >= 0 ? (num + delta / 2) : (num - delta / 2)) / delta;
            if (h < 0) h += 360;
        } else if (cmax == g) {
            int num = 60 * (b - r);
            h = 120 + (num >= 0 ? (num + delta / 2) : (num - delta / 2)) / delta;
        } else {
            int num = 60 * (r - g);
            h = 240 + (num >= 0 ? (num + delta / 2) : (num - delta / 2)) / delta;
        }
        h %= 360;
        if (h < 0) h += 360;
    }
    *h_out = h;
    *s_out = ag_clamp(s, 0, 100);
    *v_out = ag_clamp(v, 0, 100);
}

/* Exact integer HSV (H: 0..359, S: 0..100, V: 0..100) -> RGB (0..255) */
static unsigned hsv_to_rgb(int h, int s, int v) {
    h %= 360;
    if (h < 0) h += 360;
    s = ag_clamp(s, 0, 100);
    v = ag_clamp(v, 0, 100);
    int v255 = (v * 255 + 50) / 100;
    if (s == 0) return ag_rgb(v255, v255, v255);
    int region = h / 60;
    int rem = h % 60; /* 0..59 */
    int p = (v255 * (100 - s) + 50) / 100;
    int q = (v255 * (6000 - s * rem) + 3000) / 6000;
    int t = (v255 * (6000 - s * (60 - rem)) + 3000) / 6000;
    switch (region) {
    case 0: return ag_rgb(v255, t, p);
    case 1: return ag_rgb(q, v255, p);
    case 2: return ag_rgb(p, v255, t);
    case 3: return ag_rgb(p, q, v255);
    case 4: return ag_rgb(t, p, v255);
    default: return ag_rgb(v255, p, q);
    }
}

/* Exact integer RGB -> CMYK (0..100% each) */
static void rgb_to_cmyk(unsigned rgb, int *c_out, int *m_out, int *y_out, int *k_out) {
    int r = rgb_r(rgb), g = rgb_g(rgb), b = rgb_b(rgb);
    int cmax = ag_max(r, ag_max(g, b));
    if (cmax == 0) {
        *c_out = 0; *m_out = 0; *y_out = 0; *k_out = 100;
        return;
    }
    *k_out = ((255 - cmax) * 100 + 127) / 255;
    *c_out = ((cmax - r) * 100 + cmax / 2) / cmax;
    *m_out = ((cmax - g) * 100 + cmax / 2) / cmax;
    *y_out = ((cmax - b) * 100 + cmax / 2) / cmax;
}

/* Exact RGB888 -> RGB565 (16-bit packed 5-6-5) */
static unsigned rgb_to_rgb565(unsigned rgb) {
    unsigned r = (unsigned)rgb_r(rgb) >> 3;
    unsigned g = (unsigned)rgb_g(rgb) >> 2;
    unsigned b = (unsigned)rgb_b(rgb) >> 3;
    return (r << 11) | (g << 5) | b;
}

/* Minimal-shift Auto-Fix: finds nearest tint/shade of fg passing WCAG AA Normal (>= 4.5:1) */
static unsigned wcag_auto_fix_aa(unsigned fg, unsigned bg) {
    if (wcag_pass_aa_normal(fg, bg)) return fg;
    int r0 = rgb_r(fg), g0 = rgb_g(fg), b0 = rgb_b(fg);
    for (int t = 1; t <= 255; ++t) {
        /* Try tinting toward white */
        int lr = r0 + (((255 - r0) * t + 127) / 255);
        int lg = g0 + (((255 - g0) * t + 127) / 255);
        int lb = b0 + (((255 - b0) * t + 127) / 255);
        unsigned light_c = ag_rgb(lr, lg, lb);
        if (wcag_pass_aa_normal(light_c, bg)) return light_c;

        /* Try shading toward black */
        int dr = (r0 * (255 - t) + 127) / 255;
        int dg = (g0 * (255 - t) + 127) / 255;
        int db = (b0 * (255 - t) + 127) / 255;
        unsigned dark_c = ag_rgb(dr, dg, db);
        if (wcag_pass_aa_normal(dark_c, bg)) return dark_c;
    }
    return wcag_contrast_x100(0xffffffu, bg) >= wcag_contrast_x100(0x000000u, bg)
           ? 0xffffffu : 0x000000u;
}

/* =========================================================================
 * Authentic Brettel / Vienot 3x3 Color-Blindness Vision Simulator Engine
 * (Linear sRGB space, D65 white-point preserving, scale = 10000)
 * ========================================================================= */

enum {
    CB_NORMAL = 0,
    CB_PROTAN = 1,
    CB_DEUTAN = 2,
    CB_TRITAN = 3,
    CB_ACHROM = 4,
    CB_COUNT  = 5
};

static const char *const CB_NAMES[CB_COUNT] = {
    "Normal",
    "Protanopia",
    "Deuteranopia",
    "Tritanopia",
    "Achromatopsia"
};

static const char *const CB_DESC[CB_COUNT] = {
    "Normal Trichromacy: L, M, S cones intact (identity matrix).",
    "Protanopia (L-Cone, ~1% M): Red darkens, merges with olive.",
    "Deuteranopia (M-Cone, ~1% M): Red & green merge to yellow.",
    "Tritanopia (S-Cone, ~0.01%): Blue -> teal, yellow -> pink.",
    "Achromatopsia (~0.003%): Rod monochromacy, Rec.709 luma."
};

/* Vienot, Brettel & Mollon (1999) linear-sRGB 3x3 matrices (HPE D65 LMS)
 * + Rec.709 Achromatopsia, scaled by 10000. Every row sums to exactly 10000. */
static const int CB_MAT_10000[CB_COUNT][3][3] = {
    /* Normal (Identity) */
    {
        { 10000,     0,     0 },
        {     0, 10000,     0 },
        {     0,     0, 10000 }
    },
    /* Protanopia (L-cone projection, Vienot 1999) */
    {
        {  1706,  8294,     0 },
        {  1706,  8294,     0 },
        {   -45,    45, 10000 }
    },
    /* Deuteranopia (M-cone projection, Vienot 1999) */
    {
        {  3307,  6693,     0 },
        {  3307,  6693,     0 },
        {  -279,   279, 10000 }
    },
    /* Tritanopia (S-cone projection, Brettel/Vienot) */
    {
        { 10000,  1274, -1274 },
        {     0,  8739,  1261 },
        {     0,  8739,  1261 }
    },
    /* Achromatopsia (Linear Rec.709 / WCAG Luminance) */
    {
        {  2126,  7152,   722 },
        {  2126,  7152,   722 },
        {  2126,  7152,   722 }
    }
};

/* Blend Identity and Deficiency matrix by severity (0..100%), preserving row sum = 10000 */
static void cb_build_matrix(int mode, int severity, int out[3][3]) {
    mode = ag_clamp(mode, 0, CB_COUNT - 1);
    severity = ag_clamp(severity, 0, 100);
    for (int r = 0; r < 3; ++r) {
        int sum = 0;
        for (int c = 0; c < 3; ++c) {
            int id = (r == c) ? 10000 : 0;
            int target = CB_MAT_10000[mode][r][c];
            int diff = target - id;
            int val = id + ((diff * severity + (diff >= 0 ? 50 : -50)) / 100);
            out[r][c] = val;
            sum += val;
        }
        /* Keep exact D65 neutral-gray invariance: adjust diagonal by any rounding remainder */
        out[r][r] += (10000 - sum);
    }
}

/* Transform sRGB pixel through linear-sRGB 3x3 deficiency matrix back to sRGB */
static unsigned cb_apply_matrix(unsigned rgb, const int mat[3][3]) {
    long long lr = (long long)SRGB_LIN_1E6[rgb_r(rgb)];
    long long lg = (long long)SRGB_LIN_1E6[rgb_g(rgb)];
    long long lb = (long long)SRGB_LIN_1E6[rgb_b(rgb)];

    long long or_num = (long long)mat[0][0] * lr + (long long)mat[0][1] * lg + (long long)mat[0][2] * lb;
    long long og_num = (long long)mat[1][0] * lr + (long long)mat[1][1] * lg + (long long)mat[1][2] * lb;
    long long ob_num = (long long)mat[2][0] * lr + (long long)mat[2][1] * lg + (long long)mat[2][2] * lb;

    int nr = (int)((or_num >= 0 ? (or_num + 5000ll) : (or_num - 5000ll)) / 10000ll);
    int ng = (int)((og_num >= 0 ? (og_num + 5000ll) : (og_num - 5000ll)) / 10000ll);
    int nb = (int)((ob_num >= 0 ? (ob_num + 5000ll) : (ob_num - 5000ll)) / 10000ll);

    return ((unsigned)lin_to_srgb_u8(nr) << 16) |
           ((unsigned)lin_to_srgb_u8(ng) << 8)  |
           ((unsigned)lin_to_srgb_u8(nb));
}

/* Pure integer atan2 in degrees [0..359] (~0.5 deg max error) for HSV color wheel */
static const unsigned short ATAN_Q32_DEG16[33] = {
      0,  29,  57,  86, 114, 142, 170, 197,
    225, 251, 278, 304, 329, 354, 378, 402,
    425, 448, 470, 491, 512, 532, 552, 571,
    590, 608, 626, 642, 659, 675, 690, 705, 720
};

static int vc_atan2_deg(int dy, int dx) {
    if (dx == 0 && dy == 0) return 0;
    int ax = ag_abs(dx), ay = ag_abs(dy);
    int swap = ay > ax;
    if (swap) { int t = ax; ax = ay; ay = t; }
    int q = (ay * 1024) / ax;
    int idx = q >> 5;
    int rem = q & 31;
    int deg16;
    if (idx >= 32) {
        deg16 = (int)ATAN_Q32_DEG16[32];
    } else {
        int a = (int)ATAN_Q32_DEG16[idx];
        int b = (int)ATAN_Q32_DEG16[idx + 1];
        deg16 = a + (((b - a) * rem) >> 5);
    }
    int deg = (deg16 + 8) >> 4;
    if (swap) deg = 90 - deg;
    if (dx < 0) deg = 180 - deg;
    if (dy < 0) deg = 360 - deg;
    deg %= 360;
    if (deg < 0) deg += 360;
    return deg;
}

/* =========================================================================
 * 4-Corner Bilinear Gradient Mesh & Bayer 8x8 Dithering Engine
 * ========================================================================= */

static const unsigned char BAYER8[8][8] = {
    {  0, 32,  8, 40,  2, 34, 10, 42 },
    { 48, 16, 56, 24, 50, 18, 58, 26 },
    { 12, 44,  4, 36, 14, 46,  6, 38 },
    { 60, 28, 52, 20, 62, 30, 54, 22 },
    {  3, 35, 11, 43,  1, 33,  9, 41 },
    { 51, 19, 59, 27, 49, 17, 57, 25 },
    { 15, 47,  7, 39, 13, 45,  5, 37 },
    { 63, 31, 55, 23, 61, 29, 53, 21 }
};

typedef struct {
    const char *name;
    unsigned corners[4]; /* TL, TR, BL, BR */
} MeshPreset;

#define MESH_PRESET_COUNT 5
static const MeshPreset MESH_PRESETS[MESH_PRESET_COUNT] = {
    { "Aurora", { 0x0b132bu, 0x10b981u, 0x3b0764u, 0x06b6d4u } },
    { "Sunset", { 0x4c1d95u, 0xf43f5eu, 0x1e1b4bu, 0xf59e0bu } },
    { "Ocean",  { 0x0284c7u, 0x2dd4bfu, 0x082f49u, 0x0f766eu } },
    { "Cyber",  { 0xec4899u, 0x06b6d4u, 0x111827u, 0x7c3aedu } },
    { "Sakura", { 0xfce7f3u, 0xf472b6u, 0xe0e7ffu, 0xa855f7u } }
};

static const char *const CORNER_LABELS[4] = { "TL", "TR", "BL", "BR" };

/* Evaluate bilinear 4-corner gradient mesh at (x, y) in [0..w-1] x [0..h-1]
 * with optional smooth 8x8 Bayer ordered dithering in 8.8 fixed-point. */
static unsigned mesh_eval_pixel(const unsigned corners[4], int x, int y, int w, int h, int dither) {
    unsigned long long u = (w > 1) ? ((unsigned long long)x * 4096ull) / (unsigned long long)(w - 1) : 0ull;
    unsigned long long v = (h > 1) ? ((unsigned long long)y * 4096ull) / (unsigned long long)(h - 1) : 0ull;
    unsigned long long iu = 4096ull - u;
    unsigned long long iv = 4096ull - v;

    unsigned long long w_tl = iu * iv;
    unsigned long long w_tr = u  * iv;
    unsigned long long w_bl = iu * v;
    unsigned long long w_br = u  * v;

    unsigned int b_off = dither ? ((unsigned int)BAYER8[y & 7][x & 7] * 4u + 2u) : 128u;

    unsigned int r_88 = (unsigned int)((
        (unsigned long long)rgb_r(corners[0]) * w_tl +
        (unsigned long long)rgb_r(corners[1]) * w_tr +
        (unsigned long long)rgb_r(corners[2]) * w_bl +
        (unsigned long long)rgb_r(corners[3]) * w_br) >> 16);
    unsigned int g_88 = (unsigned int)((
        (unsigned long long)rgb_g(corners[0]) * w_tl +
        (unsigned long long)rgb_g(corners[1]) * w_tr +
        (unsigned long long)rgb_g(corners[2]) * w_bl +
        (unsigned long long)rgb_g(corners[3]) * w_br) >> 16);
    unsigned int b_88 = (unsigned int)((
        (unsigned long long)rgb_b(corners[0]) * w_tl +
        (unsigned long long)rgb_b(corners[1]) * w_tr +
        (unsigned long long)rgb_b(corners[2]) * w_bl +
        (unsigned long long)rgb_b(corners[3]) * w_br) >> 16);

    int r = (int)((r_88 + b_off) >> 8);
    int g = (int)((g_88 + b_off) >> 8);
    int b = (int)((b_88 + b_off) >> 8);
    return ag_rgb(r, g, b);
}

static void render_mesh_rect(int rx, int ry, int rw, int rh, const unsigned corners[4], int dither) {
    if (rw <= 0 || rh <= 0 || !ag_fb) return;
    for (int y = 0; y < rh; ++y) {
        int py = ry + y;
        if ((unsigned)py >= (unsigned)AG_H) continue;
        unsigned *row = ag_fb + py * AG_W;
        for (int x = 0; x < rw; ++x) {
            int px = rx + x;
            if ((unsigned)px >= (unsigned)AG_W) continue;
            row[px] = mesh_eval_pixel(corners, x, y, rw, rh, dither);
        }
    }
}

/* Export pure 4-corner gradient mesh as a clean 160x100 24-bit uncompressed BMP
 * (48,054 bytes, strictly within VIBE_IO_MAX = 65536, zero UI handles overlaid). */
#define MESH_BMP_W 160
#define MESH_BMP_H 100
#define MESH_BMP_BYTES (54u + (MESH_BMP_W * 3u) * MESH_BMP_H)

static long export_mesh_bmp(const char *path, const unsigned corners[4], int dither) {
    if (!ag_io_scratch) return -VIBE_EINVAL;
    unsigned stride = (unsigned)MESH_BMP_W * 3u; /* 480, already multiple of 4 */
    unsigned pix_bytes = stride * (unsigned)MESH_BMP_H;
    unsigned total = 54u + pix_bytes;
    if (total > 65536u) return -VIBE_ENOSPC;
    for (unsigned i = 0; i < 54u; ++i) ag_io_scratch[i] = 0;
    ag_io_scratch[0] = 'B'; ag_io_scratch[1] = 'M';
    ag_wr32(ag_io_scratch + 2, total);
    ag_wr32(ag_io_scratch + 10, 54u);
    ag_wr32(ag_io_scratch + 14, 40u);
    ag_wr32(ag_io_scratch + 18, (unsigned)MESH_BMP_W);
    ag_wr32(ag_io_scratch + 22, (unsigned)MESH_BMP_H);
    ag_wr16(ag_io_scratch + 26, 1u);
    ag_wr16(ag_io_scratch + 28, 24u);
    ag_wr32(ag_io_scratch + 34, pix_bytes);
    for (int y = 0; y < MESH_BMP_H; ++y) {
        unsigned char *row = ag_io_scratch + 54u + (unsigned)(MESH_BMP_H - 1 - y) * stride;
        for (int x = 0; x < MESH_BMP_W; ++x) {
            unsigned px = mesh_eval_pixel(corners, x, y, MESH_BMP_W, MESH_BMP_H, dither);
            row[x * 3 + 0] = (unsigned char)(px & 0xffu);
            row[x * 3 + 1] = (unsigned char)((px >> 8) & 0xffu);
            row[x * 3 + 2] = (unsigned char)((px >> 16) & 0xffu);
        }
    }
    return vibe_save_file(path, ag_io_scratch, total);
}

/* =========================================================================
 * Curated 16 Quick Swatches & Application State
 * ========================================================================= */

#define QUICK_SWATCH_COUNT 16
static const unsigned QUICK_SWATCHES[QUICK_SWATCH_COUNT] = {
    0x000000u, 0x0f172au, 0x334155u, 0x64748bu,
    0xcbd5e1u, 0xf8fafcu, 0xffffffu, 0xfef08au,
    0xef4444u, 0xf97316u, 0xeab308u, 0x22c55eu,
    0x06b6d4u, 0x38bdf8u, 0x6366f1u, 0xec4899u
};

enum {
    LAB_WCAG   = 0,
    LAB_VISION = 1,
    LAB_MESH   = 2
};

typedef struct {
    int lab;             /* 0=WCAG, 1=Vision, 2=Mesh */

    /* Lab 1: WCAG Contrast & Color Converter */
    unsigned fg;
    unsigned bg;
    int fg_h, fg_s, fg_v;
    int bg_h, bg_s, bg_v;
    int edit_bg;         /* 0=editing FG, 1=editing BG */
    int hsv_mode;        /* 0=RGB sliders, 1=HSV sliders */
    int active_chan;     /* 0, 1, 2 for keyboard nudging */

    /* Lab 2: Color-Blindness Vision Simulator */
    int cb_mode;         /* CB_NORMAL .. CB_ACHROM */
    int cb_severity;     /* 0 .. 100 % */

    /* Lab 3: 4-Corner Gradient Mesh Studio */
    unsigned corners[4]; /* TL, TR, BL, BR */
    int sel_corner;      /* 0..3 */
    int preset_idx;      /* 0..4 or -1 if custom */
    int mesh_dither;     /* 1 = Bayer 8x8 ON, 0 = OFF */
    int mesh_chan;       /* 0..2 RGB channel for keyboard nudging */
    int export_seq;      /* fallback numbering for repeated saves */

    char status[96];
} VibeColorApp;

static void sync_hsv_from_rgb(VibeColorApp *st, int is_bg) {
    if (is_bg) {
        rgb_to_hsv(st->bg, &st->bg_h, &st->bg_s, &st->bg_v, st->bg_h);
    } else {
        rgb_to_hsv(st->fg, &st->fg_h, &st->fg_s, &st->fg_v, st->fg_h);
    }
}

static void set_active_rgb(VibeColorApp *st, unsigned rgb) {
    rgb &= 0xffffffu;
    if (st->edit_bg) {
        st->bg = rgb;
        sync_hsv_from_rgb(st, 1);
    } else {
        st->fg = rgb;
        sync_hsv_from_rgb(st, 0);
    }
}

static void apply_mesh_preset(VibeColorApp *st, int idx) {
    idx = ((idx % MESH_PRESET_COUNT) + MESH_PRESET_COUNT) % MESH_PRESET_COUNT;
    st->preset_idx = idx;
    for (int i = 0; i < 4; ++i) st->corners[i] = MESH_PRESETS[idx].corners[i];
    int p = 0;
    st->status[0] = 0;
    sb_str(st->status, &p, (int)sizeof(st->status), "Mesh preset: ");
    sb_str(st->status, &p, (int)sizeof(st->status), MESH_PRESETS[idx].name);
    sb_str(st->status, &p, (int)sizeof(st->status), " | Press 's' to export /home/user/mesh.bmp");
}

static void init_app_state(VibeColorApp *st) {
    vu_memset(st, 0, sizeof(*st));
    st->lab = LAB_WCAG;
    st->fg = 0x38bdf8u;
    st->bg = 0x0f172au;
    sync_hsv_from_rgb(st, 0);
    sync_hsv_from_rgb(st, 1);
    st->edit_bg = 0;
    st->hsv_mode = 0;
    st->active_chan = 0;

    st->cb_mode = CB_DEUTAN;
    st->cb_severity = 100;

    st->sel_corner = 0;
    st->mesh_dither = 1;
    st->mesh_chan = 0;
    st->export_seq = 1;
    apply_mesh_preset(st, 0);

    ag_scpy(st->status, "1-3:Labs | Tab:FG/BG  m:RGB/HSV  x:Swap  a:Auto-AA | q:Quit",
            (int)sizeof(st->status));
}

/* =========================================================================
 * Custom Color-Studio Widgets
 * ========================================================================= */

/* Draw a smooth colored gradient track slider with non-overlapping label & value.
 * track_mode: 0=linear c0..c1, 1=full Hue rainbow, 2=Sat(hue,val), 3=Val(hue,sat). */
static int vc_grad_slider(int x, int y, int w, int h, const char *label,
                          int *val, int vmin, int vmax,
                          int track_mode, unsigned c0, unsigned c1,
                          int hsv_h, int hsv_s, int hsv_v,
                          int focused, int is_pct,
                          int clicked, int mx, int my) {
    int lbl_w = 14;
    int num_w = is_pct ? 30 : 24;
    int tx = x + lbl_w;
    int tw = w - lbl_w - num_w - 6;
    if (tw < 20) tw = 20;
    int changed = 0;

    if (clicked && ag_hit(mx, my, tx - 2, y, tw + 4, h) && vmax > vmin) {
        int rel = ag_clamp(mx - (tx + 1), 0, ag_max(tw - 3, 1));
        int nv = vmin + (rel * (vmax - vmin) + (ag_max(tw - 3, 1) / 2)) / ag_max(tw - 3, 1);
        nv = ag_clamp(nv, vmin, vmax);
        if (nv != *val) {
            *val = nv;
            changed = 1;
        }
    }

    int v = ag_clamp(*val, vmin, vmax);
    /* Left label */
    ag_text(x + 2, y + (h - 7) / 2, label, focused ? AG_ACCENT : AG_MUTED);

    /* Gradient track bar */
    ag_frame(tx, y + 1, tw, h - 2, focused ? AG_ACCENT : AG_BORDER);
    int inner_w = tw - 2;
    int inner_h = h - 4;
    for (int i = 0; i < inner_w; ++i) {
        unsigned col;
        if (track_mode == 1) {
            int hh = (inner_w > 1) ? (i * 359) / (inner_w - 1) : 0;
            col = hsv_to_rgb(hh, 100, 100);
        } else if (track_mode == 2) {
            int ss = (inner_w > 1) ? (i * 100) / (inner_w - 1) : 0;
            col = hsv_to_rgb(hsv_h, ss, hsv_v);
        } else if (track_mode == 3) {
            int vv = (inner_w > 1) ? (i * 100) / (inner_w - 1) : 0;
            col = hsv_to_rgb(hsv_h, hsv_s, vv);
        } else {
            int a = (inner_w > 1) ? (i * 255) / (inner_w - 1) : 0;
            col = ag_blend(c0, c1, a);
        }
        ag_rect(tx + 1 + i, y + 2, 1, inner_h, col);
    }

    /* Double-contrast thumb marker */
    int pos = (vmax > vmin) ? ((v - vmin) * (inner_w - 1)) / (vmax - vmin) : 0;
    int kx = tx + 1 + ag_clamp(pos, 0, inner_w - 1);
    ag_rect(kx - 2, y, 5, h, 0x000000u);
    ag_rect(kx - 1, y + 1, 3, h - 2, 0xffffffu);

    /* Right numeric readout */
    char num[12];
    int p = 0;
    num[0] = 0;
    sb_uint_pad(num, &p, (int)sizeof(num), (unsigned long)v, 3, ' ');
    if (is_pct) sb_ch(num, &p, (int)sizeof(num), '%');
    ag_text(tx + tw + 5, y + (h - 7) / 2, num, AG_TEXT);

    return changed;
}

static void vc_pass_badge_card(int x, int y, int w, int h,
                               const char *title, const char *req, int pass) {
    unsigned accent = pass ? AG_OK : AG_DANGER;
    unsigned bg = ag_blend(AG_WELL, accent, 30);
    ag_panel(x, y, w, h, bg, accent);
    ag_rect(x + 1, y + 1, w - 2, 2, accent);

    int tw = ag_slen(title) * 6;
    ag_text(x + (w - tw) / 2, y + 6, title, AG_TEXT);

    /* Small Pass/Fail pill */
    const char *st = pass ? "PASS" : "FAIL";
    int pw = 36;
    int px = x + 6;
    int py = y + 18;
    ag_rect(px, py, pw, 12, accent);
    ag_text(px + 6, py + 3, st, pass ? 0x052e16u : 0xffffffu);

    /* Threshold requirement text */
    ag_text(px + pw + 5, py + 3, req, AG_MUTED);
}

/* =========================================================================
 * Lab 1: WCAG 2.1 Contrast Checker & Color Converter
 * ========================================================================= */

static int render_lab_wcag(VibeColorApp *st, int clicked, int mx, int my) {
    int dirty = 0;

    /* --- Left Column (x = 8..315, w = 308): Controls, Sliders, Swatches, Readouts --- */

    /* Target Selector & Mode Row (y = 50, h = 20) */
    if (ag_button(8, 50, 102, 20, "  Foreground", !st->edit_bg, AG_ACCENT, clicked, mx, my)) {
        st->edit_bg = 0;
        dirty = 1;
    }
    ag_rect(14, 55, 10, 10, st->fg);
    ag_frame(14, 55, 10, 10, 0xffffffu);

    if (ag_button(114, 50, 102, 20, "  Background", st->edit_bg, AG_ACCENT2, clicked, mx, my)) {
        st->edit_bg = 1;
        dirty = 1;
    }
    ag_rect(120, 55, 10, 10, st->bg);
    ag_frame(120, 55, 10, 10, 0xffffffu);

    if (ag_button(220, 50, 44, 20, "Swap", 0, AG_WARN, clicked, mx, my)) {
        unsigned tmp = st->fg;
        st->fg = st->bg;
        st->bg = tmp;
        sync_hsv_from_rgb(st, 0);
        sync_hsv_from_rgb(st, 1);
        ag_scpy(st->status, "Swapped Foreground and Background colors", (int)sizeof(st->status));
        dirty = 1;
    }

    if (ag_button(268, 50, 48, 20, st->hsv_mode ? "HSV" : "RGB", 1, AG_ACCENT, clicked, mx, my)) {
        st->hsv_mode ^= 1;
        ag_scpy(st->status, st->hsv_mode ? "Slider mode: HSV (Hue / Saturation / Value)"
                                         : "Slider mode: RGB (Red / Green / Blue)",
                (int)sizeof(st->status));
        dirty = 1;
    }

    /* Active Color Sliders Panel (x = 8, y = 74, w = 308, h = 114) */
    unsigned active_col = st->edit_bg ? st->bg : st->fg;
    ag_panel(8, 74, 308, 114, AG_PANEL, st->edit_bg ? AG_ACCENT2 : AG_ACCENT);

    char hex_buf[16];
    fmt_hex_rgb(hex_buf, (int)sizeof(hex_buf), active_col);
    ag_text(16, 80, st->edit_bg ? "EDIT BACKGROUND" : "EDIT FOREGROUND", AG_TEXT);
    ag_text(136, 80, hex_buf, AG_ACCENT);
    ag_rect(240, 78, 68, 12, active_col);
    ag_frame(240, 78, 68, 12, AG_BORDER2);

    if (!st->hsv_mode) {
        int r = rgb_r(active_col);
        int g = rgb_g(active_col);
        int b = rgb_b(active_col);
        if (vc_grad_slider(14, 98, 294, 22, "R", &r, 0, 255,
                           0, ag_rgb(0, g, b), ag_rgb(255, g, b), 0, 0, 0,
                           st->active_chan == 0, 0, clicked, mx, my)) {
            st->active_chan = 0;
            set_active_rgb(st, ag_rgb(r, g, b));
            dirty = 1;
        }
        if (vc_grad_slider(14, 126, 294, 22, "G", &g, 0, 255,
                           0, ag_rgb(r, 0, b), ag_rgb(r, 255, b), 0, 0, 0,
                           st->active_chan == 1, 0, clicked, mx, my)) {
            st->active_chan = 1;
            set_active_rgb(st, ag_rgb(r, g, b));
            dirty = 1;
        }
        if (vc_grad_slider(14, 154, 294, 22, "B", &b, 0, 255,
                           0, ag_rgb(r, g, 0), ag_rgb(r, g, 255), 0, 0, 0,
                           st->active_chan == 2, 0, clicked, mx, my)) {
            st->active_chan = 2;
            set_active_rgb(st, ag_rgb(r, g, b));
            dirty = 1;
        }
    } else {
        int *ph = st->edit_bg ? &st->bg_h : &st->fg_h;
        int *ps = st->edit_bg ? &st->bg_s : &st->fg_s;
        int *pv = st->edit_bg ? &st->bg_v : &st->fg_v;
        if (vc_grad_slider(14, 98, 294, 22, "H", ph, 0, 359,
                           1, 0, 0, *ph, *ps, *pv,
                           st->active_chan == 0, 0, clicked, mx, my)) {
            st->active_chan = 0;
            unsigned nc = hsv_to_rgb(*ph, *ps, *pv);
            if (st->edit_bg) st->bg = nc; else st->fg = nc;
            dirty = 1;
        }
        if (vc_grad_slider(14, 126, 294, 22, "S", ps, 0, 100,
                           2, 0, 0, *ph, *ps, *pv,
                           st->active_chan == 1, 1, clicked, mx, my)) {
            st->active_chan = 1;
            unsigned nc = hsv_to_rgb(*ph, *ps, *pv);
            if (st->edit_bg) st->bg = nc; else st->fg = nc;
            dirty = 1;
        }
        if (vc_grad_slider(14, 154, 294, 22, "V", pv, 0, 100,
                           3, 0, 0, *ph, *ps, *pv,
                           st->active_chan == 2, 1, clicked, mx, my)) {
            st->active_chan = 2;
            unsigned nc = hsv_to_rgb(*ph, *ps, *pv);
            if (st->edit_bg) st->bg = nc; else st->fg = nc;
            dirty = 1;
        }
    }

    /* 16 Quick Swatches Panel (x = 8, y = 192, w = 308, h = 76) */
    ag_panel(8, 192, 308, 76, AG_PANEL, AG_BORDER);
    ag_text(16, 198, "QUICK SWATCHES (16) - CLICK TO APPLY", AG_MUTED);
    for (int i = 0; i < QUICK_SWATCH_COUNT; ++i) {
        int col = i & 7;
        int row = i >> 3;
        int sx = 20 + col * 36;
        int sy = 212 + row * 25;
        int sw = 32, sh = 20;
        unsigned sc = QUICK_SWATCHES[i];
        int is_sel = (sc == active_col);
        ag_rect(sx, sy, sw, sh, sc);
        ag_frame(sx, sy, sw, sh, is_sel ? 0xffffffu : AG_BORDER);
        if (is_sel) ag_frame(sx + 1, sy + 1, sw - 2, sh - 2, 0x000000u);
        /* Tiny FG/BG corner indicators */
        if (sc == st->fg) ag_rect(sx + 2, sy + 2, 4, 4, AG_ACCENT);
        if (sc == st->bg) ag_rect(sx + sw - 6, sy + sh - 6, 4, 4, AG_ACCENT2);
        if (clicked && ag_hit(mx, my, sx, sy, sw, sh)) {
            set_active_rgb(st, sc);
            char shx[16];
            fmt_hex_rgb(shx, (int)sizeof(shx), sc);
            int p = 0;
            st->status[0] = 0;
            sb_str(st->status, &p, (int)sizeof(st->status), st->edit_bg ? "BG set to " : "FG set to ");
            sb_str(st->status, &p, (int)sizeof(st->status), shx);
            dirty = 1;
        }
    }

    /* Color Space Readouts Panel (x = 8, y = 272, w = 308, h = 66) */
    active_col = st->edit_bg ? st->bg : st->fg;
    ag_panel(8, 272, 308, 66, AG_WELL, AG_BORDER);

    int ah = 0, as = 0, av = 0;
    rgb_to_hsv(active_col, &ah, &as, &av, st->edit_bg ? st->bg_h : st->fg_h);
    int cc = 0, cm = 0, cy = 0, ck = 0;
    rgb_to_cmyk(active_col, &cc, &cm, &cy, &ck);
    unsigned r565 = rgb_to_rgb565(active_col);
    unsigned alum = wcag_luminance(active_col);

    char line[64];
    int p;

    /* Line 1: HEX + RGB565 + Relative Luminance */
    p = 0; line[0] = 0;
    sb_str(line, &p, (int)sizeof(line), "HEX ");
    sb_ch(line, &p, (int)sizeof(line), '#');
    sb_hex(line, &p, (int)sizeof(line), active_col, 6);
    sb_str(line, &p, (int)sizeof(line), "   RGB565 0x");
    sb_hex(line, &p, (int)sizeof(line), r565, 4);
    sb_str(line, &p, (int)sizeof(line), "   L=");
    {
        char lbuf[12];
        fmt_lum_01(lbuf, (int)sizeof(lbuf), alum);
        sb_str(line, &p, (int)sizeof(line), lbuf);
    }
    ag_text(16, 279, line, AG_ACCENT);

    /* Line 2: RGB + HSV */
    p = 0; line[0] = 0;
    sb_str(line, &p, (int)sizeof(line), "RGB (");
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)rgb_r(active_col), 3, ' ');
    sb_ch(line, &p, (int)sizeof(line), ',');
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)rgb_g(active_col), 3, ' ');
    sb_ch(line, &p, (int)sizeof(line), ',');
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)rgb_b(active_col), 3, ' ');
    sb_str(line, &p, (int)sizeof(line), ")  HSV (");
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)ah, 3, ' ');
    sb_ch(line, &p, (int)sizeof(line), ',');
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)as, 3, ' ');
    sb_str(line, &p, (int)sizeof(line), "%,");
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)av, 3, ' ');
    sb_str(line, &p, (int)sizeof(line), "%)");
    ag_text(16, 294, line, AG_TEXT);

    /* Line 3: CMYK */
    p = 0; line[0] = 0;
    sb_str(line, &p, (int)sizeof(line), "CMYK  C:");
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)cc, 3, ' ');
    sb_str(line, &p, (int)sizeof(line), "%  M:");
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)cm, 3, ' ');
    sb_str(line, &p, (int)sizeof(line), "%  Y:");
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)cy, 3, ' ');
    sb_str(line, &p, (int)sizeof(line), "%  K:");
    sb_uint_pad(line, &p, (int)sizeof(line), (unsigned long)ck, 3, ' ');
    sb_ch(line, &p, (int)sizeof(line), '%');
    ag_text(16, 309, line, AG_TEXT);

    /* Line 4: Active FG / BG pair summary */
    {
        char fgx[12], bgx[12];
        fmt_hex_rgb(fgx, (int)sizeof(fgx), st->fg);
        fmt_hex_rgb(bgx, (int)sizeof(bgx), st->bg);
        ag_rect(16, 324, 8, 8, st->fg);
        ag_frame(16, 324, 8, 8, AG_BORDER2);
        ag_text(28, 324, "FG", AG_MUTED);
        ag_text(44, 324, fgx, AG_TEXT);
        ag_rect(164, 324, 8, 8, st->bg);
        ag_frame(164, 324, 8, 8, AG_BORDER2);
        ag_text(176, 324, "BG", AG_MUTED);
        ag_text(192, 324, bgx, AG_TEXT);
    }

    /* --- Right Column (x = 324..631, w = 308): WCAG Score, Badges & UI Preview --- */
    unsigned cr_x100 = wcag_contrast_x100(st->fg, st->bg);
    int pass_aaa = wcag_pass_aaa_normal(st->fg, st->bg);
    int pass_aa  = wcag_pass_aa_normal(st->fg, st->bg);
    int pass_aal = wcag_pass_aa_large(st->fg, st->bg);
    unsigned fg_lum = wcag_luminance(st->fg);
    unsigned bg_lum = wcag_luminance(st->bg);

    unsigned grade_col = pass_aaa ? AG_OK : (pass_aa ? AG_ACCENT : (pass_aal ? AG_WARN : AG_DANGER));
    const char *grade_txt = pass_aaa ? "AAA EXCELLENT"
                          : (pass_aa ? "AA ACCESSIBLE"
                          : (pass_aal ? "AA LARGE ONLY" : "FAILS WCAG"));

    /* WCAG Hero Panel (x = 324, y = 50, w = 308, h = 112) */
    ag_panel(324, 50, 308, 112, AG_PANEL, grade_col);
    ag_text(334, 57, "WCAG 2.1 CONTRAST RATIO", AG_MUTED);

    if (ag_button(562, 53, 64, 15, "Auto-AA", 0, AG_OK, clicked, mx, my)) {
        if (pass_aa) {
            ag_scpy(st->status, "FG/BG pair already passes WCAG AA Normal (>= 4.5:1)",
                    (int)sizeof(st->status));
        } else {
            st->fg = wcag_auto_fix_aa(st->fg, st->bg);
            sync_hsv_from_rgb(st, 0);
            ag_scpy(st->status, "Auto-AA adjusted Foreground minimally to pass >= 4.5:1",
                    (int)sizeof(st->status));
        }
        dirty = 1;
    }

    /* Large Contrast Ratio readout */
    char cr_str[16];
    fmt_contrast_ratio(cr_str, (int)sizeof(cr_str), cr_x100);
    ag_text_s(334, 76, cr_str, grade_col, 3);

    /* Right side of Hero: Rating + FG/BG Luminance bars */
    ag_text(478, 72, grade_txt, grade_col);
    {
        char fgl[12], bgl[12];
        fmt_lum_01(fgl, (int)sizeof(fgl), fg_lum);
        fmt_lum_01(bgl, (int)sizeof(bgl), bg_lum);

        p = 0; line[0] = 0;
        sb_str(line, &p, (int)sizeof(line), "FG L:");
        sb_str(line, &p, (int)sizeof(line), fgl);
        ag_text(478, 86, line, AG_MUTED);
        ag_panel(544, 87, 80, 6, AG_WELL, AG_BORDER);
        ag_rect(545, 88, (int)((fg_lum * 78u) / 1000000u), 4, AG_ACCENT);

        p = 0; line[0] = 0;
        sb_str(line, &p, (int)sizeof(line), "BG L:");
        sb_str(line, &p, (int)sizeof(line), bgl);
        ag_text(478, 99, line, AG_MUTED);
        ag_panel(544, 100, 80, 6, AG_WELL, AG_BORDER);
        ag_rect(545, 101, (int)((bg_lum * 78u) / 1000000u), 4, AG_ACCENT2);
    }

    /* 3 WCAG Compliance Pass/Fail Badge Cards (y = 118, h = 36) */
    vc_pass_badge_card(331, 118, 94, 36, "AAA Normal", "7.0:1", pass_aaa);
    vc_pass_badge_card(431, 118, 94, 36, "AA Normal",  "4.5:1", pass_aa);
    vc_pass_badge_card(531, 118, 94, 36, "AA Large",   "3.0:1", pass_aal);

    /* Live Sample UI Card Preview (x = 324, y = 166, w = 308, h = 172) */
    ag_panel(324, 166, 308, 172, AG_PANEL, AG_BORDER);
    ag_text(334, 172, "LIVE SAMPLE UI CARD PREVIEW", AG_MUTED);

    /* Inner card using actual live BG & FG colors */
    unsigned card_bd = ag_blend(st->bg, st->fg, 96);
    unsigned card_subtle = ag_blend(st->bg, st->fg, 36);
    ag_panel(334, 185, 288, 145, st->bg, card_bd);

    /* Large heading (tests AA Large 18pt+ readability) */
    ag_text_s(346, 194, "Accessible UI", st->fg, 2);
    /* Normal body text (tests AA/AAA Normal copy) */
    ag_text(346, 216, "Normal body text needs >= 4.5:1 for AA", st->fg);
    ag_text(346, 228, "and >= 7.0:1 for AAA reading comfort.", st->fg);

    /* Primary solid CTA button (inverted FG/BG) */
    ag_rect(346, 244, 118, 22, st->fg);
    ag_text(363, 252, "Primary Action", st->bg);

    /* Secondary outline button */
    ag_panel(472, 244, 138, 22, card_subtle, st->fg);
    ag_text(502, 252, "Secondary Btn", st->fg);

    /* Sample input field + live status badge */
    ag_panel(346, 274, 174, 20, card_subtle, card_bd);
    ag_text(354, 281, "design@vibeos.org", st->fg);

    ag_panel(528, 274, 82, 20, st->fg, st->fg);
    ag_fill_circle(538, 284, 3, st->bg);
    ag_text(546, 281, "Verified", st->bg);

    /* Footer caption divider + metadata line */
    ag_rect(346, 302, 264, 1, card_bd);
    ag_text(346, 311, "Caption & icon legibility  |  100% live", st->fg);

    return dirty;
}

/* =========================================================================
 * Lab 2: Color-Blindness Vision Simulator (Live Side-by-Side Test Chart)
 * ========================================================================= */

static void draw_color_wheel(int cx, int cy, int radius) {
    int r2 = radius * radius;
    for (int dy = -radius; dy <= radius; ++dy) {
        int py = cy + dy;
        if ((unsigned)py >= (unsigned)AG_H) continue;
        unsigned *row = ag_fb + py * AG_W;
        for (int dx = -radius; dx <= radius; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 > r2) continue;
            int px = cx + dx;
            if ((unsigned)px >= (unsigned)AG_W) continue;
            int dist = (int)ag_isqrt((unsigned)d2);
            int sat = (dist * 100) / radius;
            int deg = vc_atan2_deg(dy, dx);
            row[px] = hsv_to_rgb(deg, sat, 100);
        }
    }
    ag_circle(cx, cy, radius, AG_BORDER2);
}

/* Rich multi-element color test chart drawn into [vx, vy, vw=296, vh=190] */
static void draw_vision_test_chart(int vx, int vy, int vw, int vh, unsigned user_fg, unsigned user_bg) {
    ag_panel(vx, vy, vw, vh, 0x111622u, AG_BORDER);

    /* 1. Continuous 360-deg HSV Color Wheel (top-left) */
    draw_color_wheel(vx + 52, vy + 52, 42);
    ag_text(vx + 18, vy + 98, "HSV WHEEL", AG_MUTED);

    /* 2. Traffic Light & Semantic Status Badges (top-right) */
    ag_panel(vx + 104, vy + 8, 26, 62, 0x090c12u, AG_BORDER2);
    ag_fill_circle(vx + 117, vy + 20, 7, 0xef4444u); /* Red stop */
    ag_fill_circle(vx + 117, vy + 39, 7, 0xfacc15u); /* Yellow caution */
    ag_fill_circle(vx + 117, vy + 58, 7, 0x22c55eu); /* Green go */

    /* 4 Semantic traffic badges */
    struct { const char *lbl; unsigned bg; unsigned fg; } badges[4] = {
        { "STOP / ERR",  0xef4444u, 0xffffffu },
        { "WARN / HOLD", 0xf59e0bu, 0x111827u },
        { "PASS / OK",   0x22c55eu, 0x052e16u },
        { "INFO / SYNC", 0x3b82f6u, 0xffffffu }
    };
    for (int i = 0; i < 4; ++i) {
        int bx = vx + 136 + (i & 1) * 78;
        int by = vy + 8 + (i >> 1) * 32;
        ag_rect(bx, by, 74, 26, badges[i].bg);
        ag_frame(bx, by, 74, 26, 0xffffffu);
        ag_text(bx + 5, by + 10, badges[i].lbl, badges[i].fg);
    }

    /* 3. UI Buttons Row + Lab 1 User Pair Sample (middle-right) */
    ag_rect(vx + 104, vy + 76, 44, 18, 0xdc2626u);
    ag_text(vx + 108, vy + 82, "Delete", 0xffffffu);

    ag_rect(vx + 152, vy + 76, 44, 18, 0x16a34au);
    ag_text(vx + 156, vy + 82, "Deploy", 0xffffffu);

    ag_rect(vx + 200, vy + 76, 44, 18, 0x9333eau);
    ag_text(vx + 204, vy + 82, "Branch", 0xffffffu);

    ag_rect(vx + 248, vy + 76, 40, 18, 0xea580cu);
    ag_text(vx + 253, vy + 82, "Alert", 0xffffffu);

    /* Lab 1 FG/BG live preview swatch inside the vision chart */
    ag_panel(vx + 104, vy + 100, 184, 24, user_bg, ag_blend(user_bg, user_fg, 110));
    ag_text(vx + 112, vy + 109, "Lab 1 Pair: AaBb 123", user_fg);
    ag_rect(vx + 266, vy + 105, 14, 14, user_fg);

    /* 4. Ishihara-style Red/Green Confusion Plate (bottom-left: digit "8") */
    ag_panel(vx + 8, vy + 110, 90, 42, 0x0d121cu, AG_BORDER);
    {
        /* 7x5 pixel pattern for "42" in red/orange dots over green/olive dots */
        static const unsigned char pat[5][13] = {
            { 0,1,0,0,1,0,0,0,1,1,1,0,0 },
            { 0,1,0,0,1,0,0,0,0,0,1,0,0 },
            { 0,1,1,1,1,0,0,0,1,1,1,0,0 },
            { 0,0,0,0,1,0,0,0,1,0,0,0,0 },
            { 0,0,0,0,1,0,0,0,1,1,1,0,0 }
        };
        static const unsigned bg_dots[4] = { 0x65a30du, 0x84cc16u, 0x4d7c0fu, 0x8ca832u };
        static const unsigned fg_dots[4] = { 0xdc2626u, 0xef4444u, 0xea580cu, 0xf97316u };
        for (int gy = 0; gy < 5; ++gy) {
            for (int gx = 0; gx < 13; ++gx) {
                int cx = vx + 15 + gx * 6;
                int cy = vy + 117 + gy * 7;
                int h = (gx * 7 + gy * 13) & 3;
                unsigned dc = pat[gy][gx] ? fg_dots[h] : bg_dots[h];
                ag_fill_circle(cx, cy, 2, dc);
            }
        }
    }

    /* 5. Chart Legend + Confusion Pairs Bar (middle-bottom-right) */
    {
        static const unsigned pairs[6][2] = {
            { 0xef4444u, 0x22c55eu }, /* Red vs Green */
            { 0xdc2626u, 0x92400eu }, /* Crimson vs Brown */
            { 0x3b82f6u, 0x9333eau }, /* Blue vs Purple */
            { 0x06b6d4u, 0xec4899u }, /* Cyan vs Pink */
            { 0xfacc15u, 0xa3e635u }, /* Yellow vs Lime */
            { 0xf97316u, 0x16a34au }  /* Orange vs Emerald */
        };
        for (int i = 0; i < 6; ++i) {
            int px = vx + 104 + i * 31;
            ag_rect(px, vy + 130, 14, 22, pairs[i][0]);
            ag_rect(px + 14, vy + 130, 14, 22, pairs[i][1]);
            ag_frame(px, vy + 130, 28, 22, AG_BORDER);
        }
    }

    /* 6. Full Continuous Spectrum Bar + 8 Primary Patches (bottom full width) */
    int sx = vx + 8, sy = vy + 158, sw = vw - 16;
    for (int i = 0; i < sw; ++i) {
        int hue = (i * 359) / ag_max(sw - 1, 1);
        ag_rect(sx + i, sy, 1, 13, hsv_to_rgb(hue, 100, 100));
    }
    ag_frame(sx, sy, sw, 13, AG_BORDER2);

    static const unsigned prim[8] = {
        0xff0000u, 0xff8000u, 0xffff00u, 0x00ff00u,
        0x00ffffu, 0x0000ffu, 0x8000ffu, 0xff00ffu
    };
    int pw = sw / 8;
    for (int i = 0; i < 8; ++i) {
        ag_rect(sx + i * pw, sy + 15, pw - 1, 10, prim[i]);
    }
}

static int render_lab_vision(VibeColorApp *st, int clicked, int mx, int my) {
    int dirty = 0;

    /* Top Control Strip (x = 8, y = 50, w = 624, h = 28) */
    ag_panel(8, 50, 624, 28, AG_PANEL, AG_BORDER);

    static const int btn_w[CB_COUNT] = { 68, 92, 104, 92, 108 };
    int bx = 14;
    for (int i = 0; i < CB_COUNT; ++i) {
        unsigned acc = (i == CB_NORMAL) ? AG_OK : (i == CB_ACHROM ? AG_MUTED : AG_ACCENT);
        if (ag_button(bx, 54, btn_w[i], 20, CB_NAMES[i], st->cb_mode == i, acc, clicked, mx, my)) {
            st->cb_mode = i;
            int p = 0;
            st->status[0] = 0;
            sb_str(st->status, &p, (int)sizeof(st->status), "Vision mode: ");
            sb_str(st->status, &p, (int)sizeof(st->status), CB_NAMES[i]);
            dirty = 1;
        }
        bx += btn_w[i] + 4;
    }

    /* Severity Slider (x = 498, y = 54, w = 128, h = 20) */
    if (ag_slider(498, 54, 128, 20, "Sev%", &st->cb_severity, 0, 100, clicked, mx, my)) {
        dirty = 1;
    }

    /* Build effective 3x3 integer matrix */
    int mat[3][3];
    cb_build_matrix(st->cb_mode, st->cb_severity, mat);

    /* Side-by-Side Viewports (y = 82..293, h = 212) */
    const int chart_w = 296;
    const int chart_h = 190;
    const int lx = 14, ly = 98;
    const int rx = 330, ry = 98;

    /* Left: Normal Vision Reference */
    ag_panel(8, 82, 308, 212, AG_PANEL, AG_OK);
    ag_text(16, 87, "ORIGINAL (NORMAL TRICHROMAT)", AG_OK);
    draw_vision_test_chart(lx, ly, chart_w, chart_h, st->fg, st->bg);

    /* Right: Live Simulated Vision */
    unsigned sim_acc = (st->cb_mode == CB_NORMAL) ? AG_OK : AG_ACCENT;
    ag_panel(324, 82, 308, 212, AG_PANEL, sim_acc);
    {
        char hdr[48];
        int p = 0;
        hdr[0] = 0;
        sb_str(hdr, &p, (int)sizeof(hdr), "SIMULATED: ");
        sb_str(hdr, &p, (int)sizeof(hdr), CB_NAMES[st->cb_mode]);
        sb_str(hdr, &p, (int)sizeof(hdr), " (");
        sb_uint(hdr, &p, (int)sizeof(hdr), (unsigned long)st->cb_severity);
        sb_str(hdr, &p, (int)sizeof(hdr), "%)");
        ag_text(332, 87, hdr, sim_acc);
    }

    /* Pixel-by-pixel authentic linear-sRGB 3x3 matrix simulation from Left -> Right */
    if (ag_fb) {
        int is_identity = (st->cb_mode == CB_NORMAL || st->cb_severity == 0);
        for (int dy = 0; dy < chart_h; ++dy) {
            unsigned *src_row = ag_fb + (ly + dy) * AG_W + lx;
            unsigned *dst_row = ag_fb + (ry + dy) * AG_W + rx;
            if (is_identity) {
                for (int dx = 0; dx < chart_w; ++dx) dst_row[dx] = src_row[dx];
            } else {
                for (int dx = 0; dx < chart_w; ++dx) {
                    dst_row[dx] = cb_apply_matrix(src_row[dx], mat);
                }
            }
        }
    }

    /* Bottom Science Info & 3x3 Linear-RGB Matrix Panel (x = 8, y = 298, w = 624, h = 40) */
    ag_panel(8, 298, 624, 40, AG_WELL, AG_BORDER);
    ag_text(16, 304, "BRETTEL / VIENOT LINEAR-RGB MODEL", AG_ACCENT);
    ag_text_clip(16, 318, 376, CB_DESC[st->cb_mode], AG_TEXT);

    /* Live 3x3 matrix readout on right side */
    static const char *const row_lbl[3] = { "R'=[", "G'=[", "B'=[" };
    for (int r = 0; r < 3; ++r) {
        char mbuf[48];
        int p = 0;
        mbuf[0] = 0;
        sb_str(mbuf, &p, (int)sizeof(mbuf), row_lbl[r]);
        sb_mat_coeff(mbuf, &p, (int)sizeof(mbuf), mat[r][0]);
        sb_ch(mbuf, &p, (int)sizeof(mbuf), ' ');
        sb_mat_coeff(mbuf, &p, (int)sizeof(mbuf), mat[r][1]);
        sb_ch(mbuf, &p, (int)sizeof(mbuf), ' ');
        sb_mat_coeff(mbuf, &p, (int)sizeof(mbuf), mat[r][2]);
        sb_str(mbuf, &p, (int)sizeof(mbuf), " ]");
        ag_text(404, 303 + r * 11, mbuf, AG_MUTED);
    }

    return dirty;
}

/* =========================================================================
 * Lab 3: 4-Corner Gradient Mesh Studio (Bilinear + Bayer 8x8 + BMP Export)
 * ========================================================================= */

static void export_mesh_interactive(VibeColorApp *st) {
    char path[64];
    long rc = export_mesh_bmp("/home/user/mesh.bmp", st->corners, st->mesh_dither);
    if (rc == (long)MESH_BMP_BYTES) {
        ag_scpy(st->status, "Exported clean 160x100 BMP -> /home/user/mesh.bmp",
                (int)sizeof(st->status));
        return;
    }
    if (rc == -VIBE_EEXIST) {
        /* Try numbered fallback so repeated exports in one session succeed cleanly */
        for (int attempt = 0; attempt < 99; ++attempt) {
            st->export_seq++;
            int p = 0;
            path[0] = 0;
            sb_str(path, &p, (int)sizeof(path), "/home/user/mesh");
            sb_uint(path, &p, (int)sizeof(path), (unsigned long)st->export_seq);
            sb_str(path, &p, (int)sizeof(path), ".bmp");
            rc = export_mesh_bmp(path, st->corners, st->mesh_dither);
            if (rc == (long)MESH_BMP_BYTES) {
                int sp = 0;
                st->status[0] = 0;
                sb_str(st->status, &sp, (int)sizeof(st->status), "Exported 160x100 BMP -> ");
                sb_str(st->status, &sp, (int)sizeof(st->status), path);
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    int sp = 0;
    st->status[0] = 0;
    sb_str(st->status, &sp, (int)sizeof(st->status), "Export BMP failed (err ");
    sb_uint(st->status, &sp, (int)sizeof(st->status), (unsigned long)(rc < 0 ? -rc : rc));
    sb_ch(st->status, &sp, (int)sizeof(st->status), ')');
}

static int render_lab_mesh(VibeColorApp *st, int clicked, int mx, int my) {
    int dirty = 0;

    /* Main 4-Corner Gradient Mesh Viewport (x = 8, y = 50, w = 416, h = 260) */
    const int vx = 9, vy = 51, vw = 414, vh = 258;
    ag_frame(8, 50, 416, 260, AG_BORDER2);
    render_mesh_rect(vx, vy, vw, vh, st->corners, st->mesh_dither);

    /* 4 Interactive Corner Handles overlaid on viewport corners */
    const int hx[4] = { vx + 16, vx + vw - 16, vx + 16, vx + vw - 16 };
    const int hy[4] = { vy + 16, vy + 16,      vy + vh - 16, vy + vh - 16 };
    for (int i = 0; i < 4; ++i) {
        int sel = (st->sel_corner == i);
        ag_fill_circle(hx[i], hy[i], sel ? 11 : 9, 0x000000u);
        ag_fill_circle(hx[i], hy[i], sel ? 9 : 7, sel ? 0xffffffu : AG_BORDER2);
        ag_fill_circle(hx[i], hy[i], sel ? 7 : 5, st->corners[i]);
        /* Corner tag pill beside handle */
        int lx = (i & 1) ? (hx[i] - 32) : (hx[i] + 14);
        int ly = hy[i] - 5;
        ag_rect_a(lx - 2, ly - 2, 16, 11, 0x0b0f17u, 190);
        ag_text(lx, ly, CORNER_LABELS[i], sel ? AG_ACCENT : 0xffffffu);

        if (clicked && ag_hit(mx, my, hx[i] - 18, hy[i] - 18, 36, 36)) {
            st->sel_corner = i;
            dirty = 1;
        }
    }

    /* Bottom Preset & Rotate Bar (x = 8, y = 314, w = 416, h = 24) */
    int px = 8;
    static const int pw[MESH_PRESET_COUNT] = { 64, 64, 60, 60, 64 };
    for (int i = 0; i < MESH_PRESET_COUNT; ++i) {
        if (ag_button(px, 315, pw[i], 22, MESH_PRESETS[i].name,
                      st->preset_idx == i, AG_ACCENT, clicked, mx, my)) {
            apply_mesh_preset(st, i);
            dirty = 1;
        }
        px += pw[i] + 4;
    }
    if (ag_button(342, 315, 82, 22, "Rotate [r]", 0, AG_ACCENT2, clicked, mx, my)) {
        unsigned tmp = st->corners[0];
        st->corners[0] = st->corners[2];
        st->corners[2] = st->corners[3];
        st->corners[3] = st->corners[1];
        st->corners[1] = tmp;
        st->preset_idx = -1;
        ag_scpy(st->status, "Rotated 4 mesh corners clockwise", (int)sizeof(st->status));
        dirty = 1;
    }

    /* --- Right Inspector Sidebar (x = 432..631, w = 200, y = 50..337) --- */

    /* 1. 4 Corner Swatches Selector (y = 50, h = 76) */
    ag_panel(432, 50, 200, 76, AG_PANEL, AG_BORDER);
    ag_text(440, 56, "4 CORNERS (CLICK TO EDIT)", AG_MUTED);
    for (int i = 0; i < 4; ++i) {
        int cx = 440 + (i & 1) * 94;
        int cy = 70 + (i >> 1) * 26;
        int sel = (st->sel_corner == i);
        unsigned bg = sel ? ag_blend(AG_PANEL2, AG_ACCENT, 70) : AG_WELL;
        ag_panel(cx, cy, 90, 22, bg, sel ? AG_ACCENT : AG_BORDER);
        ag_rect(cx + 4, cy + 4, 14, 14, st->corners[i]);
        ag_frame(cx + 4, cy + 4, 14, 14, 0xffffffu);
        char ctxt[14];
        int p = 0;
        ctxt[0] = 0;
        sb_str(ctxt, &p, (int)sizeof(ctxt), CORNER_LABELS[i]);
        sb_ch(ctxt, &p, (int)sizeof(ctxt), ' ');
        sb_hex(ctxt, &p, (int)sizeof(ctxt), st->corners[i], 6);
        ag_text(cx + 22, cy + 7, ctxt, sel ? 0xffffffu : AG_TEXT);
        if (clicked && ag_hit(mx, my, cx, cy, 90, 22)) {
            st->sel_corner = i;
            dirty = 1;
        }
    }

    /* 2. Selected Corner RGB Sliders (y = 130, h = 92) */
    unsigned sc = st->corners[st->sel_corner];
    int cr = rgb_r(sc), cg = rgb_g(sc), cb = rgb_b(sc);
    ag_panel(432, 130, 200, 92, AG_PANEL, AG_ACCENT);
    {
        char shdr[32];
        int p = 0;
        shdr[0] = 0;
        sb_str(shdr, &p, (int)sizeof(shdr), "CORNER ");
        sb_str(shdr, &p, (int)sizeof(shdr), CORNER_LABELS[st->sel_corner]);
        sb_str(shdr, &p, (int)sizeof(shdr), "  #");
        sb_hex(shdr, &p, (int)sizeof(shdr), sc, 6);
        ag_text(440, 136, shdr, AG_TEXT);
        ag_rect(592, 134, 32, 11, sc);
        ag_frame(592, 134, 32, 11, 0xffffffu);
    }

    if (vc_grad_slider(438, 151, 188, 20, "R", &cr, 0, 255,
                       0, ag_rgb(0, cg, cb), ag_rgb(255, cg, cb), 0, 0, 0,
                       st->mesh_chan == 0, 0, clicked, mx, my)) {
        st->mesh_chan = 0;
        st->corners[st->sel_corner] = ag_rgb(cr, cg, cb);
        st->preset_idx = -1;
        dirty = 1;
    }
    if (vc_grad_slider(438, 174, 188, 20, "G", &cg, 0, 255,
                       0, ag_rgb(cr, 0, cb), ag_rgb(cr, 255, cb), 0, 0, 0,
                       st->mesh_chan == 1, 0, clicked, mx, my)) {
        st->mesh_chan = 1;
        st->corners[st->sel_corner] = ag_rgb(cr, cg, cb);
        st->preset_idx = -1;
        dirty = 1;
    }
    if (vc_grad_slider(438, 197, 188, 20, "B", &cb, 0, 255,
                       0, ag_rgb(cr, cg, 0), ag_rgb(cr, cg, 255), 0, 0, 0,
                       st->mesh_chan == 2, 0, clicked, mx, my)) {
        st->mesh_chan = 2;
        st->corners[st->sel_corner] = ag_rgb(cr, cg, cb);
        st->preset_idx = -1;
        dirty = 1;
    }

    /* 3. Quick Swatches Palette for Corner (y = 226, h = 50) */
    ag_panel(432, 226, 200, 50, AG_PANEL, AG_BORDER);
    for (int i = 0; i < QUICK_SWATCH_COUNT; ++i) {
        int col = i & 7;
        int row = i >> 3;
        int sx = 442 + col * 23;
        int sy = 232 + row * 20;
        unsigned swc = QUICK_SWATCHES[i];
        int is_sel = (swc == st->corners[st->sel_corner]);
        ag_rect(sx, sy, 19, 16, swc);
        ag_frame(sx, sy, 19, 16, is_sel ? 0xffffffu : AG_BORDER);
        if (clicked && ag_hit(mx, my, sx, sy, 19, 16)) {
            st->corners[st->sel_corner] = swc;
            st->preset_idx = -1;
            dirty = 1;
        }
    }

    /* 4. Bayer Dither Toggle & Export Wallpaper BMP Panel (y = 280, h = 58) */
    ag_panel(432, 280, 200, 58, AG_PANEL, AG_BORDER);
    if (ag_button(440, 286, 184, 20,
                  st->mesh_dither ? "Bayer 8x8 Dither: ON" : "Bayer 8x8 Dither: OFF",
                  st->mesh_dither, AG_ACCENT2, clicked, mx, my)) {
        st->mesh_dither ^= 1;
        ag_scpy(st->status, st->mesh_dither ? "Smooth Bayer 8x8 ordered dithering enabled"
                                            : "Bayer dithering disabled (raw bilinear)",
                (int)sizeof(st->status));
        dirty = 1;
    }
    if (ag_button(440, 310, 184, 22, "Export Mesh BMP [s]", 1, AG_OK, clicked, mx, my)) {
        export_mesh_interactive(st);
        dirty = 1;
    }

    return dirty;
}

/* =========================================================================
 * Main Studio Chrome & Dispatch
 * ========================================================================= */

static int render_app(VibeColorApp *st, int clicked, int mx, int my, int *quit) {
    int dirty = 0;
    ag_clear(AG_BG);

    /* Top Studio Titlebar with live context badge */
    char top_badge[32];
    int p = 0;
    top_badge[0] = 0;
    if (st->lab == LAB_WCAG) {
        char cr[12];
        fmt_contrast_ratio(cr, (int)sizeof(cr), wcag_contrast_x100(st->fg, st->bg));
        sb_str(top_badge, &p, (int)sizeof(top_badge), "WCAG ");
        sb_str(top_badge, &p, (int)sizeof(top_badge), cr);
    } else if (st->lab == LAB_VISION) {
        sb_str(top_badge, &p, (int)sizeof(top_badge), CB_NAMES[st->cb_mode]);
    } else {
        sb_str(top_badge, &p, (int)sizeof(top_badge),
               st->preset_idx >= 0 ? MESH_PRESETS[st->preset_idx].name : "Custom Mesh");
        sb_str(top_badge, &p, (int)sizeof(top_badge), st->mesh_dither ? " | BAYER" : " | RAW");
    }
    ag_topbar("VibeColor", "Color Science & Accessibility Studio", top_badge);

    /* Sub-toolbar with 3 Lab Tabs + Quit */
    ag_rect(0, 24, AG_W, 22, 0x131926u);
    ag_rect(0, 45, AG_W, 1, AG_BORDER);

    if (ag_button(8, 26, 186, 17, "1: WCAG & Converter",
                  st->lab == LAB_WCAG, AG_ACCENT, clicked, mx, my)) {
        st->lab = LAB_WCAG;
        ag_scpy(st->status, "Lab 1: WCAG 2.1 Contrast & Color Converter | Tab:FG/BG m:RGB/HSV a:Auto-AA",
                (int)sizeof(st->status));
        dirty = 1;
    }
    if (ag_button(198, 26, 188, 17, "2: Vision Simulator",
                  st->lab == LAB_VISION, AG_ACCENT2, clicked, mx, my)) {
        st->lab = LAB_VISION;
        ag_scpy(st->status, "Lab 2: Brettel/Vienot Color-Blindness Simulator | n/p/d/t/a:Mode -/+:Sev",
                (int)sizeof(st->status));
        dirty = 1;
    }
    if (ag_button(390, 26, 182, 17, "3: Gradient Mesh",
                  st->lab == LAB_MESH, AG_OK, clicked, mx, my)) {
        st->lab = LAB_MESH;
        ag_scpy(st->status, "Lab 3: 4-Corner Gradient Mesh | p:Preset r:Rotate b:Dither s:Export BMP",
                (int)sizeof(st->status));
        dirty = 1;
    }
    if (ag_button(576, 26, 56, 17, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        *quit = 1;
        return 1;
    }

    /* Render active Lab */
    if (st->lab == LAB_WCAG) {
        if (render_lab_wcag(st, clicked, mx, my)) dirty = 1;
    } else if (st->lab == LAB_VISION) {
        if (render_lab_vision(st, clicked, mx, my)) dirty = 1;
    } else {
        if (render_lab_mesh(st, clicked, mx, my)) dirty = 1;
    }

    /* Status bar */
    const char *right_hint = (st->lab == LAB_MESH) ? "s:Export /home/user/mesh.bmp | q:Quit"
                                                   : "1-3:Labs | q/Esc:Quit";
    ag_statusbar(st->status, right_hint);
    return dirty;
}

/* =========================================================================
 * CLI Help & Comprehensive Self-Test (--help, --self-test)
 * ========================================================================= */

static void print_usage(void) {
    vibe_print("VibeColor - Pro Color Science, WCAG 2.1, Vision Simulator & Mesh Studio\n\n");
    vibe_print("Usage:\n");
    vibe_print("  vibecolor              Launch interactive 640x360 Color Science Studio\n");
    vibe_print("  vibecolor --self-test  Verify WCAG 2.1, vision matrices & export test BMP\n");
    vibe_print("  vibecolor --help       Show this help text\n\n");
    vibe_print("Labs & Controls:\n");
    vibe_print("  1 / 2 / 3              Switch Lab: WCAG Contrast / Vision Sim / Gradient Mesh\n");
    vibe_print("  Lab 1: Tab=FG/BG  m=RGB/HSV  x=Swap  a=Auto-AA  c=Chan  [/]=Adjust\n");
    vibe_print("  Lab 2: n=Normal p=Protan d=Deutan t=Tritan a=Achrom  -/+=Severity\n");
    vibe_print("  Lab 3: Tab=Corner p=Preset r=Rotate b=Bayer Dither  s=Export /home/user/mesh.bmp\n");
    vibe_print("  q / Esc                Quit cleanly\n");
}

static int alloc_offscreen_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

static unsigned fb_checksum(int x0, int y0, int w, int h) {
    unsigned hval = 2166136261u;
    for (int y = y0; y < y0 + h; y += 3) {
        for (int x = x0; x < x0 + w; x += 3) {
            hval ^= ag_getpx(x, y);
            hval *= 16777619u;
        }
    }
    return hval;
}

static int run_self_test(void) {
    if (alloc_offscreen_buffers() < 0) {
        vibe_print("vibecolor: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Verify sRGB <-> Linear LUT endpoints, monotonicity, and exact 256-entry round-trip */
    if (SRGB_LIN_1E6[0] != 0u || SRGB_LIN_1E6[255] != 1000000u) {
        vibe_print("vibecolor: FAIL (srgb lut endpoints)\n");
        return 1;
    }
    for (int i = 0; i < 256; ++i) {
        if (i < 255 && SRGB_LIN_1E6[i] >= SRGB_LIN_1E6[i + 1]) {
            vibe_print("vibecolor: FAIL (srgb lut monotonic)\n");
            return 1;
        }
        if ((int)lin_to_srgb_u8((int)SRGB_LIN_1E6[i]) != i) {
            vibe_print("vibecolor: FAIL (srgb roundtrip)\n");
            return 1;
        }
    }

    /* 2. Verify exact WCAG 2.1 luminance & contrast ratios */
    if (wcag_luminance(0x000000u) != 0u || wcag_luminance(0xffffffu) != 1000000u) {
        vibe_print("vibecolor: FAIL (wcag luminance)\n");
        return 1;
    }
    /* Exact 21.0:1 (2100 hundredths, 210 tenths) for #FFFFFF vs #000000 */
    if (wcag_contrast_x100(0xffffffu, 0x000000u) != 2100u ||
        wcag_contrast_x10(0xffffffu, 0x000000u) != 210u ||
        wcag_contrast_x100(0x000000u, 0xffffffu) != 2100u ||
        !wcag_pass_aa_large(0xffffffu, 0x000000u) ||
        !wcag_pass_aa_normal(0xffffffu, 0x000000u) ||
        !wcag_pass_aaa_normal(0xffffffu, 0x000000u)) {
        vibe_print("vibecolor: FAIL (wcag 21.0:1)\n");
        return 1;
    }
    /* Exact 1.0:1 (100 hundredths, 10 tenths) for identical colors */
    static const unsigned same_tests[4] = { 0x000000u, 0xffffffu, 0x38bdf8u, 0x767676u };
    for (int i = 0; i < 4; ++i) {
        if (wcag_contrast_x100(same_tests[i], same_tests[i]) != 100u ||
            wcag_contrast_x10(same_tests[i], same_tests[i]) != 10u ||
            wcag_pass_aa_large(same_tests[i], same_tests[i]) ||
            wcag_pass_aa_normal(same_tests[i], same_tests[i]) ||
            wcag_pass_aaa_normal(same_tests[i], same_tests[i])) {
            vibe_print("vibecolor: FAIL (wcag 1.0:1)\n");
            return 1;
        }
    }
    /* Classic WCAG 2.1 threshold anchors: #767676/#FFFFFF (4.54:1 AA) & #595959/#FFFFFF (7.00:1 AAA) */
    if (wcag_contrast_x100(0x767676u, 0xffffffu) != 454u ||
        !wcag_pass_aa_normal(0x767676u, 0xffffffu) ||
        wcag_pass_aaa_normal(0x767676u, 0xffffffu) ||
        wcag_contrast_x100(0x595959u, 0xffffffu) != 700u ||
        !wcag_pass_aaa_normal(0x595959u, 0xffffffu)) {
        vibe_print("vibecolor: FAIL (wcag anchors)\n");
        return 1;
    }
    /* Verify Auto-AA guarantees >= 4.5:1 on hard backgrounds */
    if (!wcag_pass_aa_normal(wcag_auto_fix_aa(0x64748bu, 0x767676u), 0x767676u) ||
        !wcag_pass_aa_normal(wcag_auto_fix_aa(0x38bdf8u, 0xffffffu), 0xffffffu)) {
        vibe_print("vibecolor: FAIL (auto-aa)\n");
        return 1;
    }

    /* 3. Verify HSV, CMYK & RGB565 conversions */
    {
        int h = 0, s = 0, v = 0, c = 0, m = 0, y = 0, k = 0;
        if (hsv_to_rgb(0, 100, 100) != 0xff0000u ||
            hsv_to_rgb(120, 100, 100) != 0x00ff00u ||
            hsv_to_rgb(240, 100, 100) != 0x0000ffu ||
            hsv_to_rgb(0, 0, 100) != 0xffffffu ||
            hsv_to_rgb(0, 0, 0) != 0x000000u) {
            vibe_print("vibecolor: FAIL (hsv_to_rgb)\n");
            return 1;
        }
        rgb_to_hsv(0x00ffffu, &h, &s, &v, 0);
        if (h != 180 || s != 100 || v != 100) {
            vibe_print("vibecolor: FAIL (rgb_to_hsv)\n");
            return 1;
        }
        rgb_to_cmyk(0x000000u, &c, &m, &y, &k);
        if (c != 0 || m != 0 || y != 0 || k != 100) {
            vibe_print("vibecolor: FAIL (cmyk black)\n");
            return 1;
        }
        rgb_to_cmyk(0x00ffffu, &c, &m, &y, &k);
        if (c != 100 || m != 0 || y != 0 || k != 0) {
            vibe_print("vibecolor: FAIL (cmyk cyan)\n");
            return 1;
        }
        if (rgb_to_rgb565(0xffffffu) != 0xffffu ||
            rgb_to_rgb565(0x000000u) != 0x0000u ||
            rgb_to_rgb565(0xff0000u) != 0xf800u ||
            rgb_to_rgb565(0x00ff00u) != 0x07e0u ||
            rgb_to_rgb565(0x0000ffu) != 0x001fu) {
            vibe_print("vibecolor: FAIL (rgb565)\n");
            return 1;
        }
    }

    /* 4. Verify Color-Blindness 3x3 matrix row sums, clamping bounds & invariants */
    for (int mode = 0; mode < CB_COUNT; ++mode) {
        int mat[3][3];
        cb_build_matrix(mode, 100, mat);
        for (int r = 0; r < 3; ++r) {
            int row_sum = mat[r][0] + mat[r][1] + mat[r][2];
            if (row_sum != 10000) {
                vibe_print("vibecolor: FAIL (cb matrix row sum)\n");
                return 1;
            }
        }
        /* D65 achromatic invariance: black, mid-gray, white must map cleanly to themselves */
        if (cb_apply_matrix(0x000000u, mat) != 0x000000u ||
            cb_apply_matrix(0xffffffu, mat) != 0xffffffu ||
            cb_apply_matrix(0x808080u, mat) != 0x808080u) {
            vibe_print("vibecolor: FAIL (cb neutral invariance)\n");
            return 1;
        }
        /* Sample 5x5x5 = 125 RGB cube points to verify strict [0..255] bounds & behavior */
        static const int steps[5] = { 0, 64, 128, 192, 255 };
        for (int ri = 0; ri < 5; ++ri) {
            for (int gi = 0; gi < 5; ++gi) {
                for (int bi = 0; bi < 5; ++bi) {
                    unsigned src = ag_rgb(steps[ri], steps[gi], steps[bi]);
                    unsigned dst = cb_apply_matrix(src, mat);
                    if (dst > 0xffffffu) {
                        vibe_print("vibecolor: FAIL (cb bounds)\n");
                        return 1;
                    }
                    if (mode == CB_NORMAL && dst != src) {
                        vibe_print("vibecolor: FAIL (cb normal identity)\n");
                        return 1;
                    }
                    if (mode == CB_ACHROM) {
                        int dr = rgb_r(dst), dg = rgb_g(dst), db = rgb_b(dst);
                        if (dr != dg || dg != db) {
                            vibe_print("vibecolor: FAIL (cb achromatopsia gray)\n");
                            return 1;
                        }
                    }
                }
            }
        }
    }
    /* Verify Protan, Deutan, Tritan, Achrom all produce distinct simulations of primaries */
    {
        int mp[3][3], md[3][3], mt[3][3], ma[3][3];
        cb_build_matrix(CB_PROTAN, 100, mp);
        cb_build_matrix(CB_DEUTAN, 100, md);
        cb_build_matrix(CB_TRITAN, 100, mt);
        cb_build_matrix(CB_ACHROM, 100, ma);
        unsigned rp = cb_apply_matrix(0xff0000u, mp);
        unsigned rd = cb_apply_matrix(0xff0000u, md);
        unsigned rt = cb_apply_matrix(0x0000ffu, mt);
        unsigned ra = cb_apply_matrix(0xff0000u, ma);
        if (rp == rd || rp == 0xff0000u || rd == 0xff0000u ||
            rt == 0x0000ffu || ra == rp || ra == rd) {
            vibe_print("vibecolor: FAIL (cb distinctness)\n");
            return 1;
        }
    }

    /* 5. Verify Bayer 8x8 permutation (all 64 unique values 0..63) & mesh corner exactness */
    {
        unsigned long long seen = 0ull;
        for (int y = 0; y < 8; ++y) {
            for (int x = 0; x < 8; ++x) {
                unsigned b = BAYER8[y][x];
                if (b >= 64u) {
                    vibe_print("vibecolor: FAIL (bayer range)\n");
                    return 1;
                }
                seen |= (1ull << b);
            }
        }
        if (seen != ~0ull) {
            vibe_print("vibecolor: FAIL (bayer permutation)\n");
            return 1;
        }
        const unsigned *c = MESH_PRESETS[0].corners;
        if (mesh_eval_pixel(c, 0, 0, 160, 100, 0) != c[0] ||
            mesh_eval_pixel(c, 159, 0, 160, 100, 0) != c[1] ||
            mesh_eval_pixel(c, 0, 99, 160, 100, 0) != c[2] ||
            mesh_eval_pixel(c, 159, 99, 160, 100, 0) != c[3]) {
            vibe_print("vibecolor: FAIL (mesh corners)\n");
            return 1;
        }
    }

    /* 6. Exercise full offscreen rendering of all 3 Labs and verify distinct visuals */
    VibeColorApp st;
    init_app_state(&st);
    int dummy_quit = 0;

    st.lab = LAB_WCAG;
    render_app(&st, 0, 0, 0, &dummy_quit);
    unsigned h1 = fb_checksum(0, 48, AG_W, 290);

    st.lab = LAB_VISION;
    render_app(&st, 0, 0, 0, &dummy_quit);
    unsigned h2 = fb_checksum(0, 48, AG_W, 290);

    st.lab = LAB_MESH;
    render_app(&st, 0, 0, 0, &dummy_quit);
    unsigned h3 = fb_checksum(0, 48, AG_W, 290);

    if (h1 == h2 || h2 == h3 || h1 == h3) {
        vibe_print("vibecolor: FAIL (lab renders identical)\n");
        return 1;
    }

    /* Render a rich 640x360 showcase triptych and save /home/user/vibecolor-test.bmp */
    ag_clear(AG_BG);
    ag_topbar("VibeColor", "Color Science Self-Test Showcase", "WCAG 21.00:1 | OK");

    /* Left: WCAG 21.00:1 & 8.60:1 verification card */
    ag_panel(8, 30, 204, 306, AG_PANEL, AG_OK);
    ag_text(16, 38, "1. WCAG 2.1 CONTRAST", AG_ACCENT);
    ag_text_s(16, 54, "21.00:1", AG_OK, 2);
    vc_pass_badge_card(16, 78, 188, 34, "AAA Normal #FFF/#000", "7.0:1", 1);
    vc_pass_badge_card(16, 118, 188, 34, "AA Normal  #767/#FFF", "4.5:1", 1);
    ag_panel(16, 160, 188, 86, 0x0f172au, 0x38bdf8u);
    ag_text_s(24, 170, "VibeColor", 0x38bdf8u, 2);
    ag_text(24, 192, "Pure Integer sRGB LUT", 0x38bdf8u);
    ag_text(24, 206, "HEX #38BDF8  565:3DF8", 0x38bdf8u);
    ag_rect(24, 222, 172, 16, 0x38bdf8u);
    ag_text(52, 227, "CR 8.60:1 AAA", 0x0f172au);
    for (int i = 0; i < 8; ++i) {
        ag_rect(16 + i * 24, 256, 20, 20, QUICK_SWATCHES[8 + i]);
        ag_frame(16 + i * 24, 256, 20, 20, AG_BORDER2);
    }
    ag_text(16, 286, "Identical: 1.00:1 PASS", AG_MUTED);
    ag_text(16, 300, "Max Pair: 21.00:1 PASS", AG_OK);
    ag_text(16, 314, "Auto-AA:  >=4.5:1 PASS", AG_OK);

    /* Middle: Color-Blindness Side-by-Side Swatches & Wheel */
    ag_panel(218, 30, 204, 306, AG_PANEL, AG_ACCENT2);
    ag_text(226, 38, "2. VISION SIMULATOR", AG_ACCENT2);
    draw_color_wheel(270, 96, 36);
    {
        int md[3][3];
        cb_build_matrix(CB_DEUTAN, 100, md);
        /* Copy wheel right and apply Deuteranopia */
        for (int dy = -36; dy <= 36; ++dy) {
            for (int dx = -36; dx <= 36; ++dx) {
                if (dx * dx + dy * dy <= 36 * 36) {
                    unsigned p = ag_getpx(270 + dx, 96 + dy);
                    ag_px(370 + dx, 96 + dy, cb_apply_matrix(p, md));
                }
            }
        }
        ag_circle(370, 96, 36, AG_BORDER2);
    }
    ag_text(248, 138, "NORMAL", AG_OK);
    ag_text(344, 138, "DEUTAN", AG_ACCENT);
    /* 5-row deficiency spectrum comparison */
    for (int m = 0; m < CB_COUNT; ++m) {
        int mat[3][3];
        cb_build_matrix(m, 100, mat);
        int ry = 156 + m * 34;
        ag_text(226, ry, CB_NAMES[m], AG_TEXT);
        for (int i = 0; i < 188; ++i) {
            unsigned c = hsv_to_rgb((i * 359) / 187, 100, 100);
            ag_rect(226 + i, ry + 10, 1, 16, cb_apply_matrix(c, mat));
        }
        ag_frame(226, ry + 10, 188, 16, AG_BORDER);
    }

    /* Right: 4-Corner Gradient Mesh Showcase (Aurora + Sunset + Cyber) */
    ag_panel(428, 30, 204, 306, AG_PANEL, AG_ACCENT);
    ag_text(436, 38, "3. GRADIENT MESHES", AG_ACCENT);
    render_mesh_rect(436, 52, 188, 118, MESH_PRESETS[0].corners, 1); /* Aurora */
    ag_frame(436, 52, 188, 118, AG_BORDER2);
    ag_text(442, 58, "AURORA (BAYER 8x8)", 0xffffffu);

    render_mesh_rect(436, 178, 188, 70, MESH_PRESETS[1].corners, 1); /* Sunset */
    ag_frame(436, 178, 188, 70, AG_BORDER2);
    ag_text(442, 184, "SUNSET", 0xffffffu);

    render_mesh_rect(436, 256, 188, 70, MESH_PRESETS[3].corners, 1); /* Cyber */
    ag_frame(436, 256, 188, 70, AG_BORDER2);
    ag_text(442, 262, "CYBER", 0xffffffu);

    ag_statusbar("VibeColor Self-Test: WCAG 2.1 + Brettel/Vienot + Bayer Mesh verified",
                 "vibecolor: OK");

    /* Save /home/user/vibecolor-test.bmp (160x90 24-bit BMP via ag_save_bmp_region) */
    const char *bmp_path = "/home/user/vibecolor-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc == -VIBE_EEXIST) {
        long rd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
        if (rd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
            ag_rd32(ag_io_scratch + 18) != 160u ||
            ag_rd32(ag_io_scratch + 22) != 90u ||
            ag_rd16(ag_io_scratch + 28) != 24u) {
            vibe_print("vibecolor: FAIL (existing test bmp invalid)\n");
            return 1;
        }
    } else if (brc < 54) {
        vibe_print("vibecolor: FAIL (test bmp save err ");
        vu_print_i64(brc < 0 ? -brc : brc);
        vibe_print(")\n");
        return 1;
    }

    vibe_print("vibecolor: OK\n");
    return 0;
}

/* =========================================================================
 * Keyboard Nudge Helpers & Interactive Entry Point
 * ========================================================================= */

static void nudge_lab1_channel(VibeColorApp *st, int delta) {
    if (!st->hsv_mode) {
        unsigned col = st->edit_bg ? st->bg : st->fg;
        int ch[3] = { rgb_r(col), rgb_g(col), rgb_b(col) };
        ch[st->active_chan] = ag_clamp(ch[st->active_chan] + delta, 0, 255);
        set_active_rgb(st, ag_rgb(ch[0], ch[1], ch[2]));
    } else {
        int *ph = st->edit_bg ? &st->bg_h : &st->fg_h;
        int *ps = st->edit_bg ? &st->bg_s : &st->fg_s;
        int *pv = st->edit_bg ? &st->bg_v : &st->fg_v;
        if (st->active_chan == 0) {
            *ph = (*ph + delta + 360) % 360;
        } else if (st->active_chan == 1) {
            *ps = ag_clamp(*ps + delta, 0, 100);
        } else {
            *pv = ag_clamp(*pv + delta, 0, 100);
        }
        unsigned nc = hsv_to_rgb(*ph, *ps, *pv);
        if (st->edit_bg) st->bg = nc; else st->fg = nc;
    }
}

static void nudge_mesh_channel(VibeColorApp *st, int delta) {
    unsigned col = st->corners[st->sel_corner];
    int ch[3] = { rgb_r(col), rgb_g(col), rgb_b(col) };
    ch[st->mesh_chan] = ag_clamp(ch[st->mesh_chan] + delta, 0, 255);
    st->corners[st->sel_corner] = ag_rgb(ch[0], ch[1], ch[2]);
    st->preset_idx = -1;
}

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        vibe_print("vibecolor: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibecolor: failed to open 640x360 canvas\n");
        return 1;
    }

    VibeColorApp st;
    init_app_state(&st);

    int dirty = 1;
    int quit = 0;

    for (;;) {
        if (dirty) {
            render_app(&st, 0, 0, 0, &quit);
            if (quit || ag_present() < 0) break;
            dirty = 0;
        }

        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 27 || k == 'q' || k == 'Q') {
                quit = 1;
                break;
            } else if (k == '1') {
                st.lab = LAB_WCAG;
                ag_scpy(st.status, "Lab 1: WCAG 2.1 Contrast & Color Converter | Tab:FG/BG m:RGB/HSV a:Auto-AA",
                        (int)sizeof(st.status));
                dirty = 1;
            } else if (k == '2') {
                st.lab = LAB_VISION;
                ag_scpy(st.status, "Lab 2: Brettel/Vienot Color-Blindness Simulator | n/p/d/t/a:Mode -/+:Sev",
                        (int)sizeof(st.status));
                dirty = 1;
            } else if (k == '3') {
                st.lab = LAB_MESH;
                ag_scpy(st.status, "Lab 3: 4-Corner Gradient Mesh | p:Preset r:Rotate b:Dither s:Export BMP",
                        (int)sizeof(st.status));
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                if (st.lab == LAB_MESH) {
                    export_mesh_interactive(&st);
                } else {
                    render_app(&st, 0, 0, 0, &quit);
                    long brc = ag_save_bmp_region("/home/user/vibecolor.bmp", 0, 0, AG_W, AG_H);
                    if (brc >= 54) {
                        ag_scpy(st.status, "Saved studio capture -> /home/user/vibecolor.bmp",
                                (int)sizeof(st.status));
                    } else if (brc == -VIBE_EEXIST) {
                        char cap[64];
                        int saved = 0;
                        for (int attempt = 0; attempt < 99; ++attempt) {
                            st.export_seq++;
                            int cp = 0;
                            cap[0] = 0;
                            sb_str(cap, &cp, (int)sizeof(cap), "/home/user/vibecolor");
                            sb_uint(cap, &cp, (int)sizeof(cap), (unsigned long)st.export_seq);
                            sb_str(cap, &cp, (int)sizeof(cap), ".bmp");
                            brc = ag_save_bmp_region(cap, 0, 0, AG_W, AG_H);
                            if (brc >= 54) {
                                int sp = 0;
                                st.status[0] = 0;
                                sb_str(st.status, &sp, (int)sizeof(st.status), "Saved capture -> ");
                                sb_str(st.status, &sp, (int)sizeof(st.status), cap);
                                saved = 1;
                                break;
                            }
                            if (brc != -VIBE_EEXIST) break;
                        }
                        if (!saved) {
                            ag_scpy(st.status, "Capture save failed", (int)sizeof(st.status));
                        }
                    } else {
                        ag_scpy(st.status, "Capture save failed", (int)sizeof(st.status));
                    }
                }
                dirty = 1;
            } else if (st.lab == LAB_WCAG) {
                if (k == '\t') {
                    st.edit_bg ^= 1;
                    ag_scpy(st.status, st.edit_bg ? "Editing Background color" : "Editing Foreground color",
                            (int)sizeof(st.status));
                    dirty = 1;
                } else if (k == 'x' || k == 'X') {
                    unsigned tmp = st.fg;
                    st.fg = st.bg;
                    st.bg = tmp;
                    sync_hsv_from_rgb(&st, 0);
                    sync_hsv_from_rgb(&st, 1);
                    ag_scpy(st.status, "Swapped Foreground and Background colors", (int)sizeof(st.status));
                    dirty = 1;
                } else if (k == 'm' || k == 'M') {
                    st.hsv_mode ^= 1;
                    ag_scpy(st.status, st.hsv_mode ? "Slider mode: HSV" : "Slider mode: RGB",
                            (int)sizeof(st.status));
                    dirty = 1;
                } else if (k == 'a' || k == 'A') {
                    st.fg = wcag_auto_fix_aa(st.fg, st.bg);
                    sync_hsv_from_rgb(&st, 0);
                    ag_scpy(st.status, "Auto-AA adjusted Foreground for >= 4.5:1", (int)sizeof(st.status));
                    dirty = 1;
                } else if (k == 'c' || k == 'C') {
                    st.active_chan = (st.active_chan + 1) % 3;
                    dirty = 1;
                } else if (k == '[' || k == '-') {
                    nudge_lab1_channel(&st, -5);
                    dirty = 1;
                } else if (k == ']' || k == '=' || k == '+') {
                    nudge_lab1_channel(&st, 5);
                    dirty = 1;
                } else if (k == ',') {
                    nudge_lab1_channel(&st, -1);
                    dirty = 1;
                } else if (k == '.') {
                    nudge_lab1_channel(&st, 1);
                    dirty = 1;
                }
            } else if (st.lab == LAB_VISION) {
                if (k == 'n' || k == 'N') { st.cb_mode = CB_NORMAL; dirty = 1; }
                else if (k == 'p' || k == 'P') { st.cb_mode = CB_PROTAN; dirty = 1; }
                else if (k == 'd' || k == 'D') { st.cb_mode = CB_DEUTAN; dirty = 1; }
                else if (k == 't' || k == 'T') { st.cb_mode = CB_TRITAN; dirty = 1; }
                else if (k == 'a' || k == 'A') { st.cb_mode = CB_ACHROM; dirty = 1; }
                else if (k == '[') { st.cb_mode = (st.cb_mode + CB_COUNT - 1) % CB_COUNT; dirty = 1; }
                else if (k == ']') { st.cb_mode = (st.cb_mode + 1) % CB_COUNT; dirty = 1; }
                else if (k == '-') { st.cb_severity = ag_clamp(st.cb_severity - 10, 0, 100); dirty = 1; }
                else if (k == '=' || k == '+') { st.cb_severity = ag_clamp(st.cb_severity + 10, 0, 100); dirty = 1; }
            } else if (st.lab == LAB_MESH) {
                if (k == '\t') {
                    st.sel_corner = (st.sel_corner + 1) & 3;
                    dirty = 1;
                } else if (k == 'p' || k == 'P' || k == ']') {
                    apply_mesh_preset(&st, (st.preset_idx < 0 ? 0 : st.preset_idx + 1));
                    dirty = 1;
                } else if (k == '[') {
                    apply_mesh_preset(&st, (st.preset_idx < 0 ? 0 : st.preset_idx - 1));
                    dirty = 1;
                } else if (k == 'r' || k == 'R') {
                    unsigned tmp = st.corners[0];
                    st.corners[0] = st.corners[2];
                    st.corners[2] = st.corners[3];
                    st.corners[3] = st.corners[1];
                    st.corners[1] = tmp;
                    st.preset_idx = -1;
                    ag_scpy(st.status, "Rotated 4 mesh corners clockwise", (int)sizeof(st.status));
                    dirty = 1;
                } else if (k == 'b' || k == 'B' || k == 'd' || k == 'D') {
                    st.mesh_dither ^= 1;
                    ag_scpy(st.status, st.mesh_dither ? "Bayer 8x8 dithering: ON" : "Bayer 8x8 dithering: OFF",
                            (int)sizeof(st.status));
                    dirty = 1;
                } else if (k == 'c' || k == 'C') {
                    st.mesh_chan = (st.mesh_chan + 1) % 3;
                    dirty = 1;
                } else if (k == '-') {
                    nudge_mesh_channel(&st, -5);
                    dirty = 1;
                } else if (k == '=' || k == '+') {
                    nudge_mesh_channel(&st, 5);
                    dirty = 1;
                }
            }
        }
        if (quit) break;

        /* Drain pending mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long mx = vibe_mouse_x();
            long my = vibe_mouse_y();
            if (mx < 0 || my < 0) { quit = 1; break; }
            if (render_app(&st, 1, (int)mx, (int)my, &quit)) {
                dirty = 1;
            }
            if (quit) break;
        }
        if (quit) break;

        if (!dirty) {
            if (vibe_sleep(16) < 0) break;
        }
    }

    return 0;
}
