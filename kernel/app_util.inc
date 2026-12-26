/* Multi-Utility Studio: Unit Converter, Programmer Base/Bitwise Converter,
 * and Interactive RGB/#Hex Color Picker.
 * Freestanding 32-bit kernel UI module: zero libc, zero 64-bit integer divmod. */

#define UTIL_TAB_UNITS 0
#define UTIL_TAB_BASES 1
#define UTIL_TAB_COLOR 2

#define UTIL_CAT_COUNT 6
#define UTIL_MAX_UNITS 8
#define UTIL_PRESET_COUNT 12

struct UtilRect {
    int x, y, w, h;
};

struct UtilUnitDef {
    const char *sym;
    const char *name;
    double to_base;
};

struct UtilCategoryDef {
    const char *name;
    int count;
    int is_temp;
    struct UtilUnitDef units[UTIL_MAX_UNITS];
};

struct UtilPresetColor {
    u8 r, g, b;
    const char *name;
};

static const struct UtilCategoryDef util_categories[UTIL_CAT_COUNT] = {
    {
        "Length", 8, 0,
        {
            { "m",  "Meter",      1.0 },
            { "km", "Kilometer",  1000.0 },
            { "cm", "Centimeter", 0.01 },
            { "mm", "Millimeter", 0.001 },
            { "in", "Inch",       0.0254 },
            { "ft", "Foot",       0.3048 },
            { "yd", "Yard",       0.9144 },
            { "mi", "Mile",       1609.344 }
        }
    },
    {
        "Mass", 5, 0,
        {
            { "kg", "Kilogram", 1.0 },
            { "g",  "Gram",     0.001 },
            { "mg", "Milligram", 0.000001 },
            { "lb", "Pound",    0.45359237 },
            { "oz", "Ounce",    0.028349523125 }
        }
    },
    {
        "Temp", 3, 1,
        {
            { "C", "Celsius",    1.0 },
            { "F", "Fahrenheit", 1.0 },
            { "K", "Kelvin",     1.0 }
        }
    },
    {
        "Data", 6, 0,
        {
            { "B",   "Byte",     1.0 },
            { "KiB", "Kibibyte", 1024.0 },
            { "MiB", "Mebibyte", 1048576.0 },
            { "GiB", "Gibibyte", 1073741824.0 },
            { "KB",  "Kilobyte", 1000.0 },
            { "MB",  "Megabyte", 1000000.0 }
        }
    },
    {
        "Time", 5, 0,
        {
            { "ms",  "Millisecond", 0.001 },
            { "s",   "Second",      1.0 },
            { "min", "Minute",      60.0 },
            { "hr",  "Hour",        3600.0 },
            { "day", "Day",         86400.0 }
        }
    },
    {
        "Speed", 4, 0,
        {
            { "m/s",  "Meters/sec", 1.0 },
            { "km/h", "Km/hour",    1000.0 / 3600.0 },
            { "mph",  "Miles/hour", 0.44704 },
            { "kn",   "Knot",       1852.0 / 3600.0 }
        }
    }
};

static const struct UtilPresetColor util_presets[UTIL_PRESET_COUNT] = {
    {  42, 142, 180, "Vibe Teal" },
    {  37,  99, 235, "Ocean" },
    {  99, 102, 241, "Indigo" },
    { 147,  51, 234, "Violet" },
    { 225,  29,  72, "Rose" },
    { 249, 115,  22, "Coral" },
    { 234, 179,   8, "Amber" },
    {  16, 185, 129, "Emerald" },
    {   6, 182, 212, "Cyan" },
    {  51,  65,  85, "Slate" },
    {  24,  24,  27, "Charcoal" },
    { 248, 250, 252, "Snow" }
};

static const char *const util_ctrl_names[32] = {
    "NUL", "SOH", "STX", "ETX", "EOT", "ENQ", "ACK", "BEL",
    "BS",  "TAB", "LF",  "VT",  "FF",  "CR",  "SO",  "SI",
    "DLE", "DC1", "DC2", "DC3", "DC4", "NAK", "SYN", "ETB",
    "CAN", "EM",  "SUB", "ESC", "FS",  "GS",  "RS",  "US"
};

/* Compact static BSS state (< 200 bytes total). */
static int util_inited;
static int util_tab;
static char util_status[72];
static u32 util_status_ms;

static int util_unit_cat;
static int util_unit_src;
static char util_unit_in[24];

static u32 util_base_val;
static int util_base_valid;
static char util_base_in[40];

static u8 util_col_r;
static u8 util_col_g;
static u8 util_col_b;
static u8 util_col_chan;

static void util_set_status(const char *msg)
{
    str_copy(util_status, msg, sizeof(util_status));
    util_status_ms = platform_ticks_ms();
}

static void util_copy_text(const char *text, const char *tag)
{
    char msg[72];
    clipboard_set(text, k_strlen(text));
    str_copy(msg, "Copied ", sizeof(msg));
    append_str(msg, sizeof(msg), text);
    if (tag && *tag) {
        append_str(msg, sizeof(msg), " (");
        append_str(msg, sizeof(msg), tag);
        append_str(msg, sizeof(msg), ")");
    }
    util_set_status(msg);
}

static char util_hex_char(u32 v)
{
    static const char digits[] = "0123456789ABCDEF";
    return digits[v & 15u];
}

static int util_hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void util_fmt_hex32(u32 v, char *out, int cap)
{
    if (cap < 11) {
        if (cap > 0) out[0] = 0;
        return;
    }
    out[0] = '0';
    out[1] = 'x';
    for (int i = 0; i < 8; i++)
        out[2 + i] = util_hex_char(v >> (28 - i * 4));
    out[10] = 0;
}

static void util_fmt_hex16(u16 v, char *out, int cap)
{
    if (cap < 7) {
        if (cap > 0) out[0] = 0;
        return;
    }
    out[0] = '0';
    out[1] = 'x';
    for (int i = 0; i < 4; i++)
        out[2 + i] = util_hex_char((u32)v >> (12 - i * 4));
    out[6] = 0;
}

static void util_fmt_color_hex(u8 r, u8 g, u8 b, char *out, int cap)
{
    if (cap < 8) {
        if (cap > 0) out[0] = 0;
        return;
    }
    out[0] = '#';
    out[1] = util_hex_char((u32)r >> 4);
    out[2] = util_hex_char(r);
    out[3] = util_hex_char((u32)g >> 4);
    out[4] = util_hex_char(g);
    out[5] = util_hex_char((u32)b >> 4);
    out[6] = util_hex_char(b);
    out[7] = 0;
}

static void util_fmt_oct32(u32 v, char *out, int cap)
{
    char tmp[12];
    int n = 0;
    if (cap <= 1) {
        if (cap == 1) out[0] = 0;
        return;
    }
    if (v == 0) {
        str_copy(out, "0", cap);
        return;
    }
    while (v && n < 11) {
        tmp[n++] = (char)('0' + (v & 7u));
        v >>= 3;
    }
    int pos = 0;
    out[pos++] = '0';
    while (n > 0 && pos < cap - 1)
        out[pos++] = tmp[--n];
    out[pos] = 0;
}

static void util_fmt_bin32(u32 v, char *out, int cap)
{
    int pos = 0;
    for (int i = 31; i >= 0; i--) {
        if (pos < cap - 1)
            out[pos++] = ((v >> i) & 1u) ? '1' : '0';
        if (i > 0 && (i & 3) == 0 && pos < cap - 1)
            out[pos++] = ' ';
    }
    if (cap > 0)
        out[pos < cap ? pos : cap - 1] = 0;
}

static void util_fmt_i32(u32 v, char *out, int cap)
{
    if (cap <= 0) return;
    out[0] = 0;
    if (v & 0x80000000u) {
        append_str(out, cap, "-");
        append_u32(out, cap, (u32)(0u - v));
    } else {
        append_u32(out, cap, v);
    }
}

static void util_fmt_ascii(u32 v, char *out, int cap, char *copy_out, int copy_cap)
{
    char ch[2];
    out[0] = 0;
    if (copy_out && copy_cap > 0) copy_out[0] = 0;
    if (v >= 32u && v <= 126u) {
        ch[0] = (char)v;
        ch[1] = 0;
        append_str(out, cap, "'");
        append_str(out, cap, ch);
        append_str(out, cap, v == 32u ? "' (SPACE)" : "' (printable)");
        if (copy_out) str_copy(copy_out, ch, copy_cap);
    } else if (v < 32u) {
        append_str(out, cap, util_ctrl_names[v]);
        append_str(out, cap, " (ctrl)");
        if (copy_out) str_copy(copy_out, util_ctrl_names[v], copy_cap);
    } else if (v == 127u) {
        str_copy(out, "DEL (ctrl)", cap);
        if (copy_out) str_copy(copy_out, "DEL", copy_cap);
    } else {
        u8 lo = (u8)(v & 0xFFu);
        if (lo >= 32u && lo <= 126u) {
            ch[0] = (char)lo;
            ch[1] = 0;
            append_str(out, cap, "Non-ASCII (lo '");
            append_str(out, cap, ch);
            append_str(out, cap, "')");
            if (copy_out) str_copy(copy_out, ch, copy_cap);
        } else {
            str_copy(out, "Non-ASCII", cap);
            if (copy_out) str_copy(copy_out, "Non-ASCII", copy_cap);
        }
    }
}

static double util_parse_double(const char *s, int *ok)
{
    int neg = 0, digits = 0;
    double val = 0.0;
    while (*s == ' ' || *s == '\t') s++;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') s++;
    while (*s >= '0' && *s <= '9') {
        val = val * 10.0 + (double)(*s - '0');
        digits = 1;
        s++;
    }
    if (*s == '.') {
        double scale = 0.1;
        s++;
        while (*s >= '0' && *s <= '9') {
            val += (double)(*s - '0') * scale;
            scale *= 0.1;
            digits = 1;
            s++;
        }
    }
    if (digits && (*s == 'e' || *s == 'E')) {
        int eneg = 0, exp = 0, edig = 0;
        s++;
        if (*s == '-') { eneg = 1; s++; }
        else if (*s == '+') s++;
        while (*s >= '0' && *s <= '9') {
            if (exp < 300) exp = exp * 10 + (*s - '0');
            edig = 1;
            s++;
        }
        if (edig) {
            double mul = eneg ? 0.1 : 10.0;
            while (exp-- > 0) val *= mul;
        }
    }
    if (ok) *ok = digits;
    if (!digits) return 0.0;
    return neg ? -val : val;
}

static void util_fmt_fixed_frac(int frac, int digits, char *out, int cap)
{
    char buf[10];
    int len = digits;
    for (int i = digits - 1; i >= 0; i--) {
        buf[i] = (char)('0' + (frac % 10));
        frac /= 10;
    }
    while (len > 0 && buf[len - 1] == '0') len--;
    if (len == 0) return;
    buf[len] = 0;
    append_str(out, cap, ".");
    append_str(out, cap, buf);
}

static void util_fmt_double(double v, char *out, int cap)
{
    if (cap <= 0) return;
    out[0] = 0;
    if (v != v) {
        str_copy(out, "NaN", cap);
        return;
    }
    if (v > 1e300) {
        str_copy(out, "Inf", cap);
        return;
    }
    if (v < -1e300) {
        str_copy(out, "-Inf", cap);
        return;
    }
    int neg = 0;
    if (v < 0.0) {
        neg = 1;
        v = -v;
    }
    if (v == 0.0) {
        str_copy(out, "0", cap);
        return;
    }
    if (v >= 1e9 || v < 1e-4) {
        int exp = 0;
        int guard = 0;
        while (v >= 1e8 && guard++ < 64) { v *= 1e-8; exp += 8; }
        while (v >= 10.0 && guard++ < 80) { v *= 0.1; exp++; }
        while (v < 1e-7 && guard++ < 144) { v *= 1e8; exp -= 8; }
        while (v < 1.0 && guard++ < 160) { v *= 10.0; exp--; }
        double r = v + 0.0000005;
        if (r >= 10.0) { r *= 0.1; exp++; }
        int ip = (int)r;
        double rem = (r - (double)ip) * 1000000.0;
        int fp = (int)rem;
        if (fp < 0) fp = 0;
        if (fp > 999999) fp = 999999;
        if (neg) append_str(out, cap, "-");
        append_u32(out, cap, (u32)ip);
        util_fmt_fixed_frac(fp, 6, out, cap);
        append_str(out, cap, exp < 0 ? "e-" : "e+");
        append_u32(out, cap, (u32)(exp < 0 ? -exp : exp));
        return;
    }
    int digits = v >= 1000000.0 ? 2 : v >= 1000.0 ? 4 : 6;
    double half = digits == 2 ? 0.005 : digits == 4 ? 0.00005 : 0.0000005;
    int scale = digits == 2 ? 100 : digits == 4 ? 10000 : 1000000;
    double r = v + half;
    if (r >= 1e9) {
        util_fmt_double(neg ? -r : r, out, cap);
        return;
    }
    int ip = (int)r;
    double rem = (r - (double)ip) * (double)scale;
    int fp = (int)rem;
    if (fp < 0) fp = 0;
    if (fp >= scale) {
        fp -= scale;
        ip++;
    }
    if (ip == 0 && fp == 0) {
        str_copy(out, "0", cap);
        return;
    }
    if (neg) append_str(out, cap, "-");
    append_u32(out, cap, (u32)ip);
    util_fmt_fixed_frac(fp, digits, out, cap);
}

static double util_convert_unit(int cat, int src, int dst, double val)
{
    if (cat < 0 || cat >= UTIL_CAT_COUNT) return 0.0;
    const struct UtilCategoryDef *c = &util_categories[cat];
    if (src < 0 || src >= c->count || dst < 0 || dst >= c->count) return 0.0;
    if (src == dst) return val;
    if (c->is_temp) {
        double celsius;
        if (src == 0) celsius = val;
        else if (src == 1) celsius = (val - 32.0) * 5.0 / 9.0;
        else celsius = val - 273.15;

        double res;
        if (dst == 0) res = celsius;
        else if (dst == 1) res = celsius * 9.0 / 5.0 + 32.0;
        else res = celsius + 273.15;
        if (res > -1e-12 && res < 1e-12) res = 0.0;
        return res;
    }
    return val * c->units[src].to_base / c->units[dst].to_base;
}

static int util_parse_base(const char *s, u32 *out)
{
    while (*s == ' ' || *s == '\t') s++;
    if (!*s) {
        *out = 0;
        return 1;
    }
    if (s[0] == '\'') {
        if (!s[1]) return 0;
        if (s[2] == 0 || (s[2] == '\'' && s[3] == 0)) {
            *out = (u32)(u8)s[1];
            return 1;
        }
        return 0;
    }
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        u32 v = 0;
        int digits = 0;
        s += 2;
        while (*s) {
            if (*s == '_' || *s == ' ') { s++; continue; }
            int d = util_hex_val(*s);
            if (d < 0 || digits >= 8) return 0;
            v = (v << 4) | (u32)d;
            digits++;
            s++;
        }
        if (!digits) return 0;
        *out = v;
        return 1;
    }
    if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        u32 v = 0;
        int bits = 0;
        s += 2;
        while (*s) {
            if (*s == '_' || *s == ' ') { s++; continue; }
            if ((*s != '0' && *s != '1') || bits >= 32) return 0;
            v = (v << 1) | (u32)(*s - '0');
            bits++;
            s++;
        }
        if (!bits) return 0;
        *out = v;
        return 1;
    }
    int neg = 0;
    if (*s == '-') {
        neg = 1;
        s++;
    } else if (*s == '+') {
        s++;
    }
    u32 v = 0;
    int digits = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        u32 d = (u32)(*s - '0');
        if (v > (0xFFFFFFFFu - d) / 10u) return 0;
        v = v * 10u + d;
        digits++;
        s++;
    }
    if (!digits) return 0;
    if (neg) {
        if (v > 0x80000000u) return 0;
        v = (u32)(0u - v);
    }
    *out = v;
    return 1;
}

static void util_sync_base_input(void)
{
    util_base_valid = 1;
    if (util_base_in[0] == '0' && (util_base_in[1] == 'x' || util_base_in[1] == 'X')) {
        util_fmt_hex32(util_base_val, util_base_in, sizeof(util_base_in));
    } else if (util_base_in[0] == '0' && (util_base_in[1] == 'b' || util_base_in[1] == 'B')) {
        char tmp[36];
        int started = 0, pos = 0;
        tmp[pos++] = '0';
        tmp[pos++] = 'b';
        for (int i = 31; i >= 0; i--) {
            int bit = (int)((util_base_val >> i) & 1u);
            if (bit) started = 1;
            if (started || i == 0) tmp[pos++] = bit ? '1' : '0';
        }
        tmp[pos] = 0;
        str_copy(util_base_in, tmp, sizeof(util_base_in));
    } else if (util_base_in[0] == '\'' && util_base_val >= 32u && util_base_val <= 126u) {
        util_base_in[0] = '\'';
        util_base_in[1] = (char)util_base_val;
        util_base_in[2] = '\'';
        util_base_in[3] = 0;
    } else {
        util_base_in[0] = 0;
        append_u32(util_base_in, sizeof(util_base_in), util_base_val);
    }
}

static void util_button(int x, int y, int w, int h, const char *label, int active)
{
    if (w <= 0 || h <= 0) return;
    int hovered = point_in_rect(ui_hover_x, ui_hover_y, x, y, w, h);
    u32 accent = accent_color();
    u32 bg = active ? accent : hovered ? RGB(224, 234, 242) : RGB(242, 246, 248);
    u32 fg = active ? RGB(255, 255, 255) : RGB(20, 42, 58);
    u32 border = active ? ui_shade(accent, -30) : RGB(170, 182, 190);
    ui_panel(x, y, w, h, bg, border);
    if (active && w > 2)
        fill_rect(x + 1, y + 1, w - 2, 2, ui_shade(accent, 25));
    int tw = k_strlen(label) * FONT_W;
    int pad = (w - tw) / 2;
    if (pad < 3) pad = 3;
    int ty = y + (h - FONT_H) / 2;
    if (tw <= w - 4)
        draw_text(x + pad, ty, label, fg, bg);
    else
        wm_text_fit(x + 3, ty, w - 6, label, fg, bg);
}

static void util_frame_metrics(const struct Window *w, int *x, int *y, int *cw, int *body_y, int *body_h, int *status_y)
{
    *x = w->x + 10;
    *y = w->y + TITLEBAR_H + 6;
    *cw = w->w - 20;
    if (*cw < 80) *cw = 80;
    *status_y = w->y + w->h - 21;
    *body_y = *y + 30;
    *body_h = *status_y - *body_y - 4;
    if (*body_h < 60) *body_h = 60;
}

static struct UtilRect util_tab_rect(const struct Window *w, int idx)
{
    int x, y, cw, body_y, body_h, status_y;
    util_frame_metrics(w, &x, &y, &cw, &body_y, &body_h, &status_y);
    int gap = 4;
    int tw = (cw - 2 * gap) / 3;
    struct UtilRect r;
    r.x = x + idx * (tw + gap);
    r.y = y;
    r.w = idx == 2 ? (x + cw - r.x) : tw;
    r.h = 24;
    return r;
}

/* ======================== Tab 0: Unit Converter ======================== */

struct UtilUnitsLayout {
    struct UtilRect cats[UTIL_CAT_COUNT];
    struct UtilRect input_box;
    struct UtilRect sign_btn;
    struct UtilRect clr_btn;
    struct UtilRect srcs[UTIL_MAX_UNITS];
    struct UtilRect card;
    int row_y0;
    int row_h;
};

static void util_units_layout(const struct Window *w, struct UtilUnitsLayout *l)
{
    int x, y, cw, body_y, body_h, status_y;
    util_frame_metrics(w, &x, &y, &cw, &body_y, &body_h, &status_y);

    int gap = 3;
    int cat_w = (cw - (UTIL_CAT_COUNT - 1) * gap) / UTIL_CAT_COUNT;
    for (int i = 0; i < UTIL_CAT_COUNT; i++) {
        l->cats[i].x = x + i * (cat_w + gap);
        l->cats[i].y = body_y;
        l->cats[i].w = (i == UTIL_CAT_COUNT - 1) ? (x + cw - l->cats[i].x) : cat_w;
        l->cats[i].h = 22;
    }

    int in_y = body_y + 27;
    int label_w = 48;
    int sign_w = 34;
    int clr_w = 42;
    int bx = x + label_w;
    int bw = cw - label_w - sign_w - clr_w - 8;
    if (bw < 40) bw = 40;
    l->input_box = (struct UtilRect){ bx, in_y, bw, 24 };
    l->sign_btn  = (struct UtilRect){ bx + bw + 4, in_y, sign_w, 24 };
    l->clr_btn   = (struct UtilRect){ bx + bw + 4 + sign_w + 4, in_y, x + cw - (bx + bw + 8 + sign_w), 24 };

    int src_y = body_y + 56;
    int count = util_categories[util_unit_cat].count;
    int uw = (cw - (count - 1) * gap) / count;
    for (int i = 0; i < count; i++) {
        l->srcs[i].x = x + i * (uw + gap);
        l->srcs[i].y = src_y;
        l->srcs[i].w = (i == count - 1) ? (x + cw - l->srcs[i].x) : uw;
        l->srcs[i].h = 22;
    }

    int card_y = body_y + 84;
    int card_h = body_y + body_h - card_y;
    if (card_h < 40) card_h = 40;
    l->card = (struct UtilRect){ x, card_y, cw, card_h };
    l->row_y0 = card_y + 20;
    int avail = card_h - 22;
    int rh = count > 0 ? avail / count : 20;
    if (rh < 18) rh = 18;
    if (rh > 28) rh = 28;
    l->row_h = rh;
}

static void util_draw_units(struct Window *w)
{
    struct UtilUnitsLayout l;
    util_units_layout(w, &l);
    const struct UtilCategoryDef *cat = &util_categories[util_unit_cat];
    u32 accent = accent_color();
    u32 bg_win = RGB(243, 246, 247);

    for (int i = 0; i < UTIL_CAT_COUNT; i++)
        util_button(l.cats[i].x, l.cats[i].y, l.cats[i].w, l.cats[i].h, util_categories[i].name, i == util_unit_cat);

    draw_text(l.cats[0].x, l.input_box.y + 6, "Value", RGB(48, 66, 80), bg_win);
    fill_rect(l.input_box.x, l.input_box.y, l.input_box.w, l.input_box.h, RGB(255, 255, 255));
    draw_rect(l.input_box.x, l.input_box.y, l.input_box.w, l.input_box.h, accent);
    {
        int len = k_strlen(util_unit_in);
        int max_chars = (l.input_box.w - 14) / FONT_W;
        if (max_chars < 1) max_chars = 1;
        int start = len > max_chars ? len - max_chars : 0;
        const char *shown = util_unit_in + start;
        wm_text_fit(l.input_box.x + 6, l.input_box.y + 6, l.input_box.w - 14, shown, RGB(20, 42, 58), RGB(255, 255, 255));
        int cx = l.input_box.x + 6 + (len - start) * FONT_W;
        if (cx < l.input_box.x + l.input_box.w - 4)
            fill_rect(cx, l.input_box.y + 5, 2, FONT_H + 2, accent);
    }
    util_button(l.sign_btn.x, l.sign_btn.y, l.sign_btn.w, l.sign_btn.h, "+/-", 0);
    util_button(l.clr_btn.x, l.clr_btn.y, l.clr_btn.w, l.clr_btn.h, "Clr", 0);

    for (int i = 0; i < cat->count; i++)
        util_button(l.srcs[i].x, l.srcs[i].y, l.srcs[i].w, l.srcs[i].h, cat->units[i].sym, i == util_unit_src);

    ui_card(l.card.x, l.card.y, l.card.w, l.card.h);
    fill_rect(l.card.x + 1, l.card.y + 1, l.card.w - 2, 18, RGB(232, 238, 241));
    ui_hline(l.card.x + 1, l.card.y + 19, l.card.w - 2, RGB(196, 206, 214));
    draw_text(l.card.x + 8, l.card.y + 4, "Unit", RGB(72, 86, 98), RGB(232, 238, 241));
    int show_name = l.card.w >= 320;
    if (show_name)
        draw_text(l.card.x + 62, l.card.y + 4, "Name", RGB(72, 86, 98), RGB(232, 238, 241));
    {
        const char *hdr = l.card.w >= 360 ? "Converted (click row to copy)" : "Converted";
        int hw = k_strlen(hdr) * FONT_W;
        draw_text(l.card.x + l.card.w - hw - 8, l.card.y + 4, hdr, RGB(72, 86, 98), RGB(232, 238, 241));
    }

    int parsed = 0;
    double in_val = util_parse_double(util_unit_in, &parsed);
    if (!parsed) in_val = 0.0;

    for (int i = 0; i < cat->count; i++) {
        int ry = l.row_y0 + i * l.row_h;
        if (ry + l.row_h > l.card.y + l.card.h - 1) break;
        int is_src = (i == util_unit_src);
        int hovered = point_in_rect(ui_hover_x, ui_hover_y, l.card.x + 1, ry, l.card.w - 2, l.row_h);
        u32 row_bg = is_src ? RGB(224, 238, 248) : hovered ? RGB(236, 242, 247) : (i & 1) ? RGB(248, 250, 251) : RGB(255, 255, 255);
        fill_rect(l.card.x + 1, ry, l.card.w - 2, l.row_h, row_bg);
        if (is_src)
            fill_rect(l.card.x + 1, ry, 3, l.row_h, accent);
        if (i + 1 < cat->count)
            ui_hline(l.card.x + 1, ry + l.row_h - 1, l.card.w - 2, RGB(230, 236, 240));

        int ty = ry + (l.row_h - FONT_H) / 2;
        draw_text(l.card.x + 8, ty, cat->units[i].sym, is_src ? ui_shade(accent, -35) : RGB(20, 42, 58), row_bg);
        if (show_name)
            wm_text_fit(l.card.x + 62, ty, 108, cat->units[i].name, RGB(94, 108, 120), row_bg);

        char val_str[40];
        double out_val = util_convert_unit(util_unit_cat, util_unit_src, i, in_val);
        util_fmt_double(out_val, val_str, sizeof(val_str));
        int vw = k_strlen(val_str) * FONT_W;
        int val_left = show_name ? l.card.x + 174 : l.card.x + 56;
        int max_vw = l.card.x + l.card.w - 8 - val_left;
        if (vw <= max_vw)
            draw_text(l.card.x + l.card.w - 8 - vw, ty, val_str, RGB(14, 34, 48), row_bg);
        else
            wm_text_fit(val_left, ty, max_vw, val_str, RGB(14, 34, 48), row_bg);
    }
}

static int util_click_units(struct Window *w, int mx, int my)
{
    struct UtilUnitsLayout l;
    util_units_layout(w, &l);
    const struct UtilCategoryDef *cat = &util_categories[util_unit_cat];

    for (int i = 0; i < UTIL_CAT_COUNT; i++) {
        if (point_in_rect(mx, my, l.cats[i].x, l.cats[i].y, l.cats[i].w, l.cats[i].h)) {
            util_unit_cat = i;
            util_unit_src = 0;
            return 1;
        }
    }
    if (point_in_rect(mx, my, l.sign_btn.x, l.sign_btn.y, l.sign_btn.w, l.sign_btn.h)) {
        int len = k_strlen(util_unit_in);
        if (util_unit_in[0] == '-') {
            for (int i = 0; i < len; i++) util_unit_in[i] = util_unit_in[i + 1];
        } else if (len + 1 < (int)sizeof(util_unit_in)) {
            for (int i = len; i >= 0; i--) util_unit_in[i + 1] = util_unit_in[i];
            util_unit_in[0] = '-';
        }
        return 1;
    }
    if (point_in_rect(mx, my, l.clr_btn.x, l.clr_btn.y, l.clr_btn.w, l.clr_btn.h)) {
        util_unit_in[0] = 0;
        return 1;
    }
    for (int i = 0; i < cat->count; i++) {
        if (point_in_rect(mx, my, l.srcs[i].x, l.srcs[i].y, l.srcs[i].w, l.srcs[i].h)) {
            util_unit_src = i;
            return 1;
        }
    }
    for (int i = 0; i < cat->count; i++) {
        int ry = l.row_y0 + i * l.row_h;
        if (ry + l.row_h > l.card.y + l.card.h - 1) break;
        if (point_in_rect(mx, my, l.card.x + 1, ry, l.card.w - 2, l.row_h)) {
            int parsed = 0;
            double in_val = util_parse_double(util_unit_in, &parsed);
            if (!parsed) in_val = 0.0;
            char val_str[40];
            util_fmt_double(util_convert_unit(util_unit_cat, util_unit_src, i, in_val), val_str, sizeof(val_str));
            util_copy_text(val_str, cat->units[i].sym);
            return 1;
        }
    }
    return 1;
}

static int util_key_units(int key)
{
    const struct UtilCategoryDef *cat = &util_categories[util_unit_cat];
    int len = k_strlen(util_unit_in);

    if (key == KEY_LEFT) {
        util_unit_cat = (util_unit_cat + UTIL_CAT_COUNT - 1) % UTIL_CAT_COUNT;
        util_unit_src = 0;
        return 1;
    }
    if (key == KEY_RIGHT) {
        util_unit_cat = (util_unit_cat + 1) % UTIL_CAT_COUNT;
        util_unit_src = 0;
        return 1;
    }
    if (key == KEY_UP) {
        util_unit_src = (util_unit_src + cat->count - 1) % cat->count;
        return 1;
    }
    if (key == KEY_DOWN) {
        util_unit_src = (util_unit_src + 1) % cat->count;
        return 1;
    }
    if (key == KEY_BACKSPACE) {
        if (len > 0) util_unit_in[len - 1] = 0;
        return 1;
    }
    if (key == KEY_DELETE || key == 21) {
        util_unit_in[0] = 0;
        return 1;
    }
    if (key == 3) {
        int target = (util_unit_src + 1) % cat->count;
        int parsed = 0;
        double in_val = util_parse_double(util_unit_in, &parsed);
        if (!parsed) in_val = 0.0;
        char val_str[40];
        util_fmt_double(util_convert_unit(util_unit_cat, util_unit_src, target, in_val), val_str, sizeof(val_str));
        util_copy_text(val_str, cat->units[target].sym);
        return 1;
    }
    if (key == 22) {
        int pos = 0, has_dot = 0;
        for (int i = 0; desktop_clipboard[i] && pos < (int)sizeof(util_unit_in) - 1; i++) {
            char c = desktop_clipboard[i];
            if (c >= '0' && c <= '9') util_unit_in[pos++] = c;
            else if (c == '-' && pos == 0) util_unit_in[pos++] = c;
            else if (c == '.' && !has_dot) { util_unit_in[pos++] = c; has_dot = 1; }
        }
        if (pos > 0) util_unit_in[pos] = 0;
        return 1;
    }
    if (key == '-') {
        if (util_unit_in[0] == '-') {
            for (int i = 0; i < len; i++) util_unit_in[i] = util_unit_in[i + 1];
        } else if (len + 1 < (int)sizeof(util_unit_in)) {
            for (int i = len; i >= 0; i--) util_unit_in[i + 1] = util_unit_in[i];
            util_unit_in[0] = '-';
        }
        return 1;
    }
    if (key == '.') {
        for (int i = 0; i < len; i++)
            if (util_unit_in[i] == '.') return 1;
        if (len + 1 < (int)sizeof(util_unit_in)) {
            if (len == 0 || (len == 1 && util_unit_in[0] == '-')) {
                if (len + 2 < (int)sizeof(util_unit_in)) {
                    util_unit_in[len++] = '0';
                    util_unit_in[len++] = '.';
                    util_unit_in[len] = 0;
                }
            } else {
                util_unit_in[len] = '.';
                util_unit_in[len + 1] = 0;
            }
        }
        return 1;
    }
    if (key >= '0' && key <= '9') {
        if (len + 1 < (int)sizeof(util_unit_in)) {
            util_unit_in[len] = (char)key;
            util_unit_in[len + 1] = 0;
        }
        return 1;
    }
    return 0;
}

/* =================== Tab 1: Programmer Base Converter ================== */

struct UtilBasesLayout {
    struct UtilRect input_box;
    struct UtilRect clr_btn;
    struct UtilRect conv_card;
    struct UtilRect conv_rows[6];
    int bin_wrap;
    struct UtilRect bits_card;
    struct UtilRect bits[16];
    int bit_lbl_y;
    struct UtilRect actions[5];
};

static void util_bases_layout(const struct Window *w, struct UtilBasesLayout *l)
{
    int x, y, cw, body_y, body_h, status_y;
    util_frame_metrics(w, &x, &y, &cw, &body_y, &body_h, &status_y);

    int label_w = 48;
    int clr_w = 42;
    int bw = cw - label_w - clr_w - 4;
    if (bw < 60) bw = 60;
    l->input_box = (struct UtilRect){ x + label_w, body_y, bw, 24 };
    l->clr_btn   = (struct UtilRect){ x + label_w + bw + 4, body_y, x + cw - (x + label_w + bw + 4), 24 };

    int val_w = cw - 82;
    l->bin_wrap = val_w < 39 * FONT_W;
    int row_h = body_h >= 278 ? 20 : 18;
    int bin_h = l->bin_wrap ? 32 : row_h;

    int cy = body_y + 30;
    int ry = cy + 4;
    for (int i = 0; i < 6; i++) {
        int h = (i == 4) ? bin_h : row_h;
        l->conv_rows[i] = (struct UtilRect){ x + 1, ry, cw - 2, h };
        ry += h;
    }
    l->conv_card = (struct UtilRect){ x, cy, cw, (ry - cy) + 3 };

    int bits_y = l->conv_card.y + l->conv_card.h + 6;
    int bits_h = 54;
    l->bits_card = (struct UtilRect){ x, bits_y, cw, bits_h };
    l->bit_lbl_y = bits_y + 16;

    int nib_gap = cw >= 360 ? 5 : 2;
    int gap = 2;
    int bit_w = (cw - 14 - 3 * nib_gap - 15 * gap) / 16;
    if (bit_w < 12) bit_w = 12;
    int total_w = 16 * bit_w + 15 * gap + 3 * nib_gap;
    int start_x = x + (cw - total_w) / 2;
    if (start_x < x + 4) start_x = x + 4;
    for (int i = 0; i < 16; i++) {
        int bx = start_x + i * (bit_w + gap) + (i / 4) * nib_gap;
        l->bits[i] = (struct UtilRect){ bx, bits_y + 28, bit_w, 21 };
    }

    int act_y = bits_y + bits_h + 6;
    int agap = 4;
    int aw = (cw - 4 * agap) / 5;
    for (int i = 0; i < 5; i++) {
        l->actions[i].x = x + i * (aw + agap);
        l->actions[i].y = act_y;
        l->actions[i].w = (i == 4) ? (x + cw - l->actions[i].x) : aw;
        l->actions[i].h = 24;
    }
}

static void util_base_row_value(int row, char *display, int dcap, char *copy_buf, int ccap)
{
    display[0] = 0;
    copy_buf[0] = 0;
    switch (row) {
    case 0:
        append_u32(display, dcap, util_base_val);
        str_copy(copy_buf, display, ccap);
        break;
    case 1:
        util_fmt_i32(util_base_val, display, dcap);
        str_copy(copy_buf, display, ccap);
        break;
    case 2:
        util_fmt_hex32(util_base_val, display, dcap);
        str_copy(copy_buf, display, ccap);
        break;
    case 3:
        util_fmt_oct32(util_base_val, display, dcap);
        str_copy(copy_buf, display, ccap);
        break;
    case 4:
        util_fmt_bin32(util_base_val, display, dcap);
        str_copy(copy_buf, display, ccap);
        break;
    default:
        util_fmt_ascii(util_base_val, display, dcap, copy_buf, ccap);
        break;
    }
}

static void util_draw_bases(struct Window *w)
{
    struct UtilBasesLayout l;
    util_bases_layout(w, &l);
    u32 accent = accent_color();
    u32 bg_win = RGB(243, 246, 247);

    draw_text(l.conv_card.x, l.input_box.y + 6, "Input", RGB(48, 66, 80), bg_win);
    fill_rect(l.input_box.x, l.input_box.y, l.input_box.w, l.input_box.h, RGB(255, 255, 255));
    draw_rect(l.input_box.x, l.input_box.y, l.input_box.w, l.input_box.h,
              util_base_valid ? accent : RGB(210, 72, 62));
    {
        const char *tag = !util_base_valid ? "Invalid" :
                          util_base_in[0] == '\'' ? "CHAR" :
                          (util_base_in[0] == '0' && (util_base_in[1] == 'x' || util_base_in[1] == 'X')) ? "HEX" :
                          (util_base_in[0] == '0' && (util_base_in[1] == 'b' || util_base_in[1] == 'B')) ? "BIN" : "DEC";
        int tag_w = k_strlen(tag) * FONT_W + 8;
        int text_w = l.input_box.w - tag_w - 10;
        if (text_w < 24) text_w = 24;
        int len = k_strlen(util_base_in);
        int max_chars = text_w / FONT_W;
        if (max_chars < 1) max_chars = 1;
        int start = len > max_chars ? len - max_chars : 0;
        if (len > 0)
            wm_text_fit(l.input_box.x + 6, l.input_box.y + 6, text_w, util_base_in + start, RGB(20, 42, 58), RGB(255, 255, 255));
        else
            wm_text_fit(l.input_box.x + 6, l.input_box.y + 6, text_w, "1234, 0x1a2b, 0b1101, 'A'", RGB(145, 158, 168), RGB(255, 255, 255));
        int cx = l.input_box.x + 6 + (len - start) * FONT_W;
        if (cx < l.input_box.x + text_w + 4)
            fill_rect(cx, l.input_box.y + 5, 2, FONT_H + 2, util_base_valid ? accent : RGB(210, 72, 62));
        u32 tag_fg = util_base_valid ? RGB(92, 112, 128) : RGB(196, 54, 46);
        draw_text(l.input_box.x + l.input_box.w - tag_w + 2, l.input_box.y + 6, tag, tag_fg, RGB(255, 255, 255));
    }
    util_button(l.clr_btn.x, l.clr_btn.y, l.clr_btn.w, l.clr_btn.h, "Clr", 0);

    ui_card(l.conv_card.x, l.conv_card.y, l.conv_card.w, l.conv_card.h);
    static const char *const row_labels[6] = {
        "DEC (u)", "DEC (s)", "HEX", "OCT", "BIN", "ASCII"
    };
    for (int i = 0; i < 6; i++) {
        struct UtilRect r = l.conv_rows[i];
        int hovered = point_in_rect(ui_hover_x, ui_hover_y, r.x, r.y, r.w, r.h);
        u32 rbg = hovered ? RGB(230, 240, 248) : (i & 1) ? RGB(248, 250, 251) : RGB(255, 255, 255);
        fill_rect(r.x, r.y, r.w, r.h, rbg);
        if (i < 5) ui_hline(r.x, r.y + r.h - 1, r.w, RGB(232, 238, 242));

        char disp[48], copy_tmp[48];
        util_base_row_value(i, disp, sizeof(disp), copy_tmp, sizeof(copy_tmp));
        int ly = r.y + (r.h - FONT_H) / 2;
        draw_text(r.x + 8, ly, row_labels[i], RGB(86, 102, 116), rbg);

        if (i == 4 && l.bin_wrap) {
            char hi[24], lo[24];
            k_memcpy(hi, disp, 19);
            hi[19] = 0;
            str_copy(lo, disp + 20, sizeof(lo));
            wm_text_fit(r.x + 72, r.y + 3, r.w - 78, hi, RGB(20, 42, 58), rbg);
            wm_text_fit(r.x + 72, r.y + 17, r.w - 78, lo, RGB(20, 42, 58), rbg);
        } else {
            u32 fg = (i == 2) ? ui_shade(accent, -35) : RGB(20, 42, 58);
            wm_text_fit(r.x + 72, ly, r.w - 78, disp, fg, rbg);
        }
    }

    ui_card(l.bits_card.x, l.bits_card.y, l.bits_card.w, l.bits_card.h);
    wm_text_fit(l.bits_card.x + 8, l.bits_card.y + 3, l.bits_card.w - 16,
                "Bit Toggles b15..b0 (click to flip)", RGB(72, 86, 98), RGB(255, 255, 255));
    for (int i = 0; i < 16; i++) {
        int bit_idx = 15 - i;
        int is_set = (int)((util_base_val >> bit_idx) & 1u);
        struct UtilRect b = l.bits[i];
        char idx_lbl[4];
        if (b.w >= 18) {
            idx_lbl[0] = 0;
            append_u32(idx_lbl, sizeof(idx_lbl), (u32)bit_idx);
        } else {
            idx_lbl[0] = util_hex_char((u32)bit_idx);
            idx_lbl[1] = 0;
        }
        int iw = k_strlen(idx_lbl) * FONT_W;
        draw_text(b.x + (b.w - iw) / 2, l.bit_lbl_y, idx_lbl, RGB(110, 124, 136), RGB(255, 255, 255));
        util_button(b.x, b.y, b.w, b.h, is_set ? "1" : "0", is_set);
    }

    static const char *const act_labels[5] = { "<<1", ">>1", "~NOT", "Zero", "Copy Hex" };
    for (int i = 0; i < 5; i++)
        util_button(l.actions[i].x, l.actions[i].y, l.actions[i].w, l.actions[i].h, act_labels[i], 0);
}

static int util_click_bases(struct Window *w, int mx, int my)
{
    struct UtilBasesLayout l;
    util_bases_layout(w, &l);

    if (point_in_rect(mx, my, l.clr_btn.x, l.clr_btn.y, l.clr_btn.w, l.clr_btn.h)) {
        util_base_val = 0;
        util_base_valid = 1;
        util_base_in[0] = 0;
        return 1;
    }

    static const char *const row_tags[6] = { "DEC", "i32", "HEX", "OCT", "BIN", "ASCII" };
    for (int i = 0; i < 6; i++) {
        struct UtilRect r = l.conv_rows[i];
        if (point_in_rect(mx, my, r.x, r.y, r.w, r.h)) {
            char disp[48], copy_buf[48];
            util_base_row_value(i, disp, sizeof(disp), copy_buf, sizeof(copy_buf));
            util_copy_text(copy_buf, row_tags[i]);
            return 1;
        }
    }

    for (int i = 0; i < 16; i++) {
        struct UtilRect b = l.bits[i];
        if (point_in_rect(mx, my, b.x, b.y - 12, b.w, b.h + 12)) {
            int bit_idx = 15 - i;
            util_base_val ^= (1u << bit_idx);
            util_sync_base_input();
            return 1;
        }
    }

    for (int i = 0; i < 5; i++) {
        struct UtilRect a = l.actions[i];
        if (!point_in_rect(mx, my, a.x, a.y, a.w, a.h)) continue;
        if (i == 0) {
            util_base_val <<= 1;
            util_sync_base_input();
        } else if (i == 1) {
            util_base_val >>= 1;
            util_sync_base_input();
        } else if (i == 2) {
            util_base_val = ~util_base_val;
            util_sync_base_input();
        } else if (i == 3) {
            util_base_val = 0;
            util_base_valid = 1;
            str_copy(util_base_in, "0", sizeof(util_base_in));
        } else if (i == 4) {
            char hex[16];
            util_fmt_hex32(util_base_val, hex, sizeof(hex));
            util_copy_text(hex, "HEX");
        }
        return 1;
    }
    return 1;
}

static int util_key_bases(int key)
{
    int len = k_strlen(util_base_in);
    if (key == KEY_BACKSPACE) {
        if (len > 0) {
            util_base_in[len - 1] = 0;
            u32 parsed = util_base_val;
            util_base_valid = util_parse_base(util_base_in, &parsed);
            if (util_base_valid) util_base_val = parsed;
        }
        return 1;
    }
    if (key == KEY_DELETE || key == 21) {
        util_base_in[0] = 0;
        util_base_val = 0;
        util_base_valid = 1;
        return 1;
    }
    if (key == KEY_UP) {
        util_base_val++;
        util_sync_base_input();
        return 1;
    }
    if (key == KEY_DOWN) {
        util_base_val--;
        util_sync_base_input();
        return 1;
    }
    if (key == 3) {
        char hex[16];
        util_fmt_hex32(util_base_val, hex, sizeof(hex));
        util_copy_text(hex, "HEX");
        return 1;
    }
    if (key == 22) {
        str_copy(util_base_in, desktop_clipboard, sizeof(util_base_in));
        u32 parsed = util_base_val;
        util_base_valid = util_parse_base(util_base_in, &parsed);
        if (util_base_valid) util_base_val = parsed;
        return 1;
    }
    int in_char_lit = (len > 0 && util_base_in[0] == '\'');
    if (!in_char_lit && key == '~') {
        util_base_val = ~util_base_val;
        util_sync_base_input();
        return 1;
    }
    if (!in_char_lit && key == '<') {
        util_base_val <<= 1;
        util_sync_base_input();
        return 1;
    }
    if (!in_char_lit && key == '>') {
        util_base_val >>= 1;
        util_sync_base_input();
        return 1;
    }
    if (key >= 32 && key <= 126) {
        int allowed = in_char_lit ||
                      (key >= '0' && key <= '9') ||
                      (key >= 'a' && key <= 'f') ||
                      (key >= 'A' && key <= 'F') ||
                      key == 'x' || key == 'X' ||
                      key == 'b' || key == 'B' ||
                      key == '\'' || key == '-' || key == '_';
        if (!allowed) return 0;
        if (len + 1 < (int)sizeof(util_base_in)) {
            util_base_in[len] = (char)key;
            util_base_in[len + 1] = 0;
            u32 parsed = util_base_val;
            util_base_valid = util_parse_base(util_base_in, &parsed);
            if (util_base_valid) util_base_val = parsed;
        }
        return 1;
    }
    return 0;
}

/* ==================== Tab 2: RGB / #Hex Color Picker =================== */

struct UtilColorLayout {
    struct UtilRect prev_card;
    struct UtilRect swatch;
    struct UtilRect copy_hex_btn;
    struct UtilRect copy_rgb_btn;
    struct UtilRect sliders_card;
    struct UtilRect dec_btn[3];
    struct UtilRect bar[3];
    struct UtilRect inc_btn[3];
    int val_x;
    int badge_x;
    struct UtilRect presets_card;
    struct UtilRect presets[UTIL_PRESET_COUNT];
};

static void util_color_layout(const struct Window *w, struct UtilColorLayout *l)
{
    int x, y, cw, body_y, body_h, status_y;
    util_frame_metrics(w, &x, &y, &cw, &body_y, &body_h, &status_y);

    int prev_h = body_h >= 290 ? 108 : 94;
    l->prev_card = (struct UtilRect){ x, body_y, cw, prev_h };

    int sw_w = cw * 36 / 100;
    if (sw_w < 88) sw_w = 88;
    if (sw_w > 176) sw_w = 176;
    l->swatch = (struct UtilRect){ x + 8, body_y + 8, sw_w, prev_h - 16 };

    int info_x = l->swatch.x + l->swatch.w + 10;
    int info_right = x + cw - 8;
    int hex_bw = 86;
    int rgb_bw = 74;
    if (info_right - info_x < 150) { hex_bw = 76; rgb_bw = 0; }
    l->copy_hex_btn = (struct UtilRect){ info_right - hex_bw, body_y + 8, hex_bw, 22 };
    l->copy_rgb_btn = (struct UtilRect){ info_right - rgb_bw, body_y + 33, rgb_bw, 20 };

    int sl_y = body_y + prev_h + 6;
    int sl_h = 92;
    l->sliders_card = (struct UtilRect){ x, sl_y, cw, sl_h };
    l->badge_x = x + 8;
    int btn_w = 32;
    int val_w = 28;
    l->val_x = x + cw - 8 - val_w;
    int dec_x = l->badge_x + 24;
    int inc_x = l->val_x - 4 - btn_w;
    int bar_x = dec_x + btn_w + 6;
    int bar_w = inc_x - 6 - bar_x;
    if (bar_w < 20) bar_w = 20;

    for (int c = 0; c < 3; c++) {
        int ry = sl_y + 7 + c * 28;
        l->dec_btn[c] = (struct UtilRect){ dec_x, ry, btn_w, 22 };
        l->bar[c]     = (struct UtilRect){ bar_x, ry + 2, bar_w, 18 };
        l->inc_btn[c] = (struct UtilRect){ inc_x, ry, btn_w, 22 };
    }

    int pr_y = sl_y + sl_h + 6;
    int pr_h = body_y + body_h - pr_y;
    if (pr_h < 48) pr_h = 48;
    l->presets_card = (struct UtilRect){ x, pr_y, cw, pr_h };

    int pgap = 4;
    int pw = (cw - 16 - (UTIL_PRESET_COUNT - 1) * pgap) / UTIL_PRESET_COUNT;
    if (pw < 12) pw = 12;
    int ph = pr_h - 26;
    if (ph < 16) ph = 16;
    if (ph > 34) ph = 34;
    int ptotal = UTIL_PRESET_COUNT * pw + (UTIL_PRESET_COUNT - 1) * pgap;
    int px0 = x + (cw - ptotal) / 2;
    int py0 = pr_y + 20;
    for (int i = 0; i < UTIL_PRESET_COUNT; i++)
        l->presets[i] = (struct UtilRect){ px0 + i * (pw + pgap), py0, pw, ph };
}

static u8 *util_channel_ptr(int c)
{
    if (c == 0) return &util_col_r;
    if (c == 1) return &util_col_g;
    return &util_col_b;
}

static void util_draw_color(struct Window *w)
{
    struct UtilColorLayout l;
    util_color_layout(w, &l);

    u32 col = RGB(util_col_r, util_col_g, util_col_b);
    u32 luma_x1000 = (u32)util_col_r * 299u + (u32)util_col_g * 587u + (u32)util_col_b * 114u;
    u32 luma = (luma_x1000 + 500u) / 1000u;
    int use_black = (luma_x1000 >= 128000u);
    u32 contrast_fg = use_black ? RGB(16, 22, 28) : RGB(255, 255, 255);

    char hex_str[12], rgb_str[28], rgb565_str[24];
    util_fmt_color_hex(util_col_r, util_col_g, util_col_b, hex_str, sizeof(hex_str));
    str_copy(rgb_str, "RGB(", sizeof(rgb_str));
    append_u32(rgb_str, sizeof(rgb_str), util_col_r);
    append_str(rgb_str, sizeof(rgb_str), ", ");
    append_u32(rgb_str, sizeof(rgb_str), util_col_g);
    append_str(rgb_str, sizeof(rgb_str), ", ");
    append_u32(rgb_str, sizeof(rgb_str), util_col_b);
    append_str(rgb_str, sizeof(rgb_str), ")");

    u16 c565 = (u16)((((u32)util_col_r & 0xF8u) << 8) |
                     (((u32)util_col_g & 0xFCu) << 3) |
                     ((u32)util_col_b >> 3));
    str_copy(rgb565_str, "RGB565 ", sizeof(rgb565_str));
    {
        char h16[8];
        util_fmt_hex16(c565, h16, sizeof(h16));
        append_str(rgb565_str, sizeof(rgb565_str), h16);
    }

    /* Live Preview Card */
    ui_card(l.prev_card.x, l.prev_card.y, l.prev_card.w, l.prev_card.h);
    fill_rect(l.swatch.x, l.swatch.y, l.swatch.w, l.swatch.h, col);
    draw_rect(l.swatch.x, l.swatch.y, l.swatch.w, l.swatch.h, ui_shade(col, -45));
    draw_rect(l.swatch.x + 1, l.swatch.y + 1, l.swatch.w - 2, l.swatch.h - 2, RGB(255, 255, 255));
    {
        int hw = k_strlen(hex_str) * FONT_W;
        int cy = l.swatch.y + l.swatch.h / 2 - 14;
        if (hw <= l.swatch.w - 8)
            draw_text(l.swatch.x + (l.swatch.w - hw) / 2, cy, hex_str, contrast_fg, col);
        const char *sample = "Aa Bb 123";
        int sw = k_strlen(sample) * FONT_W;
        if (sw <= l.swatch.w - 8)
            draw_text(l.swatch.x + (l.swatch.w - sw) / 2, cy + 16, sample, contrast_fg, col);
    }

    int info_x = l.swatch.x + l.swatch.w + 10;
    int info_w = l.copy_hex_btn.x - info_x - 4;
    if (info_w < 40) info_w = 40;
    wm_text_fit(info_x, l.prev_card.y + 13, info_w, hex_str, RGB(18, 36, 50), RGB(255, 255, 255));
    util_button(l.copy_hex_btn.x, l.copy_hex_btn.y, l.copy_hex_btn.w, l.copy_hex_btn.h, "Copy #Hex", 1);

    int rgb_w = l.copy_rgb_btn.w > 0 ? (l.copy_rgb_btn.x - info_x - 4) : (l.prev_card.x + l.prev_card.w - 8 - info_x);
    wm_text_fit(info_x, l.prev_card.y + 37, rgb_w, rgb_str, RGB(44, 60, 74), RGB(255, 255, 255));
    if (l.copy_rgb_btn.w > 0)
        util_button(l.copy_rgb_btn.x, l.copy_rgb_btn.y, l.copy_rgb_btn.w, l.copy_rgb_btn.h, "Copy RGB", 0);

    int full_info_w = l.prev_card.x + l.prev_card.w - 8 - info_x;
    wm_text_fit(info_x, l.prev_card.y + 56, full_info_w, rgb565_str, RGB(78, 94, 108), RGB(255, 255, 255));

    {
        const char *rec = use_black ? "Black text" : "White text";
        u32 badge_bg = use_black ? RGB(236, 240, 244) : RGB(30, 42, 54);
        u32 badge_fg = use_black ? RGB(18, 26, 34) : RGB(255, 255, 255);
        int by = l.prev_card.y + l.prev_card.h - 23;
        ui_badge(info_x, by, rec, badge_bg, badge_fg);
        int bw = k_strlen(rec) * FONT_W + 16;
        if (info_x + bw + 72 <= l.prev_card.x + l.prev_card.w - 6) {
            char lbuf[20];
            str_copy(lbuf, "Luma ", sizeof(lbuf));
            append_u32(lbuf, sizeof(lbuf), luma);
            draw_text(info_x + bw + 4, by + 3, lbuf, RGB(94, 108, 120), RGB(255, 255, 255));
        }
    }

    /* Interactive R, G, B Bars Card */
    ui_card(l.sliders_card.x, l.sliders_card.y, l.sliders_card.w, l.sliders_card.h);
    static const char *const ch_names[3] = { "R", "G", "B" };
    static const u32 ch_colors[3] = { RGB(214, 58, 64), RGB(34, 168, 92), RGB(44, 122, 220) };

    for (int c = 0; c < 3; c++) {
        u8 val = *util_channel_ptr(c);
        struct UtilRect br = l.bar[c];
        int selected = (c == (int)util_col_chan);

        fill_rect(l.badge_x, l.dec_btn[c].y + 2, 18, 18, ch_colors[c]);
        draw_rect(l.badge_x, l.dec_btn[c].y + 2, 18, 18, selected ? RGB(16, 24, 34) : ui_shade(ch_colors[c], -35));
        draw_text(l.badge_x + 5, l.dec_btn[c].y + 5, ch_names[c], RGB(255, 255, 255), ch_colors[c]);

        util_button(l.dec_btn[c].x, l.dec_btn[c].y, l.dec_btn[c].w, l.dec_btn[c].h, "-10", 0);

        /* Smooth live gradient along the channel bar */
        int denom = br.w > 1 ? br.w - 1 : 1;
        for (int i = 0; i < br.w; i++) {
            u8 step = (u8)((i * 255) / denom);
            u32 gcol = c == 0 ? RGB(step, util_col_g, util_col_b) :
                       c == 1 ? RGB(util_col_r, step, util_col_b) :
                                RGB(util_col_r, util_col_g, step);
            fill_rect(br.x + i, br.y, 1, br.h, gcol);
        }
        draw_rect(br.x, br.y, br.w, br.h, selected ? RGB(30, 48, 64) : RGB(150, 164, 174));

        /* Crisp high-contrast thumb indicator */
        int tx = br.x + ((int)val * denom) / 255;
        if (tx < br.x + 2) tx = br.x + 2;
        if (tx > br.x + br.w - 3) tx = br.x + br.w - 3;
        fill_rect(tx - 2, br.y - 2, 5, br.h + 4, RGB(255, 255, 255));
        draw_rect(tx - 3, br.y - 2, 7, br.h + 4, RGB(20, 32, 44));

        util_button(l.inc_btn[c].x, l.inc_btn[c].y, l.inc_btn[c].w, l.inc_btn[c].h, "+10", 0);

        char vbuf[8];
        vbuf[0] = 0;
        append_u32(vbuf, sizeof(vbuf), val);
        int vw = k_strlen(vbuf) * FONT_W;
        draw_text(l.val_x + (28 - vw), l.dec_btn[c].y + 5, vbuf, RGB(20, 42, 58), RGB(255, 255, 255));
    }

    /* 12 Quick Preset Swatches Card */
    ui_card(l.presets_card.x, l.presets_card.y, l.presets_card.w, l.presets_card.h);
    draw_text(l.presets_card.x + 8, l.presets_card.y + 4, "Presets", RGB(72, 86, 98), RGB(255, 255, 255));
    if (l.presets_card.w >= 300) {
        const char *hint = "R/r G/g B/b or Arrows";
        int hw = k_strlen(hint) * FONT_W;
        draw_text(l.presets_card.x + l.presets_card.w - hw - 8, l.presets_card.y + 4, hint, RGB(118, 130, 140), RGB(255, 255, 255));
    }
    for (int i = 0; i < UTIL_PRESET_COUNT; i++) {
        struct UtilRect p = l.presets[i];
        u32 pcol = RGB(util_presets[i].r, util_presets[i].g, util_presets[i].b);
        int exact = (util_col_r == util_presets[i].r &&
                     util_col_g == util_presets[i].g &&
                     util_col_b == util_presets[i].b);
        int hovered = point_in_rect(ui_hover_x, ui_hover_y, p.x, p.y, p.w, p.h);
        fill_rect(p.x, p.y, p.w, p.h, pcol);
        draw_rect(p.x, p.y, p.w, p.h, exact ? RGB(16, 26, 36) : hovered ? accent_color() : RGB(150, 162, 170));
        if (exact)
            draw_rect(p.x + 1, p.y + 1, p.w - 2, p.h - 2, RGB(255, 255, 255));
    }
}

static void util_adjust_channel(int c, int delta)
{
    u8 *p = util_channel_ptr(c);
    int v = (int)(*p) + delta;
    if (v < 0) v = 0;
    if (v > 255) v = 255;
    *p = (u8)v;
    util_col_chan = (u8)c;
}

static int util_click_color(struct Window *w, int mx, int my)
{
    struct UtilColorLayout l;
    util_color_layout(w, &l);

    if (point_in_rect(mx, my, l.copy_hex_btn.x, l.copy_hex_btn.y, l.copy_hex_btn.w, l.copy_hex_btn.h)) {
        char hex[12];
        util_fmt_color_hex(util_col_r, util_col_g, util_col_b, hex, sizeof(hex));
        util_copy_text(hex, "Hex");
        return 1;
    }
    if (l.copy_rgb_btn.w > 0 &&
        point_in_rect(mx, my, l.copy_rgb_btn.x, l.copy_rgb_btn.y, l.copy_rgb_btn.w, l.copy_rgb_btn.h)) {
        char rgb[28];
        str_copy(rgb, "RGB(", sizeof(rgb));
        append_u32(rgb, sizeof(rgb), util_col_r);
        append_str(rgb, sizeof(rgb), ", ");
        append_u32(rgb, sizeof(rgb), util_col_g);
        append_str(rgb, sizeof(rgb), ", ");
        append_u32(rgb, sizeof(rgb), util_col_b);
        append_str(rgb, sizeof(rgb), ")");
        util_copy_text(rgb, "RGB");
        return 1;
    }

    for (int c = 0; c < 3; c++) {
        if (point_in_rect(mx, my, l.dec_btn[c].x, l.dec_btn[c].y, l.dec_btn[c].w, l.dec_btn[c].h)) {
            util_adjust_channel(c, -10);
            return 1;
        }
        if (point_in_rect(mx, my, l.inc_btn[c].x, l.inc_btn[c].y, l.inc_btn[c].w, l.inc_btn[c].h)) {
            util_adjust_channel(c, 10);
            return 1;
        }
        if (point_in_rect(mx, my, l.bar[c].x, l.bar[c].y - 3, l.bar[c].w, l.bar[c].h + 6)) {
            int denom = l.bar[c].w > 1 ? l.bar[c].w - 1 : 1;
            int rel = mx - l.bar[c].x;
            int val = (rel * 255 + denom / 2) / denom;
            if (val < 0) val = 0;
            if (val > 255) val = 255;
            *util_channel_ptr(c) = (u8)val;
            util_col_chan = (u8)c;
            return 1;
        }
    }

    for (int i = 0; i < UTIL_PRESET_COUNT; i++) {
        struct UtilRect p = l.presets[i];
        if (point_in_rect(mx, my, p.x, p.y, p.w, p.h)) {
            util_col_r = util_presets[i].r;
            util_col_g = util_presets[i].g;
            util_col_b = util_presets[i].b;
            {
                char msg[72], hex[12];
                util_fmt_color_hex(util_col_r, util_col_g, util_col_b, hex, sizeof(hex));
                str_copy(msg, "Preset: ", sizeof(msg));
                append_str(msg, sizeof(msg), util_presets[i].name);
                append_str(msg, sizeof(msg), " (");
                append_str(msg, sizeof(msg), hex);
                append_str(msg, sizeof(msg), ")");
                util_set_status(msg);
            }
            return 1;
        }
    }
    return 1;
}

static int util_key_color(int key)
{
    if (key == 'R') { util_adjust_channel(0, 5); return 1; }
    if (key == 'r') { util_adjust_channel(0, -5); return 1; }
    if (key == 'G') { util_adjust_channel(1, 5); return 1; }
    if (key == 'g') { util_adjust_channel(1, -5); return 1; }
    if (key == 'B') { util_adjust_channel(2, 5); return 1; }
    if (key == 'b') { util_adjust_channel(2, -5); return 1; }
    if (key == KEY_UP) {
        util_col_chan = (u8)((util_col_chan + 2u) % 3u);
        return 1;
    }
    if (key == KEY_DOWN) {
        util_col_chan = (u8)((util_col_chan + 1u) % 3u);
        return 1;
    }
    if (key == KEY_LEFT || key == KEY_RIGHT) {
        int step = keyboard_shift ? 10 : 1;
        util_adjust_channel((int)util_col_chan, key == KEY_LEFT ? -step : step);
        return 1;
    }
    if (key == 3) {
        char hex[12];
        util_fmt_color_hex(util_col_r, util_col_g, util_col_b, hex, sizeof(hex));
        util_copy_text(hex, "Hex");
        return 1;
    }
    if (key == 22) {
        const char *s = desktop_clipboard;
        if (*s == '#') s++;
        int d[6];
        for (int i = 0; i < 6; i++) {
            d[i] = util_hex_val(s[i]);
            if (d[i] < 0) return 1;
        }
        util_col_r = (u8)((d[0] << 4) | d[1]);
        util_col_g = (u8)((d[2] << 4) | d[3]);
        util_col_b = (u8)((d[4] << 4) | d[5]);
        util_set_status("Applied #Hex from clipboard");
        return 1;
    }
    return 0;
}

/* =========================== Exported API ============================ */

static void app_util_init(void)
{
    util_inited = 1;
    util_tab = UTIL_TAB_UNITS;
    util_status[0] = 0;
    util_status_ms = 0;

    util_unit_cat = 0;
    util_unit_src = 0;
    str_copy(util_unit_in, "1", sizeof(util_unit_in));

    util_base_val = 42u;
    util_base_valid = 1;
    str_copy(util_base_in, "42", sizeof(util_base_in));

    util_col_r = 42;
    util_col_g = 142;
    util_col_b = 180;
    util_col_chan = 0;
}

static void app_util_draw(struct Window *w)
{
    if (!util_inited) app_util_init();

    static const char *const tab_names[3] = { "Units", "Bases", "Color" };
    for (int i = 0; i < 3; i++) {
        struct UtilRect t = util_tab_rect(w, i);
        util_button(t.x, t.y, t.w, t.h, tab_names[i], util_tab == i);
    }

    if (util_tab == UTIL_TAB_UNITS) util_draw_units(w);
    else if (util_tab == UTIL_TAB_BASES) util_draw_bases(w);
    else util_draw_color(w);

    int x, y, cw, body_y, body_h, status_y;
    util_frame_metrics(w, &x, &y, &cw, &body_y, &body_h, &status_y);
    fill_rect(w->x + 1, status_y, w->w - 2, 19, RGB(232, 238, 241));
    ui_hline(w->x + 1, status_y, w->w - 2, RGB(204, 214, 220));

    int show_msg = util_status[0] && (u32)(platform_ticks_ms() - util_status_ms) < 3500u;
    const char *left = show_msg ? util_status :
                       util_tab == UTIL_TAB_UNITS ? "Type value  Left/Right cat  Click row copy" :
                       util_tab == UTIL_TAB_BASES ? "Type DEC/0x/0b/'A'  Click bits/rows" :
                                                    "Click RGB bars  R/r G/g B/b  Ctrl+C copy";
    const char *right = "Tab: switch";
    int rw = k_strlen(right) * FONT_W;
    int show_right = w->w >= 340;
    int lw = w->w - 16 - (show_right ? rw + 10 : 0);
    if (lw < 20) lw = 20;
    wm_text_fit(w->x + 8, status_y + 4, lw, left,
                show_msg ? ui_shade(accent_color(), -35) : RGB(86, 98, 108), RGB(232, 238, 241));
    if (show_right)
        draw_text(w->x + w->w - rw - 8, status_y + 4, right, RGB(110, 122, 132), RGB(232, 238, 241));
}

static int app_util_key(int key)
{
    if (!util_inited) app_util_init();

    if (key == KEY_TAB) {
        util_tab = (util_tab + (keyboard_shift ? 2 : 1)) % 3;
        return 1;
    }
    if (util_tab == UTIL_TAB_UNITS) return util_key_units(key);
    if (util_tab == UTIL_TAB_BASES) return util_key_bases(key);
    return util_key_color(key);
}

static int app_util_click(struct Window *w, int x, int y)
{
    if (!util_inited) app_util_init();

    for (int i = 0; i < 3; i++) {
        struct UtilRect t = util_tab_rect(w, i);
        if (point_in_rect(x, y, t.x, t.y, t.w, t.h)) {
            util_tab = i;
            return 1;
        }
    }
    if (util_tab == UTIL_TAB_UNITS) return util_click_units(w, x, y);
    if (util_tab == UTIL_TAB_BASES) return util_click_bases(w, x, y);
    return util_click_color(w, x, y);
}
