/* Gregorian Calendar & Persistent Event Scheduler (/etc/calendar.txt).
 * Relies on kernel/rtc.inc (rtc_now, rtc_is_leap, rtc_days_in_month,
 * rtc_weekday, rtc_month_name, rtc_weekday_short, rtc_format_date) and
 * kernel/notify.inc (notify_post, NOTIFY_INFO, NOTIFY_OK). */

#define CAL_MAX_EVENTS 48
#define CAL_YEAR_MIN 1600
#define CAL_YEAR_MAX 2999

struct CalEvent {
    u16 year;
    u8 month;
    u8 day;
    u8 hour;
    u8 minute;
    char title[64];
};

static struct CalEvent cal_events[CAL_MAX_EVENTS];
static int cal_event_count;

static int cal_view_year;
static int cal_view_month;
static int cal_sel_day;
static int cal_sel_event;
static int cal_adding;
static char cal_input[72];
static char cal_status[64];
static int cal_scroll;
static int cal_loaded;

struct CalLayout {
    int left_x, left_y, left_w, left_h;
    int right_x, right_y, right_w, right_h;

    int nav_y, nav_h;
    int btn_py_x, btn_py_w;
    int btn_pm_x, btn_pm_w;
    int btn_nm_x, btn_nm_w;
    int btn_ny_x, btn_ny_w;
    int btn_today_x, btn_today_w;
    int title_x, title_w;

    int wk_y, wk_h;
    int grid_x, grid_y, grid_w, grid_h;
    int cell_w, cell_h;
    int foot_y;

    int hdr_x, hdr_y, hdr_w, hdr_h;
    int list_x, list_y, list_w, list_h;
    int row_h;
    int visible_rows;

    int input_lbl_y;
    int input_x, input_y, input_w, input_h;

    int act_y, act_h;
    int btn1_x, btn1_w;
    int btn2_x, btn2_w;

    int status_x, status_y, status_w, status_h;
};

static int cal_is_digit(char c)
{
    return c >= '0' && c <= '9';
}

static int cal_parse_fixed(const char *s, int len, int digits, int *out)
{
    int v = 0;
    if (len < digits) return 0;
    for (int i = 0; i < digits; i++) {
        if (!cal_is_digit(s[i])) return 0;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 1;
}

static void cal_append_2d(char *dst, int cap, int v)
{
    char tmp[3];
    if (v < 0) v = 0;
    if (v > 99) v = 99;
    tmp[0] = (char)('0' + (v / 10));
    tmp[1] = (char)('0' + (v % 10));
    tmp[2] = 0;
    append_str(dst, cap, tmp);
}

static void cal_trim_spaces(const char *src, int len, char *dst, int cap)
{
    int a = 0;
    int b = len;
    while (a < b && (src[a] == ' ' || src[a] == '\t')) a++;
    while (b > a && (src[b - 1] == ' ' || src[b - 1] == '\t' ||
                     src[b - 1] == '\r' || src[b - 1] == '\n')) b--;
    int n = b - a;
    if (n > cap - 1) n = cap - 1;
    if (n < 0) n = 0;
    for (int i = 0; i < n; i++) {
        char c = src[a + i];
        dst[i] = (c >= 32 && c <= 126) ? c : ' ';
    }
    dst[n] = 0;
}

static int cal_days_in_month_safe(int year, int month)
{
    int dim = rtc_days_in_month(year, month);
    if (dim < 28) dim = 28;
    if (dim > 31) dim = 31;
    return dim;
}

static int cal_weekday_safe(int year, int month, int day)
{
    int wd = rtc_weekday(year, month, day);
    if (wd < 0 || wd > 6) wd = 0;
    return wd;
}

static void cal_today(int *year, int *month, int *day)
{
    if (rtc_now.valid &&
        rtc_now.year >= CAL_YEAR_MIN && rtc_now.year <= CAL_YEAR_MAX &&
        rtc_now.month >= 1 && rtc_now.month <= 12) {
        int dim = cal_days_in_month_safe((int)rtc_now.year, (int)rtc_now.month);
        if (rtc_now.day >= 1 && rtc_now.day <= dim) {
            *year = (int)rtc_now.year;
            *month = (int)rtc_now.month;
            *day = (int)rtc_now.day;
            return;
        }
    }
    *year = 2026;
    *month = 12;
    *day = 25;
}

static int cal_event_cmp(const struct CalEvent *a, const struct CalEvent *b)
{
    if (a->year != b->year) return (int)a->year - (int)b->year;
    if (a->month != b->month) return (int)a->month - (int)b->month;
    if (a->day != b->day) return (int)a->day - (int)b->day;
    if (a->hour != b->hour) return (int)a->hour - (int)b->hour;
    if (a->minute != b->minute) return (int)a->minute - (int)b->minute;
    return 0;
}

static void cal_sort_events(void)
{
    for (int i = 1; i < cal_event_count; i++) {
        struct CalEvent key = cal_events[i];
        int j = i - 1;
        while (j >= 0 && cal_event_cmp(&cal_events[j], &key) > 0) {
            cal_events[j + 1] = cal_events[j];
            j--;
        }
        cal_events[j + 1] = key;
    }
}

static int cal_day_event_count(int year, int month, int day)
{
    int count = 0;
    for (int i = 0; i < cal_event_count; i++) {
        if ((int)cal_events[i].year == year &&
            (int)cal_events[i].month == month &&
            (int)cal_events[i].day == day) {
            count++;
        }
    }
    return count;
}

static int cal_day_events(int year, int month, int day, int out[CAL_MAX_EVENTS])
{
    int count = 0;
    for (int i = 0; i < cal_event_count; i++) {
        if ((int)cal_events[i].year == year &&
            (int)cal_events[i].month == month &&
            (int)cal_events[i].day == day) {
            out[count++] = i;
        }
    }
    return count;
}

static void cal_clamp_selection(void)
{
    if (cal_view_year < CAL_YEAR_MIN) cal_view_year = CAL_YEAR_MIN;
    if (cal_view_year > CAL_YEAR_MAX) cal_view_year = CAL_YEAR_MAX;
    if (cal_view_month < 1) cal_view_month = 1;
    if (cal_view_month > 12) cal_view_month = 12;
    int dim = cal_days_in_month_safe(cal_view_year, cal_view_month);
    if (cal_sel_day < 1) cal_sel_day = 1;
    if (cal_sel_day > dim) cal_sel_day = dim;
    int count = cal_day_event_count(cal_view_year, cal_view_month, cal_sel_day);
    if (count <= 0) {
        cal_sel_event = 0;
        cal_scroll = 0;
    } else {
        if (cal_sel_event >= count) cal_sel_event = count - 1;
        if (cal_sel_event < 0) cal_sel_event = 0;
        if (cal_scroll > cal_sel_event) cal_scroll = cal_sel_event;
        if (cal_scroll < 0) cal_scroll = 0;
    }
}

static int cal_parse_line(const char *line, int len)
{
    while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == '\n')) len--;
    if (len < 18 || line[0] == '#') return 0;
    if (line[4] != '-' || line[7] != '-' || line[10] != '|' ||
        line[13] != ':' || line[16] != '|') {
        return 0;
    }
    int year = 0, month = 0, day = 0, hour = 0, minute = 0;
    if (!cal_parse_fixed(line + 0, len - 0, 4, &year)) return 0;
    if (!cal_parse_fixed(line + 5, len - 5, 2, &month)) return 0;
    if (!cal_parse_fixed(line + 8, len - 8, 2, &day)) return 0;
    if (!cal_parse_fixed(line + 11, len - 11, 2, &hour)) return 0;
    if (!cal_parse_fixed(line + 14, len - 14, 2, &minute)) return 0;
    if (year < CAL_YEAR_MIN || year > CAL_YEAR_MAX) return 0;
    if (month < 1 || month > 12) return 0;
    if (day < 1 || day > cal_days_in_month_safe(year, month)) return 0;
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) return 0;
    if (cal_event_count >= CAL_MAX_EVENTS) return 0;

    char title[64];
    cal_trim_spaces(line + 17, len - 17, title, (int)sizeof(title));
    if (!title[0]) return 0;

    struct CalEvent *ev = &cal_events[cal_event_count++];
    ev->year = (u16)year;
    ev->month = (u8)month;
    ev->day = (u8)day;
    ev->hour = (u8)hour;
    ev->minute = (u8)minute;
    str_copy(ev->title, title, (int)sizeof(ev->title));
    return 1;
}

static void cal_set_summary_status(void)
{
    cal_status[0] = 0;
    append_u32(cal_status, (int)sizeof(cal_status), (u32)cal_event_count);
    append_str(cal_status, (int)sizeof(cal_status),
               cal_event_count == 1 ? " event saved" : " events saved");
}

static void app_calendar_load(void)
{
    char *buf = (char *)file_buf;
    u32 size = 0;
    int ty = 2026, tm = 12, td = 25;

    cal_today(&ty, &tm, &td);
    cal_view_year = ty;
    cal_view_month = tm;
    cal_sel_day = td;
    cal_sel_event = 0;
    cal_scroll = 0;
    cal_adding = 0;
    cal_input[0] = 0;
    cal_event_count = 0;
    k_memset(cal_events, 0, sizeof(cal_events));

    if (fs_read_file("/etc/calendar.txt", (u8 *)buf, 4096u, &size) && size > 0) {
        u32 start = 0;
        for (u32 i = 0; i <= size; i++) {
            if (i == size || buf[i] == '\n') {
                if (i > start) {
                    cal_parse_line(buf + start, (int)(i - start));
                }
                start = i + 1;
            }
        }
        cal_sort_events();
    }

    cal_loaded = 1;
    cal_set_summary_status();

    if (cal_day_event_count(ty, tm, td) >= 1) {
        notify_post("Calendar", "Scheduled events today", NOTIFY_INFO);
    }
}

static int app_calendar_save(void)
{
    char *buf = (char *)file_buf;
    int pos = 0;

    cal_sort_events();
    for (int i = 0; i < cal_event_count; i++) {
        const struct CalEvent *ev = &cal_events[i];
        char date[16];
        char line[96];
        rtc_format_date(date, (int)sizeof(date), (int)ev->year, (int)ev->month, (int)ev->day);
        str_copy(line, date, (int)sizeof(line));
        append_str(line, (int)sizeof(line), "|");
        cal_append_2d(line, (int)sizeof(line), (int)ev->hour);
        append_str(line, (int)sizeof(line), ":");
        cal_append_2d(line, (int)sizeof(line), (int)ev->minute);
        append_str(line, (int)sizeof(line), "|");
        append_str(line, (int)sizeof(line), ev->title);
        append_str(line, (int)sizeof(line), "\n");

        int len = k_strlen(line);
        if (pos + len > 4096) break;
        k_memcpy(buf + pos, line, (u32)len);
        pos += len;
    }

    if (fs_resolve("/etc") < 0) {
        fs_mkdir_path("/etc");
    }
    if (!fs_write_file("/etc/calendar.txt", (const u8 *)buf, (u32)pos)) {
        str_copy(cal_status, "Save failed (/etc/calendar.txt)", (int)sizeof(cal_status));
        return 0;
    }
    return 1;
}

static void app_calendar_init(void)
{
    app_calendar_load();
}

static void cal_step_days(int delta)
{
    int y = cal_view_year;
    int m = cal_view_month;
    int d = cal_sel_day + delta;

    while (d < 1) {
        m--;
        if (m < 1) {
            if (y <= CAL_YEAR_MIN) {
                y = CAL_YEAR_MIN;
                m = 1;
                d = 1;
                break;
            }
            y--;
            m = 12;
        }
        d += cal_days_in_month_safe(y, m);
    }

    for (;;) {
        int dim = cal_days_in_month_safe(y, m);
        if (d <= dim) break;
        d -= dim;
        m++;
        if (m > 12) {
            if (y >= CAL_YEAR_MAX) {
                y = CAL_YEAR_MAX;
                m = 12;
                d = cal_days_in_month_safe(y, m);
                break;
            }
            y++;
            m = 1;
        }
    }

    cal_view_year = y;
    cal_view_month = m;
    cal_sel_day = d;
    cal_sel_event = 0;
    cal_scroll = 0;
    cal_set_summary_status();
}

static void cal_step_months(int delta)
{
    int total = (cal_view_year - CAL_YEAR_MIN) * 12 + (cal_view_month - 1) + delta;
    int max_total = (CAL_YEAR_MAX - CAL_YEAR_MIN) * 12 + 11;
    if (total < 0) total = 0;
    if (total > max_total) total = max_total;
    cal_view_year = CAL_YEAR_MIN + total / 12;
    cal_view_month = 1 + total % 12;
    int dim = cal_days_in_month_safe(cal_view_year, cal_view_month);
    if (cal_sel_day > dim) cal_sel_day = dim;
    if (cal_sel_day < 1) cal_sel_day = 1;
    cal_sel_event = 0;
    cal_scroll = 0;
    cal_set_summary_status();
}

static void cal_jump_today(void)
{
    cal_today(&cal_view_year, &cal_view_month, &cal_sel_day);
    cal_sel_event = 0;
    cal_scroll = 0;
    cal_adding = 0;
    cal_input[0] = 0;
    str_copy(cal_status, "Jumped to today", (int)sizeof(cal_status));
}

static void cal_start_add(void)
{
    if (cal_event_count >= CAL_MAX_EVENTS) {
        str_copy(cal_status, "Calendar full (max 48 events)", (int)sizeof(cal_status));
        return;
    }
    cal_adding = 1;
    cal_input[0] = 0;
    str_copy(cal_status, "Type HH:MM Title, Enter to save", (int)sizeof(cal_status));
}

static void cal_cancel_add(void)
{
    cal_adding = 0;
    cal_input[0] = 0;
    str_copy(cal_status, "Add cancelled", (int)sizeof(cal_status));
}

static void cal_commit_add(void)
{
    const char *p = cal_input;
    while (*p == ' ' || *p == '\t') p++;

    int hour = 9;
    int minute = 0;
    int plen = k_strlen(p);

    /* Optional leading HH:MM or H:MM prefix followed by whitespace. */
    if (plen >= 5 && cal_is_digit(p[0]) && cal_is_digit(p[1]) && p[2] == ':' &&
        cal_is_digit(p[3]) && cal_is_digit(p[4]) &&
        (plen == 5 || p[5] == ' ' || p[5] == '\t')) {
        int h = (p[0] - '0') * 10 + (p[1] - '0');
        int m = (p[3] - '0') * 10 + (p[4] - '0');
        if (h > 23 || m > 59) {
            str_copy(cal_status, "Invalid time (use 00:00-23:59)", (int)sizeof(cal_status));
            return;
        }
        hour = h;
        minute = m;
        p += 5;
    } else if (plen >= 4 && cal_is_digit(p[0]) && p[1] == ':' &&
               cal_is_digit(p[2]) && cal_is_digit(p[3]) &&
               (plen == 4 || p[4] == ' ' || p[4] == '\t')) {
        int h = p[0] - '0';
        int m = (p[2] - '0') * 10 + (p[3] - '0');
        if (m > 59) {
            str_copy(cal_status, "Invalid time (use 00:00-23:59)", (int)sizeof(cal_status));
            return;
        }
        hour = h;
        minute = m;
        p += 4;
    }

    char title[64];
    cal_trim_spaces(p, k_strlen(p), title, (int)sizeof(title));
    if (!title[0]) {
        str_copy(cal_status, "Enter a title before saving", (int)sizeof(cal_status));
        return;
    }
    if (cal_event_count >= CAL_MAX_EVENTS) {
        cal_adding = 0;
        cal_input[0] = 0;
        str_copy(cal_status, "Calendar full (max 48 events)", (int)sizeof(cal_status));
        return;
    }

    struct CalEvent *ev = &cal_events[cal_event_count++];
    ev->year = (u16)cal_view_year;
    ev->month = (u8)cal_view_month;
    ev->day = (u8)cal_sel_day;
    ev->hour = (u8)hour;
    ev->minute = (u8)minute;
    str_copy(ev->title, title, (int)sizeof(ev->title));

    cal_sort_events();

    /* Select the newly added event in the current day's agenda. */
    int day_list[CAL_MAX_EVENTS];
    int n = cal_day_events(cal_view_year, cal_view_month, cal_sel_day, day_list);
    for (int i = 0; i < n; i++) {
        const struct CalEvent *cur = &cal_events[day_list[i]];
        if ((int)cur->hour == hour && (int)cur->minute == minute && str_eq_ci(cur->title, title)) {
            cal_sel_event = i;
            break;
        }
    }

    cal_adding = 0;
    cal_input[0] = 0;

    int saved = app_calendar_save();
    if (saved) {
        str_copy(cal_status, "Event saved", (int)sizeof(cal_status));
    }

    char msg[80];
    msg[0] = 0;
    cal_append_2d(msg, (int)sizeof(msg), hour);
    append_str(msg, (int)sizeof(msg), ":");
    cal_append_2d(msg, (int)sizeof(msg), minute);
    append_str(msg, (int)sizeof(msg), " ");
    append_str(msg, (int)sizeof(msg), title);
    notify_post("Event Added", msg, NOTIFY_OK);
}

static int cal_delete_selected(void)
{
    int day_list[CAL_MAX_EVENTS];
    int n = cal_day_events(cal_view_year, cal_view_month, cal_sel_day, day_list);
    if (n <= 0) {
        str_copy(cal_status, "No event on this date", (int)sizeof(cal_status));
        return 0;
    }
    if (cal_sel_event < 0) cal_sel_event = 0;
    if (cal_sel_event >= n) cal_sel_event = n - 1;
    int idx = day_list[cal_sel_event];

    for (int i = idx; i + 1 < cal_event_count; i++) {
        cal_events[i] = cal_events[i + 1];
    }
    cal_event_count--;
    if (cal_event_count >= 0 && cal_event_count < CAL_MAX_EVENTS) {
        k_memset(&cal_events[cal_event_count], 0, sizeof(cal_events[0]));
    }
    if (cal_sel_event >= n - 1 && cal_sel_event > 0) {
        cal_sel_event--;
    }
    if (cal_scroll > cal_sel_event) cal_scroll = cal_sel_event;

    if (app_calendar_save()) {
        str_copy(cal_status, "Event deleted", (int)sizeof(cal_status));
    }
    return 1;
}

static void cal_compute_layout(struct CalLayout *L, int cx, int cy, int cw, int ch)
{
    int pad = 8;
    int gap = 8;
    int inner_w = cw - 2 * pad - gap;
    if (inner_w < 80) inner_w = 80;

    int left_w = (inner_w * 58) / 100;
    int right_w = inner_w - left_w;
    if (right_w < 110 && inner_w >= 260) {
        right_w = 110;
        left_w = inner_w - right_w;
    }

    L->left_x = cx + pad;
    L->left_y = cy + pad;
    L->left_w = left_w;
    L->left_h = ch - 2 * pad;

    L->right_x = L->left_x + L->left_w + gap;
    L->right_y = cy + pad;
    L->right_w = right_w;
    L->right_h = ch - 2 * pad;

    /* Left pane controls */
    int ip = 6;
    int lx = L->left_x + ip;
    int lw = L->left_w - 2 * ip;
    int s = lw >= 270 ? 3 : 2;

    L->nav_y = L->left_y + ip;
    L->nav_h = 24;
    L->btn_py_w = lw >= 270 ? 26 : 22;
    L->btn_pm_w = lw >= 270 ? 22 : 18;
    L->btn_nm_w = lw >= 270 ? 22 : 18;
    L->btn_ny_w = lw >= 270 ? 26 : 22;
    L->btn_today_w = lw >= 270 ? 50 : 36;

    L->btn_py_x = lx;
    L->btn_pm_x = L->btn_py_x + L->btn_py_w + s;

    L->btn_today_x = lx + lw - L->btn_today_w;
    L->btn_ny_x = L->btn_today_x - s - L->btn_ny_w;
    L->btn_nm_x = L->btn_ny_x - s - L->btn_nm_w;

    L->title_x = L->btn_pm_x + L->btn_pm_w + 4;
    L->title_w = L->btn_nm_x - 4 - L->title_x;
    if (L->title_w < 0) L->title_w = 0;

    L->wk_y = L->nav_y + L->nav_h + 6;
    L->wk_h = 18;

    L->cell_w = lw / 7;
    if (L->cell_w < 10) L->cell_w = 10;
    L->grid_w = L->cell_w * 7;
    L->grid_x = lx + (lw - L->grid_w) / 2;

    L->foot_y = L->left_y + L->left_h - 19;
    L->grid_y = L->wk_y + L->wk_h + 2;
    int avail_h = (L->foot_y - 4) - L->grid_y;
    L->cell_h = avail_h / 6;
    if (L->cell_h < 14) L->cell_h = 14;
    L->grid_h = L->cell_h * 6;

    /* Right pane controls */
    int rx = L->right_x + ip;
    int rw = L->right_w - 2 * ip;

    L->hdr_x = L->right_x + 1;
    L->hdr_y = L->right_y + 1;
    L->hdr_w = L->right_w - 2;
    L->hdr_h = 24;

    L->status_x = L->right_x + 1;
    L->status_w = L->right_w - 2;
    L->status_h = 18;
    L->status_y = L->right_y + L->right_h - L->status_h - 1;

    L->act_h = 24;
    L->act_y = L->status_y - L->act_h - 6;
    int bgap = 6;
    L->btn1_x = rx;
    L->btn1_w = (rw - bgap) / 2;
    L->btn2_x = rx + L->btn1_w + bgap;
    L->btn2_w = rw - L->btn1_w - bgap;

    L->input_h = 24;
    L->input_x = rx;
    L->input_w = rw;
    L->input_y = L->act_y - L->input_h - 6;
    L->input_lbl_y = L->input_y - 14;

    L->list_x = rx;
    L->list_y = L->hdr_y + L->hdr_h + 6;
    L->list_w = rw;
    int list_bottom = cal_adding ? (L->input_lbl_y - 6) : (L->act_y - 6);
    L->list_h = list_bottom - L->list_y;
    if (L->list_h < 0) L->list_h = 0;

    L->row_h = 22;
    L->visible_rows = L->list_h / L->row_h;
    if (L->visible_rows < 1) L->visible_rows = 1;
}

static void app_calendar_draw(struct Window *w, int cx, int cy, int cw, int ch)
{
    (void)w;
    if (!cal_loaded) {
        app_calendar_load();
    }
    cal_clamp_selection();
    if (cw < 40 || ch < 40) return;

    struct CalLayout L;
    cal_compute_layout(&L, cx, cy, cw, ch);

    int ty = 2026, tm = 12, td = 25;
    cal_today(&ty, &tm, &td);

    u32 accent = accent_color();
    u32 app_bg = RGB(236, 241, 245);
    fill_rect(cx, cy, cw, ch, app_bg);

    /* ==================== LEFT PANE: MONTH CALENDAR ==================== */
    ui_card(L.left_x, L.left_y, L.left_w, L.left_h);

    /* Navigation bar */
    ui_button(L.btn_py_x, L.nav_y, L.btn_py_w, L.nav_h, "<<", 0,
              point_in_rect(ui_hover_x, ui_hover_y, L.btn_py_x, L.nav_y, L.btn_py_w, L.nav_h));
    ui_button(L.btn_pm_x, L.nav_y, L.btn_pm_w, L.nav_h, "<", 0,
              point_in_rect(ui_hover_x, ui_hover_y, L.btn_pm_x, L.nav_y, L.btn_pm_w, L.nav_h));
    ui_button(L.btn_nm_x, L.nav_y, L.btn_nm_w, L.nav_h, ">", 0,
              point_in_rect(ui_hover_x, ui_hover_y, L.btn_nm_x, L.nav_y, L.btn_nm_w, L.nav_h));
    ui_button(L.btn_ny_x, L.nav_y, L.btn_ny_w, L.nav_h, ">>", 0,
              point_in_rect(ui_hover_x, ui_hover_y, L.btn_ny_x, L.nav_y, L.btn_ny_w, L.nav_h));
    const char *today_lbl = L.btn_today_w >= 44 ? "Today" : "Now";
    int viewing_today = (cal_view_year == ty && cal_view_month == tm && cal_sel_day == td);
    ui_button(L.btn_today_x, L.nav_y, L.btn_today_w, L.nav_h, today_lbl, viewing_today,
              point_in_rect(ui_hover_x, ui_hover_y, L.btn_today_x, L.nav_y, L.btn_today_w, L.nav_h));

    /* Centered "December 2026" month/year title */
    const char *mname = rtc_month_name(cal_view_month);
    if (!mname) mname = "";
    char mtitle[32];
    str_copy(mtitle, mname, (int)sizeof(mtitle));
    append_str(mtitle, (int)sizeof(mtitle), " ");
    append_u32(mtitle, (int)sizeof(mtitle), (u32)cal_view_year);
    int tw = k_strlen(mtitle) * FONT_W;
    if (tw > L.title_w && k_strlen(mname) > 3) {
        /* Compact fallback: "Dec 2026" */
        mtitle[0] = mname[0];
        mtitle[1] = mname[1];
        mtitle[2] = mname[2];
        mtitle[3] = ' ';
        mtitle[4] = 0;
        append_u32(mtitle, (int)sizeof(mtitle), (u32)cal_view_year);
        tw = k_strlen(mtitle) * FONT_W;
    }
    int tx = L.title_x + (L.title_w - tw) / 2;
    if (tx < L.title_x) tx = L.title_x;
    wm_text_fit(tx, L.nav_y + (L.nav_h - FONT_H) / 2, L.title_w, mtitle,
                RGB(20, 38, 54), RGB(255, 255, 255));

    /* Weekday header row: Su Mo Tu We Th Fr Sa */
    static const char *const wd_hdr[7] = {"Su", "Mo", "Tu", "We", "Th", "Fr", "Sa"};
    fill_rect(L.grid_x, L.wk_y, L.grid_w, L.wk_h, RGB(238, 243, 247));
    ui_hline(L.grid_x, L.wk_y + L.wk_h - 1, L.grid_w, RGB(205, 215, 222));
    for (int col = 0; col < 7; col++) {
        int wx = L.grid_x + col * L.cell_w;
        int lx = wx + (L.cell_w - 2 * FONT_W) / 2;
        u32 fg = (col == 0 || col == 6) ? accent : RGB(52, 68, 82);
        wm_text_fit(lx, L.wk_y + (L.wk_h - FONT_H) / 2, L.cell_w, wd_hdr[col],
                    fg, RGB(238, 243, 247));
    }

    /* 6x7 day grid */
    int first_wd = cal_weekday_safe(cal_view_year, cal_view_month, 1);
    int dim = cal_days_in_month_safe(cal_view_year, cal_view_month);
    for (int row = 0; row < 6; row++) {
        for (int col = 0; col < 7; col++) {
            int x = L.grid_x + col * L.cell_w + 1;
            int y = L.grid_y + row * L.cell_h + 1;
            int bw = L.cell_w - 2;
            int bh = L.cell_h - 2;
            int day = row * 7 + col - first_wd + 1;

            if (day < 1 || day > dim) {
                fill_rect(x, y, bw, bh, RGB(247, 249, 251));
                draw_rect(x, y, bw, bh, RGB(232, 237, 241));
                continue;
            }

            int is_selected = (day == cal_sel_day);
            int is_today = (cal_view_year == ty && cal_view_month == tm && day == td);
            int ev_cnt = cal_day_event_count(cal_view_year, cal_view_month, day);
            int hovered = point_in_rect(ui_hover_x, ui_hover_y, x, y, bw, bh);
            int weekend = (col == 0 || col == 6);

            u32 cell_bg;
            u32 cell_fg;
            if (is_selected) {
                cell_bg = accent;
                cell_fg = RGB(255, 255, 255);
                fill_rect(x, y, bw, bh, cell_bg);
                fill_rect(x + 1, y + 1, bw - 2, 2, ui_shade(accent, 26));
                draw_rect(x, y, bw, bh, ui_shade(accent, -35));
                if (is_today && bw > 6 && bh > 6) {
                    draw_rect(x + 2, y + 2, bw - 4, bh - 4, RGB(255, 255, 255));
                }
            } else if (is_today) {
                cell_bg = glass_mix(RGB(255, 255, 255), accent, hovered ? 64 : 44);
                cell_fg = ui_shade(accent, -55);
                fill_rect(x, y, bw, bh, cell_bg);
                draw_rect(x, y, bw, bh, accent);
                if (bw > 4 && bh > 4) {
                    draw_rect(x + 1, y + 1, bw - 2, bh - 2, accent);
                }
            } else {
                cell_bg = hovered ? RGB(230, 240, 248) :
                          weekend ? RGB(247, 250, 252) : RGB(255, 255, 255);
                cell_fg = weekend ? RGB(66, 86, 106) : RGB(22, 38, 52);
                fill_rect(x, y, bw, bh, cell_bg);
                draw_rect(x, y, bw, bh, hovered ? RGB(158, 184, 206) : RGB(220, 228, 234));
            }

            char num[4];
            num[0] = 0;
            append_u32(num, (int)sizeof(num), (u32)day);
            int nw = k_strlen(num) * FONT_W;
            int nx = x + (bw - nw) / 2;
            int ny = bh >= 24 ? (y + (bh - FONT_H - 5) / 2) : (y + (bh - FONT_H) / 2);
            if (ny < y + 1) ny = y + 1;
            draw_text(nx, ny, num, cell_fg, cell_bg);

            /* Crisp event indicator dots */
            if (ev_cnt > 0) {
                int dots = ev_cnt > 3 ? 3 : ev_cnt;
                u32 dot_col = is_selected ? RGB(255, 255, 255) : accent;
                if (bh >= 22) {
                    int total_dw = dots * 3 + (dots - 1) * 2;
                    int dx = x + (bw - total_dw) / 2;
                    int dy = y + bh - 6;
                    for (int d = 0; d < dots; d++) {
                        fill_rect(dx + d * 5, dy, 3, 3, dot_col);
                    }
                } else {
                    fill_rect(x + bw - 5, y + 2, 3, 3, dot_col);
                }
            }
        }
    }

    /* Left pane footer strip: year leap status + keyboard hint */
    fill_rect(L.left_x + 1, L.foot_y, L.left_w - 2, 18, RGB(241, 245, 248));
    ui_hline(L.left_x + 1, L.foot_y, L.left_w - 2, RGB(214, 222, 228));
    char lfoot[64];
    lfoot[0] = 0;
    append_u32(lfoot, (int)sizeof(lfoot), (u32)cal_view_year);
    append_str(lfoot, (int)sizeof(lfoot),
               rtc_is_leap(cal_view_year) ? " Leap (366d)" : " (365d)");
    if (L.left_w >= 260) {
        append_str(lfoot, (int)sizeof(lfoot), "  PgUp/Dn:Mo  [/]:Yr");
    }
    wm_text_fit(L.left_x + 7, L.foot_y + 4, L.left_w - 14, lfoot,
                RGB(82, 98, 112), RGB(241, 245, 248));

    /* ==================== RIGHT PANE: DAY AGENDA ==================== */
    ui_card(L.right_x, L.right_y, L.right_w, L.right_h);

    /* Agenda header: "Fri 2026-12-25" */
    fill_rect(L.hdr_x, L.hdr_y, L.hdr_w, L.hdr_h, RGB(232, 238, 242));
    fill_rect(L.hdr_x, L.hdr_y + L.hdr_h - 1, L.hdr_w, 1, RGB(200, 210, 216));
    fill_rect(L.hdr_x, L.hdr_y, 3, L.hdr_h, accent);

    int sel_wd = cal_weekday_safe(cal_view_year, cal_view_month, cal_sel_day);
    const char *wshort = rtc_weekday_short(sel_wd);
    if (!wshort) wshort = "";
    char date_str[16];
    rtc_format_date(date_str, (int)sizeof(date_str), cal_view_year, cal_view_month, cal_sel_day);
    char hdr_text[32];
    str_copy(hdr_text, wshort, (int)sizeof(hdr_text));
    if (hdr_text[0]) append_str(hdr_text, (int)sizeof(hdr_text), " ");
    append_str(hdr_text, (int)sizeof(hdr_text), date_str);

    int sel_is_today = (cal_view_year == ty && cal_view_month == tm && cal_sel_day == td);
    int badge_reserve = (sel_is_today && L.hdr_w >= 176) ? 54 : 8;
    wm_text_fit(L.hdr_x + 8, L.hdr_y + (L.hdr_h - FONT_H) / 2,
                L.hdr_w - 8 - badge_reserve, hdr_text,
                RGB(24, 40, 54), RGB(232, 238, 242));
    if (sel_is_today && L.hdr_w >= 176) {
        ui_badge(L.hdr_x + L.hdr_w - 54, L.hdr_y + 4, "Today", accent, RGB(255, 255, 255));
    }

    /* Event list for selected date */
    int day_list[CAL_MAX_EVENTS];
    int day_count = cal_day_events(cal_view_year, cal_view_month, cal_sel_day, day_list);
    if (day_count > 0) {
        if (cal_sel_event >= day_count) cal_sel_event = day_count - 1;
        if (cal_sel_event < 0) cal_sel_event = 0;
        if (cal_sel_event < cal_scroll) cal_scroll = cal_sel_event;
        if (cal_sel_event >= cal_scroll + L.visible_rows) {
            cal_scroll = cal_sel_event - L.visible_rows + 1;
        }
        if (cal_scroll < 0) cal_scroll = 0;
    } else {
        cal_sel_event = 0;
        cal_scroll = 0;
    }

    int need_scroll = day_count > L.visible_rows;
    int item_w = need_scroll ? (L.list_w - UI_SCROLL_W - 2) : L.list_w;
    if (item_w < 20) item_w = L.list_w;

    if (day_count == 0) {
        if (L.list_h >= FONT_H + 4) {
            wm_text_fit(L.list_x + 4, L.list_y + 6, L.list_w - 8,
                        "No events scheduled", RGB(112, 126, 138), RGB(255, 255, 255));
        }
        if (L.list_h >= 2 * FONT_H + 14) {
            wm_text_fit(L.list_x + 4, L.list_y + 24, L.list_w - 8,
                        "Press N or click + Add", RGB(144, 158, 168), RGB(255, 255, 255));
        }
    } else {
        for (int r = 0; r < L.visible_rows && cal_scroll + r < day_count; r++) {
            int idx = cal_scroll + r;
            const struct CalEvent *ev = &cal_events[day_list[idx]];
            int ry = L.list_y + r * L.row_h;
            int sel = (idx == cal_sel_event);
            int hovered = point_in_rect(ui_hover_x, ui_hover_y, L.list_x, ry, item_w, L.row_h - 1);

            u32 rbg = sel ? accent :
                      hovered ? RGB(232, 240, 247) :
                      (r & 1) ? RGB(246, 249, 251) : RGB(255, 255, 255);
            u32 time_fg = sel ? RGB(230, 244, 255) : accent;
            u32 title_fg = sel ? RGB(255, 255, 255) : RGB(24, 40, 54);

            fill_rect(L.list_x, ry, item_w, L.row_h - 1, rbg);
            if (!sel) {
                ui_hline(L.list_x, ry + L.row_h - 1, item_w, RGB(228, 234, 238));
            } else {
                draw_rect(L.list_x, ry, item_w, L.row_h - 1, ui_shade(accent, -30));
            }

            char tbuf[8];
            tbuf[0] = 0;
            cal_append_2d(tbuf, (int)sizeof(tbuf), (int)ev->hour);
            append_str(tbuf, (int)sizeof(tbuf), ":");
            cal_append_2d(tbuf, (int)sizeof(tbuf), (int)ev->minute);

            int ty_text = ry + (L.row_h - 1 - FONT_H) / 2;
            draw_text(L.list_x + 4, ty_text, tbuf, time_fg, rbg);
            int title_x = L.list_x + 4 + 5 * FONT_W + 6;
            int title_w = item_w - (title_x - L.list_x) - 4;
            if (title_w > 0) {
                wm_text_fit(title_x, ty_text, title_w, ev->title, title_fg, rbg);
            }
        }
        if (need_scroll) {
            ui_scrollbar(L.list_x + L.list_w - UI_SCROLL_W, L.list_y,
                         L.visible_rows * L.row_h, day_count, L.visible_rows, cal_scroll);
        }
    }

    /* Inline add-event text entry box */
    if (cal_adding) {
        wm_text_fit(L.input_x, L.input_lbl_y, L.input_w, "New (HH:MM Title):",
                    RGB(44, 62, 78), RGB(255, 255, 255));
        fill_rect(L.input_x, L.input_y, L.input_w, L.input_h, RGB(255, 255, 255));
        draw_rect(L.input_x, L.input_y, L.input_w, L.input_h, accent);

        int text_x = L.input_x + 5;
        int text_y = L.input_y + (L.input_h - FONT_H) / 2;
        int usable_w = L.input_w - 10;
        int len = k_strlen(cal_input);

        if (len == 0) {
            wm_text_fit(text_x, text_y, usable_w, "09:00 Meeting",
                        RGB(160, 172, 182), RGB(255, 255, 255));
        } else {
            int max_chars = usable_w / FONT_W;
            if (max_chars < 1) max_chars = 1;
            int start = len >= max_chars ? (len - max_chars + 1) : 0;
            wm_text_fit(text_x, text_y, usable_w, cal_input + start,
                        RGB(18, 34, 48), RGB(255, 255, 255));
            len -= start;
        }

        if (((platform_ticks_ms() / 500u) & 1u) == 0u) {
            int caret_x = text_x + len * FONT_W;
            if (caret_x + 2 <= L.input_x + L.input_w - 3) {
                fill_rect(caret_x, text_y - 1, 2, FONT_H + 2, accent);
            }
        }
    }

    /* Action buttons: (+ Add / Delete) or (Save / Cancel) */
    int h1 = point_in_rect(ui_hover_x, ui_hover_y, L.btn1_x, L.act_y, L.btn1_w, L.act_h);
    int h2 = point_in_rect(ui_hover_x, ui_hover_y, L.btn2_x, L.act_y, L.btn2_w, L.act_h);
    if (cal_adding) {
        const char *save_lbl = "Save";
        const char *cancel_lbl = L.btn2_w >= 52 ? "Cancel" : "Esc";
        ui_button(L.btn1_x, L.act_y, L.btn1_w, L.act_h, save_lbl, 1, h1);
        ui_button(L.btn2_x, L.act_y, L.btn2_w, L.act_h, cancel_lbl, 0, h2);
    } else {
        const char *add_lbl = L.btn1_w >= 46 ? "+ Add" : "Add";
        const char *del_lbl = L.btn2_w >= 52 ? "Delete" : "Del";
        ui_button(L.btn1_x, L.act_y, L.btn1_w, L.act_h, add_lbl, 0, h1);
        ui_button(L.btn2_x, L.act_y, L.btn2_w, L.act_h, del_lbl, 0, day_count > 0 && h2);
    }

    /* Status footer */
    fill_rect(L.status_x, L.status_y, L.status_w, L.status_h, RGB(236, 241, 245));
    ui_hline(L.status_x, L.status_y, L.status_w, RGB(205, 214, 220));
    wm_text_fit(L.status_x + 6, L.status_y + 4, L.status_w - 12,
                cal_status[0] ? cal_status : "Ready",
                RGB(78, 94, 108), RGB(236, 241, 245));
}

static int app_calendar_key(int key)
{
    if (!cal_loaded) {
        app_calendar_load();
    }

    if (cal_adding) {
        if (keyboard_alt || keyboard_ctrl) return 0;
        if (key == KEY_F1 || (key >= KEY_F2 && key <= KEY_CLOSE)) return 0;
        if (key == KEY_ESC) {
            cal_cancel_add();
            return 1;
        }
        if (key == KEY_ENTER) {
            cal_commit_add();
            return 1;
        }
        if (key == KEY_BACKSPACE) {
            int len = k_strlen(cal_input);
            if (len > 0) cal_input[len - 1] = 0;
            return 1;
        }
        if (key >= 32 && key <= 126) {
            int len = k_strlen(cal_input);
            if (len < (int)sizeof(cal_input) - 1) {
                cal_input[len] = (char)key;
                cal_input[len + 1] = 0;
            }
            return 1;
        }
        if (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_UP || key == KEY_DOWN ||
            key == KEY_HOME || key == KEY_END || key == KEY_DELETE) {
            return 1;
        }
        return 0;
    }

    if (keyboard_alt || keyboard_ctrl) return 0;

    if (key == KEY_LEFT) {
        cal_step_days(-1);
        return 1;
    }
    if (key == KEY_RIGHT) {
        cal_step_days(1);
        return 1;
    }
    if (key == KEY_UP) {
        cal_step_days(-7);
        return 1;
    }
    if (key == KEY_DOWN) {
        cal_step_days(7);
        return 1;
    }
    if (key == KEY_PGUP) {
        cal_step_months(-1);
        return 1;
    }
    if (key == KEY_PGDOWN) {
        cal_step_months(1);
        return 1;
    }
    if (key == '[') {
        cal_step_months(-12);
        return 1;
    }
    if (key == ']') {
        cal_step_months(12);
        return 1;
    }
    if (key == 't' || key == 'T') {
        cal_jump_today();
        return 1;
    }
    if (key == 'n' || key == 'N' || key == KEY_ENTER) {
        cal_start_add();
        return 1;
    }
    if (key == KEY_DELETE) {
        cal_delete_selected();
        return 1;
    }
    if (key == 'j' || key == 'J' || key == KEY_END) {
        int count = cal_day_event_count(cal_view_year, cal_view_month, cal_sel_day);
        if (count > 0 && cal_sel_event + 1 < count) cal_sel_event++;
        return 1;
    }
    if (key == 'k' || key == 'K' || key == KEY_HOME) {
        if (cal_sel_event > 0) cal_sel_event--;
        return 1;
    }
    return 0;
}

static int app_calendar_click(struct Window *w, int cx, int cy, int cw, int ch, int mx, int my)
{
    (void)w;
    if (!cal_loaded) {
        app_calendar_load();
    }
    cal_clamp_selection();
    if (!point_in_rect(mx, my, cx, cy, cw, ch)) return 0;

    struct CalLayout L;
    cal_compute_layout(&L, cx, cy, cw, ch);

    /* Left pane nav buttons */
    if (point_in_rect(mx, my, L.btn_py_x, L.nav_y, L.btn_py_w, L.nav_h)) {
        cal_step_months(-12);
        return 1;
    }
    if (point_in_rect(mx, my, L.btn_pm_x, L.nav_y, L.btn_pm_w, L.nav_h)) {
        cal_step_months(-1);
        return 1;
    }
    if (point_in_rect(mx, my, L.btn_nm_x, L.nav_y, L.btn_nm_w, L.nav_h)) {
        cal_step_months(1);
        return 1;
    }
    if (point_in_rect(mx, my, L.btn_ny_x, L.nav_y, L.btn_ny_w, L.nav_h)) {
        cal_step_months(12);
        return 1;
    }
    if (point_in_rect(mx, my, L.btn_today_x, L.nav_y, L.btn_today_w, L.nav_h)) {
        cal_jump_today();
        return 1;
    }

    /* Left pane 6x7 day grid */
    if (point_in_rect(mx, my, L.grid_x, L.grid_y, L.grid_w, L.grid_h)) {
        int col = (mx - L.grid_x) / L.cell_w;
        int row = (my - L.grid_y) / L.cell_h;
        if (col >= 0 && col < 7 && row >= 0 && row < 6) {
            int first_wd = cal_weekday_safe(cal_view_year, cal_view_month, 1);
            int dim = cal_days_in_month_safe(cal_view_year, cal_view_month);
            int day = row * 7 + col - first_wd + 1;
            if (day >= 1 && day <= dim) {
                cal_sel_day = day;
                cal_sel_event = 0;
                cal_scroll = 0;
                if (!cal_adding) cal_set_summary_status();
                return 1;
            }
        }
    }

    /* Right pane agenda event rows */
    if (point_in_rect(mx, my, L.list_x, L.list_y, L.list_w, L.list_h)) {
        int row = (my - L.list_y) / L.row_h;
        int idx = cal_scroll + row;
        int count = cal_day_event_count(cal_view_year, cal_view_month, cal_sel_day);
        if (row >= 0 && row < L.visible_rows && idx >= 0 && idx < count) {
            cal_sel_event = idx;
            return 1;
        }
    }

    /* Right pane action buttons */
    if (point_in_rect(mx, my, L.btn1_x, L.act_y, L.btn1_w, L.act_h)) {
        if (cal_adding) cal_commit_add();
        else cal_start_add();
        return 1;
    }
    if (point_in_rect(mx, my, L.btn2_x, L.act_y, L.btn2_w, L.act_h)) {
        if (cal_adding) cal_cancel_add();
        else cal_delete_selected();
        return 1;
    }

    /* Inline input box focus click */
    if (cal_adding && point_in_rect(mx, my, L.input_x, L.input_y, L.input_w, L.input_h)) {
        return 1;
    }

    return 1;
}
