/* VibeOS Editor productivity extensions:
 * line-number gutter, live metrics, Go to Line (Ctrl+L), Find & Replace (Ctrl+H),
 * inline Save As (Alt+S / Ctrl+W), Duplicate Line (Ctrl+D), and comment tinting. */

#define EDITOR_EXTRA_H 1

enum {
    EDITOR_EXTRA_NONE = 0,
    EDITOR_EXTRA_GOTO = 1,
    EDITOR_EXTRA_REPLACE = 2,
    EDITOR_EXTRA_SAVEAS = 3
};

static int editor_show_lines = 1;
static int editor_extra_mode;
static int editor_extra_field;
static int editor_extra_selected;
static char editor_goto_buf[16];
static char editor_repl_buf[64];
static char editor_saveas_buf[128];
static char editor_extra_msg[64];

static int editor_gutter_w(void)
{
    return editor_show_lines ? 38 : 0;
}

static void editor_draw_gutter_num(int text_x, int gw, int py, int text_y, int text_h,
                                   int line_num, int is_current, int win_active,
                                   u32 gutter_bg, u32 fg, u32 active_bg, u32 active_fg)
{
    if (py < text_y + 1 || py + FONT_H > text_y + text_h - 1) return;
    u32 bg = gutter_bg;
    u32 ink = fg;
    if (is_current) {
        bg = active_bg;
        ink = win_active ? active_fg : fg;
        int band_y = py - 1;
        int band_h = FONT_H;
        if (band_y < text_y + 1) {
            band_h -= (text_y + 1 - band_y);
            band_y = text_y + 1;
        }
        if (band_y + band_h > text_y + text_h - 1) {
            band_h = text_y + text_h - 1 - band_y;
        }
        if (band_h > 0) fill_rect(text_x + 1, band_y, gw - 2, band_h, bg);
    }
    char num[12];
    num[0] = 0;
    append_u32(num, sizeof(num), (u32)line_num);
    int nlen = k_strlen(num);
    const char *shown = num;
    if (nlen > 4) {
        shown = num + (nlen - 4);
        nlen = 4;
    }
    int lx = text_x + gw - 4 - nlen * FONT_W;
    if (lx < text_x + 2) lx = text_x + 2;
    draw_text(lx, py, shown, ink, bg);
}

static void editor_draw_gutter(struct Window *w, int text_x, int text_y, int text_h, int rows, int columns)
{
    int gw = editor_gutter_w();
    if (gw <= 0 || text_h <= 2 || !w || w->w - 44 <= gw) return;
    if (columns < 1) columns = 1;

#ifdef SYSTEM_THEME_COUNT
    const struct SystemTheme *th = theme_active();
    u32 gutter_bg = a11y_high_contrast ? RGB(236, 236, 236) : th->surface_alt;
    u32 sep_col   = a11y_high_contrast ? RGB(64, 64, 64)    : th->border_inactive;
    u32 fg        = a11y_high_contrast ? RGB(0, 0, 0)       : th->muted;
    u32 active_bg = a11y_high_contrast ? RGB(208, 208, 208) : glass_mix(th->surface_alt, accent_color(), 48);
    u32 active_fg = a11y_high_contrast ? RGB(0, 0, 0)       : accent_color();
#else
    u32 gutter_bg = a11y_high_contrast ? RGB(236, 236, 236) : RGB(241, 245, 248);
    u32 sep_col   = a11y_high_contrast ? RGB(64, 64, 64)    : RGB(205, 214, 221);
    u32 fg        = a11y_high_contrast ? RGB(0, 0, 0)       : RGB(116, 130, 142);
    u32 active_bg = a11y_high_contrast ? RGB(208, 208, 208) : RGB(226, 235, 243);
    u32 active_fg = a11y_high_contrast ? RGB(0, 0, 0)       : accent_color();
#endif

    fill_rect(text_x + 1, text_y + 1, gw - 2, text_h - 2, gutter_bg);
    fill_rect(text_x + gw - 1, text_y + 1, 1, text_h - 2, sep_col);
    if (editor_node < 0 || rows <= 0) return;

    int win_active = (w >= windows && w < windows + MAX_WINDOWS && (int)(w - windows) == active_window);
    int cur = editor_cursor;
    if (cur < 0) cur = 0;
    if (cur > editor_len) cur = editor_len;
    int cursor_line = 1;
    for (int i = 0; i < cur; i++) {
        if (editor_buf[i] == '\n') cursor_line++;
    }

    int row = 0, col = 0, line_num = 1;
    if (row >= editor_scroll_row && row < editor_scroll_row + rows) {
        int py = text_y + 6 + (row - editor_scroll_row) * FONT_H;
        editor_draw_gutter_num(text_x, gw, py, text_y, text_h,
                               line_num, line_num == cursor_line, win_active,
                               gutter_bg, fg, active_bg, active_fg);
    }

    for (int i = 0; i < editor_len; i++) {
        char c = editor_buf[i];
        if (col >= columns && c != '\n') {
            row++;
            col = 0;
        }
        if (row >= editor_scroll_row + rows) break;
        if (c == '\n') {
            row++;
            col = 0;
            line_num++;
            if (row >= editor_scroll_row + rows) break;
            if (row >= editor_scroll_row) {
                int py = text_y + 6 + (row - editor_scroll_row) * FONT_H;
                editor_draw_gutter_num(text_x, gw, py, text_y, text_h,
                                       line_num, line_num == cursor_line, win_active,
                                       gutter_bg, fg, active_bg, active_fg);
            }
        } else {
            col++;
        }
    }
}

static void editor_format_stats(char *out, int cap)
{
    if (!out || cap <= 0) return;
    int len = editor_len;
    if (len < 0) len = 0;
    if (len > (int)FS_FILE_MAX) len = (int)FS_FILE_MAX;
    int cur = editor_cursor;
    if (cur < 0) cur = 0;
    if (cur > len) cur = len;

    u32 ln = 1, col = 1, total_lines = 1, words = 0;
    int in_word = 0;
    for (int i = 0; i < len; i++) {
        char c = editor_buf[i];
        if (i < cur) {
            if (c == '\n') {
                ln++;
                col = 1;
            } else if (c != '\r') {
                col++;
            }
        }
        if (c == '\n') total_lines++;
        int ws = (c == ' ' || c == '\t' || c == '\n' || c == '\r');
        if (!ws && !in_word) {
            words++;
            in_word = 1;
        } else if (ws) {
            in_word = 0;
        }
    }

    out[0] = 0;
    append_str(out, cap, "Ln ");
    append_u32(out, cap, ln);
    append_str(out, cap, ", Col ");
    append_u32(out, cap, col);
    append_str(out, cap, " | ");
    append_u32(out, cap, total_lines);
    append_str(out, cap, "L ");
    append_u32(out, cap, words);
    append_str(out, cap, "W ");
    append_u32(out, cap, (u32)len);
    append_str(out, cap, "B");
}

static void editor_goto_line(int target_line)
{
    if (target_line < 1) target_line = 1;
    int line = 1;
    int line_start = 0;
    for (int i = 0; i < editor_len; i++) {
        if (line == target_line) break;
        if (editor_buf[i] == '\n') {
            line++;
            line_start = i + 1;
        }
    }
    editor_cursor = line_start;
    editor_anchor = -1;
    editor_preferred_col = -1;
    editor_follow_cursor = 1;
}

static u32 editor_char_color(int index, int selected)
{
    if (selected) return RGB(255, 255, 255);
#ifdef SYSTEM_THEME_COUNT
    const struct SystemTheme *th = theme_active();
    u32 normal_col = th->editor_fg;
    u32 comment_col = a11y_high_contrast ? RGB(0, 0, 0)
                    : (th->is_dark ? RGB(104, 214, 152) : RGB(48, 112, 74));
#else
    u32 normal_col = a11y_high_contrast ? RGB(0, 0, 0) : RGB(22, 32, 38);
    u32 comment_col = a11y_high_contrast ? RGB(0, 0, 0) : RGB(48, 112, 74);
#endif
    if (a11y_high_contrast) return normal_col;
    if (index < 0 || index >= editor_len) return normal_col;

    int ls = index;
    int limit = index > 2048 ? index - 2048 : 0;
    while (ls > limit && editor_buf[ls - 1] != '\n') ls--;
    if (ls > 0 && editor_buf[ls - 1] != '\n') return normal_col;

    int p = ls;
    while (p < editor_len && (editor_buf[p] == ' ' || editor_buf[p] == '\t')) p++;
    if (p < editor_len && editor_buf[p] == '#') return comment_col;
    if (p + 1 < editor_len && editor_buf[p] == '/' && editor_buf[p + 1] == '/') return comment_col;
    return normal_col;
}

static int editor_match_at(int pos, const char *needle, int nlen)
{
    if (nlen <= 0 || pos < 0 || pos + nlen > editor_len) return 0;
    for (int i = 0; i < nlen; i++) {
        if (upper_char(editor_buf[pos + i]) != upper_char(needle[i])) return 0;
    }
    return 1;
}

static int editor_find_from(int start_pos, const char *needle, int nlen)
{
    if (nlen <= 0 || editor_len < nlen) return -1;
    if (start_pos < 0 || start_pos > editor_len) start_pos = 0;
    for (int step = 0; step <= editor_len; step++) {
        int pos = start_pos + step;
        if (pos > editor_len) pos -= (editor_len + 1);
        if (pos + nlen <= editor_len && editor_match_at(pos, needle, nlen)) return pos;
    }
    return -1;
}

static void editor_extra_close(void)
{
    editor_extra_mode = EDITOR_EXTRA_NONE;
    editor_extra_field = 0;
    editor_extra_selected = 0;
    editor_status = NULL;
}

static void editor_goto_open(void)
{
    if (editor_node < 0) {
        editor_status = "No document open.";
        return;
    }
    editor_finding = 0;
    u32 cur_line = 1;
    int cur = editor_cursor;
    if (cur < 0) cur = 0;
    if (cur > editor_len) cur = editor_len;
    for (int i = 0; i < cur; i++) {
        if (editor_buf[i] == '\n') cur_line++;
    }
    editor_goto_buf[0] = 0;
    append_u32(editor_goto_buf, sizeof(editor_goto_buf), cur_line);
    editor_extra_mode = EDITOR_EXTRA_GOTO;
    editor_extra_field = 0;
    editor_extra_selected = 1;
    editor_status = NULL;
}

static void editor_goto_submit(void)
{
    if (!editor_goto_buf[0]) {
        editor_status = "Enter a line number.";
        return;
    }
    int target = 0;
    for (int i = 0; editor_goto_buf[i]; i++) {
        char c = editor_goto_buf[i];
        if (c < '0' || c > '9') {
            editor_status = "Line number must be digits.";
            return;
        }
        if (target < 1000000) target = target * 10 + (c - '0');
    }
    if (target < 1) target = 1;
    editor_goto_line(target);
    editor_extra_close();
}

static void editor_replace_open(void)
{
    if (editor_node < 0) {
        editor_status = "No document open.";
        return;
    }
    editor_finding = 0;
    int start, end;
    editor_selection(&start, &end);
    if (end > start && end - start < (int)sizeof(editor_find)) {
        int has_nl = 0;
        for (int i = start; i < end; i++) {
            if (editor_buf[i] == '\n' || editor_buf[i] == '\r') {
                has_nl = 1;
                break;
            }
        }
        if (!has_nl) {
            k_memcpy(editor_find, editor_buf + start, (u32)(end - start));
            editor_find[end - start] = 0;
        }
    }
    editor_extra_mode = EDITOR_EXTRA_REPLACE;
    editor_extra_field = 0;
    editor_extra_selected = 1;
    editor_status = NULL;
}

static void editor_replace_find_only(void)
{
    int nlen = k_strlen(editor_find);
    if (nlen <= 0) {
        editor_status = "Enter text to find.";
        return;
    }
    int start, end;
    editor_selection(&start, &end);
    int pos = editor_find_from(end, editor_find, nlen);
    if (pos < 0) {
        editor_status = "No match in this document.";
        return;
    }
    editor_anchor = pos;
    editor_cursor = pos + nlen;
    editor_follow_cursor = 1;
    editor_status = NULL;
}

static void editor_replace_next(void)
{
    if (editor_node < 0) {
        editor_status = "No document open.";
        return;
    }
    int nlen = k_strlen(editor_find);
    if (nlen <= 0) {
        editor_status = "Enter text to find.";
        return;
    }
    int rlen = k_strlen(editor_repl_buf);
    int start, end;
    editor_selection(&start, &end);

    if (end - start != nlen || !editor_match_at(start, editor_find, nlen)) {
        int pos = editor_find_from(start, editor_find, nlen);
        if (pos < 0) {
            editor_status = "No match in this document.";
            return;
        }
        editor_anchor = pos;
        editor_cursor = pos + nlen;
        start = pos;
        end = pos + nlen;
    }

    if (editor_len - (end - start) + rlen > (int)FS_FILE_MAX) {
        editor_status = "Document is full. Replace canceled.";
        return;
    }

    editor_replace(editor_repl_buf, rlen);
    int next = editor_find_from(editor_cursor, editor_find, nlen);
    if (next >= 0) {
        editor_anchor = next;
        editor_cursor = next + nlen;
        editor_follow_cursor = 1;
        editor_status = "Replaced. Next match selected.";
    } else {
        editor_status = "Replaced. No more matches.";
    }
}

static void editor_replace_all(void)
{
    if (editor_node < 0) {
        editor_status = "No document open.";
        return;
    }
    int nlen = k_strlen(editor_find);
    if (nlen <= 0) {
        editor_status = "Enter text to find.";
        return;
    }
    int rlen = k_strlen(editor_repl_buf);
    int out_len = 0;
    u32 count = 0;
    int i = 0;
    while (i < editor_len) {
        if (i + nlen <= editor_len && editor_match_at(i, editor_find, nlen)) {
            if (out_len + rlen > (int)FS_FILE_MAX) {
                editor_status = "Replace exceeds 64 KiB limit. Canceled.";
                return;
            }
            if (rlen > 0) k_memcpy(editor_disk_text + out_len, editor_repl_buf, (u32)rlen);
            out_len += rlen;
            i += nlen;
            count++;
        } else {
            if (out_len + 1 > (int)FS_FILE_MAX) {
                editor_status = "Replace exceeds 64 KiB limit. Canceled.";
                return;
            }
            editor_disk_text[out_len++] = editor_buf[i++];
        }
    }

    if (!count) {
        editor_status = "No match in this document.";
        return;
    }

    editor_disk_text[out_len] = 0;
    if (edit_count > 0 && edit_position >= 0) {
        struct EditSnapshot *before = &editor_history[(edit_first + edit_position) % EDIT_HISTORY];
        before->cursor = editor_cursor;
        before->anchor = editor_anchor;
    }
    k_memcpy(editor_buf, editor_disk_text, (u32)(out_len + 1));
    editor_len = out_len;
    if (editor_cursor > editor_len) editor_cursor = editor_len;
    editor_anchor = -1;
    editor_preferred_col = -1;
    editor_follow_cursor = 1;
    editor_dirty = editor_differs();
    editor_snapshot();

    editor_extra_msg[0] = 0;
    append_str(editor_extra_msg, sizeof(editor_extra_msg), "Replaced ");
    append_u32(editor_extra_msg, sizeof(editor_extra_msg), count);
    append_str(editor_extra_msg, sizeof(editor_extra_msg), count == 1 ? " match." : " matches.");
    editor_status = editor_extra_msg;
}

static void editor_saveas_open(void)
{
    if (editor_node < 0) {
        editor_status = "No document open.";
        return;
    }
    editor_finding = 0;
    str_copy(editor_saveas_buf, editor_path, sizeof(editor_saveas_buf));
    editor_extra_mode = EDITOR_EXTRA_SAVEAS;
    editor_extra_field = 0;
    editor_extra_selected = 0;
    editor_status = NULL;
}

static void editor_saveas_submit(void)
{
    if (editor_node < 0) {
        editor_status = "No document open.";
        return;
    }
    if (!editor_saveas_buf[0]) {
        editor_status = "Enter a file path.";
        return;
    }
    int existing = fs_resolve(editor_saveas_buf);
    if (existing >= 0 && existing != editor_node) {
        editor_status = "File exists. Choose a new path.";
        return;
    }
    if (existing == editor_node) {
        if (!editor_save()) return;
        editor_extra_close();
        editor_status = "Document saved.";
        notify_post("Editor Saved", editor_path, NOTIFY_OK);
        return;
    }
    if (!fs_write_file(editor_saveas_buf, (const u8 *)editor_buf, (u32)editor_len)) {
        editor_status = "Save failed. Check folder and filename.";
        return;
    }
    int node = fs_resolve(editor_saveas_buf);
    if (node < 0) {
        editor_status = "Save failed. Check folder and filename.";
        return;
    }
    editor_pending = EDITOR_NO_ACTION;
    editor_node = node;
    fs_path_for_node(editor_node, editor_path, sizeof(editor_path));
    str_copy(editor_saved_text, editor_buf, sizeof(editor_saved_text));
    editor_dirty = 0;
    editor_extra_close();
    editor_status = "Document saved.";
    notify_post("Editor Saved", editor_path, NOTIFY_OK);
}

static void editor_duplicate_line(void)
{
    if (editor_node < 0) {
        editor_status = "No document open.";
        return;
    }
    int cur = editor_cursor;
    if (cur < 0) cur = 0;
    if (cur > editor_len) cur = editor_len;
    int line_start = cur;
    while (line_start > 0 && editor_buf[line_start - 1] != '\n') line_start--;
    int line_end = cur;
    while (line_end < editor_len && editor_buf[line_end] != '\n') line_end++;
    int line_len = line_end - line_start;
    if (editor_len + 1 + line_len > (int)FS_FILE_MAX) {
        editor_status = "Document is full. Cannot duplicate line.";
        return;
    }

    int col = cur - line_start;
    int old_cursor = editor_cursor;
    int old_anchor = editor_anchor;
    editor_disk_text[0] = '\n';
    if (line_len > 0) k_memcpy(editor_disk_text + 1, editor_buf + line_start, (u32)line_len);
    editor_anchor = -1;
    editor_cursor = line_end;
    editor_replace(editor_disk_text, 1 + line_len);

    if (edit_count >= 2 && edit_position > 0) {
        struct EditSnapshot *prev = &editor_history[(edit_first + edit_position - 1) % EDIT_HISTORY];
        prev->cursor = old_cursor;
        prev->anchor = old_anchor;
    }
    editor_cursor = line_end + 1 + col;
    if (editor_cursor > editor_len) editor_cursor = editor_len;
    if (edit_count > 0 && edit_position >= 0) {
        struct EditSnapshot *now = &editor_history[(edit_first + edit_position) % EDIT_HISTORY];
        now->cursor = editor_cursor;
        now->anchor = -1;
    }
    editor_follow_cursor = 1;
}

static void editor_extra_dialog_rect(struct Window *w, int *dx, int *dy, int *dw, int *dh)
{
    int h = editor_extra_mode == EDITOR_EXTRA_REPLACE ? 116 : 92;
    int max_w = w->w - 16;
    if (max_w < 160) max_w = w->w - 8;
    int target_w = editor_extra_mode == EDITOR_EXTRA_GOTO ? 250 : 340;
    int width = max_w < target_w ? max_w : target_w;
    if (width < 120) width = 120;
    int x = w->x + (w->w - width) / 2;
    int y = w->y + TITLEBAR_H + (w->h - TITLEBAR_H - h) / 2;
    if (y < w->y + TITLEBAR_H + 4) y = w->y + TITLEBAR_H + 4;
    *dx = x;
    *dy = y;
    *dw = width;
    *dh = h;
}

static void editor_draw_input_field(int x, int y, int w, int h, const char *text, int active, int selected)
{
    u32 bg = (active && selected) ? RGB(202, 222, 240) : RGB(255, 255, 255);
    u32 fg = a11y_high_contrast ? RGB(0, 0, 0) : RGB(20, 32, 42);
    u32 border = active ? accent_color() : RGB(150, 166, 180);
    fill_rect(x, y, w, h, bg);
    draw_rect(x, y, w, h, border);
    int inner_w = w - 8;
    if (inner_w < FONT_W) return;
    int max_chars = inner_w / FONT_W;
    int len = k_strlen(text);
    int show_caret = active && !selected;
    int reserve = show_caret ? 1 : 0;
    int start = 0;
    if (len + reserve > max_chars) start = len + reserve - max_chars;
    char view[136];
    str_copy(view, text + start, sizeof(view));
    if (show_caret) append_str(view, sizeof(view), "_");
    wm_text_fit(x + 4, y + (h - FONT_H) / 2, inner_w, view, fg, bg);
}

static void editor_extra_draw_overlay(struct Window *w)
{
    if (!w || editor_extra_mode == EDITOR_EXTRA_NONE) return;
    if (editor_node < 0) {
        editor_extra_close();
        return;
    }
    if (editor_pending != EDITOR_NO_ACTION) return;

    int dx, dy, dw, dh;
    editor_extra_dialog_rect(w, &dx, &dy, &dw, &dh);
    glass_dialog(dx, dy, dw, dh);

    if (editor_extra_mode == EDITOR_EXTRA_GOTO) {
        wm_text_fit(dx + 10, dy + 7, dw - 20, "Go to Line", 0xffffff, GLASS_TEXT);
        editor_draw_input_field(dx + 8, dy + 24, dw - 16, 20,
                                editor_goto_buf, 1, editor_extra_selected);
        wm_text_fit(dx + 10, dy + 48, dw - 20,
                    editor_status ? editor_status : "Type line number, Enter to jump",
                    0xd3e6ff, GLASS_TEXT);
        int bw = (dw - 22) / 2;
        glass_choice(dx + 8, dy + 64, bw, 22, "Jump", 1);
        glass_choice(dx + 14 + bw, dy + 64, dw - 22 - bw, 22, "Cancel", 0);
    } else if (editor_extra_mode == EDITOR_EXTRA_REPLACE) {
        wm_text_fit(dx + 10, dy + 6, dw - 20, "Find & Replace", 0xffffff, GLASS_TEXT);
        wm_text_fit(dx + 8, dy + 26, 62, "Find",
                    editor_extra_field == 0 ? 0xffffff : 0xc0d8f5, GLASS_TEXT);
        editor_draw_input_field(dx + 72, dy + 22, dw - 80, 20,
                                editor_find, editor_extra_field == 0, editor_extra_selected);
        wm_text_fit(dx + 8, dy + 50, 62, "Replace",
                    editor_extra_field == 1 ? 0xffffff : 0xc0d8f5, GLASS_TEXT);
        editor_draw_input_field(dx + 72, dy + 46, dw - 80, 20,
                                editor_repl_buf, editor_extra_field == 1, editor_extra_selected);
        wm_text_fit(dx + 10, dy + 70, dw - 20,
                    editor_status ? editor_status : "Tab field  Enter next  Ctrl+R all  Esc",
                    0xd3e6ff, GLASS_TEXT);
        int bw = (dw - 24) / 3;
        glass_choice(dx + 8, dy + 88, bw, 22, "Replace", 1);
        glass_choice(dx + 12 + bw, dy + 88, bw, 22, "All", 0);
        glass_choice(dx + 16 + 2 * bw, dy + 88, dw - 24 - 2 * bw, 22, "Close", 0);
    } else if (editor_extra_mode == EDITOR_EXTRA_SAVEAS) {
        wm_text_fit(dx + 10, dy + 7, dw - 20, "Save As", 0xffffff, GLASS_TEXT);
        editor_draw_input_field(dx + 8, dy + 24, dw - 16, 20,
                                editor_saveas_buf, 1, editor_extra_selected);
        wm_text_fit(dx + 10, dy + 48, dw - 20,
                    editor_status ? editor_status : "Enter new file path, Esc to cancel",
                    0xd3e6ff, GLASS_TEXT);
        int bw = (dw - 22) / 2;
        glass_choice(dx + 8, dy + 64, bw, 22, "Save", 1);
        glass_choice(dx + 14 + bw, dy + 64, dw - 22 - bw, 22, "Cancel", 0);
    }
}

static void editor_extra_edit_buf(char *buf, int cap, int key, int digits_only)
{
    int len = k_strlen(buf);
    if (key == 1 && !keyboard_alt) {
        editor_extra_selected = 1;
        return;
    }
    if (key == KEY_BACKSPACE || key == KEY_DELETE) {
        if (editor_extra_selected) buf[0] = 0;
        else if (len > 0) buf[len - 1] = 0;
        editor_extra_selected = 0;
        editor_status = NULL;
        return;
    }
    if (!keyboard_alt && key >= 32 && key <= 126) {
        if (digits_only && (key < '0' || key > '9')) return;
        if (editor_extra_selected) {
            len = 0;
            buf[0] = 0;
        }
        int max_len = digits_only ? (cap - 1 < 7 ? cap - 1 : 7) : cap - 1;
        if (len < max_len) {
            buf[len] = (char)key;
            buf[len + 1] = 0;
        }
        editor_extra_selected = 0;
        editor_status = NULL;
    }
}

static int editor_extra_key(int key)
{
    if (editor_pending != EDITOR_NO_ACTION) return 0;

    if (editor_extra_mode != EDITOR_EXTRA_NONE) {
        if (editor_node < 0) {
            editor_extra_close();
            return 0;
        }
        if (key == KEY_F2 || key == KEY_F3 || key == KEY_F5 || key == KEY_F6) return 0;
        if (key == KEY_ESC) {
            editor_extra_close();
            return 1;
        }
        if (editor_extra_mode == EDITOR_EXTRA_GOTO) {
            if (key == KEY_ENTER) editor_goto_submit();
            else editor_extra_edit_buf(editor_goto_buf, (int)sizeof(editor_goto_buf), key, 1);
            return 1;
        }
        if (editor_extra_mode == EDITOR_EXTRA_REPLACE) {
            if (key == KEY_TAB || key == KEY_UP || key == KEY_DOWN) {
                editor_extra_field = editor_extra_field ? 0 : 1;
                editor_extra_selected = 1;
                editor_status = NULL;
            } else if (key == KEY_ENTER) {
                if (keyboard_shift) editor_replace_find_only();
                else editor_replace_next();
            } else if (key == 18 && !keyboard_alt) {
                editor_replace_all();
            } else if (editor_extra_field == 0) {
                editor_extra_edit_buf(editor_find, (int)sizeof(editor_find), key, 0);
            } else {
                editor_extra_edit_buf(editor_repl_buf, (int)sizeof(editor_repl_buf), key, 0);
            }
            return 1;
        }
        if (editor_extra_mode == EDITOR_EXTRA_SAVEAS) {
            if (key == KEY_ENTER) editor_saveas_submit();
            else editor_extra_edit_buf(editor_saveas_buf, (int)sizeof(editor_saveas_buf), key, 0);
            return 1;
        }
        return 1;
    }

    /* Toggle line numbers gutter: Alt+L or Ctrl+G (key 7). */
    if ((keyboard_alt && !keyboard_ctrl && (key == 'l' || key == 'L')) ||
        (key == 7 && !keyboard_alt)) {
        editor_show_lines = !editor_show_lines;
        editor_status = editor_show_lines ? "Line numbers on." : "Line numbers off.";
        return 1;
    }

    /* Go to Line: Ctrl+L (key 12). */
    if (key == 12 && !keyboard_alt) {
        editor_goto_open();
        return 1;
    }

    /* Find & Replace: Ctrl+H (key 8). */
    if (key == 8 && !keyboard_alt) {
        editor_replace_open();
        return 1;
    }

    /* Save As: Alt+S or Ctrl+W (key 23). */
    if ((keyboard_alt && !keyboard_ctrl && (key == 's' || key == 'S')) ||
        (key == 23 && !keyboard_alt)) {
        editor_saveas_open();
        return 1;
    }

    /* Duplicate Current Line: Ctrl+D (key 4). */
    if (key == 4 && !keyboard_alt && !editor_finding) {
        editor_duplicate_line();
        return 1;
    }

    return 0;
}

static int editor_extra_click(struct Window *w, int mx, int my)
{
    if (!w || editor_extra_mode == EDITOR_EXTRA_NONE || editor_pending != EDITOR_NO_ACTION) return 0;
    if (editor_node < 0) {
        editor_extra_close();
        return 0;
    }

    int dx, dy, dw, dh;
    editor_extra_dialog_rect(w, &dx, &dy, &dw, &dh);

    if (editor_extra_mode == EDITOR_EXTRA_GOTO) {
        int bw = (dw - 22) / 2;
        if (point_in_rect(mx, my, dx + 8, dy + 24, dw - 16, 20)) {
            editor_extra_selected = 0;
        } else if (point_in_rect(mx, my, dx + 8, dy + 64, bw, 22)) {
            editor_goto_submit();
        } else if (point_in_rect(mx, my, dx + 14 + bw, dy + 64, dw - 22 - bw, 22)) {
            editor_extra_close();
        }
        return 1;
    }

    if (editor_extra_mode == EDITOR_EXTRA_REPLACE) {
        int bw = (dw - 24) / 3;
        if (point_in_rect(mx, my, dx + 72, dy + 22, dw - 80, 20)) {
            editor_extra_field = 0;
            editor_extra_selected = 0;
        } else if (point_in_rect(mx, my, dx + 72, dy + 46, dw - 80, 20)) {
            editor_extra_field = 1;
            editor_extra_selected = 0;
        } else if (point_in_rect(mx, my, dx + 8, dy + 88, bw, 22)) {
            editor_replace_next();
        } else if (point_in_rect(mx, my, dx + 12 + bw, dy + 88, bw, 22)) {
            editor_replace_all();
        } else if (point_in_rect(mx, my, dx + 16 + 2 * bw, dy + 88, dw - 24 - 2 * bw, 22)) {
            editor_extra_close();
        }
        return 1;
    }

    if (editor_extra_mode == EDITOR_EXTRA_SAVEAS) {
        int bw = (dw - 22) / 2;
        if (point_in_rect(mx, my, dx + 8, dy + 24, dw - 16, 20)) {
            editor_extra_selected = 0;
        } else if (point_in_rect(mx, my, dx + 8, dy + 64, bw, 22)) {
            editor_saveas_submit();
        } else if (point_in_rect(mx, my, dx + 14 + bw, dy + 64, dw - 22 - bw, 22)) {
            editor_extra_close();
        }
        return 1;
    }

    return 1;
}
