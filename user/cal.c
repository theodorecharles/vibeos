#include "vibe_util.h"

/* Freestanding x86-64 Gregorian calendar utility for VibeOS (/bin/cal).
 * Reads the current date from /proc/sysinfo (rtc_date=YYYY-MM-DD), falling
 * back to 2026-12-25 when unavailable. Supports single-month, 3-column full
 * year (-y), and Julian day-of-year (-j) views. */

#define CAL_YEAR_MIN 1
#define CAL_YEAR_MAX 9999

#define FALLBACK_YEAR  2026
#define FALLBACK_MONTH 12
#define FALLBACK_DAY   25

typedef struct {
    int year;
    int month;
    int day;
} CalDate;

typedef struct {
    char buf[4096];
    unsigned len;
} OutBuf;

static OutBuf g_out;
static char g_sysinfo_buf[4096];

static const char *const MONTH_NAMES[12] = {
    "January", "February", "March", "April",
    "May", "June", "July", "August",
    "September", "October", "November", "December"
};

static const char *const MONTH_SHORT[12] = {
    "Jan", "Feb", "Mar", "Apr",
    "May", "Jun", "Jul", "Aug",
    "Sep", "Oct", "Nov", "Dec"
};

static const char *const WEEKDAY_SHORT[7] = {
    "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
};

/* --- Buffered terminal output --- */

static void out_flush(OutBuf *o) {
    if (o->len > 0) {
        vu_print_n(o->buf, o->len);
        o->len = 0;
    }
}

static void out_putc(OutBuf *o, char c) {
    if (o->len >= sizeof(o->buf)) out_flush(o);
    o->buf[o->len++] = c;
}

static void out_puts(OutBuf *o, const char *s) {
    while (*s) out_putc(o, *s++);
}

static void out_put_n(OutBuf *o, const char *s, unsigned n) {
    for (unsigned i = 0; i < n; ++i) out_putc(o, s[i]);
}

static void out_line_trimmed(OutBuf *o, const char *line, unsigned len) {
    while (len > 0 && line[len - 1] == ' ') --len;
    out_put_n(o, line, len);
    out_putc(o, '\n');
}

static void out_uint(OutBuf *o, unsigned v) {
    char tmp[16];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    while (n-- > 0) out_putc(o, tmp[n]);
}

static void out_uint_pad0(OutBuf *o, unsigned v, int width) {
    char tmp[16];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    while (n < width) tmp[n++] = '0';
    while (n-- > 0) out_putc(o, tmp[n]);
}

static unsigned fmt_uint(char *dst, unsigned cap, unsigned v) {
    char tmp[16];
    unsigned n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v);
    unsigned written = 0;
    while (n > 0 && written < cap) {
        dst[written++] = tmp[--n];
    }
    return written;
}

static unsigned fmt_str(char *dst, unsigned cap, const char *s) {
    unsigned n = 0;
    while (s[n] && n < cap) {
        dst[n] = s[n];
        ++n;
    }
    return n;
}

static void fill_spaces(char *dst, unsigned n) {
    for (unsigned i = 0; i < n; ++i) dst[i] = ' ';
}

static void place_centered(char *line, unsigned offset, unsigned width,
                           const char *text, unsigned len) {
    unsigned pad = (len < width) ? (width - len) / 2u : 0u;
    unsigned copy_len = (len <= width) ? len : width;
    for (unsigned i = 0; i < copy_len; ++i) {
        line[offset + pad + i] = text[i];
    }
}

/* --- Proleptic Gregorian calendar math --- */

static int is_leap_year(int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static int days_in_year(int year) {
    return is_leap_year(year) ? 366 : 365;
}

static int days_in_month(int year, int month) {
    static const int dm[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month < 1 || month > 12) return 0;
    if (month == 2 && is_leap_year(year)) return 29;
    return dm[month - 1];
}

/* Sakamoto's algorithm: returns 0 = Sunday .. 6 = Saturday. */
static int day_of_week(int year, int month, int day) {
    static const int t[12] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    if (month < 3) year -= 1;
    return (year + year / 4 - year / 100 + year / 400 + t[month - 1] + day) % 7;
}

static int day_of_year(int year, int month, int day) {
    int doy = day;
    for (int m = 1; m < month; ++m) {
        doy += days_in_month(year, m);
    }
    return doy;
}

static int weeks_in_month(int first_dow, int dim) {
    return (first_dow + dim + 6) / 7;
}

/* --- Parsing helpers --- */

static int is_digit(char c) {
    return c >= '0' && c <= '9';
}

static int is_space_or_end(char c) {
    return c == '\0' || c == '\n' || c == '\r' || c == ' ' || c == '\t';
}

static int parse_pos_int(const char *s, int *out) {
    if (!s || !*s) return 0;
    int val = 0;
    for (unsigned i = 0; s[i]; ++i) {
        if (!is_digit(s[i])) return 0;
        if (val > 1000000) return 0;
        val = val * 10 + (s[i] - '0');
    }
    *out = val;
    return 1;
}

static int parse_month_name(const char *s) {
    if (!s || !*s) return 0;
    for (int i = 0; i < 12; ++i) {
        if (vu_stricmp(s, MONTH_NAMES[i]) == 0 ||
            vu_stricmp(s, MONTH_SHORT[i]) == 0) {
            return i + 1;
        }
    }
    return 0;
}

static int parse_month_arg(const char *s, int *month_out) {
    int m = parse_month_name(s);
    if (m >= 1 && m <= 12) {
        *month_out = m;
        return 1;
    }
    int v = 0;
    if (!parse_pos_int(s, &v) || v < 1 || v > 12) return 0;
    *month_out = v;
    return 1;
}

static int parse_year_arg(const char *s, int *year_out) {
    int v = 0;
    if (!parse_pos_int(s, &v) || v < CAL_YEAR_MIN || v > CAL_YEAR_MAX) return 0;
    *year_out = v;
    return 1;
}

/* Parse YYYY-MM-DD (1- or 2-digit month/day also tolerated) at s. */
static int parse_iso_date(const char *s, CalDate *out) {
    if (!s) return 0;
    int y = 0, m = 0, d = 0;
    unsigned i = 0;

    /* 4-digit year */
    for (unsigned k = 0; k < 4; ++k) {
        if (!is_digit(s[i])) return 0;
        y = y * 10 + (s[i++] - '0');
    }
    if (s[i++] != '-') return 0;

    /* 1..2 digit month */
    unsigned md = 0;
    while (md < 2 && is_digit(s[i])) {
        m = m * 10 + (s[i++] - '0');
        ++md;
    }
    if (md == 0 || s[i++] != '-') return 0;

    /* 1..2 digit day */
    unsigned dd = 0;
    while (dd < 2 && is_digit(s[i])) {
        d = d * 10 + (s[i++] - '0');
        ++dd;
    }
    if (dd == 0 || !is_space_or_end(s[i])) return 0;

    if (y < CAL_YEAR_MIN || y > CAL_YEAR_MAX) return 0;
    if (m < 1 || m > 12) return 0;
    if (d < 1 || d > days_in_month(y, m)) return 0;

    out->year = y;
    out->month = m;
    out->day = d;
    return 1;
}

static int find_rtc_date_in_text(const char *text, unsigned len, CalDate *out) {
    unsigned pos = 0;
    while (pos < len) {
        unsigned line_start = pos;
        while (pos < len && text[pos] != '\n') ++pos;
        unsigned line_end = pos;
        if (pos < len && text[pos] == '\n') ++pos;

        while (line_start < line_end &&
               (text[line_start] == ' ' || text[line_start] == '\t')) {
            ++line_start;
        }
        if (line_end - line_start > 9 &&
            vu_strncmp(text + line_start, "rtc_date=", 9) == 0) {
            if (parse_iso_date(text + line_start + 9, out)) return 1;
        }
    }
    return 0;
}

static CalDate read_today_date(void) {
    CalDate today;
    today.year = FALLBACK_YEAR;
    today.month = FALLBACK_MONTH;
    today.day = FALLBACK_DAY;

    long n = vibe_read_file("/proc/sysinfo", g_sysinfo_buf,
                            (unsigned)(sizeof(g_sysinfo_buf) - 1u));
    if (n > 0) {
        g_sysinfo_buf[n] = '\0';
        if (find_rtc_date_in_text(g_sysinfo_buf, (unsigned)n, &today)) {
            return today;
        }
    } else if (n == -VIBE_ENOSPC) {
        unsigned long full_sz = 0;
        char *all = vu_read_all("/proc/sysinfo", &full_sz);
        if (all && full_sz > 0) {
            if (find_rtc_date_in_text(all, (unsigned)full_sz, &today)) {
                return today;
            }
        } else {
            long pn = vibe_pread_file("/proc/sysinfo", g_sysinfo_buf,
                                      (unsigned)(sizeof(g_sysinfo_buf) - 1u), 0);
            if (pn > 0) {
                g_sysinfo_buf[pn] = '\0';
                find_rtc_date_in_text(g_sysinfo_buf, (unsigned)pn, &today);
            }
        }
    }

    return today;
}

/* --- Calendar rendering --- */

static void print_today_footer(OutBuf *o, const CalDate *today, int show_star_legend) {
    int dow = day_of_week(today->year, today->month, today->day);
    int doy = day_of_year(today->year, today->month, today->day);
    int total = days_in_year(today->year);

    out_putc(o, '\n');
    out_puts(o, "Today: ");
    out_puts(o, WEEKDAY_SHORT[dow]);
    out_putc(o, ' ');
    out_uint_pad0(o, (unsigned)today->year, 4);
    out_putc(o, '-');
    out_uint_pad0(o, (unsigned)today->month, 2);
    out_putc(o, '-');
    out_uint_pad0(o, (unsigned)today->day, 2);
    out_puts(o, " (Day ");
    out_uint(o, (unsigned)doy);
    out_putc(o, '/');
    out_uint(o, (unsigned)total);
    out_putc(o, ')');
    if (show_star_legend) {
        out_puts(o, "  [* = today]");
    }
    out_putc(o, '\n');
}

static void render_single_month(OutBuf *o, int year, int month, int julian,
                                const CalDate *today) {
    int first_dow = day_of_week(year, month, 1);
    int dim = days_in_month(year, month);
    int weeks = weeks_in_month(first_dow, dim);
    int doy_base = day_of_year(year, month, 1) - 1;

    char title[48];
    unsigned tlen = 0;
    tlen += fmt_str(title + tlen, (unsigned)sizeof(title) - tlen, MONTH_NAMES[month - 1]);
    title[tlen++] = ' ';
    tlen += fmt_uint(title + tlen, (unsigned)sizeof(title) - tlen, (unsigned)year);
    if (julian) {
        tlen += fmt_str(title + tlen, (unsigned)sizeof(title) - tlen, " (Julian)");
    }

    unsigned width = julian ? 35u : 28u;
    char line[64];

    fill_spaces(line, width);
    place_centered(line, 0, width, title, tlen);
    out_line_trimmed(o, line, width);

    if (julian) {
        out_puts(o, " Sun  Mon  Tue  Wed  Thu  Fri  Sat\n");
    } else {
        out_puts(o, " Su  Mo  Tu  We  Th  Fr  Sa\n");
    }

    for (int w = 0; w < weeks; ++w) {
        fill_spaces(line, width);
        for (int c = 0; c < 7; ++c) {
            int day = w * 7 + c - first_dow + 1;
            if (day < 1 || day > dim) continue;

            int is_today = (year == today->year &&
                            month == today->month &&
                            day == today->day);

            if (julian) {
                int j = doy_base + day;
                unsigned pos = (unsigned)c * 5u;
                if (is_today) {
                    if (j < 10) {
                        line[pos + 2] = '[';
                        line[pos + 3] = (char)('0' + j);
                        line[pos + 4] = ']';
                    } else if (j < 100) {
                        line[pos + 1] = '[';
                        line[pos + 2] = (char)('0' + (j / 10));
                        line[pos + 3] = (char)('0' + (j % 10));
                        line[pos + 4] = ']';
                    } else {
                        line[pos + 0] = '[';
                        line[pos + 1] = (char)('0' + (j / 100));
                        line[pos + 2] = (char)('0' + ((j / 10) % 10));
                        line[pos + 3] = (char)('0' + (j % 10));
                        line[pos + 4] = ']';
                    }
                } else {
                    if (j >= 100) line[pos + 1] = (char)('0' + (j / 100));
                    if (j >= 10)  line[pos + 2] = (char)('0' + ((j / 10) % 10));
                    line[pos + 3] = (char)('0' + (j % 10));
                }
            } else {
                unsigned pos = (unsigned)c * 4u;
                if (is_today) {
                    if (day < 10) {
                        line[pos + 1] = '[';
                        line[pos + 2] = (char)('0' + day);
                        line[pos + 3] = ']';
                    } else {
                        line[pos + 0] = '[';
                        line[pos + 1] = (char)('0' + (day / 10));
                        line[pos + 2] = (char)('0' + (day % 10));
                        line[pos + 3] = ']';
                    }
                } else {
                    if (day >= 10) line[pos + 1] = (char)('0' + (day / 10));
                    line[pos + 2] = (char)('0' + (day % 10));
                }
            }
        }
        out_line_trimmed(o, line, width);
    }

    print_today_footer(o, today, 0);
}

static void render_full_year(OutBuf *o, int year, int julian, const CalDate *today) {
    /* 3-columns-wide full 12-month layout:
     * Normal: cell=3, month_vis=20, stride=23 (total 67 cols)
     * Julian: cell=4, month_vis=27, stride=30 (total 88 cols, fits 96-col VibeOS) */
    unsigned cell_w    = julian ? 4u : 3u;
    unsigned month_vis = julian ? 27u : 20u;
    unsigned stride    = julian ? 30u : 23u;
    unsigned total_w   = stride * 2u + cell_w * 7u;
    unsigned banner_w  = stride * 2u + month_vis;

    char banner[32];
    unsigned blen = fmt_uint(banner, (unsigned)sizeof(banner), (unsigned)year);
    if (julian) {
        blen += fmt_str(banner + blen, (unsigned)sizeof(banner) - blen, " (Julian)");
    }

    char line[128];
    fill_spaces(line, banner_w);
    place_centered(line, 0, banner_w, banner, blen);
    out_line_trimmed(o, line, banner_w);
    out_putc(o, '\n');

    const char *wday_hdr = julian ? "Sun Mon Tue Wed Thu Fri Sat"
                                  : "Su Mo Tu We Th Fr Sa";

    for (int band = 0; band < 4; ++band) {
        int m_first[3], m_dim[3], m_doy[3];
        int max_weeks = 0;

        /* Month names line */
        fill_spaces(line, total_w);
        for (int col = 0; col < 3; ++col) {
            int m = band * 3 + col + 1;
            m_first[col] = day_of_week(year, m, 1);
            m_dim[col] = days_in_month(year, m);
            m_doy[col] = day_of_year(year, m, 1) - 1;
            int w = weeks_in_month(m_first[col], m_dim[col]);
            if (w > max_weeks) max_weeks = w;

            const char *mname = MONTH_NAMES[m - 1];
            place_centered(line, (unsigned)col * stride, month_vis,
                           mname, (unsigned)vu_strlen(mname));
        }
        out_line_trimmed(o, line, total_w);

        /* Weekday headers line */
        fill_spaces(line, total_w);
        for (int col = 0; col < 3; ++col) {
            unsigned base = (unsigned)col * stride;
            for (unsigned k = 0; k < month_vis; ++k) {
                line[base + k] = wday_hdr[k];
            }
        }
        out_line_trimmed(o, line, total_w);

        /* Week rows */
        for (int w = 0; w < max_weeks; ++w) {
            fill_spaces(line, total_w);
            for (int col = 0; col < 3; ++col) {
                int m = band * 3 + col + 1;
                unsigned base = (unsigned)col * stride;
                for (int c = 0; c < 7; ++c) {
                    int day = w * 7 + c - m_first[col] + 1;
                    if (day < 1 || day > m_dim[col]) continue;

                    int is_today = (year == today->year &&
                                    m == today->month &&
                                    day == today->day);
                    unsigned pos = base + (unsigned)c * cell_w;

                    if (julian) {
                        int j = m_doy[col] + day;
                        if (j >= 100) line[pos + 0] = (char)('0' + (j / 100));
                        if (j >= 10)  line[pos + 1] = (char)('0' + ((j / 10) % 10));
                        line[pos + 2] = (char)('0' + (j % 10));
                        if (is_today) line[pos + 3] = '*';
                    } else {
                        if (day >= 10) line[pos + 0] = (char)('0' + (day / 10));
                        line[pos + 1] = (char)('0' + (day % 10));
                        if (is_today)  line[pos + 2] = '*';
                    }
                }
            }
            out_line_trimmed(o, line, total_w);
        }

        if (band < 3) out_putc(o, '\n');
    }

    print_today_footer(o, today, year == today->year);
}

static void print_usage(void) {
    vibe_print(
        "usage: run cal [-y] [-j] [MONTH] [YEAR]\n"
        "  run cal                 current month (today highlighted)\n"
        "  run cal MONTH YEAR      specific month (1..12, year 1..9999)\n"
        "  run cal -y [YEAR]       full 12-month year calendar (3 columns)\n"
        "  run cal -j [MONTH] [YEAR]  Julian day-of-year calendar\n"
    );
}

int main(int argc, char **argv) {
    int opt_year = 0;
    int opt_julian = 0;
    const char *pos_args[3];
    int npos = 0;

    for (int i = 1; i < argc; ++i) {
        const char *a = argv[i];
        if (a[0] == '-' && a[1] != '\0') {
            if (vu_strcmp(a, "--help") == 0) {
                print_usage();
                return 0;
            }
            if (vu_strcmp(a, "--year") == 0) {
                opt_year = 1;
                continue;
            }
            if (vu_strcmp(a, "--julian") == 0) {
                opt_julian = 1;
                continue;
            }
            if (a[1] == '-') {
                vibe_print("cal: unknown option: ");
                vibe_print(a);
                vibe_print("\n");
                print_usage();
                return 2;
            }
            for (unsigned j = 1; a[j]; ++j) {
                if (a[j] == 'y') {
                    opt_year = 1;
                } else if (a[j] == 'j') {
                    opt_julian = 1;
                } else if (a[j] == 'h') {
                    print_usage();
                    return 0;
                } else {
                    vibe_print("cal: unknown option: -");
                    vu_putc(a[j]);
                    vibe_print("\n");
                    print_usage();
                    return 2;
                }
            }
        } else {
            if (npos >= 2) {
                vibe_print("cal: too many arguments\n");
                print_usage();
                return 2;
            }
            pos_args[npos++] = a;
        }
    }

    CalDate today = read_today_date();
    int target_year = today.year;
    int target_month = today.month;

    if (opt_year) {
        if (npos > 1) {
            vibe_print("cal: -y accepts at most one YEAR argument\n");
            print_usage();
            return 2;
        }
        if (npos == 1) {
            if (!parse_year_arg(pos_args[0], &target_year)) {
                vibe_print("cal: invalid year (expected 1..9999): ");
                vibe_print(pos_args[0]);
                vibe_print("\n");
                return 2;
            }
        }
        render_full_year(&g_out, target_year, opt_julian, &today);
    } else if (npos == 0) {
        render_single_month(&g_out, target_year, target_month, opt_julian, &today);
    } else if (npos == 1) {
        int named = parse_month_name(pos_args[0]);
        if (named) {
            render_single_month(&g_out, target_year, named, opt_julian, &today);
        } else {
            int v = 0;
            if (!parse_pos_int(pos_args[0], &v) ||
                v < CAL_YEAR_MIN || v > CAL_YEAR_MAX) {
                vibe_print("cal: invalid month or year: ");
                vibe_print(pos_args[0]);
                vibe_print("\n");
                print_usage();
                return 2;
            }
            if (v <= 12) {
                render_single_month(&g_out, target_year, v, opt_julian, &today);
            } else {
                render_full_year(&g_out, v, opt_julian, &today);
            }
        }
    } else {
        if (!parse_month_arg(pos_args[0], &target_month)) {
            vibe_print("cal: invalid month (expected 1..12): ");
            vibe_print(pos_args[0]);
            vibe_print("\n");
            return 2;
        }
        if (!parse_year_arg(pos_args[1], &target_year)) {
            vibe_print("cal: invalid year (expected 1..9999): ");
            vibe_print(pos_args[1]);
            vibe_print("\n");
            return 2;
        }
        render_single_month(&g_out, target_year, target_month, opt_julian, &today);
    }

    out_flush(&g_out);
    return 0;
}
