/*
 * VibeOS Scientific & Programmer Calculator (app_calc.inc)
 *
 * Freestanding 32-bit x86 kernel implementation (no libc, no libm, no libgcc
 * 64-bit division helpers). Provides:
 *   - Freestanding IEEE-754 / x87 double-precision math helpers
 *   - Freestanding 64-bit shift-subtract unsigned divmod
 *   - Shared recursive-descent expression parser & evaluator (calc_eval_str)
 *   - Studio GUI calculator with STD / SCI / PROG modes, memory registers,
 *     clipboard copy/paste, and 14-entry history tape (~2.1 KiB BSS total)
 */

typedef unsigned long long calc_u64;
typedef long long calc_i64;

#define CALC_PI       3.14159265358979323846
#define CALC_HALF_PI  1.57079632679489661923
#define CALC_TWO_PI   6.28318530717958647692
#define CALC_E        2.71828182845904523536
#define CALC_LN2      0.69314718055994530942
#define CALC_LN10     2.30258509299404568402
#define CALC_SQRT2    1.41421356237309504880

/* Exact 24-bit-mantissa Cody-Waite decompositions for high-precision range reduction. */
#define CALC_TWO_PI_1 6.283185005187988
#define CALC_TWO_PI_2 3.0199157663446385e-07
#define CALC_TWO_PI_3 2.1561211432632476e-14
#define CALC_LN2_HI   0.6931471228599548
#define CALC_LN2_LO   5.7699990475432854e-08

#define CALC_INPUT_MAX   96
#define CALC_RESULT_MAX  48
#define CALC_TAPE_MAX    14
#define CALC_MAX_DEPTH   48

#define CALC_MODE_STD    0
#define CALC_MODE_SCI    1
#define CALC_MODE_PROG   2

/* =====================================================================
 * Freestanding IEEE-754 Bit Helpers & 64-bit DivMod (Zero libgcc)
 * ===================================================================== */

static calc_u64 calc_d2bits(double x)
{
    union { double d; calc_u64 u; } v;
    v.d = x;
    return v.u;
}

static double calc_bits2d(calc_u64 u)
{
    union { double d; calc_u64 u; } v;
    v.u = u;
    return v.d;
}

static double calc_nan(void)
{
    return calc_bits2d(0x7ff8000000000000ULL);
}

static double calc_inf(void)
{
    return calc_bits2d(0x7ff0000000000000ULL);
}

static int calc_isnan(double x)
{
    calc_u64 u = calc_d2bits(x);
    return ((u >> 52) & 0x7ffULL) == 0x7ffULL && (u & 0x000fffffffffffffULL) != 0ULL;
}

static int calc_isinf(double x)
{
    calc_u64 u = calc_d2bits(x);
    return ((u >> 52) & 0x7ffULL) == 0x7ffULL && (u & 0x000fffffffffffffULL) == 0ULL;
}

static int calc_isfinite(double x)
{
    return ((calc_d2bits(x) >> 52) & 0x7ffULL) != 0x7ffULL;
}

static calc_u64 calc_u64_divmod(calc_u64 num, calc_u64 den, calc_u64 *rem_out)
{
    calc_u64 q = 0, r = 0;
    if (den == 0ULL) {
        if (rem_out) *rem_out = 0ULL;
        return 0ULL;
    }
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((num >> i) & 1ULL);
        if (r >= den) {
            r -= den;
            q |= (1ULL << i);
        }
    }
    if (rem_out) *rem_out = r;
    return q;
}

/* Convert integer <-> double using only native 32-bit signed fildl / IEEE bits
 * so GCC -m32 -nostdlib never emits __fixunsdfdi or __floatundidf. */
static double calc_u32_to_d(u32 v)
{
    i32 hi = (i32)(v >> 1);
    i32 lo = (i32)(v & 1u);
    return (double)hi * 2.0 + (double)lo;
}

static double calc_u64_to_d(calc_u64 v)
{
    return calc_u32_to_d((u32)(v >> 32)) * 4294967296.0 +
           calc_u32_to_d((u32)(v & 0xffffffffu));
}

static double calc_i64_to_d(calc_i64 v)
{
    if (v < 0) return -calc_u64_to_d((calc_u64)(-(v + 1)) + 1ULL);
    return calc_u64_to_d((calc_u64)v);
}

static calc_u64 calc_d_to_u64(double x)
{
    if (calc_isnan(x) || x < 0.0) return 0ULL;
    calc_u64 u = calc_d2bits(x);
    int exp = (int)((u >> 52) & 0x7ffULL) - 1023;
    if (exp < 0) return 0ULL;
    if (exp >= 64) return 0xffffffffffffffffULL;
    calc_u64 mant = (u & 0x000fffffffffffffULL) | (1ULL << 52);
    if (exp >= 52) return mant << (exp - 52);
    return mant >> (52 - exp);
}

static calc_i64 calc_d_to_i64(double x)
{
    if (calc_isnan(x)) return 0;
    int neg = (int)(calc_d2bits(x) >> 63);
    calc_u64 mag = calc_d_to_u64(neg ? -x : x);
    if (neg) {
        if (mag >= 0x8000000000000000ULL) return (calc_i64)0x8000000000000000ULL;
        return -(calc_i64)mag;
    }
    if (mag >= 0x7fffffffffffffffULL) return (calc_i64)0x7fffffffffffffffULL;
    return (calc_i64)mag;
}

static double calc_ldexp(double x, int k)
{
    while (k > 512) {
        x *= calc_bits2d((calc_u64)(512 + 1023) << 52);
        k -= 512;
    }
    while (k < -512) {
        x *= calc_bits2d((calc_u64)(-512 + 1023) << 52);
        k += 512;
    }
    return x * calc_bits2d((calc_u64)(k + 1023) << 52);
}

/* =====================================================================
 * Freestanding Double-Precision Math Library
 * ===================================================================== */

static double calc_fabs(double x)
{
    return calc_bits2d(calc_d2bits(x) & 0x7fffffffffffffffULL);
}

static double calc_floor(double x)
{
    if (!calc_isfinite(x)) return x;
    calc_u64 u = calc_d2bits(x);
    int exp = (int)((u >> 52) & 0x7ffULL) - 1023;
    if (exp >= 52) return x;
    if (exp < 0) {
        if (x == 0.0) return 0.0;
        return x < 0.0 ? -1.0 : 0.0;
    }
    calc_u64 frac_mask = (1ULL << (52 - exp)) - 1ULL;
    if ((u & frac_mask) == 0ULL) return x;
    double trunc = calc_bits2d(u & ~frac_mask);
    return x < 0.0 ? trunc - 1.0 : trunc;
}

static double calc_ceil(double x)
{
    if (!calc_isfinite(x)) return x;
    if (x == 0.0) return 0.0;
    double r = -calc_floor(-x);
    return r == 0.0 ? 0.0 : r;
}

static double calc_sqrt(double x)
{
    if (calc_isnan(x) || x < 0.0) return calc_nan();
    if (x == 0.0 || calc_isinf(x)) return x;

    double scaled = x;
    int scale_shift = 0;
    calc_u64 u = calc_d2bits(scaled);
    int exp = (int)((u >> 52) & 0x7ffULL) - 1023;
    if (exp == -1023) {
        /* Subnormal: scale up by 2^54, then undo by 2^-27 at end. */
        scaled = calc_ldexp(scaled, 54);
        scale_shift = -27;
        u = calc_d2bits(scaled);
        exp = (int)((u >> 52) & 0x7ffULL) - 1023;
    }

    int half_exp = (exp >= 0) ? (exp >> 1) : -((-exp + 1) >> 1);
    double g = calc_bits2d((calc_u64)(half_exp + 1023) << 52);
    for (int i = 0; i < 8; i++) {
        g = 0.5 * (g + scaled / g);
    }
    if (scale_shift) g = calc_ldexp(g, scale_shift);
    return g;
}

static double calc_pow_int(double base, int exp)
{
    if (exp == 0) return 1.0;
    int neg = exp < 0;
    u32 e = neg ? (u32)(-(exp + 1)) + 1u : (u32)exp;
    double res = 1.0;
    double b = base;
    while (e) {
        if (e & 1u) res *= b;
        e >>= 1;
        if (e) b *= b;
    }
    if (neg) {
        if (res == 0.0) return calc_inf();
        return 1.0 / res;
    }
    return res;
}

static double calc_exp(double x)
{
    if (calc_isnan(x)) return calc_nan();
    if (x > 709.782712893384) return calc_inf();
    if (x < -745.133219101941) return 0.0;

    int k = (int)calc_d_to_i64(calc_floor(x / CALC_LN2 + 0.5));
    double dk = (double)k;
    double r = (x - dk * CALC_LN2_HI) - dk * CALC_LN2_LO;

    double sum = 1.0;
    double term = 1.0;
    for (int n = 1; n <= 24; n++) {
        term *= r / (double)n;
        sum += term;
        if (calc_fabs(term) < 1e-17 * sum) break;
    }
    return calc_ldexp(sum, k);
}

static double calc_ln(double x)
{
    if (calc_isnan(x) || x <= 0.0) return calc_nan();
    if (calc_isinf(x)) return calc_inf();

    calc_u64 u = calc_d2bits(x);
    int e = (int)((u >> 52) & 0x7ffULL) - 1023;
    if (e == -1023) {
        x = calc_ldexp(x, 54);
        u = calc_d2bits(x);
        e = (int)((u >> 52) & 0x7ffULL) - 1023 - 54;
    }
    double m = calc_bits2d((u & 0x000fffffffffffffULL) | (1023ULL << 52));
    if (m > CALC_SQRT2) {
        m *= 0.5;
        e += 1;
    }

    double t = (m - 1.0) / (m + 1.0);
    double t2 = t * t;
    double term = t;
    double sum = t;
    for (int k = 3; k <= 31; k += 2) {
        term *= t2;
        double delta = term / (double)k;
        sum += delta;
        if (calc_fabs(delta) < 1e-17) break;
    }
    double de = (double)e;
    return 2.0 * sum + de * CALC_LN2_HI + de * CALC_LN2_LO;
}

static double calc_pow(double base, double exp)
{
    if (calc_isnan(base) || calc_isnan(exp)) return calc_nan();
    if (exp == 0.0) return 1.0;
    if (base == 1.0) return 1.0;
    if (base == 0.0) {
        if (exp > 0.0) return 0.0;
        return calc_nan();
    }
    if (calc_floor(exp) == exp && calc_fabs(exp) <= 1000000000.0) {
        return calc_pow_int(base, (int)calc_d_to_i64(exp));
    }
    if (base < 0.0) return calc_nan();
    return calc_exp(exp * calc_ln(base));
}

static double calc_reduce_angle(double x)
{
    if (x >= -CALC_PI && x <= CALC_PI) return x;
    double k = calc_floor(x / CALC_TWO_PI + 0.5);
    double r = ((x - k * CALC_TWO_PI_1) - k * CALC_TWO_PI_2) - k * CALC_TWO_PI_3;
    for (int i = 0; i < 4 && r > CALC_PI; i++) r -= CALC_TWO_PI;
    for (int i = 0; i < 4 && r < -CALC_PI; i++) r += CALC_TWO_PI;
    return r;
}

static double calc_sin(double x)
{
    if (!calc_isfinite(x) || calc_fabs(x) > 1e13) return calc_nan();
    double r = calc_reduce_angle(x);
    if (r > CALC_HALF_PI) r = CALC_PI - r;
    else if (r < -CALC_HALF_PI) r = -CALC_PI - r;

    double r2 = r * r;
    double term = r;
    double sum = r;
    for (int n = 1; n <= 13; n++) {
        term *= -r2 / (double)((2 * n) * (2 * n + 1));
        sum += term;
        if (calc_fabs(term) < 1e-17) break;
    }
    return sum;
}

static double calc_cos(double x)
{
    if (!calc_isfinite(x) || calc_fabs(x) > 1e13) return calc_nan();
    double r = calc_fabs(calc_reduce_angle(x));
    double sign = 1.0;
    if (r > CALC_HALF_PI) {
        r = CALC_PI - r;
        sign = -1.0;
    }

    double r2 = r * r;
    double term = 1.0;
    double sum = 1.0;
    for (int n = 1; n <= 13; n++) {
        term *= -r2 / (double)((2 * n - 1) * (2 * n));
        sum += term;
        if (calc_fabs(term) < 1e-17) break;
    }
    return sign * sum;
}

static double calc_tan(double x)
{
    if (!calc_isfinite(x) || calc_fabs(x) > 1e13) return calc_nan();
    double c = calc_cos(x);
    if (calc_isnan(c) || calc_fabs(c) < 1e-15) return calc_nan();
    return calc_sin(x) / c;
}

/* =====================================================================
 * Calculator Persistent State (~2.1 KiB BSS Total)
 * ===================================================================== */

struct CalcTapeEntry {
    char expr[80];
    char result[40];
    double value;
};

static struct {
    struct CalcTapeEntry tape[CALC_TAPE_MAX];
    char expr[CALC_INPUT_MAX];
    char display[CALC_RESULT_MAX];
    char status[48];
    double ans;
    double mem;
    double last_val;
    int expr_len;
    int mode;
    int is_error;
    int just_eval;
    int tape_count;
    int tape_browse;
    int initialized;
} calc_st;

/* =====================================================================
 * Number Formatting Helpers (DEC / Scientific / HEX / OCT / BIN)
 * ===================================================================== */

static void calc_fmt_u64_base(calc_u64 v, u32 base, char *out, int cap)
{
    static const char digits[] = "0123456789ABCDEF";
    char rev[68];
    int n = 0;
    if (cap <= 0) return;
    if (base < 2u || base > 16u) base = 10u;
    if (v == 0ULL) {
        str_copy(out, "0", cap);
        return;
    }
    while (v != 0ULL && n < 66) {
        calc_u64 rem = 0ULL;
        v = calc_u64_divmod(v, (calc_u64)base, &rem);
        rev[n++] = digits[(u32)rem];
    }
    int pos = 0;
    while (n > 0 && pos < cap - 1) {
        out[pos++] = rev[--n];
    }
    out[pos] = 0;
}

static void calc_format_double(double val, char *out, int cap)
{
    static const calc_u64 pow10_u64[11] = {
        1ULL, 10ULL, 100ULL, 1000ULL, 10000ULL, 100000ULL,
        1000000ULL, 10000000ULL, 100000000ULL, 1000000000ULL, 10000000000ULL
    };
    static const double pow10_d[11] = {
        1.0, 10.0, 100.0, 1000.0, 10000.0, 100000.0,
        1000000.0, 10000000.0, 100000000.0, 1000000000.0, 10000000000.0
    };

    if (cap <= 0) return;
    out[0] = 0;
    if (!calc_isfinite(val)) {
        str_copy(out, "Domain error", cap);
        return;
    }
    if (val == 0.0) {
        str_copy(out, "0", cap);
        return;
    }

    int neg = val < 0.0;
    double a = calc_fabs(val);

    /* Exact integers up to 1e15 formatted cleanly with no decimal point. */
    if (a < 1e15 && calc_floor(a) == a) {
        char num[32];
        calc_fmt_u64_base(calc_d_to_u64(a), 10u, num, sizeof(num));
        if (neg && !(num[0] == '0' && num[1] == 0)) append_str(out, cap, "-");
        append_str(out, cap, num);
        return;
    }

    /* Scientific notation for very large or very small magnitudes. */
    if (a >= 1e12 || a < 1e-6) {
        int exp10 = 0;
        double m = a;
        while (m >= 1e100) { m *= 1e-100; exp10 += 100; }
        while (m >= 1e10)  { m *= 1e-10;  exp10 += 10;  }
        while (m >= 10.0)  { m *= 0.1;    exp10 += 1;   }
        while (m < 1e-100) { m *= 1e100;  exp10 -= 100; }
        while (m < 1e-10)  { m *= 1e10;   exp10 -= 10;  }
        while (m < 1.0)    { m *= 10.0;   exp10 -= 1;   }

        calc_u64 scaled = calc_d_to_u64(m * 1000000000.0 + 0.5);
        if (scaled >= 10000000000ULL) {
            scaled = calc_u64_divmod(scaled, 10ULL, NULL);
            exp10++;
        }
        calc_u64 frac = 0ULL;
        calc_u64 lead = calc_u64_divmod(scaled, 1000000000ULL, &frac);

        char tmp[40];
        int p = 0;
        if (neg) tmp[p++] = '-';
        tmp[p++] = (char)('0' + (u32)lead);
        if (frac != 0ULL) {
            char fbuf[12];
            for (int i = 8; i >= 0; i--) {
                calc_u64 rem = 0ULL;
                frac = calc_u64_divmod(frac, 10ULL, &rem);
                fbuf[i] = (char)('0' + (u32)rem);
            }
            int flen = 9;
            while (flen > 0 && fbuf[flen - 1] == '0') flen--;
            if (flen > 0) {
                tmp[p++] = '.';
                for (int i = 0; i < flen; i++) tmp[p++] = fbuf[i];
            }
        }
        tmp[p++] = 'e';
        tmp[p++] = exp10 >= 0 ? '+' : '-';
        tmp[p] = 0;
        str_copy(out, tmp, cap);
        append_u32(out, cap, (u32)(exp10 >= 0 ? exp10 : -exp10));
        return;
    }

    /* Fixed-point decimal in [1e-6, 1e12), trimmed cleanly to up to 12 sig digits. */
    double ip_d = calc_floor(a);
    calc_u64 ip = calc_d_to_u64(ip_d);
    double fp = a - ip_d;

    int int_digits = 0;
    if (ip == 0ULL) {
        int_digits = 0;
    } else {
        calc_u64 t = ip;
        while (t != 0ULL) {
            t = calc_u64_divmod(t, 10ULL, NULL);
            int_digits++;
        }
    }
    int frac_digits = 12 - int_digits;
    if (frac_digits > 10) frac_digits = 10;
    if (frac_digits < 0) frac_digits = 0;

    calc_u64 frac_scaled = calc_d_to_u64(fp * pow10_d[frac_digits] + 0.5);
    if (frac_scaled >= pow10_u64[frac_digits]) {
        frac_scaled = 0ULL;
        ip += 1ULL;
    }

    if (ip == 0ULL && frac_scaled == 0ULL) {
        str_copy(out, "0", cap);
        return;
    }

    char ibuf[24];
    calc_fmt_u64_base(ip, 10u, ibuf, sizeof(ibuf));
    if (neg) append_str(out, cap, "-");
    append_str(out, cap, ibuf);

    if (frac_digits > 0 && frac_scaled != 0ULL) {
        char fbuf[16];
        for (int i = frac_digits - 1; i >= 0; i--) {
            calc_u64 rem = 0ULL;
            frac_scaled = calc_u64_divmod(frac_scaled, 10ULL, &rem);
            fbuf[i] = (char)('0' + (u32)rem);
        }
        int flen = frac_digits;
        while (flen > 0 && fbuf[flen - 1] == '0') flen--;
        if (flen > 0) {
            fbuf[flen] = 0;
            append_str(out, cap, ".");
            append_str(out, cap, fbuf);
        }
    }
}

/* =====================================================================
 * Recursive-Descent Expression Parser & Evaluator
 *
 * Precedence (low -> high):
 *   1. Bitwise OR      : |
 *   2. Bitwise XOR     : ^
 *   3. Bitwise AND     : &
 *   4. Bit shifts      : <<, >>
 *   5. Additive        : +, -
 *   6. Multiplicative  : *, /, %
 *   7. Unary           : +, -, ~
 *   8. Power (R-assoc) : **
 *   9. Primary         : numbers (dec/float/0x/0b), constants/vars,
 *                        functions(...), (...)
 * ===================================================================== */

struct CalcParser {
    const char *p;
    const char *err;
    int depth;
};

static void calc_skip_ws(struct CalcParser *ps)
{
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\r' || *ps->p == '\n') {
        ps->p++;
    }
}

static void calc_set_err(struct CalcParser *ps, const char *msg)
{
    if (!ps->err) ps->err = msg;
}

static int calc_is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int calc_is_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int calc_hex_val(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static double calc_parse_bitor(struct CalcParser *ps);
static double calc_parse_unary(struct CalcParser *ps);

static double calc_parse_number(struct CalcParser *ps)
{
    calc_skip_ws(ps);
    const char *s = ps->p;

    /* Hexadecimal literal: 0x... / 0X... */
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        int count = 0;
        calc_u64 val = 0ULL;
        while (*s) {
            int hv = calc_hex_val(*s);
            if (hv < 0) break;
            if (count >= 16) {
                calc_set_err(ps, "Domain error");
                return 0.0;
            }
            val = (val << 4) | (calc_u64)hv;
            s++;
            count++;
        }
        if (count == 0 || calc_is_alpha(*s)) {
            calc_set_err(ps, "Syntax error");
            return 0.0;
        }
        ps->p = s;
        return calc_u64_to_d(val);
    }

    /* Binary literal: 0b... / 0B... */
    if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        s += 2;
        int count = 0;
        calc_u64 val = 0ULL;
        while (*s == '0' || *s == '1') {
            if (count >= 64) {
                calc_set_err(ps, "Domain error");
                return 0.0;
            }
            val = (val << 1) | (calc_u64)(*s - '0');
            s++;
            count++;
        }
        if (count == 0 || calc_is_digit(*s) || calc_is_alpha(*s)) {
            calc_set_err(ps, "Syntax error");
            return 0.0;
        }
        ps->p = s;
        return calc_u64_to_d(val);
    }

    /* Decimal integer or floating-point with optional exponent (e.g. 3.14, 1e-3). */
    double val = 0.0;
    int digits = 0;
    while (calc_is_digit(*s)) {
        val = val * 10.0 + (double)(*s - '0');
        s++;
        digits++;
    }
    if (*s == '.') {
        s++;
        double scale = 0.1;
        while (calc_is_digit(*s)) {
            val += (double)(*s - '0') * scale;
            scale *= 0.1;
            s++;
            digits++;
        }
    }
    if (digits == 0) {
        calc_set_err(ps, "Syntax error");
        return 0.0;
    }
    if (*s == 'e' || *s == 'E') {
        s++;
        int exp_sign = 1;
        if (*s == '+') {
            s++;
        } else if (*s == '-') {
            exp_sign = -1;
            s++;
        }
        int exp_digits = 0;
        int exp_val = 0;
        while (calc_is_digit(*s)) {
            if (exp_val < 10000) exp_val = exp_val * 10 + (*s - '0');
            s++;
            exp_digits++;
        }
        if (exp_digits == 0) {
            calc_set_err(ps, "Syntax error");
            return 0.0;
        }
        int signed_exp = exp_sign * exp_val;
        if (signed_exp > 308) {
            calc_set_err(ps, "Domain error");
            return 0.0;
        }
        if (signed_exp < -324) {
            val = 0.0;
        } else {
            val *= calc_pow_int(10.0, signed_exp);
        }
    }
    if (calc_is_alpha(*s)) {
        calc_set_err(ps, "Syntax error");
        return 0.0;
    }
    ps->p = s;
    if (!calc_isfinite(val)) {
        calc_set_err(ps, "Domain error");
        return 0.0;
    }
    return val;
}

static double calc_eval_func1(struct CalcParser *ps, const char *name, double a)
{
    double r = 0.0;
    if (str_eq_ci(name, "sin")) {
        r = calc_sin(a);
    } else if (str_eq_ci(name, "cos")) {
        r = calc_cos(a);
    } else if (str_eq_ci(name, "tan")) {
        r = calc_tan(a);
    } else if (str_eq_ci(name, "sqrt")) {
        if (a < 0.0) { calc_set_err(ps, "Domain error"); return 0.0; }
        r = calc_sqrt(a);
    } else if (str_eq_ci(name, "abs")) {
        r = calc_fabs(a);
    } else if (str_eq_ci(name, "ln")) {
        if (a <= 0.0) { calc_set_err(ps, "Domain error"); return 0.0; }
        r = calc_ln(a);
    } else if (str_eq_ci(name, "log")) {
        if (a <= 0.0) { calc_set_err(ps, "Domain error"); return 0.0; }
        r = calc_ln(a) / CALC_LN10;
    } else if (str_eq_ci(name, "exp")) {
        r = calc_exp(a);
    } else if (str_eq_ci(name, "floor")) {
        r = calc_floor(a);
    } else if (str_eq_ci(name, "ceil")) {
        r = calc_ceil(a);
    } else if (str_eq_ci(name, "fact")) {
        if (a < 0.0 || calc_floor(a) != a || a > 170.0) {
            calc_set_err(ps, "Domain error");
            return 0.0;
        }
        int n = (int)calc_d_to_i64(a);
        r = 1.0;
        for (int i = 2; i <= n; i++) r *= (double)i;
    } else {
        calc_set_err(ps, "Syntax error");
        return 0.0;
    }
    if (!calc_isfinite(r)) {
        calc_set_err(ps, "Domain error");
        return 0.0;
    }
    return r;
}

static double calc_eval_func2(struct CalcParser *ps, const char *name, double a, double b)
{
    double r = 0.0;
    if (str_eq_ci(name, "min")) {
        r = a < b ? a : b;
    } else if (str_eq_ci(name, "max")) {
        r = a > b ? a : b;
    } else if (str_eq_ci(name, "pow")) {
        if (a == 0.0 && b < 0.0) {
            calc_set_err(ps, "Division by zero");
            return 0.0;
        }
        r = calc_pow(a, b);
    } else {
        calc_set_err(ps, "Syntax error");
        return 0.0;
    }
    if (!calc_isfinite(r)) {
        calc_set_err(ps, "Domain error");
        return 0.0;
    }
    return r;
}

static double calc_parse_primary(struct CalcParser *ps)
{
    if (ps->err) return 0.0;
    if (++ps->depth > CALC_MAX_DEPTH) {
        calc_set_err(ps, "Syntax error");
        return 0.0;
    }

    calc_skip_ws(ps);
    double val = 0.0;
    char c = *ps->p;

    if (c == '(') {
        ps->p++;
        val = calc_parse_bitor(ps);
        calc_skip_ws(ps);
        if (!ps->err) {
            if (*ps->p != ')') {
                calc_set_err(ps, "Unmatched '('");
            } else {
                ps->p++;
            }
        }
    } else if (calc_is_digit(c) || c == '.') {
        val = calc_parse_number(ps);
    } else if (calc_is_alpha(c)) {
        char ident[16];
        int len = 0;
        while (calc_is_alpha(*ps->p) || calc_is_digit(*ps->p)) {
            if (len < 15) ident[len++] = *ps->p;
            ps->p++;
        }
        ident[len] = 0;
        calc_skip_ws(ps);

        if (*ps->p == '(') {
            /* Function call: 1-arg or 2-arg. */
            ps->p++;
            double arg1 = calc_parse_bitor(ps);
            calc_skip_ws(ps);
            if (!ps->err) {
                if (*ps->p == ',') {
                    ps->p++;
                    double arg2 = calc_parse_bitor(ps);
                    calc_skip_ws(ps);
                    if (!ps->err) {
                        if (*ps->p != ')') {
                            calc_set_err(ps, "Unmatched '('");
                        } else {
                            ps->p++;
                            val = calc_eval_func2(ps, ident, arg1, arg2);
                        }
                    }
                } else if (*ps->p == ')') {
                    ps->p++;
                    val = calc_eval_func1(ps, ident, arg1);
                } else {
                    calc_set_err(ps, "Syntax error");
                }
            }
        } else if (str_eq_ci(ident, "pi")) {
            val = CALC_PI;
        } else if (str_eq_ci(ident, "e")) {
            val = CALC_E;
        } else if (str_eq_ci(ident, "ans")) {
            val = calc_st.ans;
        } else if (str_eq_ci(ident, "mem")) {
            val = calc_st.mem;
        } else {
            calc_set_err(ps, "Syntax error");
        }
    } else if (c == ')') {
        calc_set_err(ps, "Unmatched ')'");
    } else {
        calc_set_err(ps, "Syntax error");
    }

    ps->depth--;
    return val;
}

static double calc_parse_power(struct CalcParser *ps)
{
    double base = calc_parse_primary(ps);
    if (ps->err) return 0.0;
    calc_skip_ws(ps);
    if (ps->p[0] == '*' && ps->p[1] == '*') {
        ps->p += 2;
        double exp = calc_parse_unary(ps);
        if (ps->err) return 0.0;
        if (base == 0.0 && exp < 0.0) {
            calc_set_err(ps, "Division by zero");
            return 0.0;
        }
        double r = calc_pow(base, exp);
        if (!calc_isfinite(r)) {
            calc_set_err(ps, "Domain error");
            return 0.0;
        }
        return r;
    }
    return base;
}

static double calc_parse_unary(struct CalcParser *ps)
{
    if (ps->err) return 0.0;
    if (++ps->depth > CALC_MAX_DEPTH) {
        calc_set_err(ps, "Syntax error");
        return 0.0;
    }
    calc_skip_ws(ps);
    double val = 0.0;
    if (*ps->p == '+') {
        ps->p++;
        val = calc_parse_unary(ps);
    } else if (*ps->p == '-') {
        ps->p++;
        val = -calc_parse_unary(ps);
        if (val == 0.0) val = 0.0;
    } else if (*ps->p == '~') {
        ps->p++;
        double sub = calc_parse_unary(ps);
        if (!ps->err) {
            calc_i64 iv = ~calc_d_to_i64(sub);
            val = calc_i64_to_d(iv);
        }
    } else {
        val = calc_parse_power(ps);
    }
    ps->depth--;
    return val;
}

static double calc_parse_mul(struct CalcParser *ps)
{
    double left = calc_parse_unary(ps);
    while (!ps->err) {
        calc_skip_ws(ps);
        char op = *ps->p;
        if (op == '*' && ps->p[1] != '*') {
            ps->p++;
            double right = calc_parse_unary(ps);
            if (!ps->err) left *= right;
        } else if (op == '/') {
            ps->p++;
            double right = calc_parse_unary(ps);
            if (!ps->err) {
                if (right == 0.0) {
                    calc_set_err(ps, "Division by zero");
                    return 0.0;
                }
                left /= right;
            }
        } else if (op == '%') {
            ps->p++;
            double right = calc_parse_unary(ps);
            if (!ps->err) {
                if (right == 0.0) {
                    calc_set_err(ps, "Division by zero");
                    return 0.0;
                }
                double q = left / right;
                double qt = q < 0.0 ? -calc_floor(-q) : calc_floor(q);
                left = left - qt * right;
            }
        } else {
            break;
        }
        if (!ps->err && !calc_isfinite(left)) {
            calc_set_err(ps, "Domain error");
            return 0.0;
        }
    }
    return left;
}

static double calc_parse_add(struct CalcParser *ps)
{
    double left = calc_parse_mul(ps);
    while (!ps->err) {
        calc_skip_ws(ps);
        char op = *ps->p;
        if (op == '+' || op == '-') {
            ps->p++;
            double right = calc_parse_mul(ps);
            if (!ps->err) left = (op == '+') ? (left + right) : (left - right);
            if (!ps->err && !calc_isfinite(left)) {
                calc_set_err(ps, "Domain error");
                return 0.0;
            }
        } else {
            break;
        }
    }
    return left;
}

static double calc_parse_shift(struct CalcParser *ps)
{
    double left = calc_parse_add(ps);
    while (!ps->err) {
        calc_skip_ws(ps);
        if (ps->p[0] == '<' && ps->p[1] == '<') {
            ps->p += 2;
            double right = calc_parse_add(ps);
            if (!ps->err) {
                calc_i64 sh = calc_d_to_i64(right);
                if (sh < 0 || sh >= 64) {
                    calc_set_err(ps, "Domain error");
                    return 0.0;
                }
                calc_i64 lv = calc_d_to_i64(left);
                calc_i64 rv = (calc_i64)((calc_u64)lv << (int)sh);
                left = calc_i64_to_d(rv);
            }
        } else if (ps->p[0] == '>' && ps->p[1] == '>') {
            ps->p += 2;
            double right = calc_parse_add(ps);
            if (!ps->err) {
                calc_i64 sh = calc_d_to_i64(right);
                if (sh < 0 || sh >= 64) {
                    calc_set_err(ps, "Domain error");
                    return 0.0;
                }
                calc_i64 lv = calc_d_to_i64(left);
                calc_i64 rv = lv >= 0 ? (calc_i64)((calc_u64)lv >> (int)sh) : (lv >> (int)sh);
                left = calc_i64_to_d(rv);
            }
        } else {
            break;
        }
    }
    return left;
}

static double calc_parse_bitand(struct CalcParser *ps)
{
    double left = calc_parse_shift(ps);
    while (!ps->err) {
        calc_skip_ws(ps);
        if (*ps->p == '&') {
            ps->p++;
            double right = calc_parse_shift(ps);
            if (!ps->err) {
                calc_i64 r = calc_d_to_i64(left) & calc_d_to_i64(right);
                left = calc_i64_to_d(r);
            }
        } else {
            break;
        }
    }
    return left;
}

static double calc_parse_bitxor(struct CalcParser *ps)
{
    double left = calc_parse_bitand(ps);
    while (!ps->err) {
        calc_skip_ws(ps);
        if (*ps->p == '^') {
            ps->p++;
            double right = calc_parse_bitand(ps);
            if (!ps->err) {
                calc_i64 r = calc_d_to_i64(left) ^ calc_d_to_i64(right);
                left = calc_i64_to_d(r);
            }
        } else {
            break;
        }
    }
    return left;
}

static double calc_parse_bitor(struct CalcParser *ps)
{
    double left = calc_parse_bitxor(ps);
    while (!ps->err) {
        calc_skip_ws(ps);
        if (*ps->p == '|') {
            ps->p++;
            double right = calc_parse_bitxor(ps);
            if (!ps->err) {
                calc_i64 r = calc_d_to_i64(left) | calc_d_to_i64(right);
                left = calc_i64_to_d(r);
            }
        } else {
            break;
        }
    }
    return left;
}

static int calc_eval_str(const char *expr, char *out, int cap)
{
    if (!out || cap <= 0) return 0;
    out[0] = 0;
    if (!expr) {
        str_copy(out, "Syntax error", cap);
        return 0;
    }

    struct CalcParser ps;
    ps.p = expr;
    ps.err = NULL;
    ps.depth = 0;

    calc_skip_ws(&ps);
    if (*ps.p == 0) {
        str_copy(out, "Syntax error", cap);
        return 0;
    }

    double val = calc_parse_bitor(&ps);
    calc_skip_ws(&ps);
    if (!ps.err && *ps.p != 0) {
        if (*ps.p == ')') ps.err = "Unmatched ')'";
        else ps.err = "Syntax error";
    }
    if (!ps.err && !calc_isfinite(val)) {
        ps.err = "Domain error";
    }
    if (ps.err) {
        str_copy(out, ps.err, cap);
        return 0;
    }

    if (val == 0.0) val = 0.0;
    calc_st.ans = val;
    calc_format_double(val, out, cap);
    return 1;
}

/* =====================================================================
 * GUI App State & Actions
 * ===================================================================== */

static void calc_ensure_init(void)
{
    if (calc_st.initialized) return;
    str_copy(calc_st.display, "0", sizeof(calc_st.display));
    calc_st.tape_browse = -1;
    calc_st.initialized = 1;
}

static void app_calc_init(void)
{
    k_memset(&calc_st, 0, sizeof(calc_st));
    str_copy(calc_st.display, "0", sizeof(calc_st.display));
    calc_st.tape_browse = -1;
    calc_st.initialized = 1;
}

static void calc_set_status(const char *msg)
{
    str_copy(calc_st.status, msg, sizeof(calc_st.status));
}

static void calc_tape_push(const char *expr, const char *result, double value)
{
    int limit = calc_st.tape_count < CALC_TAPE_MAX ? calc_st.tape_count : CALC_TAPE_MAX - 1;
    for (int i = limit; i > 0; i--) {
        k_memcpy(&calc_st.tape[i], &calc_st.tape[i - 1], sizeof(calc_st.tape[0]));
    }
    str_copy(calc_st.tape[0].expr, expr, sizeof(calc_st.tape[0].expr));
    str_copy(calc_st.tape[0].result, result, sizeof(calc_st.tape[0].result));
    calc_st.tape[0].value = value;
    if (calc_st.tape_count < CALC_TAPE_MAX) calc_st.tape_count++;
    calc_st.tape_browse = -1;
}

static void calc_expr_set(const char *text)
{
    str_copy(calc_st.expr, text, sizeof(calc_st.expr));
    calc_st.expr_len = k_strlen(calc_st.expr);
}

static void calc_expr_append(const char *text)
{
    while (*text && calc_st.expr_len < CALC_INPUT_MAX - 1) {
        calc_st.expr[calc_st.expr_len++] = *text++;
    }
    calc_st.expr[calc_st.expr_len] = 0;
}

static void calc_do_eval(void)
{
    calc_ensure_init();
    if (calc_st.expr_len == 0) {
        if (calc_st.tape_count > 0) {
            calc_expr_set(calc_st.tape[0].expr);
        } else {
            return;
        }
    }
    char out[CALC_RESULT_MAX];
    if (calc_eval_str(calc_st.expr, out, sizeof(out))) {
        str_copy(calc_st.display, out, sizeof(calc_st.display));
        calc_st.last_val = calc_st.ans;
        calc_st.is_error = 0;
        calc_st.just_eval = 1;
        calc_tape_push(calc_st.expr, out, calc_st.ans);
        calc_set_status("OK");
    } else {
        str_copy(calc_st.display, out, sizeof(calc_st.display));
        calc_st.is_error = 1;
        calc_st.just_eval = 0;
        calc_set_status(out);
    }
}

static void calc_copy_result(void)
{
    calc_ensure_init();
    const char *src = calc_st.display[0] ? calc_st.display : "0";
    clipboard_set(src, k_strlen(src));
    calc_set_status("Copied result");
}

static void calc_set_mode(int mode)
{
    static const char *const mode_msg[3] = {
        "Mode: Standard", "Mode: Scientific", "Mode: Programmer"
    };
    calc_st.mode = mode % 3;
    if (calc_st.mode < 0) calc_st.mode = 0;
    calc_set_status(mode_msg[calc_st.mode]);
}

static int calc_is_op_char(char c)
{
    return c == '+' || c == '-' || c == '*' || c == '/' || c == '%' ||
           c == '^' || c == '&' || c == '|' || c == '<' || c == '>';
}

static void calc_format_prog_base(double val, int row, char *out, int cap)
{
    calc_i64 iv = calc_d_to_i64(val);
    char raw[68];
    if (row == 0) {
        /* DEC */
        if (iv < 0) {
            str_copy(out, "-", cap);
            calc_fmt_u64_base((calc_u64)(-(iv + 1)) + 1ULL, 10u, raw, sizeof(raw));
            append_str(out, cap, raw);
        } else {
            calc_fmt_u64_base((calc_u64)iv, 10u, out, cap);
        }
        return;
    }

    /* For HEX/OCT/BIN, represent small negative numbers as 32-bit two's
     * complement so ~0 displays cleanly as 0xFFFFFFFF without clipping. */
    calc_u64 uv;
    if (iv < 0 && iv >= -2147483648LL) {
        uv = (calc_u64)(u32)iv;
    } else {
        uv = (calc_u64)iv;
    }
    if (row == 1) {
        str_copy(out, "0x", cap);
        calc_fmt_u64_base(uv, 16u, raw, sizeof(raw));
        append_str(out, cap, raw);
    } else if (row == 2) {
        str_copy(out, "0o", cap);
        calc_fmt_u64_base(uv, 8u, raw, sizeof(raw));
        append_str(out, cap, raw);
    } else {
        str_copy(out, "0b", cap);
        calc_fmt_u64_base(uv, 2u, raw, sizeof(raw));
        append_str(out, cap, raw);
    }
}

static int calc_mem_current_value(double *out_val)
{
    if (calc_st.expr_len > 0 && !calc_st.just_eval) {
        char tmp[CALC_RESULT_MAX];
        double saved_ans = calc_st.ans;
        if (!calc_eval_str(calc_st.expr, tmp, sizeof(tmp))) {
            calc_st.ans = saved_ans;
            calc_set_status(tmp);
            return 0;
        }
        *out_val = calc_st.ans;
        calc_st.last_val = calc_st.ans;
        str_copy(calc_st.display, tmp, sizeof(calc_st.display));
        calc_st.is_error = 0;
        calc_st.just_eval = 1;
        return 1;
    }
    *out_val = calc_st.last_val;
    return 1;
}

static void calc_mem_action(int btn)
{
    double v = 0.0;
    if (btn == 0) {
        /* MC */
        calc_st.mem = 0.0;
        calc_set_status("Memory cleared");
    } else if (btn == 1) {
        /* MR */
        char mbuf[CALC_RESULT_MAX];
        calc_format_double(calc_st.mem, mbuf, sizeof(mbuf));
        int append_mode = 0;
        if (!calc_st.just_eval && !calc_st.is_error && calc_st.expr_len > 0) {
            char last = calc_st.expr[calc_st.expr_len - 1];
            if (calc_is_op_char(last) || last == '(' || last == ',' || last == '~') {
                append_mode = 1;
            }
        }
        if (append_mode) {
            calc_expr_append("mem");
        } else {
            calc_expr_set("mem");
        }
        str_copy(calc_st.display, mbuf, sizeof(calc_st.display));
        calc_st.last_val = calc_st.mem;
        calc_st.just_eval = 0;
        calc_st.is_error = 0;
        calc_st.tape_browse = -1;
        calc_set_status("Recalled mem");
    } else if (btn == 2) {
        /* M+ */
        if (calc_mem_current_value(&v)) {
            calc_st.mem += v;
            calc_set_status("Memory added (M+)");
        }
    } else if (btn == 3) {
        /* M- */
        if (calc_mem_current_value(&v)) {
            calc_st.mem -= v;
            calc_set_status("Memory subtracted (M-)");
        }
    } else if (btn == 4) {
        calc_copy_result();
    }
}

/* =====================================================================
 * Keypad Definitions (3 Modes x 5 Columns x 5 Rows)
 * ===================================================================== */

#define CK_DIGIT  0
#define CK_OP     1
#define CK_FUNC   2
#define CK_CLEAR  3
#define CK_BS     4
#define CK_NEG    5
#define CK_EQ     6
#define CK_CLOSE  7

struct CalcKeyDef {
    const char *label;
    const char *insert;
    u8 kind;
};

static const struct CalcKeyDef calc_keys[3][25] = {
    /* MODE 0: STD */
    {
        { "C",    "",      CK_CLEAR }, { "BS",   "",      CK_BS    }, { "(",    "(",     CK_FUNC  }, { ")",    ")",     CK_CLOSE }, { "/",    "/",     CK_OP    },
        { "7",    "7",     CK_DIGIT }, { "8",    "8",     CK_DIGIT }, { "9",    "9",     CK_DIGIT }, { "*",    "*",     CK_OP    }, { "%",    "%",     CK_OP    },
        { "4",    "4",     CK_DIGIT }, { "5",    "5",     CK_DIGIT }, { "6",    "6",     CK_DIGIT }, { "-",    "-",     CK_OP    }, { "**",   "**",    CK_OP    },
        { "1",    "1",     CK_DIGIT }, { "2",    "2",     CK_DIGIT }, { "3",    "3",     CK_DIGIT }, { "+",    "+",     CK_OP    }, { "sqrt", "sqrt(", CK_FUNC  },
        { "+/-",  "",      CK_NEG   }, { "0",    "0",     CK_DIGIT }, { ".",    ".",     CK_DIGIT }, { "ans",  "ans",   CK_FUNC  }, { "=",    "",      CK_EQ    }
    },
    /* MODE 1: SCI */
    {
        { "sin",  "sin(",  CK_FUNC  }, { "cos",  "cos(",  CK_FUNC  }, { "tan",  "tan(",  CK_FUNC  }, { "ln",   "ln(",   CK_FUNC  }, { "log",  "log(",  CK_FUNC  },
        { "exp",  "exp(",  CK_FUNC  }, { "sqrt", "sqrt(", CK_FUNC  }, { "pow",  "pow(",  CK_FUNC  }, { "abs",  "abs(",  CK_FUNC  }, { "fact", "fact(", CK_FUNC  },
        { "pi",   "pi",    CK_FUNC  }, { "e",    "e",     CK_FUNC  }, { "(",    "(",     CK_FUNC  }, { ")",    ")",     CK_CLOSE }, { ",",    ",",     CK_CLOSE },
        { "flr",  "floor(",CK_FUNC  }, { "ceil", "ceil(", CK_FUNC  }, { "min",  "min(",  CK_FUNC  }, { "max",  "max(",  CK_FUNC  }, { "**",   "**",    CK_OP    },
        { "C",    "",      CK_CLEAR }, { "BS",   "",      CK_BS    }, { "ans",  "ans",   CK_FUNC  }, { "mem",  "mem",   CK_FUNC  }, { "=",    "",      CK_EQ    }
    },
    /* MODE 2: PROG */
    {
        { "0x",   "0x",    CK_DIGIT }, { "0b",   "0b",    CK_DIGIT }, { "A",    "A",     CK_DIGIT }, { "B",    "B",     CK_DIGIT }, { "C",    "C",     CK_DIGIT },
        { "D",    "D",     CK_DIGIT }, { "E",    "E",     CK_DIGIT }, { "F",    "F",     CK_DIGIT }, { "(",    "(",     CK_FUNC  }, { ")",    ")",     CK_CLOSE },
        { "&",    "&",     CK_OP    }, { "|",    "|",     CK_OP    }, { "^",    "^",     CK_OP    }, { "~",    "~",     CK_FUNC  }, { "<<",   "<<",    CK_OP    },
        { ">>",   ">>",    CK_OP    }, { "+",    "+",     CK_OP    }, { "-",    "-",     CK_OP    }, { "*",    "*",     CK_OP    }, { "/",    "/",     CK_OP    },
        { "CLR",  "",      CK_CLEAR }, { "BS",   "",      CK_BS    }, { "%",    "%",     CK_OP    }, { "ans",  "ans",   CK_FUNC  }, { "=",    "",      CK_EQ    }
    }
};

static void calc_press_keydef(const struct CalcKeyDef *kd)
{
    calc_ensure_init();
    if (kd->kind == CK_CLEAR) {
        calc_st.expr[0] = 0;
        calc_st.expr_len = 0;
        str_copy(calc_st.display, "0", sizeof(calc_st.display));
        calc_st.last_val = 0.0;
        calc_st.is_error = 0;
        calc_st.just_eval = 0;
        calc_st.tape_browse = -1;
        calc_set_status("Cleared");
        return;
    }
    if (kd->kind == CK_BS) {
        if (calc_st.just_eval) {
            calc_st.expr[0] = 0;
            calc_st.expr_len = 0;
            calc_st.just_eval = 0;
        } else if (calc_st.expr_len > 0) {
            calc_st.expr[--calc_st.expr_len] = 0;
        }
        calc_st.is_error = 0;
        calc_st.tape_browse = -1;
        return;
    }
    if (kd->kind == CK_EQ) {
        calc_do_eval();
        return;
    }
    if (kd->kind == CK_NEG) {
        if (calc_st.just_eval && !calc_st.is_error && calc_st.display[0]) {
            char tmp[CALC_INPUT_MAX];
            if (calc_st.display[0] == '-') {
                str_copy(tmp, calc_st.display + 1, sizeof(tmp));
            } else {
                str_copy(tmp, "-", sizeof(tmp));
                append_str(tmp, sizeof(tmp), calc_st.display);
            }
            calc_expr_set(tmp);
            calc_st.just_eval = 0;
        } else if (calc_st.expr_len == 0) {
            calc_expr_set("-");
        } else if (calc_st.expr[0] == '-') {
            char tmp[CALC_INPUT_MAX];
            str_copy(tmp, calc_st.expr + 1, sizeof(tmp));
            calc_expr_set(tmp);
        } else {
            char tmp[CALC_INPUT_MAX];
            str_copy(tmp, "-", sizeof(tmp));
            append_str(tmp, sizeof(tmp), calc_st.expr);
            calc_expr_set(tmp);
        }
        calc_st.is_error = 0;
        calc_st.tape_browse = -1;
        return;
    }
    if (kd->kind == CK_OP) {
        if (calc_st.just_eval && !calc_st.is_error) {
            calc_expr_set("ans");
        } else if (calc_st.is_error) {
            calc_st.is_error = 0;
        }
        calc_expr_append(kd->insert);
        calc_st.just_eval = 0;
        calc_st.tape_browse = -1;
        calc_st.status[0] = 0;
        return;
    }
    if (kd->kind == CK_CLOSE) {
        if (calc_st.just_eval) {
            calc_st.expr[0] = 0;
            calc_st.expr_len = 0;
            calc_st.just_eval = 0;
        }
        calc_expr_append(kd->insert);
        calc_st.is_error = 0;
        calc_st.tape_browse = -1;
        calc_st.status[0] = 0;
        return;
    }

    /* CK_DIGIT or CK_FUNC */
    if (calc_st.just_eval || calc_st.is_error) {
        calc_st.expr[0] = 0;
        calc_st.expr_len = 0;
        calc_st.just_eval = 0;
        calc_st.is_error = 0;
    }
    calc_expr_append(kd->insert);
    calc_st.tape_browse = -1;
    calc_st.status[0] = 0;
}

/* =====================================================================
 * Shared Layout Geometry (100% Exact Alignment Between Draw & Click)
 * ===================================================================== */

struct CalcLayout {
    int valid;
    int has_right;
    int mode_x[3], mode_y, mode_w[3], mode_h;
    int ncopy_x, ncopy_y, ncopy_w, ncopy_h;
    int left_x, left_w;
    int disp_x, disp_y, disp_w, disp_h;
    int base_y[4], base_h;
    int grid_x, grid_y, grid_w, grid_h;
    int right_x, right_w;
    int mem_x[5], mem_y, mem_w[5], mem_h;
    int tape_x, tape_y, tape_w, tape_h;
    int tclr_x, tclr_y, tclr_w, tclr_h;
    int list_y, row_h, visible_rows;
    int status_y;
};

static void calc_compute_layout(int cx, int cy, int cw, int ch, struct CalcLayout *L)
{
    k_memset(L, 0, sizeof(*L));
    if (cw < 160 || ch < 160) return;
    L->valid = 1;

    int pad = 8;
    L->status_y = cy + ch - UI_STATUS_H;

    /* Top mode bar: STD | SCI | PROG */
    L->mode_y = cy + 6;
    L->mode_h = 22;
    int mw = cw < 240 ? (cw - 2 * pad - 8) / 3 : 56;
    for (int i = 0; i < 3; i++) {
        L->mode_x[i] = cx + pad + i * (mw + 4);
        L->mode_w[i] = mw;
    }

    int body_y = L->mode_y + L->mode_h + 6;
    int body_h = L->status_y - body_y - 4;
    if (body_h < 100) {
        L->valid = 0;
        return;
    }

    L->has_right = (cw >= 420);
    if (L->has_right) {
        int rw = (cw * 38) / 100;
        if (rw < 168) rw = 168;
        if (rw > 256) rw = 256;
        L->left_x = cx + pad;
        L->left_w = cw - rw - 2 * pad - 6;
        L->right_x = L->left_x + L->left_w + 6;
        L->right_w = cx + cw - pad - L->right_x;
    } else {
        L->left_x = cx + pad;
        L->left_w = cw - 2 * pad;
        /* Narrow-mode quick Copy button in top-right of toolbar. */
        L->ncopy_w = 48;
        L->ncopy_h = 22;
        L->ncopy_x = cx + cw - pad - L->ncopy_w;
        L->ncopy_y = L->mode_y;
    }

    /* Display card at top of left pane. */
    L->disp_x = L->left_x;
    L->disp_y = body_y;
    L->disp_w = L->left_w;
    if (calc_st.mode == CALC_MODE_PROG) {
        L->disp_h = body_h >= 240 ? 96 : 86;
        L->base_h = (L->disp_h - 40) / 4;
        if (L->base_h < 11) L->base_h = 11;
        for (int i = 0; i < 4; i++) {
            L->base_y[i] = L->disp_y + 39 + i * L->base_h;
        }
    } else {
        L->disp_h = body_h >= 220 ? 64 : 54;
    }

    /* 5 cols x 5 rows keypad below display. */
    L->grid_x = L->left_x;
    L->grid_y = L->disp_y + L->disp_h + 6;
    L->grid_w = L->left_w;
    L->grid_h = body_y + body_h - L->grid_y;

    /* Right pane: Memory/Copy bar + History Tape card. */
    if (L->has_right) {
        L->mem_y = body_y;
        L->mem_h = 24;
        int mgap = 3;
        for (int i = 0; i < 5; i++) {
            int x0 = L->right_x + (i * (L->right_w + mgap)) / 5;
            int x1 = L->right_x + ((i + 1) * (L->right_w + mgap)) / 5 - mgap;
            L->mem_x[i] = x0;
            L->mem_w[i] = x1 - x0;
        }

        L->tape_x = L->right_x;
        L->tape_y = L->mem_y + L->mem_h + 5;
        L->tape_w = L->right_w;
        L->tape_h = body_y + body_h - L->tape_y;

        L->tclr_w = 34;
        L->tclr_h = 16;
        L->tclr_x = L->tape_x + L->tape_w - L->tclr_w - 4;
        L->tclr_y = L->tape_y + 3;

        L->list_y = L->tape_y + 22;
        int avail = L->tape_h - 24;
        L->row_h = avail >= CALC_TAPE_MAX * 18 ? 18 : 16;
        L->visible_rows = avail > 0 ? avail / L->row_h : 0;
        if (L->visible_rows > CALC_TAPE_MAX) L->visible_rows = CALC_TAPE_MAX;
    }
}

static void calc_grid_cell(const struct CalcLayout *L, int row, int col,
                           int *bx, int *by, int *bw, int *bh)
{
    int gap = 4;
    int x0 = L->grid_x + (col * (L->grid_w + gap)) / 5;
    int x1 = L->grid_x + ((col + 1) * (L->grid_w + gap)) / 5 - gap;
    int y0 = L->grid_y + (row * (L->grid_h + gap)) / 5;
    int y1 = L->grid_y + ((row + 1) * (L->grid_h + gap)) / 5 - gap;
    *bx = x0;
    *by = y0;
    *bw = x1 - x0;
    *bh = y1 - y0;
}

static void calc_draw_btn(int x, int y, int w, int h, const char *label, u8 kind, int hovered)
{
    if (w < 4 || h < 4) return;
    u32 accent = accent_color();
    u32 bg, fg, border;

    if (kind == CK_EQ) {
        bg = hovered ? ui_shade(accent, 14) : accent;
        fg = RGB(255, 255, 255);
        border = ui_shade(accent, -32);
    } else if (kind == CK_CLEAR || kind == CK_BS) {
        bg = hovered ? RGB(242, 214, 214) : RGB(248, 232, 232);
        fg = RGB(154, 38, 38);
        border = RGB(206, 168, 168);
    } else if (kind == CK_OP || kind == CK_FUNC || kind == CK_CLOSE || kind == CK_NEG) {
        bg = hovered ? RGB(212, 226, 236) : RGB(228, 236, 242);
        fg = RGB(22, 46, 64);
        border = RGB(168, 182, 192);
    } else {
        bg = hovered ? RGB(230, 240, 246) : RGB(250, 252, 254);
        fg = RGB(16, 36, 52);
        border = RGB(174, 186, 194);
    }

    ui_panel(x, y, w, h, bg, border);
    if (kind == CK_EQ) {
        fill_rect(x + 1, y + 1, w - 2, 2, ui_shade(accent, 26));
    }

    int tw = k_strlen(label) * FONT_W;
    int tx = x + (w - tw) / 2;
    if (tx < x + 2) tx = x + 2;
    int ty = y + (h - FONT_H) / 2;
    wm_text_fit(tx, ty, w - 4, label, fg, bg);
}

static void calc_draw_result_text(int x, int y, int w, int h, const char *text, u32 fg, u32 bg, int allow_2x)
{
    int len = k_strlen(text);
    if (allow_2x && h >= 26 && len > 0 && len * (FONT_W * 2) <= w) {
        int rx = x + w - len * (FONT_W * 2);
        int ry = y + (h - FONT_H * 2) / 2;
        for (int i = 0; i < len; i++) {
            draw_scaled_char(rx + i * (FONT_W * 2), ry, text[i], fg, bg, 1);
        }
        return;
    }
    int max_chars = w / FONT_W;
    if (max_chars <= 0) return;
    const char *shown = text;
    if (len > max_chars) shown = text + (len - max_chars);
    int slen = k_strlen(shown);
    int rx = x + w - slen * FONT_W;
    if (rx < x) rx = x;
    wm_text_fit(rx, y + (h - FONT_H) / 2, w, shown, fg, bg);
}

/* =====================================================================
 * Exported GUI App Interface
 * ===================================================================== */

static void app_calc_draw(struct Window *w, int cx, int cy, int cw, int ch)
{
    (void)w;
    calc_ensure_init();

    fill_rect(cx, cy, cw, ch, RGB(236, 241, 244));
    struct CalcLayout L;
    calc_compute_layout(cx, cy, cw, ch, &L);
    if (!L.valid) return;

    u32 accent = accent_color();

    /* Mode bar: STD / SCI / PROG */
    static const char *const mode_labels[3] = { "STD", "SCI", "PROG" };
    for (int i = 0; i < 3; i++) {
        int hov = point_in_rect(ui_hover_x, ui_hover_y, L.mode_x[i], L.mode_y, L.mode_w[i], L.mode_h);
        ui_button(L.mode_x[i], L.mode_y, L.mode_w[i], L.mode_h, mode_labels[i], calc_st.mode == i, hov);
    }

    /* Memory indicator badge in toolbar when mem != 0 */
    int badge_x = L.mode_x[2] + L.mode_w[2] + 8;
    if (calc_st.mem != 0.0) {
        char mbuf[36];
        str_copy(mbuf, "M=", sizeof(mbuf));
        char mval[28];
        calc_format_double(calc_st.mem, mval, sizeof(mval));
        append_str(mbuf, sizeof(mbuf), mval);
        int limit_x = L.has_right ? (cx + cw - 8) : (L.ncopy_x - 6);
        int avail_w = limit_x - badge_x;
        if (avail_w >= 48) {
            int max_c = (avail_w - 12) / FONT_W;
            if (max_c > 0 && k_strlen(mbuf) > max_c) mbuf[max_c] = 0;
            ui_badge(badge_x, L.mode_y + 3, mbuf, ui_shade(accent, 20), RGB(255, 255, 255));
        }
    } else if (L.has_right && cx + cw - 8 - badge_x >= 112) {
        wm_text_fit(badge_x, L.mode_y + 5, cx + cw - 8 - badge_x,
                    "Tab: Mode  Ctrl+C: Copy", RGB(96, 112, 124), RGB(236, 241, 244));
    }

    if (!L.has_right) {
        int chov = point_in_rect(ui_hover_x, ui_hover_y, L.ncopy_x, L.ncopy_y, L.ncopy_w, L.ncopy_h);
        calc_draw_btn(L.ncopy_x, L.ncopy_y, L.ncopy_w, L.ncopy_h, "Copy", CK_FUNC, chov);
    }

    /* Display Card */
    ui_card(L.disp_x, L.disp_y, L.disp_w, L.disp_h);
    int inner_x = L.disp_x + 8;
    int inner_w = L.disp_w - 16;

    /* Top line: editable expression with live tail-scroll & blinking caret. */
    char expr_line[CALC_INPUT_MAX + 4];
    str_copy(expr_line, calc_st.expr, sizeof(expr_line));
    if (!calc_st.just_eval && ((platform_ticks_ms() / 500u) & 1u)) {
        append_str(expr_line, sizeof(expr_line), "|");
    }
    int max_expr_chars = inner_w / FONT_W;
    const char *expr_shown = expr_line;
    int elen = k_strlen(expr_line);
    if (max_expr_chars > 0 && elen > max_expr_chars) {
        expr_shown = expr_line + (elen - max_expr_chars);
    }
    int expr_y = L.disp_y + (calc_st.mode == CALC_MODE_PROG ? 4 : 7);
    if (expr_shown[0]) {
        wm_text_fit(inner_x, expr_y, inner_w, expr_shown, RGB(82, 98, 112), RGB(255, 255, 255));
    } else {
        wm_text_fit(inner_x, expr_y, inner_w, "Enter expression...", RGB(164, 176, 184), RGB(255, 255, 255));
    }

    u32 res_fg = calc_st.is_error ? RGB(192, 42, 42) : RGB(16, 36, 52);
    if (calc_st.mode == CALC_MODE_PROG) {
        calc_draw_result_text(inner_x, L.disp_y + 19, inner_w, 16, calc_st.display, res_fg, RGB(255, 255, 255), 0);
        ui_hline(L.disp_x + 4, L.disp_y + 37, L.disp_w - 8, RGB(224, 232, 238));

        /* Live DEC / HEX / OCT / BIN readout rows */
        static const char *const base_tags[4] = { "DEC", "HEX", "OCT", "BIN" };
        for (int i = 0; i < 4; i++) {
            int ry = L.base_y[i];
            int hov = point_in_rect(ui_hover_x, ui_hover_y, L.disp_x + 2, ry, L.disp_w - 4, L.base_h);
            u32 rbg = hov ? RGB(226, 238, 246) : (i & 1 ? RGB(247, 250, 252) : RGB(255, 255, 255));
            fill_rect(L.disp_x + 2, ry, L.disp_w - 4, L.base_h, rbg);
            int ty = ry + (L.base_h - FONT_H) / 2;
            if (ty < ry) ty = ry;
            wm_text_fit(L.disp_x + 6, ty, 28, base_tags[i], accent, rbg);
            char bval[72];
            calc_format_prog_base(calc_st.last_val, i, bval, sizeof(bval));
            wm_text_fit(L.disp_x + 38, ty, L.disp_w - 44, bval, RGB(24, 46, 62), rbg);
        }
    } else {
        ui_hline(L.disp_x + 6, L.disp_y + 23, L.disp_w - 12, RGB(232, 238, 242));
        calc_draw_result_text(inner_x, L.disp_y + 26, inner_w, L.disp_h - 30,
                              calc_st.display, res_fg, RGB(255, 255, 255), 1);
    }

    /* 5x5 Button Keypad */
    const struct CalcKeyDef *keys = calc_keys[calc_st.mode];
    for (int r = 0; r < 5; r++) {
        for (int c = 0; c < 5; c++) {
            int bx, by, bw, bh;
            calc_grid_cell(&L, r, c, &bx, &by, &bw, &bh);
            int hov = point_in_rect(ui_hover_x, ui_hover_y, bx, by, bw, bh);
            const struct CalcKeyDef *kd = &keys[r * 5 + c];
            calc_draw_btn(bx, by, bw, bh, kd->label, kd->kind, hov);
        }
    }

    /* Right Pane: Memory + Copy + History Tape */
    if (L.has_right) {
        static const char *const mem_labels[5] = { "MC", "MR", "M+", "M-", "Copy" };
        for (int i = 0; i < 5; i++) {
            int hov = point_in_rect(ui_hover_x, ui_hover_y, L.mem_x[i], L.mem_y, L.mem_w[i], L.mem_h);
            calc_draw_btn(L.mem_x[i], L.mem_y, L.mem_w[i], L.mem_h, mem_labels[i],
                          i == 4 ? CK_OP : CK_FUNC, hov);
        }

        ui_card(L.tape_x, L.tape_y, L.tape_w, L.tape_h);
        fill_rect(L.tape_x + 1, L.tape_y + 1, L.tape_w - 2, 20, RGB(236, 241, 245));
        ui_hline(L.tape_x + 1, L.tape_y + 21, L.tape_w - 2, RGB(204, 214, 222));
        wm_text_fit(L.tape_x + 7, L.tape_y + 5, L.tape_w - 48, "History Tape", RGB(34, 54, 68), RGB(236, 241, 245));

        int clrhov = point_in_rect(ui_hover_x, ui_hover_y, L.tclr_x, L.tclr_y, L.tclr_w, L.tclr_h);
        calc_draw_btn(L.tclr_x, L.tclr_y, L.tclr_w, L.tclr_h, "Clr", CK_CLEAR, clrhov);

        if (calc_st.tape_count == 0) {
            wm_text_fit(L.tape_x + 8, L.list_y + 8, L.tape_w - 16,
                        "No calculations yet", RGB(130, 146, 158), RGB(255, 255, 255));
            wm_text_fit(L.tape_x + 8, L.list_y + 24, L.tape_w - 16,
                        "Click entry to recall", RGB(154, 168, 178), RGB(255, 255, 255));
        } else {
            int rows = calc_st.tape_count < L.visible_rows ? calc_st.tape_count : L.visible_rows;
            for (int i = 0; i < rows; i++) {
                int ry = L.list_y + i * L.row_h;
                int hov = point_in_rect(ui_hover_x, ui_hover_y, L.tape_x + 2, ry, L.tape_w - 4, L.row_h);
                int sel = (calc_st.tape_browse == i);
                u32 rbg = sel ? ui_shade(accent, 140) : hov ? RGB(222, 236, 246) :
                          (i & 1 ? RGB(247, 250, 252) : RGB(255, 255, 255));
                u32 rfg = RGB(22, 44, 60);
                fill_rect(L.tape_x + 2, ry, L.tape_w - 4, L.row_h, rbg);

                char line[128];
                str_copy(line, calc_st.tape[i].expr, sizeof(line));
                append_str(line, sizeof(line), " = ");
                append_str(line, sizeof(line), calc_st.tape[i].result);
                wm_text_fit(L.tape_x + 6, ry + (L.row_h - FONT_H) / 2, L.tape_w - 12, line, rfg, rbg);
            }
        }
    }

    /* Bottom status bar */
    char right_stat[32];
    str_copy(right_stat, mode_labels[calc_st.mode], sizeof(right_stat));
    append_str(right_stat, sizeof(right_stat), "  ans=");
    char abuf[20];
    calc_format_double(calc_st.ans, abuf, sizeof(abuf));
    append_str(right_stat, sizeof(right_stat), abuf);
    const char *left_stat = calc_st.status[0] ? calc_st.status : "Ready";
    ui_statusbar(cx, L.status_y, cw, left_stat, right_stat);
}

static int app_calc_key(int key)
{
    calc_ensure_init();

    if (key == KEY_ENTER || key == '=') {
        calc_do_eval();
        return 1;
    }
    if (key == KEY_BACKSPACE || key == KEY_DELETE) {
        if (calc_st.just_eval) {
            calc_st.expr[0] = 0;
            calc_st.expr_len = 0;
            calc_st.just_eval = 0;
        } else if (calc_st.expr_len > 0) {
            calc_st.expr[--calc_st.expr_len] = 0;
        }
        calc_st.is_error = 0;
        calc_st.tape_browse = -1;
        return 1;
    }
    if (key == KEY_ESC) {
        calc_st.expr[0] = 0;
        calc_st.expr_len = 0;
        str_copy(calc_st.display, "0", sizeof(calc_st.display));
        calc_st.last_val = 0.0;
        calc_st.is_error = 0;
        calc_st.just_eval = 0;
        calc_st.tape_browse = -1;
        calc_set_status("Cleared");
        return 1;
    }
    if (key == 3) {
        /* Ctrl+C: copy result to desktop clipboard */
        calc_copy_result();
        return 1;
    }
    if (key == 22) {
        /* Ctrl+V: paste calculator-safe characters from clipboard */
        if (desktop_clipboard[0]) {
            if (calc_st.just_eval || calc_st.is_error) {
                calc_st.expr[0] = 0;
                calc_st.expr_len = 0;
                calc_st.just_eval = 0;
                calc_st.is_error = 0;
            }
            for (int i = 0; desktop_clipboard[i] && calc_st.expr_len < CALC_INPUT_MAX - 1; i++) {
                char c = desktop_clipboard[i];
                if (c >= 32 && c <= 126 && c != '=') {
                    calc_st.expr[calc_st.expr_len++] = c;
                }
            }
            calc_st.expr[calc_st.expr_len] = 0;
            calc_st.tape_browse = -1;
            calc_set_status("Pasted");
        }
        return 1;
    }
    if (key == KEY_TAB) {
        calc_set_mode((calc_st.mode + 1) % 3);
        return 1;
    }
    if (key == KEY_UP) {
        if (calc_st.tape_count == 0) return 1;
        if (calc_st.tape_browse < calc_st.tape_count - 1) {
            calc_st.tape_browse++;
        }
        calc_expr_set(calc_st.tape[calc_st.tape_browse].expr);
        calc_st.just_eval = 0;
        calc_st.is_error = 0;
        calc_set_status("History recall");
        return 1;
    }
    if (key == KEY_DOWN) {
        if (calc_st.tape_browse > 0) {
            calc_st.tape_browse--;
            calc_expr_set(calc_st.tape[calc_st.tape_browse].expr);
            calc_st.just_eval = 0;
            calc_st.is_error = 0;
            calc_set_status("History recall");
        } else if (calc_st.tape_browse == 0) {
            calc_st.tape_browse = -1;
            calc_st.expr[0] = 0;
            calc_st.expr_len = 0;
            calc_st.just_eval = 0;
            calc_st.is_error = 0;
            calc_st.status[0] = 0;
        }
        return 1;
    }

    /* Printable expression characters: digits, operators, parens, comma, space, letters. */
    if (key >= 32 && key <= 126) {
        char c = (char)key;
        int ok = (c >= '0' && c <= '9') ||
                 (c >= 'a' && c <= 'z') ||
                 (c >= 'A' && c <= 'Z') ||
                 c == '+' || c == '-' || c == '*' || c == '/' ||
                 c == '(' || c == ')' || c == '.' || c == '^' ||
                 c == '%' || c == '&' || c == '|' || c == '~' ||
                 c == '<' || c == '>' || c == ',' || c == ' ';
        if (!ok) return 0;

        if (calc_st.just_eval) {
            if (!calc_st.is_error && calc_is_op_char(c)) {
                calc_expr_set("ans");
            } else {
                calc_st.expr[0] = 0;
                calc_st.expr_len = 0;
            }
            calc_st.just_eval = 0;
        }
        if (calc_st.is_error) {
            calc_st.is_error = 0;
        }
        if (calc_st.expr_len < CALC_INPUT_MAX - 1) {
            calc_st.expr[calc_st.expr_len++] = c;
            calc_st.expr[calc_st.expr_len] = 0;
        }
        calc_st.tape_browse = -1;
        calc_st.status[0] = 0;
        return 1;
    }

    return 0;
}

static int app_calc_click(struct Window *w, int cx, int cy, int cw, int ch, int mx, int my)
{
    (void)w;
    calc_ensure_init();

    struct CalcLayout L;
    calc_compute_layout(cx, cy, cw, ch, &L);
    if (!L.valid) return 0;

    /* Mode buttons: STD / SCI / PROG */
    for (int i = 0; i < 3; i++) {
        if (point_in_rect(mx, my, L.mode_x[i], L.mode_y, L.mode_w[i], L.mode_h)) {
            calc_set_mode(i);
            return 1;
        }
    }

    /* Narrow-mode Copy button */
    if (!L.has_right && point_in_rect(mx, my, L.ncopy_x, L.ncopy_y, L.ncopy_w, L.ncopy_h)) {
        calc_copy_result();
        return 1;
    }

    /* PROG base readout rows: click copies that base representation */
    if (calc_st.mode == CALC_MODE_PROG) {
        static const char *const base_copied[4] = {
            "Copied DEC", "Copied HEX", "Copied OCT", "Copied BIN"
        };
        for (int i = 0; i < 4; i++) {
            if (point_in_rect(mx, my, L.disp_x + 2, L.base_y[i], L.disp_w - 4, L.base_h)) {
                char bval[72];
                calc_format_prog_base(calc_st.last_val, i, bval, sizeof(bval));
                clipboard_set(bval, k_strlen(bval));
                calc_set_status(base_copied[i]);
                return 1;
            }
        }
    }

    /* 5x5 Button Keypad */
    const struct CalcKeyDef *keys = calc_keys[calc_st.mode];
    for (int r = 0; r < 5; r++) {
        for (int c = 0; c < 5; c++) {
            int bx, by, bw, bh;
            calc_grid_cell(&L, r, c, &bx, &by, &bw, &bh);
            if (point_in_rect(mx, my, bx, by, bw, bh)) {
                calc_press_keydef(&keys[r * 5 + c]);
                return 1;
            }
        }
    }

    /* Right Pane: Memory / Copy buttons & History Tape */
    if (L.has_right) {
        for (int i = 0; i < 5; i++) {
            if (point_in_rect(mx, my, L.mem_x[i], L.mem_y, L.mem_w[i], L.mem_h)) {
                calc_mem_action(i);
                return 1;
            }
        }
        if (point_in_rect(mx, my, L.tclr_x, L.tclr_y, L.tclr_w, L.tclr_h)) {
            calc_st.tape_count = 0;
            calc_st.tape_browse = -1;
            calc_set_status("History cleared");
            return 1;
        }
        int rows = calc_st.tape_count < L.visible_rows ? calc_st.tape_count : L.visible_rows;
        for (int i = 0; i < rows; i++) {
            int ry = L.list_y + i * L.row_h;
            if (point_in_rect(mx, my, L.tape_x + 2, ry, L.tape_w - 4, L.row_h)) {
                const char *res = calc_st.tape[i].result;
                int append_mode = 0;
                if (!calc_st.just_eval && !calc_st.is_error && calc_st.expr_len > 0) {
                    char last = calc_st.expr[calc_st.expr_len - 1];
                    if (calc_is_op_char(last) || last == '(' || last == ',' || last == '~') {
                        append_mode = 1;
                    }
                }
                if (append_mode) {
                    calc_expr_append(res);
                } else {
                    calc_expr_set(res);
                }
                calc_st.just_eval = 0;
                calc_st.is_error = 0;
                calc_st.tape_browse = -1;
                calc_set_status("Recalled result");
                return 1;
            }
        }
    }

    return 0;
}
