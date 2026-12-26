#include "vibe_util.h"

namespace {

constexpr vu_i64 I64_MAX = 9223372036854775807LL;
constexpr vu_i64 I64_MIN = (-I64_MAX - 1LL);

constexpr double PI = 3.141592653589793238462643383279502884;
constexpr double TAU = 6.283185307179586476925286766559005768;
constexpr double HALF_PI = 1.570796326794896619231321691639751442;
constexpr double SIXTH_PI = 0.523598775598298873077107230546583814;
constexpr double E_CONST = 2.718281828459045235360287471352662498;
constexpr double INV_LN2 = 1.442695040888963407359924681001892137;
constexpr double INV_LN10 = 0.434294481903251827651128918916605082;
constexpr double INV_HALF_PI = 0.636619772367581343075535053490057448;
constexpr double SQRT_HALF = 0.707106781186547524400844362104849039;
constexpr double SQRT3 = 1.732050807568877293527446341505872367;
constexpr double TAN_PI_12 = 0.267949192431122706472553658494127633;

/* Cody-Waite high-precision splits (25 trailing zero mantissa bits in high terms). */
constexpr double LN2_HI = 0.6931471787393093;        /* 0x3fe62e42fe000000 */
constexpr double LN2_LO = 1.8206359985041462e-09;    /* 0x3e1f473de6af278f */
constexpr double HP0 = 1.570796325802803;            /* 0x3ff921fb54000000 */
constexpr double HP1 = 9.920935739593517e-10;        /* 0x3e110b4610000000 */
constexpr double HP2 = 5.721188726109832e-18;        /* 0x3c5a62633145c06e */

/* ---- IEEE-754 double bit helpers ---- */

union DoubleBits {
    double d;
    vu_u64 u;
};

vu_u64 d_to_u64(double x) {
    DoubleBits b;
    b.d = x;
    return b.u;
}

double u64_to_d(vu_u64 u) {
    DoubleBits b;
    b.u = u;
    return b.d;
}

double make_nan() { return u64_to_d(0x7ff8000000000000ULL); }
double make_inf() { return u64_to_d(0x7ff0000000000000ULL); }

bool m_isnan(double x) {
    return (d_to_u64(x) & 0x7fffffffffffffffULL) > 0x7ff0000000000000ULL;
}

bool m_isinf(double x) {
    return (d_to_u64(x) & 0x7fffffffffffffffULL) == 0x7ff0000000000000ULL;
}

bool m_isfinite(double x) {
    return (d_to_u64(x) & 0x7ff0000000000000ULL) != 0x7ff0000000000000ULL;
}

bool m_signbit(double x) {
    return (d_to_u64(x) >> 63) != 0;
}

double m_abs(double x) {
    return u64_to_d(d_to_u64(x) & 0x7fffffffffffffffULL);
}

double m_frexp(double x, int *exp_out) {
    if (x == 0.0 || !m_isfinite(x)) {
        *exp_out = 0;
        return x;
    }
    vu_u64 u = d_to_u64(x);
    int e = static_cast<int>((u >> 52) & 0x7ffULL);
    int bias_adj = 0;
    if (e == 0) {
        x *= 18014398509481984.0; /* 2^54 to normalize subnormals */
        u = d_to_u64(x);
        e = static_cast<int>((u >> 52) & 0x7ffULL);
        bias_adj = 54;
    }
    *exp_out = e - 1022 - bias_adj;
    u = (u & 0x800fffffffffffffULL) | (0x3feULL << 52);
    return u64_to_d(u);
}

double m_ldexp(double x, int exp) {
    if (x == 0.0 || !m_isfinite(x) || exp == 0) return x;
    while (exp > 512) {
        x *= u64_to_d((1023ULL + 512ULL) << 52);
        exp -= 512;
        if (!m_isfinite(x) || x == 0.0) return x;
    }
    while (exp < -512) {
        x *= u64_to_d((1023ULL - 512ULL) << 52);
        exp += 512;
        if (!m_isfinite(x) || x == 0.0) return x;
    }
    return x * u64_to_d(static_cast<vu_u64>(1023 + exp) << 52);
}

/* ---- Freestanding math library (no libm) ---- */

double m_trunc(double x) {
    if (!m_isfinite(x)) return x;
    vu_u64 u = d_to_u64(x);
    int e = static_cast<int>((u >> 52) & 0x7ffULL) - 1023;
    if (e < 0) return u64_to_d(u & 0x8000000000000000ULL);
    if (e >= 52) return x;
    vu_u64 frac_mask = (1ULL << (52 - e)) - 1ULL;
    return u64_to_d(u & ~frac_mask);
}

double m_floor(double x) {
    double t = m_trunc(x);
    if (x < t) return t - 1.0;
    return t;
}

double m_ceil(double x) {
    double t = m_trunc(x);
    if (x > t) return t + 1.0;
    return t;
}

double m_round(double x) {
    if (!m_isfinite(x) || m_abs(x) >= 4503599627370496.0) return x;
    return x >= 0.0 ? m_floor(x + 0.5) : m_ceil(x - 0.5);
}

double m_fmod(double a, double b) {
    if (m_isnan(a) || m_isnan(b) || m_isinf(a) || b == 0.0) return make_nan();
    if (m_isinf(b)) return a;
    bool neg = m_signbit(a);
    double x = m_abs(a);
    double y = m_abs(b);
    if (x < y) return a;
    int ex = 0, ey = 0;
    m_frexp(x, &ex);
    m_frexp(y, &ey);
    for (int shift = ex - ey; shift >= 0; --shift) {
        double ys = m_ldexp(y, shift);
        if (x >= ys) x -= ys;
        if (x == 0.0) break;
    }
    return neg ? -x : x;
}

double m_sqrt(double x) {
    if (m_isnan(x) || x < 0.0) return make_nan();
    if (x == 0.0 || m_isinf(x)) return x;
    int e = 0;
    double m = m_frexp(x, &e);
    if (e & 1) {
        m *= 2.0;
        --e;
    }
    double y = 0.41731 + 0.59016 * m;
    for (int i = 0; i < 6; ++i) {
        y = 0.5 * (y + m / y);
    }
    return m_ldexp(y, e / 2);
}

double m_cbrt(double x) {
    if (!m_isfinite(x) || x == 0.0) return x;
    bool neg = x < 0.0;
    double ax = neg ? -x : x;
    int e = 0;
    double m = m_frexp(ax, &e);
    int r = e % 3;
    if (r < 0) r += 3;
    if (r == 1) {
        m *= 2.0;
        e -= 1;
    } else if (r == 2) {
        m *= 4.0;
        e -= 2;
    }
    double y = 0.65 + 0.35 * m;
    for (int i = 0; i < 8; ++i) {
        y = (2.0 * y + m / (y * y)) / 3.0;
    }
    y = m_ldexp(y, e / 3);
    return neg ? -y : y;
}

double m_exp(double x) {
    if (m_isnan(x)) return make_nan();
    if (x > 709.782712893384) return make_inf();
    if (x < -745.1332191019412) return 0.0;
    int k = static_cast<int>(m_round(x * INV_LN2));
    double kd = static_cast<double>(k);
    double r = (x - kd * LN2_HI) - kd * LN2_LO;
    double sum = 1.0;
    double term = 1.0;
    for (int n = 1; n <= 20; ++n) {
        term *= r / static_cast<double>(n);
        sum += term;
    }
    return m_ldexp(sum, k);
}

double m_ln(double x) {
    if (m_isnan(x) || x < 0.0) return make_nan();
    if (x == 0.0) return -make_inf();
    if (m_isinf(x)) return make_inf();
    int e = 0;
    double m = m_frexp(x, &e);
    if (m < SQRT_HALF) {
        m *= 2.0;
        --e;
    }
    double t = (m - 1.0) / (m + 1.0);
    double t2 = t * t;
    double poly = 0.0;
    for (int k = 25; k >= 1; k -= 2) {
        poly = poly * t2 + (1.0 / static_cast<double>(k));
    }
    double ln_m = 2.0 * t * poly;
    double ed = static_cast<double>(e);
    return ed * LN2_HI + (ed * LN2_LO + ln_m);
}

double m_log10(double x) {
    return m_ln(x) * INV_LN10;
}

double m_log2(double x) {
    return m_ln(x) * INV_LN2;
}

double m_pow_int(double base, vu_i64 exp) {
    if (exp == 0) return 1.0;
    bool neg_exp = exp < 0;
    vu_u64 e = neg_exp ? (static_cast<vu_u64>(-(exp + 1)) + 1ULL) : static_cast<vu_u64>(exp);
    double result = 1.0;
    double cur = base;
    while (e > 0) {
        if (e & 1ULL) result *= cur;
        e >>= 1;
        if (e > 0) cur *= cur;
    }
    return neg_exp ? (1.0 / result) : result;
}

double m_pow(double a, double b) {
    if (b == 0.0) return 1.0;
    if (a == 1.0) return 1.0;
    if (m_isnan(a) || m_isnan(b)) return make_nan();
    if (m_isfinite(b) && b == m_trunc(b) && m_abs(b) <= 1e9) {
        vu_i64 ei = static_cast<vu_i64>(b);
        if (a == 0.0 && ei < 0) return make_inf();
        return m_pow_int(a, ei);
    }
    if (a < 0.0) return make_nan();
    if (a == 0.0) return b > 0.0 ? 0.0 : make_inf();
    return m_exp(b * m_ln(a));
}

void m_sincos(double x, double &sin_out, double &cos_out) {
    if (!m_isfinite(x)) {
        sin_out = make_nan();
        cos_out = make_nan();
        return;
    }
    if (m_abs(x) > 1e7) {
        x = m_fmod(x, TAU);
    }
    vu_i64 k = static_cast<vu_i64>(m_round(x * INV_HALF_PI));
    double kd = static_cast<double>(k);
    double r = ((x - kd * HP0) - kd * HP1) - kd * HP2;
    double r2 = r * r;

    /* sin(r) = r * sum_{n=0..9} (-1)^n r^(2n) / (2n+1)! */
    double sin_term = r;
    double sin_r = r;
    for (int n = 1; n <= 9; ++n) {
        sin_term *= -r2 / static_cast<double>((2 * n) * (2 * n + 1));
        sin_r += sin_term;
    }

    /* cos(r) = sum_{n=0..9} (-1)^n r^(2n) / (2n)! */
    double cos_term = 1.0;
    double cos_r = 1.0;
    for (int n = 1; n <= 9; ++n) {
        cos_term *= -r2 / static_cast<double>((2 * n - 1) * (2 * n));
        cos_r += cos_term;
    }

    int q = static_cast<int>(((k % 4) + 4) % 4);
    if (q == 0) {
        sin_out = sin_r;
        cos_out = cos_r;
    } else if (q == 1) {
        sin_out = cos_r;
        cos_out = -sin_r;
    } else if (q == 2) {
        sin_out = -sin_r;
        cos_out = -cos_r;
    } else {
        sin_out = -cos_r;
        cos_out = sin_r;
    }
}

double m_sin(double x) {
    double s = 0.0, c = 0.0;
    m_sincos(x, s, c);
    return s;
}

double m_cos(double x) {
    double s = 0.0, c = 0.0;
    m_sincos(x, s, c);
    return c;
}

double m_tan(double x) {
    double s = 0.0, c = 0.0;
    m_sincos(x, s, c);
    return s / c;
}

double m_atan(double x) {
    if (m_isnan(x)) return make_nan();
    if (x == 0.0) return x;
    if (m_isinf(x)) return x > 0.0 ? HALF_PI : -HALF_PI;
    bool neg = x < 0.0;
    double ax = neg ? -x : x;
    bool inverted = false;
    if (ax > 1.0) {
        ax = 1.0 / ax;
        inverted = true;
    }
    bool shifted = false;
    if (ax > TAN_PI_12) {
        ax = (ax * SQRT3 - 1.0) / (ax + SQRT3);
        shifted = true;
    }
    /* |ax| <= tan(pi/12) ~= 0.26795; Horner alternating series up to x^29/29 */
    double a2 = ax * ax;
    double poly = 0.0;
    for (int k = 29; k >= 1; k -= 2) {
        double coeff = 1.0 / static_cast<double>(k);
        if (((k - 1) / 2) & 1) coeff = -coeff;
        poly = poly * a2 + coeff;
    }
    double res = ax * poly;
    if (shifted) res += SIXTH_PI;
    if (inverted) res = HALF_PI - res;
    return neg ? -res : res;
}

double m_atan2(double y, double x) {
    if (m_isnan(y) || m_isnan(x)) return make_nan();
    if (x > 0.0) return m_atan(y / x);
    if (x < 0.0) return y >= 0.0 ? m_atan(y / x) + PI : m_atan(y / x) - PI;
    if (y > 0.0) return HALF_PI;
    if (y < 0.0) return -HALF_PI;
    return 0.0;
}

double m_asin(double x) {
    if (m_isnan(x) || x < -1.0 || x > 1.0) return make_nan();
    if (x == 1.0) return HALF_PI;
    if (x == -1.0) return -HALF_PI;
    double ax = m_abs(x);
    double denom = m_sqrt((1.0 - ax) * (1.0 + ax));
    return m_atan(x / denom);
}

double m_acos(double x) {
    if (m_isnan(x) || x < -1.0 || x > 1.0) return make_nan();
    if (x == -1.0) return PI;
    if (x == 1.0) return 0.0;
    return 2.0 * m_atan(m_sqrt((1.0 - x) / (1.0 + x)));
}

/* ---- Exact 64-bit integer helpers ---- */

bool i64_add_overflow(vu_i64 a, vu_i64 b, vu_i64 *out) {
    if ((b > 0 && a > I64_MAX - b) || (b < 0 && a < I64_MIN - b)) return true;
    *out = a + b;
    return false;
}

bool i64_sub_overflow(vu_i64 a, vu_i64 b, vu_i64 *out) {
    if ((b < 0 && a > I64_MAX + b) || (b > 0 && a < I64_MIN + b)) return true;
    *out = a - b;
    return false;
}

bool i64_mul_overflow(vu_i64 a, vu_i64 b, vu_i64 *out) {
    if (a == 0 || b == 0) {
        *out = 0;
        return false;
    }
    if ((a == -1 && b == I64_MIN) || (b == -1 && a == I64_MIN)) return true;
    bool neg = (a < 0) != (b < 0);
    vu_u64 ua = a < 0 ? (static_cast<vu_u64>(-(a + 1)) + 1ULL) : static_cast<vu_u64>(a);
    vu_u64 ub = b < 0 ? (static_cast<vu_u64>(-(b + 1)) + 1ULL) : static_cast<vu_u64>(b);
    vu_u64 limit = neg ? (static_cast<vu_u64>(I64_MAX) + 1ULL) : static_cast<vu_u64>(I64_MAX);
    if (ua > limit / ub) return true;
    vu_u64 prod = ua * ub;
    if (neg) {
        *out = (prod == static_cast<vu_u64>(I64_MAX) + 1ULL) ? I64_MIN : -static_cast<vu_i64>(prod);
    } else {
        *out = static_cast<vu_i64>(prod);
    }
    return false;
}

vu_u64 i64_abs_u64(vu_i64 v) {
    return v < 0 ? (static_cast<vu_u64>(-(v + 1)) + 1ULL) : static_cast<vu_u64>(v);
}

vu_u64 u64_gcd(vu_u64 a, vu_u64 b) {
    while (b != 0) {
        vu_u64 t = a % b;
        a = b;
        b = t;
    }
    return a;
}

double scale_pow10(double v, int exp10) {
    if (v == 0.0 || exp10 == 0) return v;
    if (exp10 > 350) return make_inf();
    if (exp10 < -350) return 0.0;

    static const double exact_p10[23] = {
        1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7,
        1e8, 1e9, 1e10, 1e11, 1e12, 1e13, 1e14, 1e15,
        1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
    };
    if (exp10 > 0 && exp10 <= 22) return v * exact_p10[exp10];
    if (exp10 < 0 && exp10 >= -22) return v / exact_p10[-exp10];

    bool neg = exp10 < 0;
    int e = neg ? -exp10 : exp10;
    static const double bin_p10[9] = {
        1e1, 1e2, 1e4, 1e8, 1e16, 1e32, 1e64, 1e128, 1e256
    };
    for (int bit = 0; bit < 9 && e > 0; ++bit) {
        if (e & 1) {
            if (neg) v /= bin_p10[bit];
            else v *= bin_p10[bit];
        }
        e >>= 1;
    }
    return v;
}

/* ---- Dual-mode Value (exact 64-bit int + IEEE-754 double) ---- */

struct Value {
    bool is_int = true;
    vu_i64 i = 0;
    double d = 0.0;

    static Value from_int(vu_i64 v) {
        Value r;
        r.is_int = true;
        r.i = v;
        r.d = static_cast<double>(v);
        return r;
    }

    static Value from_double(double v) {
        Value r;
        r.is_int = false;
        r.i = 0;
        r.d = v;
        return r;
    }

    double as_double() const {
        return is_int ? static_cast<double>(i) : d;
    }
};

bool to_exact_i64(const Value &v, vu_i64 &out) {
    if (v.is_int) {
        out = v.i;
        return true;
    }
    if (!m_isfinite(v.d) || v.d != m_trunc(v.d)) return false;
    if (v.d >= -9223372036854775808.0 && v.d < 9223372036854775808.0) {
        out = static_cast<vu_i64>(v.d);
        return true;
    }
    if (v.d >= 9223372036854775808.0 && v.d < 18446744073709551616.0) {
        out = static_cast<vu_i64>(static_cast<vu_u64>(v.d));
        return true;
    }
    return false;
}

bool to_rounded_u64(const Value &v, vu_u64 &out) {
    if (v.is_int) {
        out = static_cast<vu_u64>(v.i);
        return true;
    }
    if (!m_isfinite(v.d)) return false;
    double r = m_round(v.d);
    if (r >= 0.0 && r < 18446744073709551616.0) {
        out = static_cast<vu_u64>(r);
        return true;
    }
    if (r < 0.0 && r >= -9223372036854775808.0) {
        out = static_cast<vu_u64>(static_cast<vu_i64>(r));
        return true;
    }
    return false;
}

Value eval_pow(const Value &a, const Value &b, const char *&err) {
    if (a.is_int && b.is_int && b.i >= 0) {
        if (b.i == 0) return Value::from_int(1);
        if (a.i == 0) return Value::from_int(0);
        if (a.i == 1) return Value::from_int(1);
        if (a.i == -1) return Value::from_int((b.i & 1) ? -1 : 1);
        vu_i64 res = 1;
        vu_i64 base = a.i;
        vu_u64 exp = static_cast<vu_u64>(b.i);
        bool overflow = false;
        while (exp > 0) {
            if (exp & 1ULL) {
                if (i64_mul_overflow(res, base, &res)) {
                    overflow = true;
                    break;
                }
            }
            exp >>= 1;
            if (exp > 0) {
                if (i64_mul_overflow(base, base, &base)) {
                    overflow = true;
                    break;
                }
            }
        }
        if (!overflow) return Value::from_int(res);
    }

    double ad = a.as_double();
    double bd = b.as_double();
    if (ad == 0.0 && bd < 0.0) {
        err = "division by zero in power";
        return Value::from_int(0);
    }
    if (ad < 0.0 && bd != m_trunc(bd)) {
        err = "negative base with fractional exponent";
        return Value::from_int(0);
    }
    double r = m_pow(ad, bd);
    if (m_isnan(r)) {
        err = "domain error in power";
        return Value::from_int(0);
    }
    return Value::from_double(r);
}

/* ---- Formatting ---- */

enum class OutputMode {
    DEC,
    HEX,
    BIN,
    OCT
};

struct StrBuf {
    char data[96];
    int len = 0;

    void reset() {
        len = 0;
        data[0] = '\0';
    }

    void put(char c) {
        if (len + 1 < static_cast<int>(sizeof(data))) data[len++] = c;
    }

    void puts(const char *s) {
        while (*s) put(*s++);
    }

    void put_u64_dec(vu_u64 v) {
        char tmp[24];
        int n = 0;
        do {
            tmp[n++] = static_cast<char>('0' + (v % 10ULL));
            v /= 10ULL;
        } while (v != 0 && n < 24);
        for (int i = n - 1; i >= 0; --i) put(tmp[i]);
    }

    void put_i64_dec(vu_i64 v) {
        if (v < 0) {
            put('-');
            put_u64_dec(i64_abs_u64(v));
        } else {
            put_u64_dec(static_cast<vu_u64>(v));
        }
    }

    void finish() {
        data[len] = '\0';
    }
};

void format_double_dec(double x, StrBuf &out) {
    if (m_isnan(x)) {
        out.puts("nan");
        return;
    }
    if (m_isinf(x)) {
        if (m_signbit(x)) out.put('-');
        out.puts("inf");
        return;
    }
    if (x == 0.0) {
        out.put('0');
        return;
    }
    if (x < 0.0) {
        out.put('-');
        x = -x;
    }

    /* Exact whole number representable without precision loss in double. */
    if (x == m_trunc(x) && x < 9007199254740992.0) {
        out.put_u64_dec(static_cast<vu_u64>(x));
        return;
    }

    int exp10 = 0;
    if (x >= 10.0) {
        if (x >= 1e256) { x /= 1e256; exp10 += 256; }
        if (x >= 1e128) { x /= 1e128; exp10 += 128; }
        if (x >= 1e64)  { x /= 1e64;  exp10 += 64; }
        if (x >= 1e32)  { x /= 1e32;  exp10 += 32; }
        if (x >= 1e16)  { x /= 1e16;  exp10 += 16; }
        if (x >= 1e8)   { x /= 1e8;   exp10 += 8; }
        if (x >= 1e4)   { x /= 1e4;   exp10 += 4; }
        if (x >= 1e2)   { x /= 1e2;   exp10 += 2; }
        if (x >= 1e1)   { x /= 1e1;   exp10 += 1; }
        while (x >= 10.0) { x /= 10.0; ++exp10; }
    } else if (x < 1.0) {
        if (x < 1e-255) { x *= 1e256; exp10 -= 256; }
        if (x < 1e-127) { x *= 1e128; exp10 -= 128; }
        if (x < 1e-63)  { x *= 1e64;  exp10 -= 64; }
        if (x < 1e-31)  { x *= 1e32;  exp10 -= 32; }
        if (x < 1e-15)  { x *= 1e16;  exp10 -= 16; }
        if (x < 1e-7)   { x *= 1e8;   exp10 -= 8; }
        if (x < 1e-3)   { x *= 1e4;   exp10 -= 4; }
        if (x < 1e-1)   { x *= 1e2;   exp10 -= 2; }
        if (x < 1.0)    { x *= 1e1;   exp10 -= 1; }
        while (x < 1.0) { x *= 10.0; --exp10; }
        while (x >= 10.0) { x /= 10.0; ++exp10; }
    }

    vu_u64 digits = static_cast<vu_u64>(x * 1e14 + 0.5);
    if (digits >= 1000000000000000ULL) {
        digits /= 10ULL;
        ++exp10;
    }

    char d[15];
    for (int i = 14; i >= 0; --i) {
        d[i] = static_cast<char>('0' + (digits % 10ULL));
        digits /= 10ULL;
    }

    int nd = 15;
    while (nd > 1 && d[nd - 1] == '0') --nd;

    if (exp10 >= 0 && exp10 < 15) {
        for (int i = 0; i <= exp10; ++i) {
            out.put(i < nd ? d[i] : '0');
        }
        if (nd > exp10 + 1) {
            out.put('.');
            for (int i = exp10 + 1; i < nd; ++i) out.put(d[i]);
        }
    } else if (exp10 >= -4 && exp10 < 0) {
        out.puts("0.");
        for (int i = 0; i < -exp10 - 1; ++i) out.put('0');
        for (int i = 0; i < nd; ++i) out.put(d[i]);
    } else {
        out.put(d[0]);
        if (nd > 1) {
            out.put('.');
            for (int i = 1; i < nd; ++i) out.put(d[i]);
        }
        out.put('e');
        if (exp10 < 0) {
            out.put('-');
            exp10 = -exp10;
        } else {
            out.put('+');
        }
        if (exp10 < 10) out.put('0');
        out.put_u64_dec(static_cast<vu_u64>(exp10));
    }
}

bool format_value(const Value &v, OutputMode mode, StrBuf &out, const char *&err) {
    out.reset();
    if (mode == OutputMode::DEC) {
        if (v.is_int) out.put_i64_dec(v.i);
        else format_double_dec(v.d, out);
        out.finish();
        return true;
    }

    vu_u64 u = 0;
    if (!to_rounded_u64(v, u)) {
        err = "value out of 64-bit integer range for base conversion";
        return false;
    }

    if (mode == OutputMode::HEX) {
        static const char hex[] = "0123456789abcdef";
        char tmp[16];
        int n = 0;
        do {
            tmp[n++] = hex[u & 15ULL];
            u >>= 4;
        } while (u != 0 && n < 16);
        out.puts("0x");
        for (int i = n - 1; i >= 0; --i) out.put(tmp[i]);
    } else if (mode == OutputMode::BIN) {
        char tmp[64];
        int n = 0;
        do {
            tmp[n++] = (u & 1ULL) ? '1' : '0';
            u >>= 1;
        } while (u != 0 && n < 64);
        out.puts("0b");
        for (int i = n - 1; i >= 0; --i) out.put(tmp[i]);
    } else {
        char tmp[24];
        int n = 0;
        do {
            tmp[n++] = static_cast<char>('0' + (u & 7ULL));
            u >>= 3;
        } while (u != 0 && n < 24);
        out.puts("0o");
        for (int i = n - 1; i >= 0; --i) out.put(tmp[i]);
    }
    out.finish();
    return true;
}

/* ---- Recursive-descent parser ---- */

bool is_space(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool is_digit(char c) {
    return c >= '0' && c <= '9';
}

bool is_ident_start(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool is_ident_char(char c) {
    return is_ident_start(c) || is_digit(c);
}

int hex_val(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

struct Parser {
    static constexpr int MAX_DEPTH = 128;

    const char *src = nullptr;
    unsigned long pos = 0;
    Value ans = Value::from_int(0);
    const char *err = nullptr;
    int depth = 0;

    void set_err(const char *msg) {
        if (!err) err = msg;
    }

    void skip_ws() {
        while (src[pos] && is_space(src[pos])) ++pos;
    }

    char peek() {
        skip_ws();
        return src[pos];
    }

    bool match_char(char c) {
        skip_ws();
        if (src[pos] == c) {
            ++pos;
            return true;
        }
        return false;
    }

    bool match_two(char a, char b) {
        skip_ws();
        if (src[pos] == a && src[pos + 1] == b) {
            pos += 2;
            return true;
        }
        return false;
    }

    bool parse_expression(const char *expr, Value &out) {
        src = expr;
        pos = 0;
        err = nullptr;
        depth = 0;
        skip_ws();
        if (!src[pos]) {
            set_err("empty expression");
            return false;
        }
        Value v = parse_bit_or();
        if (err) return false;
        skip_ws();
        if (src[pos] != '\0') {
            set_err("unexpected trailing token");
            return false;
        }
        out = v;
        return true;
    }

    Value parse_bit_or() {
        Value lhs = parse_bit_xor();
        while (!err && match_char('|')) {
            Value rhs = parse_bit_xor();
            if (err) return Value::from_int(0);
            vu_i64 a = 0, b = 0;
            if (!to_exact_i64(lhs, a) || !to_exact_i64(rhs, b)) {
                set_err("bitwise '|' requires integer operands");
                return Value::from_int(0);
            }
            lhs = Value::from_int(static_cast<vu_i64>(static_cast<vu_u64>(a) | static_cast<vu_u64>(b)));
        }
        return lhs;
    }

    Value parse_bit_xor() {
        Value lhs = parse_bit_and();
        while (!err && match_char('^')) {
            Value rhs = parse_bit_and();
            if (err) return Value::from_int(0);
            vu_i64 a = 0, b = 0;
            if (!to_exact_i64(lhs, a) || !to_exact_i64(rhs, b)) {
                set_err("bitwise '^' requires integer operands");
                return Value::from_int(0);
            }
            lhs = Value::from_int(static_cast<vu_i64>(static_cast<vu_u64>(a) ^ static_cast<vu_u64>(b)));
        }
        return lhs;
    }

    Value parse_bit_and() {
        Value lhs = parse_shift();
        while (!err && match_char('&')) {
            Value rhs = parse_shift();
            if (err) return Value::from_int(0);
            vu_i64 a = 0, b = 0;
            if (!to_exact_i64(lhs, a) || !to_exact_i64(rhs, b)) {
                set_err("bitwise '&' requires integer operands");
                return Value::from_int(0);
            }
            lhs = Value::from_int(static_cast<vu_i64>(static_cast<vu_u64>(a) & static_cast<vu_u64>(b)));
        }
        return lhs;
    }

    Value parse_shift() {
        Value lhs = parse_add();
        while (!err) {
            bool is_shl = match_two('<', '<');
            bool is_shr = !is_shl && match_two('>', '>');
            if (!is_shl && !is_shr) break;
            Value rhs = parse_add();
            if (err) return Value::from_int(0);
            vu_i64 a = 0, b = 0;
            if (!to_exact_i64(lhs, a) || !to_exact_i64(rhs, b)) {
                set_err("bit shift requires integer operands");
                return Value::from_int(0);
            }
            if (b < 0) {
                set_err("negative shift count");
                return Value::from_int(0);
            }
            if (is_shl) {
                lhs = (b >= 64)
                    ? Value::from_int(0)
                    : Value::from_int(static_cast<vu_i64>(static_cast<vu_u64>(a) << b));
            } else {
                lhs = (b >= 64)
                    ? Value::from_int(a < 0 ? -1 : 0)
                    : Value::from_int(a >> b);
            }
        }
        return lhs;
    }

    Value parse_add() {
        Value lhs = parse_mul();
        while (!err) {
            char c = peek();
            if (c != '+' && c != '-') break;
            ++pos;
            Value rhs = parse_mul();
            if (err) return Value::from_int(0);
            if (lhs.is_int && rhs.is_int) {
                vu_i64 res = 0;
                bool ov = (c == '+')
                    ? i64_add_overflow(lhs.i, rhs.i, &res)
                    : i64_sub_overflow(lhs.i, rhs.i, &res);
                if (!ov) {
                    lhs = Value::from_int(res);
                    continue;
                }
            }
            lhs = Value::from_double((c == '+')
                ? (lhs.as_double() + rhs.as_double())
                : (lhs.as_double() - rhs.as_double()));
        }
        return lhs;
    }

    Value parse_mul() {
        Value lhs = parse_unary();
        while (!err) {
            skip_ws();
            char c = src[pos];
            if (c == '*' && src[pos + 1] == '*') break; /* '**' binds tighter in power */
            if (c != '*' && c != '/' && c != '%') break;
            ++pos;
            Value rhs = parse_unary();
            if (err) return Value::from_int(0);
            if (c == '*') {
                if (lhs.is_int && rhs.is_int) {
                    vu_i64 res = 0;
                    if (!i64_mul_overflow(lhs.i, rhs.i, &res)) {
                        lhs = Value::from_int(res);
                        continue;
                    }
                }
                lhs = Value::from_double(lhs.as_double() * rhs.as_double());
            } else if (c == '/') {
                if ((rhs.is_int && rhs.i == 0) || (!rhs.is_int && rhs.d == 0.0)) {
                    set_err("division by zero");
                    return Value::from_int(0);
                }
                if (lhs.is_int && rhs.is_int &&
                    !(lhs.i == I64_MIN && rhs.i == -1) &&
                    (lhs.i % rhs.i == 0)) {
                    lhs = Value::from_int(lhs.i / rhs.i);
                } else {
                    lhs = Value::from_double(lhs.as_double() / rhs.as_double());
                }
            } else {
                if ((rhs.is_int && rhs.i == 0) || (!rhs.is_int && rhs.d == 0.0)) {
                    set_err("modulo by zero");
                    return Value::from_int(0);
                }
                if (lhs.is_int && rhs.is_int) {
                    if (lhs.i == I64_MIN && rhs.i == -1) {
                        lhs = Value::from_int(0);
                    } else {
                        lhs = Value::from_int(lhs.i % rhs.i);
                    }
                } else {
                    lhs = Value::from_double(m_fmod(lhs.as_double(), rhs.as_double()));
                }
            }
        }
        return lhs;
    }

    Value parse_unary() {
        if (++depth > MAX_DEPTH) {
            set_err("expression too deeply nested");
            return Value::from_int(0);
        }
        Value res;
        char c = peek();
        if (c == '+') {
            ++pos;
            res = parse_unary();
        } else if (c == '-') {
            ++pos;
            Value v = parse_unary();
            if (!err) {
                if (v.is_int) {
                    if (v.i == I64_MIN) res = Value::from_double(9223372036854775808.0);
                    else res = Value::from_int(-v.i);
                } else {
                    res = Value::from_double(-v.d);
                }
            }
        } else if (c == '~') {
            ++pos;
            Value v = parse_unary();
            if (!err) {
                vu_i64 a = 0;
                if (!to_exact_i64(v, a)) {
                    set_err("bitwise '~' requires integer operand");
                } else {
                    res = Value::from_int(static_cast<vu_i64>(~static_cast<vu_u64>(a)));
                }
            }
        } else {
            res = parse_power();
        }
        --depth;
        return res;
    }

    Value parse_power() {
        Value base = parse_primary();
        if (err) return Value::from_int(0);
        if (match_two('*', '*')) {
            Value exp = parse_unary(); /* Right-associative and allows 2**-3 */
            if (err) return Value::from_int(0);
            return eval_pow(base, exp, err);
        }
        return base;
    }

    Value parse_number() {
        skip_ws();
        if (src[pos] == '0' && (src[pos + 1] == 'x' || src[pos + 1] == 'X')) {
            pos += 2;
            vu_u64 val = 0;
            int digits = 0;
            int sig = 0;
            while (true) {
                int hv = hex_val(src[pos]);
                if (hv < 0) break;
                ++pos;
                ++digits;
                if (val != 0 || hv != 0) ++sig;
                if (sig > 16) {
                    set_err("hex literal overflow");
                    return Value::from_int(0);
                }
                val = (val << 4) | static_cast<vu_u64>(hv);
            }
            if (digits == 0) {
                set_err("invalid hex literal");
                return Value::from_int(0);
            }
            return Value::from_int(static_cast<vu_i64>(val));
        }

        if (src[pos] == '0' && (src[pos + 1] == 'b' || src[pos + 1] == 'B')) {
            pos += 2;
            vu_u64 val = 0;
            int digits = 0;
            int sig = 0;
            while (src[pos] == '0' || src[pos] == '1') {
                vu_u64 bit = static_cast<vu_u64>(src[pos] - '0');
                ++pos;
                ++digits;
                if (val != 0 || bit != 0) ++sig;
                if (sig > 64) {
                    set_err("binary literal overflow");
                    return Value::from_int(0);
                }
                val = (val << 1) | bit;
            }
            if (digits == 0) {
                set_err("invalid binary literal");
                return Value::from_int(0);
            }
            return Value::from_int(static_cast<vu_i64>(val));
        }

        if (src[pos] == '0' && (src[pos + 1] == 'o' || src[pos + 1] == 'O')) {
            pos += 2;
            vu_u64 val = 0;
            int digits = 0;
            while (src[pos] >= '0' && src[pos] <= '7') {
                vu_u64 d = static_cast<vu_u64>(src[pos] - '0');
                ++pos;
                ++digits;
                if (val > (0xffffffffffffffffULL >> 3)) {
                    set_err("octal literal overflow");
                    return Value::from_int(0);
                }
                val = (val << 3) | d;
            }
            if (digits == 0) {
                set_err("invalid octal literal");
                return Value::from_int(0);
            }
            return Value::from_int(static_cast<vu_i64>(val));
        }

        /* Decimal integer or floating-point literal. */
        vu_u64 int_val = 0;
        bool int_overflow = false;
        vu_u64 sig = 0;
        int sig_digits = 0;
        int dec_exp = 0;
        int total_digits = 0;
        bool is_float = false;

        while (is_digit(src[pos])) {
            vu_u64 d = static_cast<vu_u64>(src[pos] - '0');
            ++pos;
            ++total_digits;
            if (!int_overflow) {
                if (int_val > (static_cast<vu_u64>(I64_MAX) - d) / 10ULL) {
                    int_overflow = true;
                } else {
                    int_val = int_val * 10ULL + d;
                }
            }
            if (sig_digits < 19) {
                sig = sig * 10ULL + d;
                if (sig != 0) ++sig_digits;
            } else {
                ++dec_exp;
            }
        }

        if (src[pos] == '.') {
            is_float = true;
            ++pos;
            while (is_digit(src[pos])) {
                vu_u64 d = static_cast<vu_u64>(src[pos] - '0');
                ++pos;
                ++total_digits;
                if (sig_digits < 19) {
                    sig = sig * 10ULL + d;
                    if (sig != 0) ++sig_digits;
                    --dec_exp;
                }
            }
        }

        if (total_digits == 0) {
            set_err("invalid number");
            return Value::from_int(0);
        }

        if (src[pos] == 'e' || src[pos] == 'E') {
            is_float = true;
            ++pos;
            bool exp_neg = false;
            if (src[pos] == '-') {
                exp_neg = true;
                ++pos;
            } else if (src[pos] == '+') {
                ++pos;
            }
            int exp_digits = 0;
            int exp_part = 0;
            while (is_digit(src[pos])) {
                int d = src[pos] - '0';
                ++pos;
                ++exp_digits;
                if (exp_part < 10000) exp_part = exp_part * 10 + d;
            }
            if (exp_digits == 0) {
                set_err("invalid exponent in number");
                return Value::from_int(0);
            }
            dec_exp += exp_neg ? -exp_part : exp_part;
        }

        if (!is_float && !int_overflow) {
            return Value::from_int(static_cast<vu_i64>(int_val));
        }

        if (sig == 0) return Value::from_double(0.0);
        return Value::from_double(scale_pow10(static_cast<double>(sig), dec_exp));
    }

    Value eval_function(const char *name, const Value *args, int argc) {
        auto check_argc = [&](int expected) -> bool {
            if (argc != expected) {
                set_err("wrong number of function arguments");
                return false;
            }
            return true;
        };

        if (vu_stricmp(name, "sin") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            return Value::from_double(m_sin(args[0].as_double()));
        }
        if (vu_stricmp(name, "cos") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            return Value::from_double(m_cos(args[0].as_double()));
        }
        if (vu_stricmp(name, "tan") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            return Value::from_double(m_tan(args[0].as_double()));
        }
        if (vu_stricmp(name, "asin") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            double x = args[0].as_double();
            if (x < -1.0 || x > 1.0) {
                set_err("asin domain error (expected [-1, 1])");
                return Value::from_int(0);
            }
            return Value::from_double(m_asin(x));
        }
        if (vu_stricmp(name, "acos") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            double x = args[0].as_double();
            if (x < -1.0 || x > 1.0) {
                set_err("acos domain error (expected [-1, 1])");
                return Value::from_int(0);
            }
            return Value::from_double(m_acos(x));
        }
        if (vu_stricmp(name, "atan") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            return Value::from_double(m_atan(args[0].as_double()));
        }
        if (vu_stricmp(name, "atan2") == 0) {
            if (!check_argc(2)) return Value::from_int(0);
            return Value::from_double(m_atan2(args[0].as_double(), args[1].as_double()));
        }
        if (vu_stricmp(name, "sqrt") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            double x = args[0].as_double();
            if (x < 0.0) {
                set_err("sqrt domain error (negative argument)");
                return Value::from_int(0);
            }
            return Value::from_double(m_sqrt(x));
        }
        if (vu_stricmp(name, "cbrt") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            return Value::from_double(m_cbrt(args[0].as_double()));
        }
        if (vu_stricmp(name, "ln") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            double x = args[0].as_double();
            if (x <= 0.0) {
                set_err("ln domain error (expected x > 0)");
                return Value::from_int(0);
            }
            return Value::from_double(m_ln(x));
        }
        if (vu_stricmp(name, "log10") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            double x = args[0].as_double();
            if (x <= 0.0) {
                set_err("log10 domain error (expected x > 0)");
                return Value::from_int(0);
            }
            return Value::from_double(m_log10(x));
        }
        if (vu_stricmp(name, "log2") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            double x = args[0].as_double();
            if (x <= 0.0) {
                set_err("log2 domain error (expected x > 0)");
                return Value::from_int(0);
            }
            return Value::from_double(m_log2(x));
        }
        if (vu_stricmp(name, "exp") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            return Value::from_double(m_exp(args[0].as_double()));
        }
        if (vu_stricmp(name, "pow") == 0) {
            if (!check_argc(2)) return Value::from_int(0);
            return eval_pow(args[0], args[1], err);
        }
        if (vu_stricmp(name, "abs") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            if (args[0].is_int) {
                if (args[0].i == I64_MIN) return Value::from_double(9223372036854775808.0);
                return Value::from_int(args[0].i < 0 ? -args[0].i : args[0].i);
            }
            return Value::from_double(m_abs(args[0].d));
        }
        if (vu_stricmp(name, "floor") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            if (args[0].is_int) return args[0];
            double r = m_floor(args[0].d);
            if (m_isfinite(r) && r >= -9223372036854775808.0 && r < 9223372036854775808.0) {
                return Value::from_int(static_cast<vu_i64>(r));
            }
            return Value::from_double(r);
        }
        if (vu_stricmp(name, "ceil") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            if (args[0].is_int) return args[0];
            double r = m_ceil(args[0].d);
            if (m_isfinite(r) && r >= -9223372036854775808.0 && r < 9223372036854775808.0) {
                return Value::from_int(static_cast<vu_i64>(r));
            }
            return Value::from_double(r);
        }
        if (vu_stricmp(name, "round") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            if (args[0].is_int) return args[0];
            double r = m_round(args[0].d);
            if (m_isfinite(r) && r >= -9223372036854775808.0 && r < 9223372036854775808.0) {
                return Value::from_int(static_cast<vu_i64>(r));
            }
            return Value::from_double(r);
        }
        if (vu_stricmp(name, "trunc") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            if (args[0].is_int) return args[0];
            double r = m_trunc(args[0].d);
            if (m_isfinite(r) && r >= -9223372036854775808.0 && r < 9223372036854775808.0) {
                return Value::from_int(static_cast<vu_i64>(r));
            }
            return Value::from_double(r);
        }
        if (vu_stricmp(name, "fact") == 0) {
            if (!check_argc(1)) return Value::from_int(0);
            vu_i64 n = 0;
            if (!to_exact_i64(args[0], n) || n < 0) {
                set_err("fact requires a non-negative integer");
                return Value::from_int(0);
            }
            if (n > 170) {
                set_err("factorial overflow (max 170)");
                return Value::from_int(0);
            }
            if (n <= 20) {
                vu_i64 f = 1;
                for (vu_i64 k = 2; k <= n; ++k) f *= k;
                return Value::from_int(f);
            }
            double f = 2432902008176640000.0; /* 20! */
            for (int k = 21; k <= static_cast<int>(n); ++k) f *= static_cast<double>(k);
            return Value::from_double(f);
        }
        if (vu_stricmp(name, "gcd") == 0) {
            if (!check_argc(2)) return Value::from_int(0);
            vu_i64 a = 0, b = 0;
            if (!to_exact_i64(args[0], a) || !to_exact_i64(args[1], b)) {
                set_err("gcd requires integer arguments");
                return Value::from_int(0);
            }
            vu_u64 g = u64_gcd(i64_abs_u64(a), i64_abs_u64(b));
            if (g <= static_cast<vu_u64>(I64_MAX)) return Value::from_int(static_cast<vu_i64>(g));
            return Value::from_double(static_cast<double>(g));
        }
        if (vu_stricmp(name, "lcm") == 0) {
            if (!check_argc(2)) return Value::from_int(0);
            vu_i64 a = 0, b = 0;
            if (!to_exact_i64(args[0], a) || !to_exact_i64(args[1], b)) {
                set_err("lcm requires integer arguments");
                return Value::from_int(0);
            }
            vu_u64 ua = i64_abs_u64(a);
            vu_u64 ub = i64_abs_u64(b);
            if (ua == 0 || ub == 0) return Value::from_int(0);
            vu_u64 q = ua / u64_gcd(ua, ub);
            if (q <= static_cast<vu_u64>(I64_MAX) / ub) {
                return Value::from_int(static_cast<vu_i64>(q * ub));
            }
            return Value::from_double(static_cast<double>(q) * static_cast<double>(ub));
        }
        if (vu_stricmp(name, "min") == 0) {
            if (argc < 2) {
                set_err("min requires at least 2 arguments");
                return Value::from_int(0);
            }
            Value best = args[0];
            for (int i = 1; i < argc; ++i) {
                if (best.is_int && args[i].is_int) {
                    if (args[i].i < best.i) best = args[i];
                } else if (args[i].as_double() < best.as_double()) {
                    best = args[i];
                }
            }
            return best;
        }
        if (vu_stricmp(name, "max") == 0) {
            if (argc < 2) {
                set_err("max requires at least 2 arguments");
                return Value::from_int(0);
            }
            Value best = args[0];
            for (int i = 1; i < argc; ++i) {
                if (best.is_int && args[i].is_int) {
                    if (args[i].i > best.i) best = args[i];
                } else if (args[i].as_double() > best.as_double()) {
                    best = args[i];
                }
            }
            return best;
        }

        set_err("unknown function");
        return Value::from_int(0);
    }

    Value parse_primary() {
        skip_ws();
        char c = src[pos];
        if (!c) {
            set_err("unexpected end of expression");
            return Value::from_int(0);
        }

        if (c == '(') {
            ++pos;
            if (++depth > MAX_DEPTH) {
                set_err("expression too deeply nested");
                return Value::from_int(0);
            }
            Value v = parse_bit_or();
            --depth;
            if (err) return Value::from_int(0);
            if (!match_char(')')) {
                set_err("expected ')'");
                return Value::from_int(0);
            }
            return v;
        }

        if (is_digit(c) || (c == '.' && is_digit(src[pos + 1]))) {
            return parse_number();
        }

        if (is_ident_start(c)) {
            char name[32];
            int nlen = 0;
            while (is_ident_char(src[pos])) {
                if (nlen + 1 < static_cast<int>(sizeof(name))) {
                    name[nlen++] = src[pos];
                }
                ++pos;
            }
            name[nlen] = '\0';

            if (match_char('(')) {
                Value args[8];
                int argc = 0;
                if (!match_char(')')) {
                    while (true) {
                        if (argc >= 8) {
                            set_err("too many function arguments");
                            return Value::from_int(0);
                        }
                        if (++depth > MAX_DEPTH) {
                            set_err("expression too deeply nested");
                            return Value::from_int(0);
                        }
                        args[argc++] = parse_bit_or();
                        --depth;
                        if (err) return Value::from_int(0);
                        if (match_char(',')) continue;
                        if (match_char(')')) break;
                        set_err("expected ',' or ')' in argument list");
                        return Value::from_int(0);
                    }
                }
                return eval_function(name, args, argc);
            }

            if (vu_stricmp(name, "pi") == 0) return Value::from_double(PI);
            if (vu_stricmp(name, "e") == 0) return Value::from_double(E_CONST);
            if (vu_stricmp(name, "tau") == 0) return Value::from_double(TAU);
            if (vu_stricmp(name, "ans") == 0) return ans;
            set_err("unknown identifier");
            return Value::from_int(0);
        }

        set_err("unexpected character");
        return Value::from_int(0);
    }
};

/* ---- Self-test suite ---- */

struct SelfTest {
    int passed = 0;
    int failed = 0;
    Parser parser;

    void report_fail(const char *label, const char *detail) {
        ++failed;
        vibe_print("FAIL [");
        vibe_print(label);
        vibe_print("]: ");
        vibe_print(detail);
        vibe_print("\n");
    }

    void check_int(const char *expr, vu_i64 expected) {
        Value v;
        if (!parser.parse_expression(expr, v)) {
            report_fail(expr, parser.err ? parser.err : "parse error");
            return;
        }
        if (!v.is_int || v.i != expected) {
            report_fail(expr, "integer result mismatch");
            return;
        }
        parser.ans = v;
        ++passed;
    }

    void check_near(const char *expr, double expected, double tol) {
        Value v;
        if (!parser.parse_expression(expr, v)) {
            report_fail(expr, parser.err ? parser.err : "parse error");
            return;
        }
        double got = v.as_double();
        if (!m_isfinite(got) || m_abs(got - expected) > tol) {
            report_fail(expr, "floating-point result out of tolerance");
            return;
        }
        parser.ans = v;
        ++passed;
    }

    void check_fmt(const char *expr, OutputMode mode, const char *expected) {
        Value v;
        if (!parser.parse_expression(expr, v)) {
            report_fail(expr, parser.err ? parser.err : "parse error");
            return;
        }
        StrBuf buf;
        const char *ferr = nullptr;
        if (!format_value(v, mode, buf, ferr)) {
            report_fail(expr, ferr ? ferr : "format error");
            return;
        }
        if (vu_strcmp(buf.data, expected) != 0) {
            report_fail(expr, "formatted output mismatch");
            return;
        }
        ++passed;
    }

    void check_error(const char *expr) {
        Value v;
        if (parser.parse_expression(expr, v)) {
            report_fail(expr, "expected error but succeeded");
            return;
        }
        ++passed;
    }
};

int run_self_test() {
    SelfTest t;

    /* Arithmetic & floats */
    t.check_int("2 + 3", 5);
    t.check_int("10 - 25", -15);
    t.check_int("-5 + 3", -2);
    t.check_int("7 * 8", 56);
    t.check_int("6 / 2", 3);
    t.check_near("5 / 2", 2.5, 1e-12);
    t.check_int("17 % 5", 2);
    t.check_near("5.5 % 2", 1.5, 1e-12);
    t.check_near("1.25e-2", 0.0125, 1e-15);
    t.check_near(".5 + 1.5e1", 15.5, 1e-12);

    /* Precedence & associativity */
    t.check_int("2 + 3 * 4", 14);
    t.check_int("(2 + 3) * 4", 20);
    t.check_int("10 - 3 - 2", 5);
    t.check_int("24 / 6 / 2", 2);
    t.check_int("2 ** 3 ** 2", 512);
    t.check_int("-2 ** 2", -4);
    t.check_int("(-2) ** 2", 4);
    t.check_near("2 ** -3", 0.125, 1e-15);
    t.check_int("1 << 2 + 1", 8);
    t.check_int("1 | 2 ^ 3 & 6", 1);

    /* Trigonometry & constants */
    t.check_near("sin(0)", 0.0, 1e-15);
    t.check_near("sin(pi / 6)", 0.5, 1e-14);
    t.check_near("sin(pi / 2)", 1.0, 1e-14);
    t.check_near("cos(0)", 1.0, 1e-15);
    t.check_near("cos(pi)", -1.0, 1e-14);
    t.check_near("cos(tau)", 1.0, 1e-14);
    t.check_near("tan(pi / 4)", 1.0, 1e-14);
    t.check_near("asin(0.5)", PI / 6.0, 1e-14);
    t.check_near("acos(0.5)", PI / 3.0, 1e-14);
    t.check_near("acos(1)", 0.0, 1e-15);
    t.check_near("atan(1)", PI / 4.0, 1e-14);
    t.check_near("sin(1000) ** 2 + cos(1000) ** 2", 1.0, 1e-12);

    /* Roots, logs, exp, pow, rounding, min/max */
    t.check_near("sqrt(2)", 1.4142135623730951, 1e-14);
    t.check_near("sqrt(144)", 12.0, 1e-14);
    t.check_near("cbrt(27)", 3.0, 1e-14);
    t.check_near("cbrt(-8)", -2.0, 1e-14);
    t.check_near("ln(e)", 1.0, 1e-14);
    t.check_near("ln(1)", 0.0, 1e-15);
    t.check_near("log10(1000)", 3.0, 1e-14);
    t.check_near("exp(0)", 1.0, 1e-15);
    t.check_near("exp(1)", E_CONST, 1e-14);
    t.check_near("exp(ln(42))", 42.0, 1e-12);
    t.check_int("pow(2, 10)", 1024);
    t.check_near("pow(9, 0.5)", 3.0, 1e-14);
    t.check_int("abs(-42)", 42);
    t.check_near("abs(-3.5)", 3.5, 1e-15);
    t.check_int("floor(3.9)", 3);
    t.check_int("floor(-3.1)", -4);
    t.check_int("ceil(3.1)", 4);
    t.check_int("ceil(-3.9)", -3);
    t.check_int("min(7, -3)", -3);
    t.check_int("max(7, -3)", 7);

    /* Hex, binary, octal & 64-bit bitwise */
    t.check_int("0xff", 255);
    t.check_int("0b101010", 42);
    t.check_int("0o755", 493);
    t.check_int("0xff & 0x0f", 0x0f);
    t.check_int("0xf0 | 0x0f", 0xff);
    t.check_int("0xff ^ 0x0f", 0xf0);
    t.check_int("~0", -1);
    t.check_int("(~0) & 0xff", 255);
    t.check_int("1 << 60", 1152921504606846976LL);
    t.check_int("(1 << 60) >> 56", 16);
    t.check_int("-16 >> 2", -4);
    t.check_int("(0x123456789abcdef0 & 0xffffffff00000000) >> 32", 0x12345678LL);

    /* Factorial, gcd, lcm */
    t.check_int("fact(0)", 1);
    t.check_int("fact(5)", 120);
    t.check_int("fact(20)", 2432902008176640000LL);
    t.check_near("fact(25)", 1.5511210043330986e25, 1e12);
    t.check_int("gcd(48, 18)", 6);
    t.check_int("gcd(-48, 18)", 6);
    t.check_int("gcd(0, 7)", 7);
    t.check_int("lcm(12, 18)", 36);
    t.check_int("lcm(0, 5)", 0);

    /* Sequential ans tracking */
    t.check_int("10 + 5", 15);
    t.check_int("ans * 2 + 1", 31);
    t.check_int("ans - 1", 30);

    /* Output formatting */
    t.check_fmt("1.25e-2", OutputMode::DEC, "0.0125");
    t.check_fmt("sqrt(9)", OutputMode::DEC, "3");
    t.check_fmt("sin(pi / 6)", OutputMode::DEC, "0.5");
    t.check_fmt("255", OutputMode::HEX, "0xff");
    t.check_fmt("255", OutputMode::BIN, "0b11111111");
    t.check_fmt("255", OutputMode::OCT, "0o377");
    t.check_fmt("~0", OutputMode::HEX, "0xffffffffffffffff");

    /* Error handling */
    t.check_error("1 / 0");
    t.check_error("1 % 0");
    t.check_error("sqrt(-1)");
    t.check_error("ln(0)");
    t.check_error("asin(2)");
    t.check_error("fact(-1)");
    t.check_error("(1 + 2");
    t.check_error("1 + * 2");
    t.check_error("unknown_fn(1)");

    vibe_print("calc self-test: ");
    vibe_print(t.failed == 0 ? "PASS (" : "FAIL (");
    vibe_print_uint(static_cast<unsigned long>(t.passed));
    vibe_print("/");
    vibe_print_uint(static_cast<unsigned long>(t.passed + t.failed));
    vibe_print(" checks)\n");
    return t.failed == 0 ? 0 : 1;
}

void print_usage() {
    vibe_print("usage: run calc [-x|-b|-o|-t] EXPR [EXPR ...]\n");
    vibe_print("  -x, --hex        print results in hexadecimal (0x...)\n");
    vibe_print("  -b, --bin        print results in binary (0b...)\n");
    vibe_print("  -o, --oct        print results in octal (0o...)\n");
    vibe_print("  -t, --self-test  run built-in math/parser verification suite\n");
    vibe_print("  operators: | ^ & << >> + - * / % ** unary(+ - ~) (...)\n");
    vibe_print("  constants: pi e tau ans   literals: 1.25e-2 0x... 0b... 0o...\n");
    vibe_print("  functions: sin cos tan asin acos atan atan2 sqrt cbrt ln log10\n");
    vibe_print("             log2 exp pow abs floor ceil round trunc fact gcd lcm min max\n");
}

} /* anonymous namespace */

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage();
        return 2;
    }

    OutputMode mode = OutputMode::DEC;
    bool self_test = false;
    int first_expr = 1;

    while (first_expr < argc) {
        const char *arg = argv[first_expr];
        if (vu_strcmp(arg, "--") == 0) {
            ++first_expr;
            break;
        } else if (vu_strcmp(arg, "-x") == 0 || vu_strcmp(arg, "--hex") == 0) {
            mode = OutputMode::HEX;
            ++first_expr;
        } else if (vu_strcmp(arg, "-b") == 0 || vu_strcmp(arg, "--bin") == 0) {
            mode = OutputMode::BIN;
            ++first_expr;
        } else if (vu_strcmp(arg, "-o") == 0 || vu_strcmp(arg, "--oct") == 0) {
            mode = OutputMode::OCT;
            ++first_expr;
        } else if (vu_strcmp(arg, "-d") == 0 || vu_strcmp(arg, "--dec") == 0) {
            mode = OutputMode::DEC;
            ++first_expr;
        } else if (vu_strcmp(arg, "-t") == 0 || vu_strcmp(arg, "--self-test") == 0) {
            self_test = true;
            ++first_expr;
        } else if (vu_strcmp(arg, "-h") == 0 || vu_strcmp(arg, "--help") == 0) {
            print_usage();
            return 0;
        } else {
            break;
        }
    }

    if (self_test) {
        return run_self_test();
    }

    if (first_expr >= argc) {
        print_usage();
        return 2;
    }

    Parser parser;
    StrBuf out;

    for (int i = first_expr; i < argc; ++i) {
        Value v;
        if (!parser.parse_expression(argv[i], v)) {
            vibe_print("calc: error: ");
            vibe_print(parser.err ? parser.err : "invalid expression");
            vibe_print(" in '");
            vibe_print(argv[i]);
            vibe_print("'\n");
            return 1;
        }
        parser.ans = v;
        const char *ferr = nullptr;
        if (!format_value(v, mode, out, ferr)) {
            vibe_print("calc: error: ");
            vibe_print(ferr ? ferr : "format error");
            vibe_print("\n");
            return 1;
        }
        vu_print_n(out.data, static_cast<unsigned long>(out.len));
        vu_putc('\n');
    }

    return 0;
}
