/* CMOS real-time clock reader, Gregorian calendar math, and text formatting.
 * Shared by the desktop clock, calendar tools, and shell utilities. */

struct RtcDateTime {
    u16 year;
    u8 month, day, hour, minute, second, weekday;
    int valid;
};

static struct RtcDateTime rtc_now;

__attribute__((unused))
static int rtc_is_leap(int year)
{
    return (year % 4 == 0) && (year % 100 != 0 || year % 400 == 0);
}

__attribute__((unused))
static int rtc_days_in_month(int year, int month)
{
    static const u8 days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };
    if (month < 1 || month > 12) {
        return 0;
    }
    if (month == 2 && rtc_is_leap(year)) {
        return 29;
    }
    return (int)days[month - 1];
}

/* Sakamoto's algorithm: returns 0=Sun..6=Sat for a Gregorian date. */
__attribute__((unused))
static int rtc_weekday(int year, int month, int day)
{
    static const int offsets[12] = { 0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4 };
    if (month < 1 || month > 12) {
        return 0;
    }
    if (month < 3) {
        year--;
    }
    int wd = (year + year / 4 - year / 100 + year / 400 + offsets[month - 1] + day) % 7;
    if (wd < 0) {
        wd += 7;
    }
    return wd;
}

__attribute__((unused))
static const char *rtc_month_name(int month)
{
    static const char *const names[12] = {
        "January", "February", "March", "April", "May", "June",
        "July", "August", "September", "October", "November", "December"
    };
    if (month < 1 || month > 12) {
        return "";
    }
    return names[month - 1];
}

__attribute__((unused))
static const char *rtc_month_short(int month)
{
    static const char *const names[12] = {
        "Jan", "Feb", "Mar", "Apr", "May", "Jun",
        "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"
    };
    if (month < 1 || month > 12) {
        return "";
    }
    return names[month - 1];
}

__attribute__((unused))
static const char *rtc_weekday_short(int wd)
{
    static const char *const names[7] = {
        "Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"
    };
    if (wd < 0 || wd > 6) {
        return "";
    }
    return names[wd];
}

#if !__STDC_HOSTED__
static u8 rtc_cmos_read(u8 reg)
{
    outb(0x70, reg);
    return inb(0x71);
}

static int rtc_bcd_valid(u8 v)
{
    return ((v >> 4) <= 9u) && ((v & 0x0fu) <= 9u);
}
#endif

__attribute__((unused))
static u8 rtc_bcd_decode(u8 v)
{
    return (u8)(((v >> 4) * 10u) + (v & 0x0fu));
}

__attribute__((unused))
static int rtc_refresh(void)
{
#if __STDC_HOSTED__
    if (!rtc_now.valid) {
        rtc_now.year = 2026;
        rtc_now.month = 12;
        rtc_now.day = 25;
        rtc_now.hour = 12;
        rtc_now.minute = 0;
        rtc_now.second = 0;
        rtc_now.weekday = 5;
        rtc_now.valid = 1;
    }
    return 0;
#else
    static const u8 regs[8] = { 0x00, 0x02, 0x04, 0x07, 0x08, 0x09, 0x32, 0x0b };
    u8 a[8], b[8];
    int stable = 0;

    for (int tries = 0; tries < 16 && !stable; tries++) {
        int uip_guard = rtc_now.valid ? 4 : 500;
        while (rtc_cmos_read(0x0a) & 0x80u) {
            if (--uip_guard <= 0) {
                return 0;
            }
        }
        for (int i = 0; i < 8; i++) {
            a[i] = rtc_cmos_read(regs[i]);
        }
        if (rtc_cmos_read(0x0a) & 0x80u) {
            continue;
        }
        for (int i = 0; i < 8; i++) {
            b[i] = rtc_cmos_read(regs[i]);
        }
        if (rtc_cmos_read(0x0a) & 0x80u) {
            continue;
        }
        stable = 1;
        for (int i = 0; i < 8; i++) {
            if (a[i] != b[i]) {
                stable = 0;
                break;
            }
        }
    }
    if (!stable) {
        return 0;
    }

    u8 sec  = a[0];
    u8 min  = a[1];
    u8 hr   = a[2];
    u8 day  = a[3];
    u8 mon  = a[4];
    u8 yr   = a[5];
    u8 cent = a[6];
    u8 mode = a[7];
    int pm  = 0;

    if (!(mode & 2u)) {
        pm = (hr & 0x80u) != 0u;
        hr &= 0x7fu;
    }
    if (!(mode & 4u)) {
        if (!rtc_bcd_valid(sec) || !rtc_bcd_valid(min) || !rtc_bcd_valid(hr) ||
            !rtc_bcd_valid(day) || !rtc_bcd_valid(mon) || !rtc_bcd_valid(yr)) {
            return 0;
        }
        sec  = rtc_bcd_decode(sec);
        min  = rtc_bcd_decode(min);
        hr   = rtc_bcd_decode(hr);
        day  = rtc_bcd_decode(day);
        mon  = rtc_bcd_decode(mon);
        yr   = rtc_bcd_decode(yr);
        cent = rtc_bcd_valid(cent) ? rtc_bcd_decode(cent) : 0u;
    }
    if (!(mode & 2u)) {
        if (hr < 1u || hr > 12u) {
            return 0;
        }
        hr = (u8)((hr % 12u) + (pm ? 12u : 0u));
    }

    if (yr > 99u || mon < 1u || mon > 12u || hr > 23u || min > 59u || sec > 59u) {
        return 0;
    }
    int year = (cent >= 19u && cent <= 21u) ? ((int)cent * 100 + (int)yr) : (2000 + (int)yr);
    int max_day = rtc_days_in_month(year, (int)mon);
    if (day < 1u || (int)day > max_day) {
        return 0;
    }

    int changed = !rtc_now.valid ||
                  rtc_now.year != (u16)year ||
                  rtc_now.month != mon ||
                  rtc_now.day != day ||
                  rtc_now.hour != hr ||
                  rtc_now.minute != min ||
                  rtc_now.second != sec;
    if (!changed) {
        return 0;
    }

    rtc_now.year = (u16)year;
    rtc_now.month = mon;
    rtc_now.day = day;
    rtc_now.hour = hr;
    rtc_now.minute = min;
    rtc_now.second = sec;
    rtc_now.weekday = (u8)rtc_weekday(year, (int)mon, (int)day);
    rtc_now.valid = 1;
    return 1;
#endif
}

static int rtc_put_str(char *out, int cap, int pos, const char *s)
{
    while (*s && pos < cap - 1) {
        out[pos++] = *s++;
    }
    if (cap > 0) {
        out[pos] = '\0';
    }
    return pos;
}

static int rtc_put_char(char *out, int cap, int pos, char c)
{
    if (pos < cap - 1) {
        out[pos++] = c;
    }
    if (cap > 0) {
        out[pos] = '\0';
    }
    return pos;
}

static int rtc_put_u32_pad(char *out, int cap, int pos, u32 val, int width)
{
    char tmp[12];
    int n = 0;
    if (val == 0u) {
        tmp[n++] = '0';
    } else {
        while (val && n < 11) {
            tmp[n++] = (char)('0' + (val % 10u));
            val /= 10u;
        }
    }
    while (n < width && n < 11) {
        tmp[n++] = '0';
    }
    while (n > 0 && pos < cap - 1) {
        out[pos++] = tmp[--n];
    }
    if (cap > 0) {
        out[pos] = '\0';
    }
    return pos;
}

__attribute__((unused))
static void rtc_format_2d(char *out, int cap, u32 val)
{
    if (!out || cap <= 0) {
        return;
    }
    (void)rtc_put_u32_pad(out, cap, 0, val, 2);
}

__attribute__((unused))
static void rtc_format_date(char *out, int cap, int year, int month, int day)
{
    char d2[12];
    int pos = 0;
    if (!out || cap <= 0) {
        return;
    }
    out[0] = '\0';
    pos = rtc_put_u32_pad(out, cap, pos, year < 0 ? 0u : (u32)year, 4);
    pos = rtc_put_char(out, cap, pos, '-');
    rtc_format_2d(d2, (int)sizeof(d2), month < 0 ? 0u : (u32)month);
    pos = rtc_put_str(out, cap, pos, d2);
    pos = rtc_put_char(out, cap, pos, '-');
    rtc_format_2d(d2, (int)sizeof(d2), day < 0 ? 0u : (u32)day);
    (void)rtc_put_str(out, cap, pos, d2);
}

__attribute__((unused))
static void rtc_format_time(char *out, int cap, int h, int m, int s)
{
    char d2[12];
    int pos = 0;
    if (!out || cap <= 0) {
        return;
    }
    out[0] = '\0';
    rtc_format_2d(d2, (int)sizeof(d2), h < 0 ? 0u : (u32)h);
    pos = rtc_put_str(out, cap, pos, d2);
    pos = rtc_put_char(out, cap, pos, ':');
    rtc_format_2d(d2, (int)sizeof(d2), m < 0 ? 0u : (u32)m);
    pos = rtc_put_str(out, cap, pos, d2);
    pos = rtc_put_char(out, cap, pos, ':');
    rtc_format_2d(d2, (int)sizeof(d2), s < 0 ? 0u : (u32)s);
    (void)rtc_put_str(out, cap, pos, d2);
}

__attribute__((unused))
static void rtc_format_iso(char *out, int cap)
{
    char date_buf[16];
    char time_buf[16];
    int pos = 0;
    if (!out || cap <= 0) {
        return;
    }
    out[0] = '\0';
    if (!rtc_now.valid) {
        (void)rtc_put_str(out, cap, 0, "---- -- -- --:--:--");
        return;
    }
    rtc_format_date(date_buf, (int)sizeof(date_buf),
                    (int)rtc_now.year, (int)rtc_now.month, (int)rtc_now.day);
    rtc_format_time(time_buf, (int)sizeof(time_buf),
                    (int)rtc_now.hour, (int)rtc_now.minute, (int)rtc_now.second);
    pos = rtc_put_str(out, cap, pos, date_buf);
    pos = rtc_put_char(out, cap, pos, ' ');
    (void)rtc_put_str(out, cap, pos, time_buf);
}
