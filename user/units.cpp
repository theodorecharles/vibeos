/* units: freestanding scientific unit & programmer base converter for VibeOS. */
#include "vibe_util.h"

namespace {

enum class Category : vu_u8 {
    Length,
    Mass,
    Temp,
    Data,
    Time,
    Speed,
    Area,
    Pressure,
    Bases
};

struct UnitDef {
    Category cat;
    const char *symbol;
    const char *aliases;
    double factor; /* To base unit, or base radix for Bases, or tag for Temp. */
};

constexpr const char *category_name(Category c) {
    switch (c) {
    case Category::Length:   return "Length";
    case Category::Mass:     return "Mass";
    case Category::Temp:     return "Temp";
    case Category::Data:     return "Data";
    case Category::Time:     return "Time";
    case Category::Speed:    return "Speed";
    case Category::Area:     return "Area";
    case Category::Pressure: return "Pressure";
    case Category::Bases:    return "Bases";
    }
    return "Unknown";
}

constexpr UnitDef kUnits[] = {
    /* Length (base: meter) */
    { Category::Length, "nm",  "nanometer|nanometers|nanometre|nanometres", 1e-9 },
    { Category::Length, "um",  "micrometer|micrometers|micrometre|micrometres|micron|microns", 1e-6 },
    { Category::Length, "mm",  "millimeter|millimeters|millimetre|millimetres", 1e-3 },
    { Category::Length, "cm",  "centimeter|centimeters|centimetre|centimetres", 1e-2 },
    { Category::Length, "m",   "meter|meters|metre|metres", 1.0 },
    { Category::Length, "km",  "kilometer|kilometers|kilometre|kilometres", 1000.0 },
    { Category::Length, "in",  "inch|inches", 0.0254 },
    { Category::Length, "ft",  "foot|feet", 0.3048 },
    { Category::Length, "yd",  "yard|yards", 0.9144 },
    { Category::Length, "mi",  "mile|miles", 1609.344 },
    { Category::Length, "nmi", "nmile|nautical_mile", 1852.0 },
    { Category::Length, "au",  "astronomical_unit", 149597870700.0 },
    { Category::Length, "ly",  "lightyear|lightyears", 9460730472580800.0 },

    /* Mass (base: kilogram) */
    { Category::Mass, "ug",  "microgram|micrograms", 1e-9 },
    { Category::Mass, "mg",  "milligram|milligrams", 1e-6 },
    { Category::Mass, "g",   "gram|grams", 1e-3 },
    { Category::Mass, "kg",  "kilogram|kilograms", 1.0 },
    { Category::Mass, "t",   "tonne|tonnes|metric_ton", 1000.0 },
    { Category::Mass, "oz",  "ounce|ounces", 0.028349523125 },
    { Category::Mass, "lb",  "lbs|pound|pounds", 0.45359237 },
    { Category::Mass, "st",  "stone|stones", 6.35029318 },
    { Category::Mass, "ton", "short_ton|uston", 907.18474 },

    /* Temp (affine via Celsius; factor encodes kind: 0=C, 1=F, 2=K, 3=R) */
    { Category::Temp, "C", "celsius|degc", 0.0 },
    { Category::Temp, "F", "fahrenheit|degf", 1.0 },
    { Category::Temp, "K", "kelvin|degk", 2.0 },
    { Category::Temp, "R", "rankine|degr", 3.0 },

    /* Data (base: byte) */
    { Category::Data, "bit",   "bits", 0.125 },
    { Category::Data, "kbit",  "kilobit|kilobits", 125.0 },
    { Category::Data, "mbit",  "megabit|megabits", 125000.0 },
    { Category::Data, "gbit",  "gigabit|gigabits", 125000000.0 },
    { Category::Data, "tbit",  "terabit|terabits", 125000000000.0 },
    { Category::Data, "kibit", "kibibit|kibibits", 128.0 },
    { Category::Data, "mibit", "mebibit|mebibits", 131072.0 },
    { Category::Data, "gibit", "gibibit|gibibits", 134217728.0 },
    { Category::Data, "B",     "byte|bytes", 1.0 },
    { Category::Data, "KB",    "kilobyte|kilobytes", 1000.0 },
    { Category::Data, "MB",    "megabyte|megabytes", 1e6 },
    { Category::Data, "GB",    "gigabyte|gigabytes", 1e9 },
    { Category::Data, "TB",    "terabyte|terabytes", 1e12 },
    { Category::Data, "PB",    "petabyte|petabytes", 1e15 },
    { Category::Data, "KiB",   "kibibyte|kibibytes", 1024.0 },
    { Category::Data, "MiB",   "mebibyte|mebibytes", 1048576.0 },
    { Category::Data, "GiB",   "gibibyte|gibibytes", 1073741824.0 },
    { Category::Data, "TiB",   "tebibyte|tebibytes", 1099511627776.0 },
    { Category::Data, "PiB",   "pebibyte|pebibytes", 1125899906842624.0 },

    /* Time (base: second) */
    { Category::Time, "ns",  "nanosecond|nanoseconds", 1e-9 },
    { Category::Time, "us",  "microsecond|microseconds", 1e-6 },
    { Category::Time, "ms",  "millisecond|milliseconds", 1e-3 },
    { Category::Time, "s",   "sec|secs|second|seconds", 1.0 },
    { Category::Time, "min", "mins|minute|minutes", 60.0 },
    { Category::Time, "h",   "hr|hrs|hour|hours", 3600.0 },
    { Category::Time, "d",   "day|days", 86400.0 },
    { Category::Time, "wk",  "week|weeks", 604800.0 },
    { Category::Time, "yr",  "year|years", 31557600.0 },

    /* Speed (base: m/s) */
    { Category::Speed, "m/s",  "mps", 1.0 },
    { Category::Speed, "km/h", "kph|kmh|kmph", 1000.0 / 3600.0 },
    { Category::Speed, "mph",  "mi/h", 0.44704 },
    { Category::Speed, "ft/s", "fps", 0.3048 },
    { Category::Speed, "kn",   "kt|kts|knot|knots", 1852.0 / 3600.0 },
    { Category::Speed, "mach", "", 340.29 },

    /* Area (base: m2) */
    { Category::Area, "mm2",  "sqmm|mm^2", 1e-6 },
    { Category::Area, "cm2",  "sqcm|cm^2", 1e-4 },
    { Category::Area, "m2",   "sqm|m^2", 1.0 },
    { Category::Area, "ha",   "hectare|hectares", 10000.0 },
    { Category::Area, "km2",  "sqkm|km^2", 1e6 },
    { Category::Area, "in2",  "sqin|in^2", 0.00064516 },
    { Category::Area, "ft2",  "sqft|ft^2", 0.09290304 },
    { Category::Area, "yd2",  "sqyd|yd^2", 0.83612736 },
    { Category::Area, "acre", "acres|ac", 4046.8564224 },
    { Category::Area, "mi2",  "sqmi|mi^2", 2589988.110336 },

    /* Pressure (base: pascal) */
    { Category::Pressure, "Pa",   "pascal|pascals", 1.0 },
    { Category::Pressure, "hPa",  "hectopascal|hectopascals", 100.0 },
    { Category::Pressure, "mbar", "millibar|millibars", 100.0 },
    { Category::Pressure, "kPa",  "kilopascal|kilopascals", 1000.0 },
    { Category::Pressure, "MPa",  "megapascal|megapascals", 1e6 },
    { Category::Pressure, "bar",  "bars", 100000.0 },
    { Category::Pressure, "atm",  "atmosphere|atmospheres", 101325.0 },
    { Category::Pressure, "psi",  "", 6894.757293168361 },
    { Category::Pressure, "torr", "", 101325.0 / 760.0 },
    { Category::Pressure, "mmHg", "", 133.322387415 },

    /* Bases (factor holds integer radix) */
    { Category::Bases, "bin", "binary|base2|b2", 2.0 },
    { Category::Bases, "oct", "octal|base8|b8", 8.0 },
    { Category::Bases, "dec", "decimal|base10|b10", 10.0 },
    { Category::Bases, "hex", "hexadecimal|base16|b16", 16.0 },
};

constexpr unsigned long kUnitCount = sizeof(kUnits) / sizeof(kUnits[0]);

constexpr double kPow10Pos[9] = {
    1e1, 1e2, 1e4, 1e8, 1e16, 1e32, 1e64, 1e128, 1e256
};

constexpr double kPow10Neg[9] = {
    1e-1, 1e-2, 1e-4, 1e-8, 1e-16, 1e-32, 1e-64, 1e-128, 1e-256
};

bool alias_matches(const char *aliases, const char *query) {
    if (!aliases || !*aliases) return false;
    const char *p = aliases;
    while (*p) {
        const char *q = query;
        while (*p && *p != '|' && *q && vu_tolower(*p) == vu_tolower(*q)) {
            ++p;
            ++q;
        }
        if ((*p == '\0' || *p == '|') && *q == '\0') return true;
        while (*p && *p != '|') ++p;
        if (*p == '|') ++p;
    }
    return false;
}

const UnitDef *find_unit(const char *name) {
    for (unsigned long i = 0; i < kUnitCount; ++i) {
        if (vu_stricmp(kUnits[i].symbol, name) == 0) return &kUnits[i];
        if (alias_matches(kUnits[i].aliases, name)) return &kUnits[i];
    }
    return nullptr;
}

bool is_finite_double(double v) {
    vu_u64 bits = 0;
    vu_memcpy(&bits, &v, sizeof(bits));
    return (bits & 0x7ff0000000000000ull) != 0x7ff0000000000000ull;
}

bool parse_double(const char *s, double *out) {
    if (!s || !*s) return false;
    bool neg = false;
    if (*s == '-') { neg = true; ++s; }
    else if (*s == '+') { ++s; }
    if (!*s) return false;

    vu_u64 mant = 0;
    int sig_digits = 0;
    int dec_exp = 0;
    bool saw_digit = false;

    while (*s >= '0' && *s <= '9') {
        saw_digit = true;
        vu_u64 d = (vu_u64)(*s - '0');
        if (mant != 0 || d != 0) {
            if (sig_digits < 18) {
                mant = mant * 10u + d;
                ++sig_digits;
            } else {
                ++dec_exp;
            }
        }
        ++s;
    }

    if (*s == '.') {
        ++s;
        while (*s >= '0' && *s <= '9') {
            saw_digit = true;
            vu_u64 d = (vu_u64)(*s - '0');
            if (mant == 0 && d == 0) {
                --dec_exp;
            } else if (sig_digits < 18) {
                mant = mant * 10u + d;
                ++sig_digits;
                --dec_exp;
            }
            ++s;
        }
    }

    if (!saw_digit) return false;

    int exp_part = 0;
    if (*s == 'e' || *s == 'E') {
        ++s;
        bool exp_neg = false;
        if (*s == '-') { exp_neg = true; ++s; }
        else if (*s == '+') { ++s; }
        if (*s < '0' || *s > '9') return false;
        while (*s >= '0' && *s <= '9') {
            if (exp_part < 10000) {
                exp_part = exp_part * 10 + (*s - '0');
            }
            ++s;
        }
        if (exp_neg) exp_part = -exp_part;
    }

    if (*s != '\0') return false;

    if (mant == 0) {
        *out = 0.0;
        return true;
    }

    int total_exp = dec_exp + exp_part;
    if (total_exp > 310) return false;
    if (total_exp < -350) {
        *out = 0.0;
        return true;
    }

    /* mant fits in 18 decimal digits (< 10^18 < 2^60), convert cleanly via signed. */
    double val = (double)(vu_i64)mant;
    if (total_exp > 0) {
        unsigned e = (unsigned)total_exp;
        for (int bit = 0; bit < 9 && e; ++bit) {
            if (e & (1u << bit)) {
                val *= kPow10Pos[bit];
                e &= ~(1u << bit);
            }
        }
    } else if (total_exp < 0) {
        unsigned ae = (unsigned)(-total_exp);
        while (ae >= 256u) {
            val /= kPow10Pos[8];
            ae -= 256u;
        }
        for (int bit = 0; bit < 8 && ae; ++bit) {
            if (ae & (1u << bit)) {
                val /= kPow10Pos[bit];
                ae &= ~(1u << bit);
            }
        }
    }

    if (!is_finite_double(val)) return false;
    *out = neg ? -val : val;
    return true;
}

void print_frac6(vu_u64 fp) {
    char d[6];
    for (int i = 5; i >= 0; --i) {
        d[i] = (char)('0' + (fp % 10u));
        fp /= 10u;
    }
    int len = 6;
    while (len > 0 && d[len - 1] == '0') --len;
    if (len > 0) {
        vu_putc('.');
        vu_print_n(d, (unsigned long)len);
    }
}

void print_double(double v) {
    if (v == 0.0) {
        vu_putc('0');
        return;
    }
    bool neg = false;
    if (v < 0.0) {
        neg = true;
        v = -v;
    }

    if (v >= 1e-4 && v < 9000000000000000.0) {
        vu_i64 ip_s = (vu_i64)v;
        vu_u64 ip = (vu_u64)ip_s;
        double rem = v - (double)ip_s;
        if (rem < 0.0) rem = 0.0;
        vu_u64 fp = (vu_u64)(vu_i64)(rem * 1000000.0 + 0.5);
        if (fp >= 1000000ull) {
            fp = 0;
            ++ip;
        }
        if (ip == 0 && fp == 0) {
            vu_putc('0');
            return;
        }
        if (neg) vu_putc('-');
        vibe_print_uint((unsigned long)ip);
        if (fp != 0) print_frac6(fp);
        return;
    }

    /* Scientific notation for very small or very large values. */
    int exp = 0;
    if (v >= 10.0) {
        for (int bit = 8; bit >= 0; --bit) {
            if (v >= kPow10Pos[bit]) {
                v /= kPow10Pos[bit];
                exp += (1 << bit);
            }
        }
        while (v >= 10.0) {
            v /= 10.0;
            ++exp;
        }
    } else if (v < 1.0) {
        for (int bit = 8; bit >= 0; --bit) {
            if (v <= kPow10Neg[bit]) {
                v *= kPow10Pos[bit];
                exp -= (1 << bit);
            }
        }
        while (v < 1.0) {
            v *= 10.0;
            --exp;
        }
    }

    vu_u64 scaled = (vu_u64)(vu_i64)(v * 1000000.0 + 0.5);
    if (scaled >= 10000000ull) {
        scaled /= 10u;
        ++exp;
    }
    vu_u64 ip = scaled / 1000000u;
    vu_u64 fp = scaled % 1000000u;

    if (neg) vu_putc('-');
    vibe_print_uint((unsigned long)ip);
    if (fp != 0) print_frac6(fp);
    vu_putc('e');
    if (exp < 0) {
        vu_putc('-');
        vibe_print_uint((unsigned long)(-exp));
    } else {
        vu_putc('+');
        vibe_print_uint((unsigned long)exp);
    }
}

double convert_temp(double v, int from_kind, int to_kind) {
    if (from_kind == to_kind) return v;
    double c = 0.0;
    switch (from_kind) {
    case 0: c = v; break;
    case 1: c = (v - 32.0) * (5.0 / 9.0); break;
    case 2: c = v - 273.15; break;
    case 3: c = (v - 491.67) * (5.0 / 9.0); break;
    default: c = v; break;
    }
    switch (to_kind) {
    case 0: return c;
    case 1: return c * (9.0 / 5.0) + 32.0;
    case 2: return c + 273.15;
    case 3: return (c + 273.15) * (9.0 / 5.0);
    default: return c;
    }
}

bool parse_base_int(const char *s, unsigned base, bool *neg_out, vu_u64 *mag_out) {
    if (!s || !*s) return false;
    bool neg = false;
    if (*s == '-') { neg = true; ++s; }
    else if (*s == '+') { ++s; }
    if (!*s) return false;

    if (base == 16u && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) s += 2;
    else if (base == 2u && s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) s += 2;
    else if (base == 8u && s[0] == '0' && (s[1] == 'o' || s[1] == 'O')) s += 2;

    if (!*s) return false;

    vu_u64 mag = 0;
    bool saw_digit = false;
    constexpr vu_u64 kMaxU64 = ~0ull;

    while (*s) {
        if (*s == '_') {
            ++s;
            continue;
        }
        int d = -1;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = 10 + (*s - 'a');
        else if (*s >= 'A' && *s <= 'F') d = 10 + (*s - 'A');
        if (d < 0 || (unsigned)d >= base) return false;

        vu_u64 ud = (vu_u64)d;
        if (mag > (kMaxU64 - ud) / (vu_u64)base) return false;
        mag = mag * (vu_u64)base + ud;
        saw_digit = true;
        ++s;
    }

    if (!saw_digit) return false;
    *neg_out = (mag == 0) ? false : neg;
    *mag_out = mag;
    return true;
}

void print_base_int(bool neg, vu_u64 mag, unsigned base) {
    static constexpr char kDigits[] = "0123456789abcdef";
    if (neg && mag != 0) vu_putc('-');
    if (base == 16u) vibe_print("0x");
    else if (base == 2u) vibe_print("0b");
    else if (base == 8u) vibe_print("0o");

    char buf[65];
    int n = 0;
    do {
        buf[n++] = kDigits[mag % base];
        mag /= base;
    } while (mag != 0 && n < 65);
    for (int i = n - 1; i >= 0; --i) vu_putc(buf[i]);
    vu_putc('\n');
}

void print_list() {
    constexpr Category kCats[] = {
        Category::Length, Category::Mass, Category::Temp,
        Category::Data,   Category::Time, Category::Speed,
        Category::Area,   Category::Pressure, Category::Bases
    };
    for (unsigned long ci = 0; ci < sizeof(kCats) / sizeof(kCats[0]); ++ci) {
        Category c = kCats[ci];
        const char *cname = category_name(c);
        vibe_print(cname);
        vu_putc(':');
        unsigned long pad = 10;
        unsigned long clen = vu_strlen(cname) + 1;
        for (unsigned long p = clen; p < pad; ++p) vu_putc(' ');

        bool first = true;
        for (unsigned long i = 0; i < kUnitCount; ++i) {
            if (kUnits[i].cat != c) continue;
            if (!first) vibe_print(", ");
            vibe_print(kUnits[i].symbol);
            first = false;
        }
        vu_putc('\n');
    }
}

void print_usage() {
    vibe_print(
        "usage:\n"
        "  run units VALUE FROM TO\n"
        "  run units --list\n"
        "examples:\n"
        "  run units 100 c f\n"
        "  run units 5 km mi\n"
        "  run units 64 mib kib\n"
        "  run units 255 dec hex\n"
        "  run units 0x2a hex bin\n"
    );
}

} /* namespace */

int main(int argc, char **argv) {
    if (argc == 2) {
        if (vu_strcmp(argv[1], "--list") == 0 || vu_strcmp(argv[1], "-l") == 0) {
            print_list();
            return 0;
        }
        if (vu_strcmp(argv[1], "--help") == 0 || vu_strcmp(argv[1], "-h") == 0) {
            print_usage();
            return 0;
        }
    }

    if (argc != 4) {
        print_usage();
        return 2;
    }

    const char *val_str = argv[1];
    const UnitDef *from = find_unit(argv[2]);
    if (!from) {
        vibe_print("units: unknown unit '");
        vibe_print(argv[2]);
        vibe_print("' (try: run units --list)\n");
        return 1;
    }
    const UnitDef *to = find_unit(argv[3]);
    if (!to) {
        vibe_print("units: unknown unit '");
        vibe_print(argv[3]);
        vibe_print("' (try: run units --list)\n");
        return 1;
    }

    if (from->cat != to->cat) {
        vibe_print("units: incompatible categories: ");
        vibe_print(from->symbol);
        vibe_print(" (");
        vibe_print(category_name(from->cat));
        vibe_print(") -> ");
        vibe_print(to->symbol);
        vibe_print(" (");
        vibe_print(category_name(to->cat));
        vibe_print(")\n");
        return 1;
    }

    if (from->cat == Category::Bases) {
        unsigned from_base = (unsigned)(int)from->factor;
        unsigned to_base = (unsigned)(int)to->factor;
        bool neg = false;
        vu_u64 mag = 0;
        if (!parse_base_int(val_str, from_base, &neg, &mag)) {
            vibe_print("units: invalid ");
            vibe_print(from->symbol);
            vibe_print(" value '");
            vibe_print(val_str);
            vibe_print("'\n");
            return 1;
        }
        print_base_int(neg, mag, to_base);
        return 0;
    }

    double val = 0.0;
    if (!parse_double(val_str, &val)) {
        vibe_print("units: invalid numeric value '");
        vibe_print(val_str);
        vibe_print("'\n");
        return 1;
    }

    double result = val;
    if (from != to) {
        if (from->cat == Category::Temp) {
            result = convert_temp(val, (int)from->factor, (int)to->factor);
        } else {
            result = (val * from->factor) / to->factor;
        }
    }

    if (!is_finite_double(result)) {
        vibe_print("units: result overflow\n");
        return 1;
    }

    print_double(result);
    vu_putc(' ');
    vibe_print(to->symbol);
    vu_putc('\n');
    return 0;
}
