/* Extended shell commands, environment variables, aliases, text tools,
 * timing utilities, storage diagnostics, and Studio app launchers.
 * Included in kernel/kernel.c right before shell_dispatch(), and also
 * compiled by tests/test_shell.py under ASan/UBSan. */

static void shell_dispatch(int argc, char **argv);
static void shell_execute(char *line);

/* ------------------------------------------------------------------------- */
/* Environment variables (16 slots x 89 B = 1,424 B BSS)                     */
/* ------------------------------------------------------------------------- */

#define SHELL_ENV_MAX 16
#define SHELL_ENV_KEY_MAX 24
#define SHELL_ENV_VAL_MAX 64

struct ShellEnvVar {
    u8 used;
    char key[SHELL_ENV_KEY_MAX];
    char val[SHELL_ENV_VAL_MAX];
};

static struct ShellEnvVar shell_env[SHELL_ENV_MAX];

static int shell_str_eq(const char *a, const char *b)
{
    while (*a && *b) {
        if (*a != *b) return 0;
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int shell_bytes_eq(const u8 *a, const u8 *b, u32 len)
{
    for (u32 i = 0; i < len; i++) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

static int shell_is_key_start(char c)
{
    return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_';
}

static int shell_is_key_char(char c)
{
    return shell_is_key_start(c) || (c >= '0' && c <= '9');
}

static int shell_env_valid_key(const char *key)
{
    if (!key || !shell_is_key_start(key[0])) return 0;
    int len = 1;
    while (key[len]) {
        if (len >= SHELL_ENV_KEY_MAX - 1 || !shell_is_key_char(key[len])) return 0;
        len++;
    }
    return 1;
}

static const char *shell_env_get(const char *key)
{
    if (!key || !*key) return NULL;
    for (int i = 0; i < SHELL_ENV_MAX; i++) {
        if (shell_env[i].used && shell_str_eq(shell_env[i].key, key))
            return shell_env[i].val;
    }
    return NULL;
}

static int shell_env_set(const char *key, const char *val)
{
    if (!shell_env_valid_key(key) || !val) return 0;
    int free_slot = -1;
    for (int i = 0; i < SHELL_ENV_MAX; i++) {
        if (shell_env[i].used && shell_str_eq(shell_env[i].key, key)) {
            str_copy(shell_env[i].val, val, SHELL_ENV_VAL_MAX);
            return 1;
        }
        if (!shell_env[i].used && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return 0;
    shell_env[free_slot].used = 1;
    str_copy(shell_env[free_slot].key, key, SHELL_ENV_KEY_MAX);
    str_copy(shell_env[free_slot].val, val, SHELL_ENV_VAL_MAX);
    return 1;
}

static int shell_env_unset(const char *key)
{
    if (!key || !*key) return 0;
    for (int i = 0; i < SHELL_ENV_MAX; i++) {
        if (shell_env[i].used && shell_str_eq(shell_env[i].key, key)) {
            shell_env[i].used = 0;
            shell_env[i].key[0] = 0;
            shell_env[i].val[0] = 0;
            return 1;
        }
    }
    return 0;
}

/* Expand $KEY / ${KEY} outside single quotes ONLY when KEY is defined.
 * Undefined $KEY stays verbatim so literal $ in scripts/tests is untouched. */
static void shell_expand_vars(const char *in, char *out, int cap)
{
    if (cap <= 0) return;
    if (!in) { out[0] = 0; return; }
    int o = 0, i = 0;
    int quote = 0, escaped = 0;
    while (in[i] && o < cap - 1) {
        char c = in[i];
        if (escaped) {
            out[o++] = c;
            escaped = 0;
            i++;
            continue;
        }
        if (c == '\\' && quote != '\'') {
            out[o++] = c;
            escaped = 1;
            i++;
            continue;
        }
        if (c == '\'' || c == '"') {
            if (!quote) quote = c;
            else if (quote == c) quote = 0;
            out[o++] = c;
            i++;
            continue;
        }
        if (!quote && c == '#' && (i == 0 || in[i - 1] == ' ' || in[i - 1] == '\t' || in[i - 1] == ';')) {
            while (in[i] && o < cap - 1) out[o++] = in[i++];
            break;
        }
        if (c == '$' && quote != '\'') {
            if (in[i + 1] == '{') {
                int j = i + 2;
                char key[SHELL_ENV_KEY_MAX];
                int klen = 0, ok = 1;
                while (in[j] && in[j] != '}') {
                    if (klen >= SHELL_ENV_KEY_MAX - 1 || !shell_is_key_char(in[j])) ok = 0;
                    else key[klen++] = in[j];
                    j++;
                }
                if (ok && klen > 0 && in[j] == '}') {
                    key[klen] = 0;
                    const char *val = shell_env_get(key);
                    if (val) {
                        for (int v = 0; val[v] && o < cap - 1; v++) out[o++] = val[v];
                        i = j + 1;
                        continue;
                    }
                }
            } else if (shell_is_key_start(in[i + 1])) {
                int j = i + 1;
                char key[SHELL_ENV_KEY_MAX];
                int klen = 0, overflow = 0;
                while (shell_is_key_char(in[j])) {
                    if (klen < SHELL_ENV_KEY_MAX - 1) key[klen++] = in[j];
                    else overflow = 1;
                    j++;
                }
                if (!overflow && klen > 0) {
                    key[klen] = 0;
                    const char *val = shell_env_get(key);
                    if (val) {
                        for (int v = 0; val[v] && o < cap - 1; v++) out[o++] = val[v];
                        i = j;
                        continue;
                    }
                }
                while (i < j && o < cap - 1) out[o++] = in[i++];
                continue;
            }
        }
        out[o++] = c;
        i++;
    }
    out[o] = 0;
}

static void cmd_env(int argc, char **argv)
{
    (void)argv;
    if (argc != 1) {
        term_println("USAGE: ENV");
        return;
    }
    for (int i = 0; i < SHELL_ENV_MAX; i++) {
        if (!shell_env[i].used) continue;
        char line[SHELL_ENV_KEY_MAX + SHELL_ENV_VAL_MAX + 2];
        line[0] = 0;
        append_str(line, sizeof(line), shell_env[i].key);
        append_str(line, sizeof(line), "=");
        append_str(line, sizeof(line), shell_env[i].val);
        term_println(line);
    }
}

static void cmd_set(int argc, char **argv)
{
    if (argc == 1) {
        cmd_env(1, argv);
        return;
    }
    const char *eq = NULL;
    for (const char *p = argv[1]; *p; p++) {
        if (*p == '=') { eq = p; break; }
    }
    char key[SHELL_ENV_KEY_MAX];
    char val[SHELL_ENV_VAL_MAX];
    val[0] = 0;
    if (eq) {
        int klen = (int)(eq - argv[1]);
        if (klen <= 0 || klen >= SHELL_ENV_KEY_MAX) {
            term_println("ERROR: INVALID VARIABLE NAME");
            return;
        }
        k_memcpy(key, argv[1], (u32)klen);
        key[klen] = 0;
        str_copy(val, eq + 1, sizeof(val));
        for (int i = 2; i < argc; i++) {
            append_str(val, sizeof(val), " ");
            append_str(val, sizeof(val), argv[i]);
        }
    } else if (argc >= 3) {
        str_copy(key, argv[1], sizeof(key));
        shell_join(val, sizeof(val), argc, argv, 2);
    } else {
        term_println("USAGE: SET [KEY=VAL | KEY VAL]");
        return;
    }
    if (!shell_env_set(key, val)) {
        term_println("ERROR: INVALID VARIABLE OR ENV FULL");
    }
}

static void cmd_unset(int argc, char **argv)
{
    if (argc != 2) {
        term_println("USAGE: UNSET KEY");
        return;
    }
    if (!shell_env_unset(argv[1])) {
        term_println("NOT FOUND");
    }
}

/* ------------------------------------------------------------------------- */
/* Command aliases (12 slots x 81 B + 4 B depth = 976 B BSS)                 */
/* ------------------------------------------------------------------------- */

#define SHELL_ALIAS_MAX 12
#define SHELL_ALIAS_NAME_MAX 16
#define SHELL_ALIAS_VAL_MAX 64
#define SHELL_ALIAS_DEPTH_MAX 4

struct ShellAlias {
    u8 used;
    char name[SHELL_ALIAS_NAME_MAX];
    char value[SHELL_ALIAS_VAL_MAX];
};

static struct ShellAlias shell_aliases[SHELL_ALIAS_MAX];
static int shell_alias_depth;

static int shell_alias_valid_name(const char *name)
{
    if (!name || !*name) return 0;
    int len = 0;
    while (name[len]) {
        char c = name[len];
        if (len >= SHELL_ALIAS_NAME_MAX - 1) return 0;
        if (c <= 32 || c >= 127 || c == '=' || c == ';' || c == '>' ||
            c == '<' || c == '|' || c == '&' || c == '\'' || c == '"' || c == '\\')
            return 0;
        len++;
    }
    return 1;
}

static const char *shell_alias_lookup(const char *name)
{
    if (!name || !*name) return NULL;
    for (int i = 0; i < SHELL_ALIAS_MAX; i++) {
        if (shell_aliases[i].used && str_eq_ci(shell_aliases[i].name, name))
            return shell_aliases[i].value;
    }
    return NULL;
}

static int shell_alias_set(const char *name, const char *value)
{
    if (!shell_alias_valid_name(name) || !value || !*value) return 0;
    int free_slot = -1;
    for (int i = 0; i < SHELL_ALIAS_MAX; i++) {
        if (shell_aliases[i].used && str_eq_ci(shell_aliases[i].name, name)) {
            str_copy(shell_aliases[i].value, value, SHELL_ALIAS_VAL_MAX);
            return 1;
        }
        if (!shell_aliases[i].used && free_slot < 0) free_slot = i;
    }
    if (free_slot < 0) return 0;
    shell_aliases[free_slot].used = 1;
    str_copy(shell_aliases[free_slot].name, name, SHELL_ALIAS_NAME_MAX);
    str_copy(shell_aliases[free_slot].value, value, SHELL_ALIAS_VAL_MAX);
    return 1;
}

static int shell_alias_unset(const char *name)
{
    if (!name || !*name) return 0;
    for (int i = 0; i < SHELL_ALIAS_MAX; i++) {
        if (shell_aliases[i].used && str_eq_ci(shell_aliases[i].name, name)) {
            shell_aliases[i].used = 0;
            shell_aliases[i].name[0] = 0;
            shell_aliases[i].value[0] = 0;
            return 1;
        }
    }
    return 0;
}

static void cmd_alias(int argc, char **argv)
{
    if (argc == 1) {
        for (int i = 0; i < SHELL_ALIAS_MAX; i++) {
            if (!shell_aliases[i].used) continue;
            char line[SHELL_ALIAS_NAME_MAX + SHELL_ALIAS_VAL_MAX + 4];
            line[0] = 0;
            append_str(line, sizeof(line), shell_aliases[i].name);
            append_str(line, sizeof(line), "=");
            append_str(line, sizeof(line), shell_aliases[i].value);
            term_println(line);
        }
        return;
    }
    const char *eq = NULL;
    for (const char *p = argv[1]; *p; p++) {
        if (*p == '=') { eq = p; break; }
    }
    if (!eq && argc == 2) {
        const char *val = shell_alias_lookup(argv[1]);
        if (!val) {
            term_println("ALIAS NOT FOUND");
            return;
        }
        char line[SHELL_ALIAS_NAME_MAX + SHELL_ALIAS_VAL_MAX + 4];
        line[0] = 0;
        append_str(line, sizeof(line), argv[1]);
        append_str(line, sizeof(line), "=");
        append_str(line, sizeof(line), val);
        term_println(line);
        return;
    }
    char name[SHELL_ALIAS_NAME_MAX];
    char val[SHELL_ALIAS_VAL_MAX];
    val[0] = 0;
    if (eq) {
        int nlen = (int)(eq - argv[1]);
        if (nlen <= 0 || nlen >= SHELL_ALIAS_NAME_MAX) {
            term_println("ERROR: INVALID ALIAS NAME");
            return;
        }
        k_memcpy(name, argv[1], (u32)nlen);
        name[nlen] = 0;
        str_copy(val, eq + 1, sizeof(val));
        for (int i = 2; i < argc; i++) {
            append_str(val, sizeof(val), " ");
            append_str(val, sizeof(val), argv[i]);
        }
    } else {
        str_copy(name, argv[1], sizeof(name));
        shell_join(val, sizeof(val), argc, argv, 2);
    }
    if (!shell_alias_set(name, val)) {
        term_println("ERROR: INVALID ALIAS OR ALIAS TABLE FULL");
    }
}

static void cmd_unalias(int argc, char **argv)
{
    if (argc != 2) {
        term_println("USAGE: UNALIAS NAME");
        return;
    }
    if (!shell_alias_unset(argv[1])) {
        term_println("ALIAS NOT FOUND");
    }
}

static int shell_append_quoted_arg(char *dst, int cap, int *pos, const char *arg)
{
    int p = *pos;
    int needs_quote = (arg[0] == 0);
    for (const char *s = arg; *s; s++) {
        char c = *s;
        if (c == ' ' || c == '\t' || c == ';' || c == '>' || c == '<' ||
            c == '|' || c == '&' || c == '#' || c == '\'' || c == '"' ||
            c == '\\' || c == '$') {
            needs_quote = 1;
            break;
        }
    }
    if (!needs_quote) {
        for (const char *s = arg; *s; s++) {
            if (p >= cap - 1) return 0;
            dst[p++] = *s;
        }
        dst[p] = 0;
        *pos = p;
        return 1;
    }
    if (p >= cap - 1) return 0;
    dst[p++] = '\'';
    for (const char *s = arg; *s; s++) {
        if (*s == '\'') {
            if (p + 4 >= cap) return 0;
            dst[p++] = '\'';
            dst[p++] = '\\';
            dst[p++] = '\'';
            dst[p++] = '\'';
        } else {
            if (p >= cap - 1) return 0;
            dst[p++] = *s;
        }
    }
    if (p >= cap - 1) return 0;
    dst[p++] = '\'';
    dst[p] = 0;
    *pos = p;
    return 1;
}

static int shell_run_alias(int argc, char **argv)
{
    const char *expansion = shell_alias_lookup(argv[0]);
    if (!expansion) return 0;
    if (shell_alias_depth >= SHELL_ALIAS_DEPTH_MAX) {
        term_println("ERROR: ALIAS RECURSION LIMIT (4)");
        return 1;
    }
    char line[INPUT_MAX];
    int pos = 0;
    int elen = k_strlen(expansion);
    if (elen >= INPUT_MAX) {
        term_println("ERROR: ALIAS EXPANSION TOO LONG");
        return 1;
    }
    str_copy(line, expansion, sizeof(line));
    pos = elen;
    for (int i = 1; i < argc; i++) {
        if (pos >= INPUT_MAX - 1) {
            term_println("ERROR: ALIAS EXPANSION TOO LONG");
            return 1;
        }
        line[pos++] = ' ';
        line[pos] = 0;
        if (!shell_append_quoted_arg(line, INPUT_MAX, &pos, argv[i])) {
            term_println("ERROR: ALIAS EXPANSION TOO LONG");
            return 1;
        }
    }
    shell_alias_depth++;
    shell_execute(line);
    shell_alias_depth--;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Date & Calendar (via rtc.inc)                                             */
/* ------------------------------------------------------------------------- */

static void cmd_date(void)
{
    rtc_refresh();
    char dstr[16], tstr[16], line[64];
    rtc_format_date(dstr, sizeof(dstr), rtc_now.year, rtc_now.month, rtc_now.day);
    rtc_format_time(tstr, sizeof(tstr), rtc_now.hour, rtc_now.minute, rtc_now.second);
    line[0] = 0;
    append_str(line, sizeof(line), rtc_weekday_short(rtc_now.weekday));
    append_str(line, sizeof(line), " ");
    append_str(line, sizeof(line), dstr);
    append_str(line, sizeof(line), " ");
    append_str(line, sizeof(line), tstr);
    append_str(line, sizeof(line), " UTC");
    term_println(line);
}

static void cmd_cal(int argc, char **argv)
{
    rtc_refresh();
    u32 month = rtc_now.month;
    u32 year = rtc_now.year;
    if (argc == 2) {
        if (!shell_parse_count(argv[1], &month) || month < 1 || month > 12) {
            term_println("USAGE: CAL [MONTH 1-12] [YEAR]");
            return;
        }
    } else if (argc == 3) {
        if (!shell_parse_count(argv[1], &month) || month < 1 || month > 12 ||
            !shell_parse_count(argv[2], &year) || year < 1 || year > 9999) {
            term_println("USAGE: CAL [MONTH 1-12] [YEAR]");
            return;
        }
    } else if (argc > 3) {
        term_println("USAGE: CAL [MONTH 1-12] [YEAR]");
        return;
    }

    const char *mname = rtc_month_name((int)month);
    char title[32];
    title[0] = 0;
    append_str(title, sizeof(title), mname);
    append_str(title, sizeof(title), " ");
    append_u32(title, sizeof(title), year);

    char hdr[32];
    int tlen = k_strlen(title);
    int pad = tlen < 20 ? (20 - tlen) / 2 : 0;
    int hi = 0;
    for (int i = 0; i < pad && hi < (int)sizeof(hdr) - 1; i++) hdr[hi++] = ' ';
    hdr[hi] = 0;
    append_str(hdr, sizeof(hdr), title);
    term_println(hdr);
    term_println("Su Mo Tu We Th Fr Sa");

    int first_wd = rtc_weekday((int)year, (int)month, 1);
    if (first_wd < 0 || first_wd > 6) first_wd = 0;
    int dim = rtc_days_in_month((int)year, (int)month);
    if (dim < 28 || dim > 31) dim = 30;

    char row[32];
    int col = 0, p = 0;
    for (int i = 0; i < first_wd; i++) {
        row[p++] = ' ';
        row[p++] = ' ';
        row[p++] = ' ';
        col++;
    }
    for (int d = 1; d <= dim; d++) {
        int is_today = (year == (u32)rtc_now.year &&
                        month == (u32)rtc_now.month &&
                        d == (int)rtc_now.day);
        if (d < 10) {
            row[p++] = ' ';
            row[p++] = (char)('0' + d);
        } else {
            row[p++] = (char)('0' + d / 10);
            row[p++] = (char)('0' + d % 10);
        }
        if (col == 6) {
            if (is_today) row[p++] = '*';
            row[p] = 0;
            term_println(row);
            p = 0;
            col = 0;
        } else {
            row[p++] = is_today ? '*' : ' ';
            col++;
        }
    }
    if (col > 0) {
        if (p > 0 && row[p - 1] == ' ') p--;
        row[p] = 0;
        term_println(row);
    }
}

/* ------------------------------------------------------------------------- */
/* Text Processing Tools: sort, uniq, diff, nl, tr, rev, cut                 */
/* ------------------------------------------------------------------------- */

static void shell_parse_leading_num(const u8 *s, u32 len, int *neg_out, u32 *mag_out)
{
    u32 i = 0;
    while (i < len && (s[i] == ' ' || s[i] == '\t')) i++;
    int neg = 0;
    if (i < len && (s[i] == '-' || s[i] == '+')) {
        neg = (s[i] == '-');
        i++;
    }
    u32 mag = 0;
    u32 limit = neg ? 2147483648u : 2147483647u;
    while (i < len && s[i] >= '0' && s[i] <= '9') {
        u32 d = (u32)(s[i] - '0');
        if (mag > limit / 10u || (mag == limit / 10u && d > limit % 10u)) {
            mag = limit;
            break;
        }
        mag = mag * 10u + d;
        i++;
    }
    if (mag == 0) neg = 0;
    *neg_out = neg;
    *mag_out = mag;
}

static int shell_sort_cmp(u16 off_a, u16 len_a, u16 off_b, u16 len_b, int numeric, int reverse)
{
    const u8 *a = file_buf + off_a;
    const u8 *b = file_buf + off_b;
    int cmp = 0;
    if (numeric) {
        int neg_a, neg_b;
        u32 mag_a, mag_b;
        shell_parse_leading_num(a, len_a, &neg_a, &mag_a);
        shell_parse_leading_num(b, len_b, &neg_b, &mag_b);
        if (neg_a != neg_b) {
            cmp = neg_a ? -1 : 1;
        } else if (mag_a != mag_b) {
            if (!neg_a) cmp = mag_a < mag_b ? -1 : 1;
            else cmp = mag_a > mag_b ? -1 : 1;
        }
    }
    if (cmp == 0) {
        u32 n = len_a < len_b ? len_a : len_b;
        for (u32 i = 0; i < n; i++) {
            if (a[i] != b[i]) {
                cmp = a[i] < b[i] ? -1 : 1;
                break;
            }
        }
        if (cmp == 0 && len_a != len_b) {
            cmp = len_a < len_b ? -1 : 1;
        }
    }
    return reverse ? -cmp : cmp;
}

static void cmd_sort(int argc, char **argv)
{
    int reverse = 0, numeric = 0, unique = 0;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && argv[i][1] != 0) {
            for (const char *f = argv[i] + 1; *f; f++) {
                char c = upper_char(*f);
                if (c == 'R') reverse = 1;
                else if (c == 'N') numeric = 1;
                else if (c == 'U') unique = 1;
                else {
                    term_println("USAGE: SORT [-R] [-N] [-U] FILE");
                    return;
                }
            }
        } else if (!path) {
            path = argv[i];
        } else {
            term_println("USAGE: SORT [-R] [-N] [-U] FILE");
            return;
        }
    }
    if (!path) {
        term_println("USAGE: SORT [-R] [-N] [-U] FILE");
        return;
    }
    u32 size;
    if (!shell_read(path, &size) || size == 0) return;

    /* Handle the lone case where a full 64 KiB file has no newlines at all. */
    if (size == FS_FILE_MAX) {
        u32 k = 0;
        while (k < size && file_buf[k] != '\n') k++;
        if (k == size) {
            shell_print_bytes(file_buf, size);
            term_putc('\n');
            return;
        }
    }

    u16 line_off[1024];
    u16 line_len[1024];
    int nlines = 0;
    u32 pos = 0;
    while (pos < size && nlines < 1024) {
        u32 start = pos;
        while (pos < size && file_buf[pos] != '\n') pos++;
        line_off[nlines] = (u16)start;
        line_len[nlines] = (u16)(pos - start);
        nlines++;
        if (pos < size && file_buf[pos] == '\n') pos++;
    }

    /* Shellsort (iterative, O(n log^2 n), zero recursion). */
    for (int gap = nlines / 2; gap > 0; gap /= 2) {
        for (int i = gap; i < nlines; i++) {
            u16 off = line_off[i];
            u16 len = line_len[i];
            int j = i;
            while (j >= gap &&
                   shell_sort_cmp(line_off[j - gap], line_len[j - gap], off, len, numeric, reverse) > 0) {
                line_off[j] = line_off[j - gap];
                line_len[j] = line_len[j - gap];
                j -= gap;
            }
            line_off[j] = off;
            line_len[j] = len;
        }
    }

    for (int i = 0; i < nlines; i++) {
        if (unique && i > 0 && line_len[i] == line_len[i - 1] &&
            shell_bytes_eq(file_buf + line_off[i], file_buf + line_off[i - 1], line_len[i])) {
            continue;
        }
        shell_print_bytes(file_buf + line_off[i], line_len[i]);
        term_putc('\n');
    }
}

static void shell_print_padded_u32(u32 val, int width, const char *suffix)
{
    char digits[12];
    int n = 0;
    if (val == 0) {
        digits[n++] = '0';
    } else {
        while (val && n < 11) {
            digits[n++] = (char)('0' + (val % 10u));
            val /= 10u;
        }
    }
    for (int i = n; i < width; i++) term_putc(' ');
    while (n > 0) term_putc(digits[--n]);
    term_print(suffix);
}

static void cmd_uniq(int argc, char **argv)
{
    int show_count = 0;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (str_eq_ci(argv[i], "-c")) {
            show_count = 1;
        } else if (!path && argv[i][0] != '-') {
            path = argv[i];
        } else {
            term_println("USAGE: UNIQ [-C] FILE");
            return;
        }
    }
    if (!path) {
        term_println("USAGE: UNIQ [-C] FILE");
        return;
    }
    u32 size;
    if (!shell_read(path, &size) || size == 0) return;

    u32 prev_off = 0, prev_len = 0, count = 0;
    int has_prev = 0;
    u32 pos = 0;
    while (pos < size) {
        u32 start = pos;
        while (pos < size && file_buf[pos] != '\n') pos++;
        u32 len = pos - start;
        if (pos < size && file_buf[pos] == '\n') pos++;

        if (has_prev && len == prev_len && shell_bytes_eq(file_buf + start, file_buf + prev_off, len)) {
            count++;
        } else {
            if (has_prev) {
                if (show_count) shell_print_padded_u32(count, 4, " ");
                shell_print_bytes(file_buf + prev_off, prev_len);
                term_putc('\n');
            }
            prev_off = start;
            prev_len = len;
            count = 1;
            has_prev = 1;
        }
    }
    if (has_prev) {
        if (show_count) shell_print_padded_u32(count, 4, " ");
        shell_print_bytes(file_buf + prev_off, prev_len);
        term_putc('\n');
    }
}

struct DiffReader {
    u32 start_lba;
    u32 size;
    u32 pos;
    u32 cached_sec;
    int has_cache;
    int io_error;
    u8 sec[512];
};

static int diff_getc(struct DiffReader *r)
{
    if (r->pos >= r->size || r->io_error) return -1;
    u32 s = r->pos / 512u;
    u32 off = r->pos % 512u;
    if (!r->has_cache || r->cached_sec != s) {
        if (!ata_read_sector(r->start_lba + s, r->sec)) {
            r->io_error = 1;
            return -1;
        }
        r->cached_sec = s;
        r->has_cache = 1;
    }
    r->pos++;
    return (int)r->sec[off];
}

static int diff_read_line(struct DiffReader *r, u8 *buf, u32 cap,
                          u32 *stored_out, u32 *true_len_out, u32 *hash_out)
{
    if (r->pos >= r->size || r->io_error) return 0;
    u32 stored = 0, total = 0, hash = 2166136261u;
    for (;;) {
        int ch = diff_getc(r);
        if (ch < 0 || ch == '\n') break;
        u8 b = (u8)ch;
        hash ^= b;
        hash *= 16777619u;
        if (stored < cap) buf[stored++] = b;
        total++;
    }
    *stored_out = stored;
    *true_len_out = total;
    *hash_out = hash;
    return !r->io_error;
}

static void cmd_diff(int argc, char **argv)
{
    if (argc != 3) {
        term_println("USAGE: DIFF FILE1 FILE2");
        return;
    }
    int node1 = fs_resolve(argv[1]);
    int node2 = fs_resolve(argv[2]);
    if (!fs_is_file(node1) || !fs_is_file(node2)) {
        term_println("ERROR: FILE NOT FOUND OR UNREADABLE");
        return;
    }
    u32 size1 = 0;
    if (!fs_read_node(node1, file_buf, FS_FILE_MAX, &size1)) {
        term_println("ERROR: FILE NOT FOUND OR UNREADABLE");
        return;
    }
    file_buf[size1] = 0;

    struct DiffReader r;
    k_memset(&r, 0, sizeof(r));
    r.start_lba = fs_dir[node2].start_lba;
    r.size = fs_dir[node2].size;

    u8 line2[256];
    u32 pos1 = 0, line_no = 0, diffs = 0;
    while (pos1 < size1 || r.pos < r.size) {
        line_no++;
        int has1 = 0, has2 = 0;
        u32 off1 = 0, len1 = 0, hash1 = 2166136261u;
        if (pos1 < size1) {
            has1 = 1;
            off1 = pos1;
            while (pos1 < size1 && file_buf[pos1] != '\n') {
                hash1 ^= file_buf[pos1];
                hash1 *= 16777619u;
                pos1++;
            }
            len1 = pos1 - off1;
            if (pos1 < size1 && file_buf[pos1] == '\n') pos1++;
        }
        u32 stored2 = 0, len2 = 0, hash2 = 2166136261u;
        if (r.pos < r.size) {
            has2 = diff_read_line(&r, line2, sizeof(line2), &stored2, &len2, &hash2);
            if (r.io_error) {
                term_println("ERROR: FILE READ FAILED");
                return;
            }
        }
        u32 cmp_len = len1 < sizeof(line2) ? len1 : (u32)sizeof(line2);
        int same = (has1 && has2 && len1 == len2 && hash1 == hash2 &&
                    shell_bytes_eq(file_buf + off1, line2, cmp_len));
        if (!same) {
            diffs++;
            if (has1) {
                shell_print_padded_u32(line_no, 0, ": - ");
                shell_print_bytes(file_buf + off1, len1);
                term_putc('\n');
            }
            if (has2) {
                shell_print_padded_u32(line_no, 0, ": + ");
                shell_print_bytes(line2, stored2);
                if (len2 > stored2) term_print("...");
                term_putc('\n');
            }
        }
    }
    if (diffs == 0) {
        if (size1 != r.size) {
            term_println("FILES DIFFER IN TRAILING NEWLINE");
        } else {
            term_println("FILES ARE IDENTICAL");
        }
    }
}

static void cmd_nl(int argc, char **argv)
{
    if (argc != 2) {
        term_println("USAGE: NL FILE");
        return;
    }
    u32 size;
    if (!shell_read(argv[1], &size) || size == 0) return;
    u32 pos = 0, line_no = 1;
    while (pos < size) {
        u32 start = pos;
        while (pos < size && file_buf[pos] != '\n') pos++;
        shell_print_padded_u32(line_no++, 4, "  ");
        shell_print_bytes(file_buf + start, pos - start);
        term_putc('\n');
        if (pos < size && file_buf[pos] == '\n') pos++;
    }
}

static u32 shell_expand_tr_set(const char *spec, u8 *out, u32 cap)
{
    u32 n = 0;
    for (int i = 0; spec[i] && n < cap; i++) {
        if (spec[i + 1] == '-' && spec[i + 2] != 0 && (u8)spec[i] <= (u8)spec[i + 2]) {
            u32 lo = (u8)spec[i];
            u32 hi = (u8)spec[i + 2];
            for (u32 c = lo; c <= hi && n < cap; c++) out[n++] = (u8)c;
            i += 2;
        } else {
            out[n++] = (u8)spec[i];
        }
    }
    return n;
}

static void cmd_tr(int argc, char **argv)
{
    if (argc != 4 || !argv[1][0] || !argv[2][0]) {
        term_println("USAGE: TR SET1 SET2 FILE");
        return;
    }
    u8 set1[256], set2[256], map[256];
    u32 len1 = shell_expand_tr_set(argv[1], set1, sizeof(set1));
    u32 len2 = shell_expand_tr_set(argv[2], set2, sizeof(set2));
    if (!len1 || !len2) {
        term_println("USAGE: TR SET1 SET2 FILE");
        return;
    }
    for (u32 i = 0; i < 256; i++) map[i] = (u8)i;
    for (u32 i = 0; i < len1; i++) {
        map[set1[i]] = set2[i < len2 ? i : len2 - 1];
    }
    u32 size;
    if (!shell_read(argv[3], &size)) return;
    for (u32 i = 0; i < size; i++) {
        term_putc((char)map[file_buf[i]]);
    }
}

static void cmd_rev(int argc, char **argv)
{
    if (argc != 2) {
        term_println("USAGE: REV FILE");
        return;
    }
    u32 size;
    if (!shell_read(argv[1], &size)) return;
    u32 pos = 0;
    while (pos < size) {
        u32 start = pos;
        while (pos < size && file_buf[pos] != '\n') pos++;
        u32 i = pos;
        while (i > start) {
            i--;
            term_putc((char)file_buf[i]);
        }
        if (pos < size && file_buf[pos] == '\n') {
            term_putc('\n');
            pos++;
        }
    }
}

static void cmd_cut(int argc, char **argv)
{
    char delim = '\t';
    u32 field = 0;
    int has_field = 0;
    const char *path = NULL;
    for (int i = 1; i < argc; i++) {
        if (argv[i][0] == '-' && upper_char(argv[i][1]) == 'D') {
            const char *d = argv[i][2] ? argv[i] + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (!d || !d[0] || d[1] != 0) {
                term_println("USAGE: CUT -D DELIM -F FIELD FILE");
                return;
            }
            delim = d[0];
        } else if (argv[i][0] == '-' && upper_char(argv[i][1]) == 'F') {
            const char *f = argv[i][2] ? argv[i] + 2 : (i + 1 < argc ? argv[++i] : NULL);
            if (!f || !shell_parse_count(f, &field) || field == 0) {
                term_println("USAGE: CUT -D DELIM -F FIELD FILE");
                return;
            }
            has_field = 1;
        } else if (!path && argv[i][0] != '-') {
            path = argv[i];
        } else {
            term_println("USAGE: CUT -D DELIM -F FIELD FILE");
            return;
        }
    }
    if (!has_field || !path) {
        term_println("USAGE: CUT -D DELIM -F FIELD FILE");
        return;
    }
    u32 size;
    if (!shell_read(path, &size) || size == 0) return;

    u32 pos = 0;
    while (pos < size) {
        u32 start = pos;
        while (pos < size && file_buf[pos] != '\n') pos++;
        u32 end = pos;
        if (pos < size && file_buf[pos] == '\n') pos++;

        u32 cur = 1, fstart = start;
        for (u32 p = start; p <= end; p++) {
            if (p == end || (char)file_buf[p] == delim) {
                if (cur == field) {
                    shell_print_bytes(file_buf + fstart, p - fstart);
                    break;
                }
                cur++;
                fstart = p + 1;
            }
        }
        term_putc('\n');
    }
}

/* ------------------------------------------------------------------------- */
/* Utilities, Timing, Search & Calculator                                    */
/* ------------------------------------------------------------------------- */

static const char *const shell_extra_commands[] = {
    "date", "cal", "calc", "sort", "uniq", "diff", "nl", "tr", "rev", "cut",
    "env", "set", "unset", "alias", "unalias", "time", "sleep", "which",
    "crc32", "fsck", "appfsck", "diskinfo", "fsmanifest",
    "diag", "dmesg", "notify", "a11y", "search", "spotlight",
    "calendar", "draw", "paint", "clock", "timer", "tasks", "todo", "utils", "convert"
};

static const char *const shell_base_commands[] = {
    "help", "clear", "pwd", "cd", "ls", "tree", "stat", "nodes", "df", "du", "find",
    "cat", "touch", "write", "append", "cp", "mv", "rm", "mkdir", "rmdir", "echo", "grep",
    "wc", "head", "tail", "hexdump", "uname", "uptime", "free", "video", "perf", "refresh",
    "bench", "sync", "programs", "run", "stop", "cc", "codex", "readback", "whoami", "lock",
    "adduser", "helpapp", "history", "source", ".", "sound", "browser", "net", "snap",
    "tile", "cascade", "doom", "gui", "apps", "files", "settings", "system", "about",
    "edit", "saveas", "screenshot", "analyze", "jobcheck", "open", "format", "hostclip",
    "reboot", "shutdown", "display"
};

static void cmd_time(int argc, char **argv)
{
    if (argc < 2) {
        term_println("USAGE: TIME CMD [ARGS...]");
        return;
    }
    u32 t0 = platform_ticks_ms();
    shell_dispatch(argc - 1, argv + 1);
    u32 elapsed = platform_ticks_ms() - t0;
    shell_number("ELAPSED MS: ", elapsed, "");
}

static void cmd_sleep(int argc, char **argv)
{
    u32 ms = 0;
    if (argc != 2 || !shell_parse_count(argv[1], &ms) || ms > 5000u) {
        term_println("USAGE: SLEEP MS (0-5000)");
        return;
    }
#if !__STDC_HOSTED__
    if (ms > 0) {
        u32 start = platform_ticks_ms();
        while ((u32)(platform_ticks_ms() - start) < ms) {
            __asm__ volatile ("hlt");
        }
    }
#else
    (void)ms;
#endif
}

static void cmd_which(int argc, char **argv)
{
    if (argc != 2) {
        term_println("USAGE: WHICH CMD");
        return;
    }
    const char *name = argv[1];
    const char *al = shell_alias_lookup(name);
    if (al) {
        char line[SHELL_ALIAS_NAME_MAX + SHELL_ALIAS_VAL_MAX + 24];
        line[0] = 0;
        append_str(line, sizeof(line), name);
        append_str(line, sizeof(line), ": alias '");
        append_str(line, sizeof(line), al);
        append_str(line, sizeof(line), "'");
        term_println(line);
        return;
    }
    for (u32 i = 0; i < sizeof(shell_base_commands) / sizeof(shell_base_commands[0]); i++) {
        if (str_eq_ci(name, shell_base_commands[i])) {
            char line[64];
            line[0] = 0;
            append_str(line, sizeof(line), name);
            append_str(line, sizeof(line), ": shell built-in");
            term_println(line);
            return;
        }
    }
    for (u32 i = 0; i < sizeof(shell_extra_commands) / sizeof(shell_extra_commands[0]); i++) {
        if (str_eq_ci(name, shell_extra_commands[i])) {
            char line[64];
            line[0] = 0;
            append_str(line, sizeof(line), name);
            append_str(line, sizeof(line), ": shell built-in");
            term_println(line);
            return;
        }
    }
    char path[APPFS_PATH];
    if (name[0] == '/') {
        str_copy(path, name, sizeof(path));
    } else {
        str_copy(path, "/bin/", sizeof(path));
        append_str(path, sizeof(path), name);
    }
    AppFile app;
    if (appfs_open(path, &app)) {
        term_println(path);
        return;
    }
    /* Retry lowercase in /bin/ for case-insensitive command entry. */
    if (name[0] != '/') {
        char lower[APPFS_PATH];
        str_copy(lower, "/bin/", sizeof(lower));
        int p = k_strlen(lower);
        for (int i = 0; name[i] && p < (int)sizeof(lower) - 1; i++) {
            char c = name[i];
            lower[p++] = (c >= 'A' && c <= 'Z') ? (char)(c + 32) : c;
        }
        lower[p] = 0;
        if (appfs_open(lower, &app)) {
            term_println(lower);
            return;
        }
    }
    term_print("NOT FOUND: ");
    term_println(name);
}

#if __STDC_HOSTED__
struct ShellCalcParser {
    const char *p;
    int err;
};

static void shell_calc_skip_ws(struct ShellCalcParser *cp)
{
    while (*cp->p == ' ' || *cp->p == '\t') cp->p++;
}

static long long shell_calc_parse_expr(struct ShellCalcParser *cp);

static long long shell_calc_parse_factor(struct ShellCalcParser *cp)
{
    shell_calc_skip_ws(cp);
    if (*cp->p == '+') {
        cp->p++;
        return shell_calc_parse_factor(cp);
    }
    if (*cp->p == '-') {
        cp->p++;
        return -shell_calc_parse_factor(cp);
    }
    if (*cp->p == '(') {
        cp->p++;
        long long v = shell_calc_parse_expr(cp);
        shell_calc_skip_ws(cp);
        if (*cp->p != ')') { cp->err = 1; return 0; }
        cp->p++;
        return v;
    }
    if (*cp->p < '0' || *cp->p > '9') {
        cp->err = 1;
        return 0;
    }
    long long v = 0;
    while (*cp->p >= '0' && *cp->p <= '9') {
        if (v > 214748364LL) { cp->err = 3; return 0; }
        v = v * 10 + (*cp->p++ - '0');
    }
    return v;
}

static long long shell_calc_parse_term(struct ShellCalcParser *cp)
{
    long long lhs = shell_calc_parse_factor(cp);
    while (!cp->err) {
        shell_calc_skip_ws(cp);
        char op = *cp->p;
        if (op != '*' && op != '/' && op != '%') break;
        cp->p++;
        long long rhs = shell_calc_parse_factor(cp);
        if (cp->err) break;
        if ((op == '/' || op == '%') && rhs == 0) { cp->err = 2; return 0; }
        if (op == '*') lhs *= rhs;
        else if (op == '/') lhs /= rhs;
        else lhs %= rhs;
        if (lhs > 2147483647LL || lhs < -2147483648LL) { cp->err = 3; return 0; }
    }
    return lhs;
}

static long long shell_calc_parse_expr(struct ShellCalcParser *cp)
{
    long long lhs = shell_calc_parse_term(cp);
    while (!cp->err) {
        shell_calc_skip_ws(cp);
        char op = *cp->p;
        if (op != '+' && op != '-') break;
        cp->p++;
        long long rhs = shell_calc_parse_term(cp);
        if (cp->err) break;
        lhs = (op == '+') ? (lhs + rhs) : (lhs - rhs);
        if (lhs > 2147483647LL || lhs < -2147483648LL) { cp->err = 3; return 0; }
    }
    return lhs;
}

static void shell_calc_hosted(const char *expr)
{
    struct ShellCalcParser cp;
    cp.p = expr;
    cp.err = 0;
    long long val = shell_calc_parse_expr(&cp);
    shell_calc_skip_ws(&cp);
    if (!cp.err && *cp.p != 0) cp.err = 1;
    if (cp.err == 2) { term_println("ERROR: DIVISION BY ZERO"); return; }
    if (cp.err == 3) { term_println("ERROR: OVERFLOW"); return; }
    if (cp.err) { term_println("ERROR: INVALID EXPRESSION"); return; }
    char out[32];
    out[0] = 0;
    u32 mag;
    if (val < 0) {
        append_str(out, sizeof(out), "-");
        mag = (u32)(-(val + 1)) + 1u;
    } else {
        mag = (u32)val;
    }
    append_u32(out, sizeof(out), mag);
    term_println(out);
}

static void shell_search_hosted(const char *query)
{
    int hits = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used) continue;
        char full[256];
        fs_path_for_node(i, full, sizeof(full));
        if (shell_contains(fs_dir[i].name, (u32)k_strlen(fs_dir[i].name), query, 1)) {
            term_print(fs_is_dir(i) ? "DIR  " : "FILE ");
            term_println(full);
            hits++;
        }
        if (fs_is_file(i)) {
            u32 size = 0;
            if (!fs_read_node(i, file_buf, FS_FILE_MAX, &size)) continue;
            u32 pos = 0, line_no = 0;
            int file_hits = 0;
            while (pos < size && file_hits < 5) {
                line_no++;
                u32 start = pos;
                while (pos < size && file_buf[pos] != '\n') pos++;
                u32 len = pos - start;
                if (shell_contains((const char *)file_buf + start, len, query, 1)) {
                    term_print(full);
                    term_putc(':');
                    shell_print_padded_u32(line_no, 0, ": ");
                    shell_print_bytes(file_buf + start, len > 120 ? 120 : len);
                    term_putc('\n');
                    hits++;
                    file_hits++;
                }
                if (pos < size && file_buf[pos] == '\n') pos++;
            }
        }
    }
    if (!hits) term_println("NO MATCHES");
}
#endif

static void cmd_calc(int argc, char **argv)
{
    if (argc == 1) {
#if !__STDC_HOSTED__
        studio_open(STUDIO_CALC);
#else
        term_println("USAGE: CALC EXPR");
#endif
        return;
    }
    char expr[INPUT_MAX];
    shell_join(expr, sizeof(expr), argc, argv, 1);
#if !__STDC_HOSTED__
    char out[64];
    out[0] = 0;
    calc_eval_str(expr, out, sizeof(out));
    term_println(out[0] ? out : "ERROR");
#else
    shell_calc_hosted(expr);
#endif
}

static void cmd_search(int argc, char **argv)
{
    if (argc == 1 || (argc == 2 && str_eq_ci(argv[1], "-g"))) {
#if !__STDC_HOSTED__
        studio_open(STUDIO_SEARCH);
#else
        term_println("USAGE: SEARCH QUERY");
#endif
        return;
    }
    char query[INPUT_MAX];
    shell_join(query, sizeof(query), argc, argv, 1);
#if !__STDC_HOSTED__
    search_run_cli(query);
#else
    shell_search_hosted(query);
#endif
}

/* ------------------------------------------------------------------------- */
/* Extended shell dispatcher (returns 1 if handled, 0 if unknown)            */
/* ------------------------------------------------------------------------- */

static int shell_dispatch_extra(int argc, char **argv)
{
    if (argc < 1 || !argv[0] || !argv[0][0]) return 0;

    if (str_eq_ci(argv[0], "date")) {
        cmd_date();
        return 1;
    }
    if (str_eq_ci(argv[0], "cal")) {
        cmd_cal(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "calc")) {
        cmd_calc(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "sort")) {
        cmd_sort(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "uniq")) {
        cmd_uniq(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "diff")) {
        cmd_diff(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "nl")) {
        cmd_nl(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "tr")) {
        cmd_tr(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "rev")) {
        cmd_rev(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "cut")) {
        cmd_cut(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "env")) {
        cmd_env(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "set")) {
        cmd_set(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "unset")) {
        cmd_unset(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "alias")) {
        cmd_alias(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "unalias")) {
        cmd_unalias(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "time")) {
        cmd_time(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "sleep")) {
        cmd_sleep(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "which")) {
        cmd_which(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "crc32")) {
        cmd_crc32(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "fsck")) {
        cmd_fsck(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "appfsck")) {
        cmd_appfsck();
        return 1;
    }
    if (str_eq_ci(argv[0], "diskinfo")) {
        cmd_diskinfo();
        return 1;
    }
    if (str_eq_ci(argv[0], "fsmanifest")) {
        cmd_fsmanifest(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "search") || str_eq_ci(argv[0], "spotlight")) {
        cmd_search(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "calendar")) {
#if !__STDC_HOSTED__
        studio_open(STUDIO_CALENDAR);
#else
        term_println("CALENDAR GUI UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
    if (str_eq_ci(argv[0], "draw") || str_eq_ci(argv[0], "paint")) {
#if !__STDC_HOSTED__
        studio_open(STUDIO_DRAW);
#else
        term_println("DRAW GUI UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
    if (str_eq_ci(argv[0], "clock") || str_eq_ci(argv[0], "timer")) {
#if !__STDC_HOSTED__
        studio_open(STUDIO_CLOCK);
#else
        term_println("CLOCK GUI UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
    if (str_eq_ci(argv[0], "tasks") || str_eq_ci(argv[0], "todo")) {
#if !__STDC_HOSTED__
        studio_open(STUDIO_TASKS);
#else
        term_println("TASKS GUI UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
    if (str_eq_ci(argv[0], "utils") || str_eq_ci(argv[0], "convert")) {
#if !__STDC_HOSTED__
        studio_open(STUDIO_UTIL);
#else
        term_println("UTILS GUI UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
    if (str_eq_ci(argv[0], "diag")) {
#if !__STDC_HOSTED__
        cmd_diag(argc, argv);
#else
        term_println("DIAG UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
    if (str_eq_ci(argv[0], "dmesg")) {
#if !__STDC_HOSTED__
        cmd_dmesg();
#else
        term_println("DMESG UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
    if (str_eq_ci(argv[0], "notify")) {
#if !__STDC_HOSTED__
        notify_cmd(argc, argv);
#else
        term_println("NOTIFY UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
    if (str_eq_ci(argv[0], "a11y")) {
#if !__STDC_HOSTED__
        a11y_cmd(argc, argv);
#else
        term_println("A11Y UNAVAILABLE IN HEADLESS TEST");
#endif
        return 1;
    }
#if !__STDC_HOSTED__
    if (str_eq_ci(argv[0], "log")) {
        klog_shell_cmd(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "telemetry")) {
        telemetry_shell_cmd(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "debug")) {
        debug_shell_cmd(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "theme")) {
        theme_shell_cmd(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "font")) {
        font_shell_cmd(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "wallpaper")) {
        wallpaper_shell_cmd(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "mixer")) {
        mixer_shell_cmd(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "vpkg")) {
        vpkg_shell_cmd(argc, argv);
        return 1;
    }
    if (str_eq_ci(argv[0], "sshd")) {
        cmd_sshd(argc, argv);
        return 1;
    }
#ifdef SNAP_SLOTS
    if (str_eq_ci(argv[0], "snapshot") || str_eq_ci(argv[0], "sysupdate")) {
        if (str_eq_ci(argv[0], "snapshot")) snapshot_shell_cmd(argc, argv);
        else sysupdate_shell_cmd(argc, argv);
        return 1;
    }
#endif
#ifdef INSTALLER_MAX_DRIVES
    if (str_eq_ci(argv[0], "install")) {
        installer_shell_cmd(argc, argv);
        return 1;
    }
#endif
#endif
    if (shell_run_alias(argc, argv)) {
        return 1;
    }
    return 0;
}
