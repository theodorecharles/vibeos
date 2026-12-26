/* =====================================================================
 * VibeOS Local Instant Search (Spotlight)
 * Searches Desktop Apps, VibeFS filenames/paths, VibeFS full-text lines,
 * and AppFS /bin executables with live filtering, scope pills, and CLI.
 * ===================================================================== */

#define SEARCH_MAX_RESULTS 48
#define SEARCH_ROW_H 34

enum SearchKind { SRCH_APP = 0, SRCH_DIR, SRCH_FILE, SRCH_TEXT, SRCH_BIN };

struct SearchResult {
    u8 kind;
    int ref;
    int line;
    char title[44];
    char detail[84];
};

static struct SearchResult search_results[SEARCH_MAX_RESULTS];
static int search_count, search_sel, search_scroll, search_scope;
static char search_query[64];
static char search_status[64];
static int search_cursor, search_ready, search_vis_rows, search_follow_sel;

static int search_starts_with(const char *s, const char *prefix)
{
    if (!s || !prefix) return 0;
    while (*prefix) {
        if (*s++ != *prefix++) return 0;
    }
    return 1;
}

static int search_ci_find(const char *hay, int hay_len, const char *needle)
{
    if (!hay || !needle) return -1;
    if (hay_len < 0) hay_len = k_strlen(hay);
    int nlen = k_strlen(needle);
    if (nlen == 0) return 0;
    if (nlen > hay_len) return -1;
    char first = upper_char(needle[0]);
    int limit = hay_len - nlen;
    for (int i = 0; i <= limit; i++) {
        if (upper_char(hay[i]) != first) continue;
        int j = 1;
        while (j < nlen && upper_char(hay[i + j]) == upper_char(needle[j])) j++;
        if (j == nlen) return i;
    }
    return -1;
}

static int search_add(u8 kind, int ref, int line, const char *title, const char *detail)
{
    if (search_count >= SEARCH_MAX_RESULTS) return 0;
    struct SearchResult *r = &search_results[search_count++];
    r->kind = kind;
    r->ref = ref;
    r->line = line;
    str_copy(r->title, title ? title : "", (int)sizeof(r->title));
    str_copy(r->detail, detail ? detail : "", (int)sizeof(r->detail));
    return 1;
}

static void search_add_fs_node(int node)
{
    if (node <= FS_ROOT || node >= FS_MAX_NODES || !fs_dir[node].used) return;
    char path[128];
    char detail[84];
    fs_path_for_node(node, path, (int)sizeof(path));
    str_copy(detail, path, (int)sizeof(detail));
    if (fs_is_dir(node)) {
        append_str(detail, (int)sizeof(detail), " / Folder");
        search_add(SRCH_DIR, node, 0, fs_dir[node].name, detail);
    } else if (fs_is_file(node)) {
        append_str(detail, (int)sizeof(detail), " / ");
        append_u32(detail, (int)sizeof(detail), fs_dir[node].size);
        append_str(detail, (int)sizeof(detail), " B");
        search_add(SRCH_FILE, node, 0, fs_dir[node].name, detail);
    }
}

static void search_add_appfs_item(unsigned idx, const AppFile *app)
{
    char detail[84];
    if (search_starts_with(app->path, "/bin/")) {
        str_copy(detail, "ELF64 binary / ", (int)sizeof(detail));
    } else {
        str_copy(detail, "AppFS file / ", (int)sizeof(detail));
    }
    append_u32(detail, (int)sizeof(detail), (u32)app->size);
    append_str(detail, (int)sizeof(detail), " B");
    search_add(SRCH_BIN, (int)idx, 0, app->path, detail);
}

static void search_build_snippet(const u8 *buf, u32 line_start, u32 line_end,
                                 int match_off, char *out, int max)
{
    u32 s = line_start;
    u32 e = line_end;
    while (s < e && (buf[s] == ' ' || buf[s] == '\t')) s++;
    while (e > s && (buf[e - 1] == ' ' || buf[e - 1] == '\t')) e--;

    int out_pos = 0;
    int cap = max - 1;
    if (cap <= 0) {
        if (max > 0) out[0] = 0;
        return;
    }

    int rel = (int)(line_start + (u32)match_off) - (int)s;
    if (rel < 0) rel = 0;
    if ((int)(e - s) > cap && rel > cap / 2) {
        int shift = rel - 20;
        if (shift > 0 && s + (u32)shift < e) {
            s += (u32)shift;
            if (cap > 6) {
                out[out_pos++] = '.';
                out[out_pos++] = '.';
                out[out_pos++] = '.';
            }
        }
    }

    u32 p = s;
    for (; p < e && out_pos < cap; p++) {
        u8 ch = buf[p];
        if (ch < 32 || ch > 126) ch = ' ';
        out[out_pos++] = (char)ch;
    }
    out[out_pos] = 0;

    if (p < e && cap >= 6 && out_pos == cap) {
        out[cap - 3] = '.';
        out[cap - 2] = '.';
        out[cap - 1] = '.';
    }
}

static void search_populate_shortcuts(void)
{
    if (search_scope == 0 || search_scope == 3) {
        for (int i = 0; i < MENU_ITEMS && search_count < SEARCH_MAX_RESULTS; i++) {
            const char *lbl = menu_label(i);
            if (!lbl || !lbl[0]) continue;
            search_add(SRCH_APP, i, 0, lbl, "Desktop application");
        }
    }

    if ((search_scope == 0 || search_scope == 1 || search_scope == 2) && fs_is_dir(FS_ROOT)) {
        int home = fs_resolve("/home/user");
        if (!fs_is_dir(home)) home = FS_ROOT;
        int file_limit = search_scope == 0 ? (SEARCH_MAX_RESULTS - 12) : SEARCH_MAX_RESULTS;
        if (file_limit < 0) file_limit = SEARCH_MAX_RESULTS;

        /* Prefer /home/user items first. */
        for (int i = 1; i < FS_MAX_NODES && search_count < file_limit; i++) {
            if (!fs_dir[i].used || (int)fs_dir[i].parent != home) continue;
            if (search_scope == 2 && (!fs_is_file(i) || fs_dir[i].size == 0)) continue;
            search_add_fs_node(i);
        }

        /* For Files/Content scope, fill remaining slots with other VibeFS nodes. */
        if (search_scope == 1 || search_scope == 2) {
            for (int i = 1; i < FS_MAX_NODES && search_count < SEARCH_MAX_RESULTS; i++) {
                if (!fs_dir[i].used || (int)fs_dir[i].parent == home) continue;
                if (search_scope == 2 && (!fs_is_file(i) || fs_dir[i].size == 0)) continue;
                search_add_fs_node(i);
            }
        }
    }

    if (search_scope == 0 || search_scope == 4) {
        unsigned n = appfs_count();
        for (unsigned idx = 0; idx < n && search_count < SEARCH_MAX_RESULTS; idx++) {
            AppFile app;
            if (!appfs_entry(idx, &app)) break;
            if (!search_starts_with(app.path, "/bin/")) continue;
            search_add_appfs_item(idx, &app);
        }
    }
}

static void search_execute(void)
{
    search_count = 0;
    search_sel = 0;
    search_scroll = 0;
    search_follow_sel = 1;

    if (search_query[0] == 0) {
        search_populate_shortcuts();
        if (search_scope == 2) {
            str_copy(search_status, "Type to search inside text files", (int)sizeof(search_status));
        } else {
            str_copy(search_status, "Quick shortcuts: ", (int)sizeof(search_status));
            append_u32(search_status, (int)sizeof(search_status), (u32)search_count);
            append_str(search_status, (int)sizeof(search_status), " items");
        }
        return;
    }

    /* 1. Desktop Apps */
    if (search_scope == 0 || search_scope == 3) {
        for (int i = 0; i < MENU_ITEMS && search_count < SEARCH_MAX_RESULTS; i++) {
            const char *lbl = menu_label(i);
            if (!lbl || !lbl[0]) continue;
            if (search_ci_find(lbl, k_strlen(lbl), search_query) >= 0) {
                search_add(SRCH_APP, i, 0, lbl, "Desktop application");
            }
        }
    }

    /* 2. VibeFS filenames & paths */
    if ((search_scope == 0 || search_scope == 1) && fs_is_dir(FS_ROOT)) {
        for (int i = 1; i < FS_MAX_NODES && search_count < SEARCH_MAX_RESULTS; i++) {
            if (!fs_dir[i].used) continue;
            char path[128];
            fs_path_for_node(i, path, (int)sizeof(path));
            if (search_ci_find(fs_dir[i].name, k_strlen(fs_dir[i].name), search_query) >= 0 ||
                search_ci_find(path, k_strlen(path), search_query) >= 0) {
                search_add_fs_node(i);
            }
        }
    }

    /* 3. VibeFS full-text contents */
    if ((search_scope == 0 || search_scope == 2) && fs_is_dir(FS_ROOT)) {
        for (int i = 1; i < FS_MAX_NODES && search_count < SEARCH_MAX_RESULTS; i++) {
            if (!fs_is_file(i)) continue;
            u32 fsize = fs_dir[i].size;
            if (fsize == 0 || fsize > FS_FILE_MAX) continue;
            u32 got = 0;
            if (!fs_read_node(i, file_buf, FS_FILE_MAX, &got) || got == 0) continue;
            if (got > FS_FILE_MAX) got = FS_FILE_MAX;
            file_buf[got] = 0;

            /* Skip binary files if control bytes appear in first 256 bytes. */
            u32 probe = got < 256u ? got : 256u;
            int binary = 0;
            for (u32 b = 0; b < probe; b++) {
                u8 ch = file_buf[b];
                if (ch < 9 || (ch > 13 && ch < 32)) {
                    binary = 1;
                    break;
                }
            }
            if (binary) continue;

            int line_num = 1;
            int file_hits = 0;
            u32 pos = 0;
            while (pos < got && file_hits < 2 && search_count < SEARCH_MAX_RESULTS) {
                u32 line_start = pos;
                while (pos < got && file_buf[pos] != '\n') pos++;
                u32 line_end = pos;
                if (pos < got && file_buf[pos] == '\n') pos++;
                while (line_end > line_start && file_buf[line_end - 1] == '\r') line_end--;

                int line_len = (int)(line_end - line_start);
                int hit = search_ci_find((const char *)(file_buf + line_start), line_len, search_query);
                if (hit >= 0) {
                    char title[44];
                    char snippet[84];
                    str_copy(title, fs_dir[i].name, (int)sizeof(title));
                    append_str(title, (int)sizeof(title), ":");
                    append_u32(title, (int)sizeof(title), (u32)line_num);
                    search_build_snippet(file_buf, line_start, line_end, hit,
                                         snippet, (int)sizeof(snippet));
                    search_add(SRCH_TEXT, i, line_num, title, snippet);
                    file_hits++;
                }
                line_num++;
            }
        }
    }

    /* 4. AppFS /bin executables and assets */
    if (search_scope == 0 || search_scope == 4) {
        unsigned n = appfs_count();
        for (unsigned idx = 0; idx < n && search_count < SEARCH_MAX_RESULTS; idx++) {
            AppFile app;
            if (!appfs_entry(idx, &app)) break;
            if (search_ci_find(app.path, k_strlen(app.path), search_query) >= 0) {
                search_add_appfs_item(idx, &app);
            }
        }
    }

    if (search_count == 0) {
        str_copy(search_status, "No matches for \"", (int)sizeof(search_status));
        append_str(search_status, (int)sizeof(search_status), search_query);
        append_str(search_status, (int)sizeof(search_status), "\"");
    } else {
        search_status[0] = 0;
        append_u32(search_status, (int)sizeof(search_status), (u32)search_count);
        append_str(search_status, (int)sizeof(search_status),
                   search_count == 1 ? " match" : " matches");
        if (search_count >= SEARCH_MAX_RESULTS) {
            append_str(search_status, (int)sizeof(search_status), " (first 48)");
        }
    }
}

static void search_activate(int idx)
{
    if (idx < 0 || idx >= search_count) return;
    const struct SearchResult *r = &search_results[idx];

    if (r->kind == SRCH_APP) {
        if (r->ref >= 0 && r->ref < MENU_ITEMS) {
            str_copy(search_status, "Opened ", (int)sizeof(search_status));
            append_str(search_status, (int)sizeof(search_status), r->title);
            open_menu_item(r->ref);
        }
    } else if (r->kind == SRCH_DIR) {
        if (!fs_is_dir(r->ref)) {
            str_copy(search_status, "Folder no longer exists", (int)sizeof(search_status));
            return;
        }
        str_copy(search_status, "Opened ", (int)sizeof(search_status));
        append_str(search_status, (int)sizeof(search_status), r->title);
        files_show_folder(r->ref, -1);
        open_app(APP_FILES);
    } else if (r->kind == SRCH_FILE) {
        if (!fs_is_file(r->ref)) {
            str_copy(search_status, "File no longer exists", (int)sizeof(search_status));
            return;
        }
        str_copy(search_status, "Opened ", (int)sizeof(search_status));
        append_str(search_status, (int)sizeof(search_status), r->title);
        files_open_item(r->ref);
    } else if (r->kind == SRCH_TEXT) {
        if (!fs_is_file(r->ref)) {
            str_copy(search_status, "File no longer exists", (int)sizeof(search_status));
            return;
        }
        str_copy(search_status, "Jumped to ", (int)sizeof(search_status));
        append_str(search_status, (int)sizeof(search_status), r->title);
        editor_load_node(r->ref);
        open_app(APP_EDITOR);
        if (editor_node == r->ref && r->line > 0) {
            editor_goto_line(r->line);
        }
    } else if (r->kind == SRCH_BIN) {
        if (r->ref < 0 || (unsigned)r->ref >= appfs_count()) {
            str_copy(search_status, "Executable unavailable", (int)sizeof(search_status));
            return;
        }
        AppFile app;
        if (!appfs_entry((unsigned)r->ref, &app)) {
            str_copy(search_status, "AppFS read error", (int)sizeof(search_status));
            return;
        }
        open_app(APP_TERMINAL);
        term_print("Running ");
        term_println(app.path);
        if (search_starts_with(app.path, "/bin/")) {
            const char *prog = app.path;
            const char *err = native_start(1, &prog, &x64_services, NULL);
            if (err) {
                term_println(err);
                str_copy(search_status, err, (int)sizeof(search_status));
            } else {
                str_copy(search_status, "Running ", (int)sizeof(search_status));
                append_str(search_status, (int)sizeof(search_status), app.path);
            }
        } else {
            term_println("Not a /bin/ executable.");
            str_copy(search_status, "AppFS asset (not /bin/)", (int)sizeof(search_status));
        }
    }
}

static const char *search_cli_tag(u8 kind)
{
    switch (kind) {
    case SRCH_APP:  return "[APP] ";
    case SRCH_DIR:  return "[DIR] ";
    case SRCH_FILE: return "[FILE]";
    case SRCH_TEXT: return "[TEXT]";
    case SRCH_BIN:  return "[BIN] ";
    default:        return "[ITEM]";
    }
}

static void search_run_cli(const char *query)
{
    str_copy(search_query, query ? query : "", (int)sizeof(search_query));
    search_cursor = k_strlen(search_query);
    search_scope = 0;
    search_ready = 1;
    search_execute();

    for (int i = 0; i < search_count; i++) {
        const struct SearchResult *r = &search_results[i];
        term_print(search_cli_tag(r->kind));
        term_print(" ");
        term_print(r->title);
        if (r->detail[0]) {
            term_print("  ");
            term_print(r->detail);
        }
        term_putc('\n');
    }

    char summary[96];
    summary[0] = 0;
    append_u32(summary, (int)sizeof(summary), (u32)search_count);
    if (search_query[0]) {
        append_str(summary, (int)sizeof(summary),
                   search_count == 1 ? " result for \"" : " results for \"");
        append_str(summary, (int)sizeof(summary), search_query);
        append_str(summary, (int)sizeof(summary), "\"");
        if (search_count >= SEARCH_MAX_RESULTS) {
            append_str(summary, (int)sizeof(summary), " (limit 48)");
        }
    } else {
        append_str(summary, (int)sizeof(summary), " quick items (use: search <query>)");
    }
    term_println(summary);
}

/* =====================================================================
 * GUI Geometry & Rendering Helpers
 * ===================================================================== */

struct SearchLayout {
    int cx, cy, cw, ch;
    int ix, iw;
    int input_x, input_y, input_w, input_h;
    int pills_y, pills_h;
    int list_x, list_y, list_w, list_h;
    int row_w, vis_rows;
    int sb_x;
    int status_y;
};

static void search_layout(const struct Window *w, struct SearchLayout *L)
{
    L->cx = w->x + 2;
    L->cy = w->y + TITLEBAR_H;
    L->cw = w->w - 4;
    L->ch = w->h - TITLEBAR_H - 2;
    int pad = L->cw < 320 ? 6 : 10;
    L->ix = L->cx + pad;
    L->iw = L->cw - 2 * pad;
    if (L->iw < 40) L->iw = 40;

    L->input_x = L->ix;
    L->input_y = L->cy + 8;
    L->input_w = L->iw;
    L->input_h = 28;

    L->pills_y = L->input_y + L->input_h + 7;
    L->pills_h = 22;

    L->status_y = L->cy + L->ch - UI_STATUS_H;
    L->list_x = L->ix;
    L->list_y = L->pills_y + L->pills_h + 9;
    L->list_w = L->iw;
    L->list_h = L->status_y - L->list_y - 6;
    if (L->list_h < SEARCH_ROW_H) L->list_h = SEARCH_ROW_H;

    L->sb_x = L->list_x + L->list_w - UI_SCROLL_W - 1;
    L->row_w = L->list_w - UI_SCROLL_W - 2;
    if (L->row_w < 20) L->row_w = 20;

    L->vis_rows = (L->list_h - 2) / SEARCH_ROW_H;
    if (L->vis_rows < 1) L->vis_rows = 1;
}

static void search_scope_rect(const struct SearchLayout *L, int idx,
                              int *rx, int *ry, int *rw, int *rh)
{
    static const int fixed_w[5] = {42, 56, 72, 50, 50};
    *ry = L->pills_y;
    *rh = L->pills_h;
    if (L->iw >= 294) {
        int x = L->ix;
        for (int i = 0; i < idx; i++) x += fixed_w[i] + 6;
        *rx = x;
        *rw = fixed_w[idx];
    } else {
        int gap = 3;
        int pw = (L->iw - 4 * gap) / 5;
        if (pw < 20) pw = 20;
        *rx = L->ix + idx * (pw + gap);
        *rw = pw;
    }
}

static void search_ensure_visible(int vis_rows)
{
    if (vis_rows < 1) vis_rows = 1;
    if (search_count <= 0) {
        search_sel = 0;
        search_scroll = 0;
        return;
    }
    if (search_sel < 0) search_sel = 0;
    if (search_sel >= search_count) search_sel = search_count - 1;
    if (search_sel < search_scroll) search_scroll = search_sel;
    if (search_sel >= search_scroll + vis_rows) search_scroll = search_sel - vis_rows + 1;
    int max_scroll = search_count > vis_rows ? search_count - vis_rows : 0;
    if (search_scroll > max_scroll) search_scroll = max_scroll;
    if (search_scroll < 0) search_scroll = 0;
}

static void search_draw_magnifier(int x, int y, u32 color)
{
    fill_rect(x + 2, y, 4, 1, color);
    fill_rect(x + 2, y + 7, 4, 1, color);
    fill_rect(x, y + 2, 1, 4, color);
    fill_rect(x + 7, y + 2, 1, 4, color);
    put_pixel(x + 1, y + 1, color);
    put_pixel(x + 6, y + 1, color);
    put_pixel(x + 1, y + 6, color);
    put_pixel(x + 6, y + 6, color);
    for (int d = 0; d < 4; d++) {
        put_pixel(x + 7 + d, y + 7 + d, color);
        put_pixel(x + 8 + d, y + 7 + d, color);
    }
}

static void search_badge_style(u8 kind, const char **label, u32 *bg)
{
    switch (kind) {
    case SRCH_APP:  *label = "APP";  *bg = RGB(42, 112, 212); break;
    case SRCH_DIR:  *label = "DIR";  *bg = RGB(204, 138, 32); break;
    case SRCH_FILE: *label = "FILE"; *bg = RGB(44, 146, 98);  break;
    case SRCH_TEXT: *label = "TEXT"; *bg = RGB(132, 74, 198); break;
    case SRCH_BIN:  *label = "BIN";  *bg = RGB(196, 72, 68);  break;
    default:        *label = "ITEM"; *bg = RGB(100, 114, 128); break;
    }
}

static void search_draw_badge(int x, int y, u8 kind, int on_selected)
{
    const char *label = "";
    u32 bg = 0;
    search_badge_style(kind, &label, &bg);
    int bw = 44;
    int bh = 16;
    fill_rect(x, y, bw, bh, bg);
    draw_rect(x, y, bw, bh, on_selected ? RGB(230, 242, 255) : ui_shade(bg, -28));
    int tw = k_strlen(label) * FONT_W;
    draw_text(x + (bw - tw) / 2, y + 2, label, RGB(255, 255, 255), bg);
}

static void app_search_init(void)
{
    search_query[0] = 0;
    search_status[0] = 0;
    search_cursor = 0;
    search_scope = 0;
    search_sel = 0;
    search_scroll = 0;
    search_vis_rows = 8;
    search_follow_sel = 1;
    search_ready = 1;
    search_execute();
}

static void app_search_focus(const char *q)
{
    if (q) {
        str_copy(search_query, q, (int)sizeof(search_query));
        search_scope = 0;
    }
    search_cursor = k_strlen(search_query);
    search_ready = 1;
    search_execute();
}

static void app_search_draw(struct Window *w)
{
    if (!search_ready) app_search_init();

    struct SearchLayout L;
    search_layout(w, &L);
    search_vis_rows = L.vis_rows;

    u32 panel_bg = RGB(244, 247, 250);
    u32 ink = RGB(22, 36, 48);
    u32 muted = RGB(96, 112, 124);
    u32 accent = accent_color();
    int is_active = (w >= windows && w < windows + MAX_WINDOWS)
                    ? ((int)(w - windows) == active_window)
                    : (active_window >= 0 && windows[active_window].app == w->app);

    /* Client background */
    fill_rect(L.cx, L.cy, L.cw, L.ch, panel_bg);

    /* 1. Search Input Box */
    u32 box_border = is_active ? accent : RGB(172, 184, 194);
    fill_rect(L.input_x, L.input_y, L.input_w, L.input_h, RGB(255, 255, 255));
    draw_rect(L.input_x, L.input_y, L.input_w, L.input_h, box_border);
    if (is_active) {
        fill_rect(L.input_x + 1, L.input_y + 1, L.input_w - 2, 1, ui_shade(accent, 90));
    }
    search_draw_magnifier(L.input_x + 8, L.input_y + 8,
                          search_query[0] ? accent : muted);

    int has_clear = search_query[0] != 0 && L.input_w >= 96;
    int tx = L.input_x + 26;
    int tw = L.input_w - (has_clear ? 54 : 34);
    if (tw < FONT_W) tw = FONT_W;
    int cols = tw / FONT_W;
    if (cols < 1) cols = 1;

    int qlen = k_strlen(search_query);
    if (search_cursor < 0) search_cursor = 0;
    if (search_cursor > qlen) search_cursor = qlen;
    int tstart = search_cursor >= cols ? search_cursor - cols + 1 : 0;
    if (tstart < 0) tstart = 0;

    if (qlen == 0) {
        wm_text_fit(tx, L.input_y + 8, tw, "Search apps, files, text, /bin...",
                    RGB(132, 146, 158), RGB(255, 255, 255));
    } else {
        wm_text_fit(tx, L.input_y + 8, tw, search_query + tstart,
                    ink, RGB(255, 255, 255));
    }

    if (is_active) {
        int caret_x = tx + (search_cursor - tstart) * FONT_W;
        if (caret_x >= tx && caret_x < tx + tw) {
            fill_rect(caret_x, L.input_y + 7, 2, 14, accent);
        }
    }

    if (has_clear) {
        int bx = L.input_x + L.input_w - 24;
        int by = L.input_y + 4;
        int hov = point_in_rect(ui_hover_x, ui_hover_y, bx, by, 20, 20);
        if (hov) {
            fill_rect(bx, by, 20, 20, RGB(230, 238, 245));
            draw_rect(bx, by, 20, 20, RGB(184, 198, 210));
        }
        u32 xcol = hov ? RGB(180, 56, 56) : muted;
        for (int i = 0; i < 7; i++) {
            put_pixel(bx + 7 + i, by + 6 + i, xcol);
            put_pixel(bx + 13 - i, by + 6 + i, xcol);
        }
    }

    /* 2. Scope Filter Pills: All | Files | Content | Apps | /bin */
    static const char *scope_names[5] = {"All", "Files", "Content", "Apps", "/bin"};
    int pills_right = L.ix;
    for (int i = 0; i < 5; i++) {
        int rx, ry, rw, rh;
        search_scope_rect(&L, i, &rx, &ry, &rw, &rh);
        int selected = (i == search_scope);
        int hovered = !selected && point_in_rect(ui_hover_x, ui_hover_y, rx, ry, rw, rh);
        u32 pbg = selected ? accent : hovered ? RGB(224, 234, 242) : RGB(234, 240, 245);
        u32 pfg = selected ? RGB(255, 255, 255) : ink;
        u32 pbd = selected ? ui_shade(accent, -28) : hovered ? RGB(158, 176, 190) : RGB(194, 206, 214);
        fill_rect(rx, ry, rw, rh, pbg);
        draw_rect(rx, ry, rw, rh, pbd);
        if (selected) {
            fill_rect(rx + 1, ry + 1, rw - 2, 1, ui_shade(accent, 26));
        }
        int tw_lbl = k_strlen(scope_names[i]) * FONT_W;
        int tx_lbl = rx + (rw - tw_lbl) / 2;
        if (tx_lbl < rx + 2) tx_lbl = rx + 2;
        wm_text_fit(tx_lbl, ry + 5, rw - 4, scope_names[i], pfg, pbg);
        pills_right = rx + rw;
    }

    if (L.ix + L.iw - pills_right >= 84) {
        char cnt[24];
        cnt[0] = 0;
        append_u32(cnt, (int)sizeof(cnt), (u32)search_count);
        append_str(cnt, (int)sizeof(cnt), search_count == 1 ? " item" : " items");
        int cw_cnt = k_strlen(cnt) * FONT_W;
        draw_text(L.ix + L.iw - cw_cnt, L.pills_y + 5, cnt, muted, panel_bg);
    }

    ui_hline(L.ix, L.pills_y + L.pills_h + 4, L.iw, RGB(204, 214, 222));

    /* 3. Scrollable Results Card */
    ui_card(L.list_x, L.list_y, L.list_w, L.list_h);

    if (search_follow_sel) {
        search_ensure_visible(L.vis_rows);
    } else {
        int max_scroll = search_count > L.vis_rows ? search_count - L.vis_rows : 0;
        if (search_scroll > max_scroll) search_scroll = max_scroll;
        if (search_scroll < 0) search_scroll = 0;
    }

    if (search_count == 0) {
        const char *m1 = "No matching results";
        const char *m2 = "Try another keyword or press Tab to change scope";
        int mid_y = L.list_y + L.list_h / 2 - 14;
        if (mid_y < L.list_y + 10) mid_y = L.list_y + 10;
        int w1 = k_strlen(m1) * FONT_W;
        int x1 = L.list_x + (L.row_w - w1) / 2;
        if (x1 < L.list_x + 8) x1 = L.list_x + 8;
        wm_text_fit(x1, mid_y, L.row_w - 16, m1, ink, RGB(255, 255, 255));
        int w2 = k_strlen(m2) * FONT_W;
        int x2 = L.list_x + (L.row_w - w2) / 2;
        if (x2 < L.list_x + 8) x2 = L.list_x + 8;
        wm_text_fit(x2, mid_y + 18, L.row_w - 16, m2, muted, RGB(255, 255, 255));
    } else {
        int end = search_scroll + L.vis_rows;
        if (end > search_count) end = search_count;
        for (int i = search_scroll; i < end; i++) {
            const struct SearchResult *r = &search_results[i];
            int rx = L.list_x + 1;
            int ry = L.list_y + 1 + (i - search_scroll) * SEARCH_ROW_H;
            int sel = (i == search_sel);
            int hov = !sel && point_in_rect(ui_hover_x, ui_hover_y, rx, ry, L.row_w, SEARCH_ROW_H);

            u32 rbg = sel ? accent : hov ? RGB(234, 241, 248) : RGB(255, 255, 255);
            u32 title_fg = sel ? RGB(255, 255, 255) : ink;
            u32 det_fg = sel ? RGB(224, 240, 255) : muted;

            fill_rect(rx, ry, L.row_w, SEARCH_ROW_H, rbg);
            if (sel) {
                fill_rect(rx, ry, 3, SEARCH_ROW_H, ui_shade(accent, 55));
            } else {
                ui_hline(rx + 6, ry + SEARCH_ROW_H - 1, L.row_w - 12, RGB(232, 238, 243));
            }

            search_draw_badge(rx + 6, ry + 3, r->kind, sel);

            int text_x = rx + 58;
            int text_w = L.row_w - 64;
            if (text_w < FONT_W) text_w = FONT_W;

            int show_enter = sel && L.row_w >= 300;
            int title_w = show_enter ? text_w - 48 : text_w;
            if (title_w < FONT_W) title_w = FONT_W;

            wm_text_fit(text_x, ry + 5, title_w, r->title, title_fg, rbg);
            if (show_enter) {
                draw_text(rx + L.row_w - 46, ry + 5, "Enter", RGB(214, 234, 255), rbg);
            }

            /* Subtle match highlight inside snippet on unselected rows. */
            if (!sel && search_query[0] && r->detail[0]) {
                int m = search_ci_find(r->detail, k_strlen(r->detail), search_query);
                if (m >= 0) {
                    int hx = text_x + m * FONT_W;
                    int hw = qlen * FONT_W;
                    int max_right = text_x + text_w;
                    if (hx < max_right) {
                        if (hx + hw > max_right) hw = max_right - hx;
                        if (hw > 0) fill_rect(hx, ry + 19, hw, FONT_H, RGB(255, 244, 186));
                    }
                }
            }
            wm_text_fit(text_x, ry + 19, text_w, r->detail, det_fg, GLASS_TEXT);
        }
    }

    /* Scrollbar */
    ui_scrollbar(L.sb_x, L.list_y + 1, L.list_h - 2, search_count, L.vis_rows, search_scroll);

    /* 4. Status Bar */
    const char *right_hint = NULL;
    if (L.cw >= 540) right_hint = "Tab:Scope  Enter:Open  Esc:Clear";
    else if (L.cw >= 360) right_hint = "Tab:Scope  Enter:Open";
    ui_statusbar(L.cx, L.status_y, L.cw, search_status, right_hint);
}

static int app_search_key(int key)
{
    if (!search_ready) app_search_init();

    int len = k_strlen(search_query);
    if (search_cursor < 0) search_cursor = 0;
    if (search_cursor > len) search_cursor = len;
    int vis = search_vis_rows > 0 ? search_vis_rows : 8;

    if (key == KEY_UP) {
        if (search_count > 0 && search_sel > 0) search_sel--;
        search_follow_sel = 1;
        search_ensure_visible(vis);
        return 1;
    }
    if (key == KEY_DOWN) {
        if (search_count > 0 && search_sel + 1 < search_count) search_sel++;
        search_follow_sel = 1;
        search_ensure_visible(vis);
        return 1;
    }
    if (key == KEY_PGUP) {
        if (search_count > 0) {
            search_sel -= vis;
            if (search_sel < 0) search_sel = 0;
            search_follow_sel = 1;
            search_ensure_visible(vis);
        }
        return 1;
    }
    if (key == KEY_PGDOWN) {
        if (search_count > 0) {
            search_sel += vis;
            if (search_sel >= search_count) search_sel = search_count - 1;
            search_follow_sel = 1;
            search_ensure_visible(vis);
        }
        return 1;
    }
    if (key == KEY_LEFT) {
        if (keyboard_ctrl) {
            search_scope = (search_scope + 4) % 5;
            search_execute();
        } else if (search_cursor > 0) {
            search_cursor--;
        }
        return 1;
    }
    if (key == KEY_RIGHT) {
        if (keyboard_ctrl) {
            search_scope = (search_scope + 1) % 5;
            search_execute();
        } else if (search_cursor < len) {
            search_cursor++;
        }
        return 1;
    }
    if (key == KEY_HOME) {
        if (keyboard_ctrl) {
            search_sel = 0;
            search_follow_sel = 1;
            search_ensure_visible(vis);
        } else {
            search_cursor = 0;
        }
        return 1;
    }
    if (key == KEY_END) {
        if (keyboard_ctrl) {
            search_sel = search_count > 0 ? search_count - 1 : 0;
            search_follow_sel = 1;
            search_ensure_visible(vis);
        } else {
            search_cursor = len;
        }
        return 1;
    }
    if (key == KEY_TAB) {
        search_scope = (search_scope + (keyboard_shift ? 4 : 1)) % 5;
        search_execute();
        return 1;
    }
    if (key == KEY_ENTER) {
        if (search_count > 0 && search_sel >= 0 && search_sel < search_count) {
            search_activate(search_sel);
        }
        return 1;
    }
    if (key == KEY_ESC) {
        if (search_query[0]) {
            search_query[0] = 0;
            search_cursor = 0;
            search_execute();
            return 1;
        }
        if (search_scope != 0) {
            search_scope = 0;
            search_execute();
            return 1;
        }
        return 0;
    }
    if (key == KEY_BACKSPACE) {
        if (search_cursor > 0) {
            for (int i = search_cursor; i <= len; i++) {
                search_query[i - 1] = search_query[i];
            }
            search_cursor--;
            search_execute();
        }
        return 1;
    }
    if (key == KEY_DELETE) {
        if (search_cursor < len) {
            for (int i = search_cursor + 1; i <= len; i++) {
                search_query[i - 1] = search_query[i];
            }
            search_execute();
        }
        return 1;
    }
    if (key == 21 || key == 12) { /* Ctrl+U / Ctrl+L: clear query */
        search_query[0] = 0;
        search_cursor = 0;
        search_execute();
        return 1;
    }
    if (key == 23) { /* Ctrl+W: delete previous word */
        if (search_cursor > 0) {
            int pos = search_cursor;
            while (pos > 0 && search_query[pos - 1] == ' ') pos--;
            while (pos > 0 && search_query[pos - 1] != ' ') pos--;
            int del = search_cursor - pos;
            for (int i = search_cursor; i <= len; i++) {
                search_query[i - del] = search_query[i];
            }
            search_cursor = pos;
            search_execute();
        }
        return 1;
    }
    if (key == 3) { /* Ctrl+C: copy selected item path or title */
        if (search_sel >= 0 && search_sel < search_count) {
            const struct SearchResult *r = &search_results[search_sel];
            char clip[128];
            clip[0] = 0;
            if ((r->kind == SRCH_DIR || r->kind == SRCH_FILE || r->kind == SRCH_TEXT) &&
                r->ref > FS_ROOT && r->ref < FS_MAX_NODES && fs_dir[r->ref].used) {
                fs_path_for_node(r->ref, clip, (int)sizeof(clip));
            } else if (r->kind == SRCH_BIN && r->ref >= 0 && (unsigned)r->ref < appfs_count()) {
                AppFile app;
                if (appfs_entry((unsigned)r->ref, &app)) {
                    str_copy(clip, app.path, (int)sizeof(clip));
                }
            }
            if (!clip[0]) str_copy(clip, r->title, (int)sizeof(clip));
            clipboard_set(clip, k_strlen(clip));
            str_copy(search_status, "Copied: ", (int)sizeof(search_status));
            append_str(search_status, (int)sizeof(search_status), clip);
        }
        return 1;
    }
    if (key == 22) { /* Ctrl+V: paste clipboard first line into query */
        if (desktop_clipboard[0]) {
            int changed = 0;
            for (int i = 0; desktop_clipboard[i] && len + 1 < (int)sizeof(search_query); i++) {
                u8 ch = (u8)desktop_clipboard[i];
                if (ch == '\n' || ch == '\r') break;
                if (ch < 32 || ch > 126) continue;
                for (int j = len; j >= search_cursor; j--) {
                    search_query[j + 1] = search_query[j];
                }
                search_query[search_cursor++] = (char)ch;
                len++;
                changed = 1;
            }
            if (changed) search_execute();
        }
        return 1;
    }
    if (key == 18) { /* Ctrl+R: refresh search index */
        search_execute();
        str_copy(search_status, "Search refreshed", (int)sizeof(search_status));
        return 1;
    }
    if (keyboard_ctrl && key >= '1' && key <= '5') {
        search_scope = key - '1';
        search_execute();
        return 1;
    }
    if (!keyboard_alt && !keyboard_ctrl && key >= 32 && key <= 126) {
        if (len + 1 < (int)sizeof(search_query)) {
            for (int i = len; i >= search_cursor; i--) {
                search_query[i + 1] = search_query[i];
            }
            search_query[search_cursor++] = (char)key;
            search_execute();
        }
        return 1;
    }
    return 0;
}

static int app_search_click(struct Window *w, int mx, int my)
{
    if (!search_ready) app_search_init();

    struct SearchLayout L;
    search_layout(w, &L);
    search_vis_rows = L.vis_rows;

    if (!point_in_rect(mx, my, L.cx, L.cy, L.cw, L.ch)) return 0;

    /* 1. Search Input Box */
    if (point_in_rect(mx, my, L.input_x, L.input_y, L.input_w, L.input_h)) {
        int has_clear = search_query[0] != 0 && L.input_w >= 96;
        if (has_clear && point_in_rect(mx, my, L.input_x + L.input_w - 24, L.input_y + 4, 20, 20)) {
            search_query[0] = 0;
            search_cursor = 0;
            search_execute();
            return 1;
        }
        int tx = L.input_x + 26;
        int tw = L.input_w - (has_clear ? 54 : 34);
        int cols = tw / FONT_W;
        if (cols < 1) cols = 1;
        int qlen = k_strlen(search_query);
        int tstart = search_cursor >= cols ? search_cursor - cols + 1 : 0;
        if (tstart < 0) tstart = 0;
        int col = (mx - tx + FONT_W / 2) / FONT_W;
        if (col < 0) col = 0;
        int pos = tstart + col;
        if (pos > qlen) pos = qlen;
        search_cursor = pos;
        return 1;
    }

    /* 2. Scope Filter Pills */
    for (int i = 0; i < 5; i++) {
        int rx, ry, rw, rh;
        search_scope_rect(&L, i, &rx, &ry, &rw, &rh);
        if (point_in_rect(mx, my, rx, ry, rw, rh)) {
            search_scope = i;
            search_execute();
            return 1;
        }
    }

    /* 3. Scrollbar */
    if (point_in_rect(mx, my, L.sb_x, L.list_y + 1, UI_SCROLL_W, L.list_h - 2)) {
        int max_scroll = search_count > L.vis_rows ? search_count - L.vis_rows : 0;
        if (max_scroll > 0) {
            int track_y = L.list_y + 1;
            int track_h = L.list_h - 2;
            if (my < track_y + 16) {
                search_scroll--;
            } else if (my >= track_y + track_h - 16) {
                search_scroll++;
            } else {
                int rel = my - (track_y + 16);
                int span = track_h - 32;
                if (span < 1) span = 1;
                search_scroll = rel * max_scroll / span;
            }
            if (search_scroll < 0) search_scroll = 0;
            if (search_scroll > max_scroll) search_scroll = max_scroll;
            search_follow_sel = 0;
        }
        return 1;
    }

    /* 4. Result Rows (single click selects & launches) */
    if (point_in_rect(mx, my, L.list_x + 1, L.list_y + 1, L.row_w, L.list_h - 2)) {
        int row = (my - (L.list_y + 1)) / SEARCH_ROW_H;
        int idx = search_scroll + row;
        if (row >= 0 && row < L.vis_rows && idx >= 0 && idx < search_count) {
            search_sel = idx;
            search_follow_sel = 1;
            search_activate(idx);
        }
        return 1;
    }

    return 1;
}
