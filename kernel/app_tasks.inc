/*
 * Persistent Tasks, Checklist & Quick Notes Organizer for VibeOS.
 * Stored in /home/user/tasks.txt using human-readable lines:
 *   [x] !1 Task title
 *   [ ] !2 Task title
 * Priority values: 1=High, 2=Med, 3=Low.
 */

#define TASKS_MAX 48
#define TASKS_PATH "/home/user/tasks.txt"
#define TASK_ROW_H 24

struct TaskItem {
    char text[76];
    u8 done;
    u8 priority;
};

static struct TaskItem task_items[TASKS_MAX];
static int task_count, task_sel, task_scroll, task_filter;
static int task_adding;
static char task_input[76];
static char task_status[64];
static int task_vis_rows, task_follow_sel;

struct TasksRect {
    int x, y, w, h;
};

struct TasksLayout {
    int valid;
    int compact;
    struct TasksRect btn_all;
    struct TasksRect btn_active;
    struct TasksRect btn_done;
    struct TasksRect btn_new;
    struct TasksRect btn_clear;
    struct TasksRect btn_copy;
    int prog_x, prog_y, prog_w;
    int list_x, list_y, list_w, list_h;
    int inner_x, inner_y, inner_w, inner_h;
    int sb_x, sb_y, sb_w, sb_h;
    int cb_x, cb_w;
    int pri_x, pri_hit_w;
    int txt_x, txt_w;
    int vis_rows;
    int add_y;
    struct TasksRect add_input;
    struct TasksRect add_ok;
    struct TasksRect add_cancel;
    int hint_y;
    int status_y;
};

static u8 task_clamp_priority(u8 p)
{
    return (p >= 1 && p <= 3) ? p : 2;
}

static const char *task_priority_label(u8 p)
{
    if (p == 1) return "HIGH";
    if (p == 3) return "LOW";
    return "MED";
}

static u32 task_priority_bg(u8 p)
{
    if (p == 1) return RGB(210, 58, 58);
    if (p == 3) return RGB(48, 122, 204);
    return RGB(214, 138, 24);
}

static int task_matches_filter(int idx)
{
    if (idx < 0 || idx >= task_count) return 0;
    if (task_filter == 1) return !task_items[idx].done;
    if (task_filter == 2) return task_items[idx].done != 0;
    return 1;
}

static int tasks_filtered(int *out)
{
    int n = 0;
    for (int i = 0; i < task_count; i++) {
        if (task_matches_filter(i)) {
            if (out) out[n] = i;
            n++;
        }
    }
    return n;
}

static int tasks_done_count(void)
{
    int done = 0;
    for (int i = 0; i < task_count; i++) {
        if (task_items[i].done) done++;
    }
    return done;
}

static void tasks_set_status_count(const char *prefix, int count, const char *suffix)
{
    str_copy(task_status, prefix, sizeof(task_status));
    if (count >= 0) append_u32(task_status, sizeof(task_status), (u32)count);
    if (suffix && *suffix) append_str(task_status, sizeof(task_status), suffix);
}

static void tasks_clamp_sel(void)
{
    int n = tasks_filtered(NULL);
    if (n <= 0) {
        task_sel = 0;
        task_scroll = 0;
        return;
    }
    if (task_sel >= n) task_sel = n - 1;
    if (task_sel < 0) task_sel = 0;
}

static int tasks_serialize(char *buf, int cap, const int *indices, int count)
{
    int pos = 0;
    if (cap <= 0) return 0;
    for (int i = 0; i < count; i++) {
        int idx = indices ? indices[i] : i;
        if (idx < 0 || idx >= task_count) continue;
        const struct TaskItem *it = &task_items[idx];
        u8 pri = task_clamp_priority(it->priority);
        int tlen = k_strlen(it->text);
        /* Need: "[x] !1 " (7 bytes) + text + "\n" (1 byte) + NUL safety */
        if (pos + 8 + tlen >= cap) break;
        buf[pos++] = '[';
        buf[pos++] = it->done ? 'x' : ' ';
        buf[pos++] = ']';
        buf[pos++] = ' ';
        buf[pos++] = '!';
        buf[pos++] = (char)('0' + pri);
        buf[pos++] = ' ';
        for (int j = 0; j < tlen; j++) {
            char c = it->text[j];
            if (c == '\r' || c == '\n') c = ' ';
            buf[pos++] = c;
        }
        buf[pos++] = '\n';
    }
    buf[pos] = 0;
    return pos;
}

static void app_tasks_load(void)
{
    u8 *buf = file_buf;
    u32 size = 0;
    task_count = 0;
    task_sel = 0;
    task_scroll = 0;
    task_adding = 0;
    task_input[0] = 0;
    task_follow_sel = 0;

    if (!fs_read_file(TASKS_PATH, buf, 4095u, &size)) {
        if (fs_resolve(TASKS_PATH) >= 0) {
            str_copy(task_status, "tasks.txt too large (>4 KiB)", sizeof(task_status));
        } else {
            str_copy(task_status, "Ready - press N or + New to add a task", sizeof(task_status));
        }
        return;
    }
    buf[size] = 0;

    u32 pos = 0;
    while (pos < size && task_count < TASKS_MAX) {
        u32 start = pos;
        while (pos < size && buf[pos] != '\n') pos++;
        u32 end = pos;
        if (pos < size && buf[pos] == '\n') pos++;

        while (end > start && (buf[end - 1] == '\r' || buf[end - 1] == ' ' || buf[end - 1] == '\t')) {
            end--;
        }
        while (start < end && (buf[start] == ' ' || buf[start] == '\t')) {
            start++;
        }
        if (start >= end) continue;

        u8 done = 0;
        u8 pri = 2;
        if (start + 3 <= end && buf[start] == '[' && buf[start + 2] == ']' &&
            (buf[start + 1] == 'x' || buf[start + 1] == 'X' || buf[start + 1] == ' ')) {
            done = (buf[start + 1] == 'x' || buf[start + 1] == 'X') ? 1 : 0;
            start += 3;
            while (start < end && (buf[start] == ' ' || buf[start] == '\t')) start++;
        }
        if (start + 2 <= end && buf[start] == '!' && buf[start + 1] >= '1' && buf[start + 1] <= '3' &&
            (start + 2 == end || buf[start + 2] == ' ' || buf[start + 2] == '\t')) {
            pri = (u8)(buf[start + 1] - '0');
            start += 2;
            while (start < end && (buf[start] == ' ' || buf[start] == '\t')) start++;
        }
        if (start >= end) continue;

        struct TaskItem *it = &task_items[task_count];
        int cap = (int)sizeof(it->text) - 1;
        int len = 0;
        while (start < end && len < cap) {
            u8 ch = buf[start++];
            it->text[len++] = (ch >= 32 && ch <= 126) ? (char)ch : ' ';
        }
        while (len > 0 && it->text[len - 1] == ' ') len--;
        if (len == 0) continue;
        it->text[len] = 0;
        it->done = done;
        it->priority = pri;
        task_count++;
    }

    if (task_count == 0) {
        str_copy(task_status, "No tasks yet - press N to add", sizeof(task_status));
    } else {
        tasks_set_status_count("Loaded ", task_count, task_count == 1 ? " task" : " tasks");
    }
}

static int app_tasks_save(void)
{
    char *buf = (char *)file_buf;
    int len = tasks_serialize(buf, 4096, NULL, task_count);
    if (!fs_is_dir(fs_resolve("/home"))) {
        fs_mkdir_path("/home");
    }
    if (!fs_is_dir(fs_resolve("/home/user"))) {
        fs_mkdir_path("/home/user");
    }
    return fs_write_file(TASKS_PATH, (const u8 *)buf, (u32)len);
}

static void app_tasks_copy(void)
{
    char *buf = (char *)file_buf;
    int vis[TASKS_MAX];
    int n = tasks_filtered(vis);
    if (n <= 0) {
        str_copy(task_status, "No tasks in view to copy", sizeof(task_status));
        return;
    }
    int len = tasks_serialize(buf, 4096, vis, n);
    clipboard_set(buf, len);
    tasks_set_status_count("Copied ", n, n == 1 ? " task to clipboard" : " tasks to clipboard");
}

static void app_tasks_init(void)
{
    k_memset(task_items, 0, sizeof(task_items));
    task_count = 0;
    task_sel = 0;
    task_scroll = 0;
    task_filter = 0;
    task_adding = 0;
    task_input[0] = 0;
    task_status[0] = 0;
    task_vis_rows = 8;
    task_follow_sel = 0;
    app_tasks_load();
}

static void tasks_set_filter(int filter)
{
    if (filter < 0 || filter > 2) filter = 0;
    task_filter = filter;
    task_sel = 0;
    task_scroll = 0;
    task_follow_sel = 1;
    str_copy(task_status,
             filter == 0 ? "Filter: All" : filter == 1 ? "Filter: Active" : "Filter: Done",
             sizeof(task_status));
}

static void tasks_start_add(void)
{
    if (task_count >= TASKS_MAX) {
        str_copy(task_status, "Task list full (48 max)", sizeof(task_status));
        return;
    }
    task_adding = 1;
    task_input[0] = 0;
    str_copy(task_status, "Type task title, Enter to save, Esc to cancel", sizeof(task_status));
}

static void tasks_commit_add(void)
{
    int start = 0;
    int end = k_strlen(task_input);
    while (start < end && task_input[start] == ' ') start++;
    while (end > start && task_input[end - 1] == ' ') end--;

    task_adding = 0;
    if (start >= end) {
        task_input[0] = 0;
        str_copy(task_status, "Empty task discarded", sizeof(task_status));
        return;
    }
    if (task_count >= TASKS_MAX) {
        task_input[0] = 0;
        str_copy(task_status, "Task list full (48 max)", sizeof(task_status));
        return;
    }

    struct TaskItem *it = &task_items[task_count];
    int len = end - start;
    if (len >= (int)sizeof(it->text)) len = (int)sizeof(it->text) - 1;
    for (int i = 0; i < len; i++) {
        it->text[i] = task_input[start + i];
    }
    it->text[len] = 0;
    it->done = 0;
    it->priority = 2;
    task_count++;
    task_input[0] = 0;

    if (task_filter == 2) task_filter = 0;
    int n = tasks_filtered(NULL);
    task_sel = n > 0 ? n - 1 : 0;
    task_follow_sel = 1;

    if (app_tasks_save()) {
        str_copy(task_status, "Task added & saved", sizeof(task_status));
    } else {
        str_copy(task_status, "Task added (save failed)", sizeof(task_status));
    }
}

static void tasks_toggle_item(int idx)
{
    if (idx < 0 || idx >= task_count) return;
    task_items[idx].done = task_items[idx].done ? 0 : 1;
    int now_done = task_items[idx].done;
    tasks_clamp_sel();
    task_follow_sel = 1;
    if (app_tasks_save()) {
        str_copy(task_status, now_done ? "Marked done & saved" : "Marked active & saved", sizeof(task_status));
    } else {
        str_copy(task_status, now_done ? "Marked done (save failed)" : "Marked active (save failed)", sizeof(task_status));
    }
}

static void tasks_cycle_priority(int idx)
{
    if (idx < 0 || idx >= task_count) return;
    u8 p = task_clamp_priority(task_items[idx].priority);
    p = (p == 1) ? 2 : (p == 2) ? 3 : 1;
    task_items[idx].priority = p;
    if (app_tasks_save()) {
        str_copy(task_status,
                 p == 1 ? "Priority: HIGH (saved)" : p == 2 ? "Priority: MED (saved)" : "Priority: LOW (saved)",
                 sizeof(task_status));
    } else {
        str_copy(task_status, "Priority changed (save failed)", sizeof(task_status));
    }
}

static void tasks_delete_item(int idx)
{
    if (idx < 0 || idx >= task_count) return;
    for (int i = idx; i + 1 < task_count; i++) {
        k_memcpy(&task_items[i], &task_items[i + 1], sizeof(struct TaskItem));
    }
    task_count--;
    tasks_clamp_sel();
    task_follow_sel = 1;
    if (app_tasks_save()) {
        str_copy(task_status, "Task removed & saved", sizeof(task_status));
    } else {
        str_copy(task_status, "Task removed (save failed)", sizeof(task_status));
    }
}

static void tasks_clear_done(void)
{
    int keep = 0;
    int removed = 0;
    for (int i = 0; i < task_count; i++) {
        if (task_items[i].done) {
            removed++;
        } else {
            if (keep != i) {
                k_memcpy(&task_items[keep], &task_items[i], sizeof(struct TaskItem));
            }
            keep++;
        }
    }
    task_count = keep;
    if (removed == 0) {
        str_copy(task_status, "No completed tasks to clear", sizeof(task_status));
        return;
    }
    tasks_clamp_sel();
    task_follow_sel = 1;
    if (app_tasks_save()) {
        tasks_set_status_count("Cleared ", removed, removed == 1 ? " completed task" : " completed tasks");
    } else {
        tasks_set_status_count("Cleared ", removed, " (save failed)");
    }
}

static void tasks_layout(int cx, int cy, int cw, int ch, struct TasksLayout *lo)
{
    k_memset(lo, 0, sizeof(*lo));
    if (cw < 120 || ch < 100) return;
    lo->valid = 1;

    int pad = 8;
    int x = cx + pad;
    int w = cw - pad * 2;
    int bar_y = cy + 6;
    int bar_h = 24;

    if (w >= 372) {
        lo->compact = 0;
        lo->btn_all    = (struct TasksRect){x, bar_y, 40, bar_h};
        lo->btn_active = (struct TasksRect){x + 44, bar_y, 62, bar_h};
        lo->btn_done   = (struct TasksRect){x + 110, bar_y, 48, bar_h};

        int rx = x + w;
        lo->btn_copy  = (struct TasksRect){rx - 48, bar_y, 48, bar_h};
        lo->btn_clear = (struct TasksRect){rx - 48 - 4 - 94, bar_y, 94, bar_h};
        lo->btn_new   = (struct TasksRect){rx - 48 - 4 - 94 - 4 - 56, bar_y, 56, bar_h};
    } else {
        lo->compact = 1;
        int gap = 3;
        int bw = (w - gap * 5) / 6;
        if (bw < 16) bw = 16;
        lo->btn_all    = (struct TasksRect){x + (bw + gap) * 0, bar_y, bw, bar_h};
        lo->btn_active = (struct TasksRect){x + (bw + gap) * 1, bar_y, bw, bar_h};
        lo->btn_done   = (struct TasksRect){x + (bw + gap) * 2, bar_y, bw, bar_h};
        lo->btn_new    = (struct TasksRect){x + (bw + gap) * 3, bar_y, bw, bar_h};
        lo->btn_clear  = (struct TasksRect){x + (bw + gap) * 4, bar_y, bw, bar_h};
        lo->btn_copy   = (struct TasksRect){x + (bw + gap) * 5, bar_y, w - (bw + gap) * 5, bar_h};
    }

    lo->prog_x = x;
    lo->prog_y = bar_y + bar_h + 6;
    lo->prog_w = w;

    int status_h = UI_STATUS_H;
    lo->status_y = cy + ch - status_h - 2;
    if (task_adding) {
        lo->add_y = lo->status_y - 30;
        int ok_w = 44;
        int cancel_w = 54;
        int label_w = 38;
        int inp_x = x + label_w;
        int inp_w = w - label_w - ok_w - cancel_w - 10;
        if (inp_w < 30) inp_w = 30;
        lo->add_input  = (struct TasksRect){inp_x, lo->add_y + 2, inp_w, 22};
        lo->add_ok     = (struct TasksRect){inp_x + inp_w + 5, lo->add_y + 2, ok_w, 22};
        lo->add_cancel = (struct TasksRect){inp_x + inp_w + 5 + ok_w + 5, lo->add_y + 2, cancel_w, 22};
        lo->hint_y = lo->add_y;
    } else {
        lo->hint_y = lo->status_y - 18;
        lo->add_y = lo->hint_y;
    }

    lo->list_x = x;
    lo->list_y = lo->prog_y + 26;
    lo->list_w = w;
    lo->list_h = (task_adding ? lo->add_y : lo->hint_y) - lo->list_y - 4;
    if (lo->list_h < TASK_ROW_H + 4) lo->list_h = TASK_ROW_H + 4;

    lo->sb_w = UI_SCROLL_W;
    lo->sb_x = lo->list_x + lo->list_w - 1 - lo->sb_w;
    lo->sb_y = lo->list_y + 1;
    lo->sb_h = lo->list_h - 2;

    lo->inner_x = lo->list_x + 1;
    lo->inner_y = lo->list_y + 1;
    lo->inner_w = lo->list_w - 2 - lo->sb_w;
    lo->inner_h = lo->list_h - 2;

    lo->vis_rows = lo->inner_h / TASK_ROW_H;
    if (lo->vis_rows < 1) lo->vis_rows = 1;

    lo->cb_x = lo->inner_x + 7;
    lo->cb_w = 28;
    lo->pri_x = lo->cb_x + lo->cb_w + 6;
    lo->pri_hit_w = 46;
    lo->txt_x = lo->pri_x + lo->pri_hit_w + 4;
    lo->txt_w = (lo->inner_x + lo->inner_w) - lo->txt_x - 6;
    if (lo->txt_w < 0) lo->txt_w = 0;
}

static int tasks_in_rect(int mx, int my, struct TasksRect r)
{
    return point_in_rect(mx, my, r.x, r.y, r.w, r.h);
}

static void tasks_draw_btn(struct TasksRect r, const char *label, int active)
{
    int hovered = tasks_in_rect(ui_hover_x, ui_hover_y, r);
    ui_button(r.x, r.y, r.w, r.h, label, active, hovered);
}

static void app_tasks_draw(struct Window *w, int cx, int cy, int cw, int ch)
{
    (void)w;
    fill_rect(cx, cy, cw, ch, RGB(243, 246, 247));

    struct TasksLayout lo;
    tasks_layout(cx, cy, cw, ch, &lo);
    if (!lo.valid) return;

    task_vis_rows = lo.vis_rows;

    /* Top toolbar: filter pills + action buttons. */
    tasks_draw_btn(lo.btn_all,    "All",                              task_filter == 0);
    tasks_draw_btn(lo.btn_active, lo.compact ? "Act" : "Active",      task_filter == 1);
    tasks_draw_btn(lo.btn_done,   lo.compact ? "Don" : "Done",        task_filter == 2);
    tasks_draw_btn(lo.btn_new,    lo.compact ? "+New" : "+ New",      task_adding);
    tasks_draw_btn(lo.btn_clear,  lo.compact ? "Clr" : "Clear Done",  0);
    tasks_draw_btn(lo.btn_copy,   lo.compact ? "Cpy" : "Copy",        0);

    /* Progress strip. */
    int done = tasks_done_count();
    int pct = task_count > 0 ? (done * 100) / task_count : 0;
    char prog_lbl[32];
    prog_lbl[0] = 0;
    append_u32(prog_lbl, sizeof(prog_lbl), (u32)done);
    append_str(prog_lbl, sizeof(prog_lbl), " / ");
    append_u32(prog_lbl, sizeof(prog_lbl), (u32)task_count);
    append_str(prog_lbl, sizeof(prog_lbl), " completed");

    char pct_lbl[8];
    pct_lbl[0] = 0;
    append_u32(pct_lbl, sizeof(pct_lbl), (u32)pct);
    append_str(pct_lbl, sizeof(pct_lbl), "%");

    int lbl_w = k_strlen(prog_lbl) * FONT_W;
    int pct_w = k_strlen(pct_lbl) * FONT_W;
    wm_text_fit(lo.prog_x, lo.prog_y + 5, lo.prog_w, prog_lbl, RGB(34, 52, 66), RGB(243, 246, 247));
    int bar_x = lo.prog_x + lbl_w + 10;
    int bar_w = (lo.prog_x + lo.prog_w) - bar_x - pct_w - 8;
    if (bar_w >= 24) {
        u32 pcolor = (task_count > 0 && done == task_count) ? RGB(42, 148, 86) : accent_color();
        ui_progress(bar_x, lo.prog_y + 6, bar_w, pct, pcolor);
        draw_text(bar_x + bar_w + 6, lo.prog_y + 5, pct_lbl, RGB(64, 80, 92), RGB(243, 246, 247));
    }
    ui_hline(lo.prog_x, lo.prog_y + 22, lo.prog_w, RGB(207, 216, 222));

    /* Scrollable task list card. */
    int vis[TASKS_MAX];
    int n = tasks_filtered(vis);
    if (n <= 0) {
        task_sel = 0;
        task_scroll = 0;
    } else {
        if (task_sel >= n) task_sel = n - 1;
        if (task_sel < 0) task_sel = 0;
        if (task_follow_sel) {
            if (task_sel < task_scroll) task_scroll = task_sel;
            if (task_sel >= task_scroll + lo.vis_rows) task_scroll = task_sel - lo.vis_rows + 1;
            task_follow_sel = 0;
        }
        int max_scroll = n - lo.vis_rows;
        if (max_scroll < 0) max_scroll = 0;
        if (task_scroll > max_scroll) task_scroll = max_scroll;
        if (task_scroll < 0) task_scroll = 0;
    }

    ui_card(lo.list_x, lo.list_y, lo.list_w, lo.list_h);
    ui_scrollbar(lo.sb_x, lo.sb_y, lo.sb_h, n, lo.vis_rows, task_scroll);

    if (n == 0) {
        const char *empty_msg =
            task_count == 0 ? "No tasks yet. Press N or click + New to add a task." :
            task_filter == 1 ? "All tasks completed! Switch to All or Done." :
                               "No completed tasks yet. Press Space or click [ ].";
        wm_text_fit(lo.inner_x + 10, lo.inner_y + 10, lo.inner_w - 20,
                    empty_msg, RGB(104, 118, 128), RGB(255, 255, 255));
    } else {
        for (int row = 0; row < lo.vis_rows; row++) {
            int vi = task_scroll + row;
            if (vi >= n) break;
            int idx = vis[vi];
            const struct TaskItem *it = &task_items[idx];
            int ry = lo.inner_y + row * TASK_ROW_H;
            int selected = (vi == task_sel);
            int hovered = point_in_rect(ui_hover_x, ui_hover_y, lo.inner_x, ry, lo.inner_w, TASK_ROW_H);

            u32 row_bg = selected ? RGB(216, 232, 246)
                       : hovered  ? RGB(236, 243, 249)
                       : (row & 1) ? RGB(248, 250, 252) : RGB(255, 255, 255);
            fill_rect(lo.inner_x, ry, lo.inner_w, TASK_ROW_H, row_bg);
            if (selected) {
                fill_rect(lo.inner_x, ry, 3, TASK_ROW_H, accent_color());
            }
            ui_hline(lo.inner_x, ry + TASK_ROW_H - 1, lo.inner_w, RGB(230, 236, 240));

            /* Clickable checkbox [x] / [ ]. */
            u32 cb_bg = it->done ? RGB(224, 244, 232) : RGB(255, 255, 255);
            u32 cb_bd = it->done ? RGB(66, 156, 98)   : RGB(150, 165, 178);
            u32 cb_fg = it->done ? RGB(28, 118, 62)   : RGB(60, 76, 90);
            fill_rect(lo.cb_x, ry + 4, lo.cb_w, 16, cb_bg);
            draw_rect(lo.cb_x, ry + 4, lo.cb_w, 16, cb_bd);
            draw_text(lo.cb_x + 2, ry + 6, it->done ? "[x]" : "[ ]", cb_fg, cb_bg);

            /* Clickable priority badge (HIGH red, MED amber, LOW blue). */
            u8 pri = task_clamp_priority(it->priority);
            ui_badge(lo.pri_x, ry + 4, task_priority_label(pri), task_priority_bg(pri), RGB(255, 255, 255));

            /* Task title (dimmed + subtle strikethrough when completed). */
            if (lo.txt_w > 0) {
                u32 text_fg = it->done ? RGB(132, 144, 154) : RGB(20, 36, 48);
                wm_text_fit(lo.txt_x, ry + 6, lo.txt_w, it->text, text_fg, row_bg);
                if (it->done) {
                    int strike_w = k_strlen(it->text) * FONT_W;
                    if (strike_w > lo.txt_w) strike_w = lo.txt_w;
                    if (strike_w > 0) {
                        ui_hline(lo.txt_x, ry + 11, strike_w, RGB(154, 166, 176));
                    }
                }
            }
        }
    }

    /* Bottom inline Add Task bar or keyboard hints strip. */
    if (task_adding) {
        fill_rect(lo.list_x, lo.add_y, lo.list_w, 26, RGB(232, 238, 241));
        draw_rect(lo.list_x, lo.add_y, lo.list_w, 26, RGB(185, 198, 208));
        draw_text(lo.list_x + 6, lo.add_y + 7, "New:", RGB(28, 46, 60), RGB(232, 238, 241));

        fill_rect(lo.add_input.x, lo.add_input.y, lo.add_input.w, lo.add_input.h, RGB(255, 255, 255));
        draw_rect(lo.add_input.x, lo.add_input.y, lo.add_input.w, lo.add_input.h, accent_color());

        int len = k_strlen(task_input);
        int max_chars = (lo.add_input.w - 12) / FONT_W;
        if (max_chars < 1) max_chars = 1;
        int start = len >= max_chars ? len - (max_chars - 1) : 0;
        const char *vis_txt = task_input + start;
        int vis_len = len - start;
        wm_text_fit(lo.add_input.x + 5, lo.add_input.y + 5, lo.add_input.w - 10,
                    vis_txt, RGB(20, 34, 46), RGB(255, 255, 255));
        int caret_x = lo.add_input.x + 5 + vis_len * FONT_W;
        if (caret_x + 2 < lo.add_input.x + lo.add_input.w - 2) {
            fill_rect(caret_x, lo.add_input.y + 4, 2, FONT_H + 2, accent_color());
        }

        tasks_draw_btn(lo.add_ok, "Add", 1);
        tasks_draw_btn(lo.add_cancel, "Cancel", 0);
    } else {
        wm_text_fit(lo.list_x, lo.hint_y + 2, lo.list_w,
                    "N:New  Space:Done  P:Priority  Del:Remove  1-3:Filter  C:Clear  Ctrl+C:Copy",
                    RGB(86, 100, 112), RGB(243, 246, 247));
    }

    /* Footer status bar. */
    fill_rect(cx, lo.status_y, cw, UI_STATUS_H, RGB(232, 238, 241));
    ui_hline(cx, lo.status_y, cw, RGB(207, 216, 222));
    const char *right_lbl = TASKS_PATH;
    int right_w = k_strlen(right_lbl) * FONT_W + 10;
    int left_w = cw - 12 - (cw > 300 ? right_w : 0);
    if (left_w < 20) left_w = 20;
    wm_text_fit(cx + 6, lo.status_y + 4, left_w,
                task_status[0] ? task_status : "Ready",
                RGB(56, 72, 84), RGB(232, 238, 241));
    if (cw > 300) {
        draw_text(cx + cw - right_w + 4, lo.status_y + 4, right_lbl,
                  RGB(102, 116, 126), RGB(232, 238, 241));
    }
}

static int app_tasks_key(int key)
{
    if (task_adding) {
        if (key == KEY_ESC) {
            task_adding = 0;
            task_input[0] = 0;
            str_copy(task_status, "Cancelled", sizeof(task_status));
            return 1;
        }
        if (key == KEY_ENTER) {
            tasks_commit_add();
            return 1;
        }
        if (key == KEY_BACKSPACE) {
            int len = k_strlen(task_input);
            if (len > 0) task_input[len - 1] = 0;
            return 1;
        }
        if (key == 22) {
            /* Ctrl+V: paste first line from desktop clipboard into task_input. */
            int len = k_strlen(task_input);
            int max_len = (int)sizeof(task_input) - 1;
            for (int i = 0; desktop_clipboard[i] && len < max_len; i++) {
                char c = desktop_clipboard[i];
                if (c == '\n' || c == '\r') break;
                if (c >= 32 && c <= 126) task_input[len++] = c;
            }
            task_input[len] = 0;
            return 1;
        }
        if (key >= 32 && key <= 126) {
            int len = k_strlen(task_input);
            if (len + 1 < (int)sizeof(task_input)) {
                task_input[len] = (char)key;
                task_input[len + 1] = 0;
            }
            return 1;
        }
        if (key == KEY_DELETE || key == KEY_LEFT || key == KEY_RIGHT ||
            key == KEY_UP || key == KEY_DOWN || key == KEY_HOME || key == KEY_END) {
            return 1;
        }
        return 0;
    }

    int vis[TASKS_MAX];
    int n = tasks_filtered(vis);
    if (n > 0) {
        if (task_sel >= n) task_sel = n - 1;
        if (task_sel < 0) task_sel = 0;
    } else {
        task_sel = 0;
    }

    if (key == KEY_UP) {
        if (task_sel > 0) task_sel--;
        task_follow_sel = 1;
        return 1;
    }
    if (key == KEY_DOWN) {
        if (task_sel + 1 < n) task_sel++;
        task_follow_sel = 1;
        return 1;
    }
    if (key == KEY_HOME) {
        task_sel = 0;
        task_follow_sel = 1;
        return 1;
    }
    if (key == KEY_END) {
        task_sel = n > 0 ? n - 1 : 0;
        task_follow_sel = 1;
        return 1;
    }
    if (key == KEY_PGUP) {
        int step = task_vis_rows > 0 ? task_vis_rows : 6;
        task_sel -= step;
        if (task_sel < 0) task_sel = 0;
        task_follow_sel = 1;
        return 1;
    }
    if (key == KEY_PGDOWN) {
        int step = task_vis_rows > 0 ? task_vis_rows : 6;
        task_sel += step;
        if (task_sel >= n) task_sel = n > 0 ? n - 1 : 0;
        task_follow_sel = 1;
        return 1;
    }
    if (key == ' ' || key == KEY_ENTER) {
        if (n > 0) tasks_toggle_item(vis[task_sel]);
        return 1;
    }
    if (key == 'n' || key == 'N') {
        tasks_start_add();
        return 1;
    }
    if (key == 'p' || key == 'P') {
        if (n > 0) tasks_cycle_priority(vis[task_sel]);
        return 1;
    }
    if (key == KEY_DELETE) {
        if (n > 0) tasks_delete_item(vis[task_sel]);
        return 1;
    }
    if (key == '1' || key == '2' || key == '3') {
        tasks_set_filter(key - '1');
        return 1;
    }
    if (key == 'c' || key == 'C') {
        tasks_clear_done();
        return 1;
    }
    if (key == 3) {
        app_tasks_copy();
        return 1;
    }
    return 0;
}

static int app_tasks_click(struct Window *w, int cx, int cy, int cw, int ch, int mx, int my)
{
    (void)w;
    if (!point_in_rect(mx, my, cx, cy, cw, ch)) return 0;

    struct TasksLayout lo;
    tasks_layout(cx, cy, cw, ch, &lo);
    if (!lo.valid) return 1;

    /* Top bar buttons. */
    if (tasks_in_rect(mx, my, lo.btn_all))    { tasks_set_filter(0); return 1; }
    if (tasks_in_rect(mx, my, lo.btn_active)) { tasks_set_filter(1); return 1; }
    if (tasks_in_rect(mx, my, lo.btn_done))   { tasks_set_filter(2); return 1; }
    if (tasks_in_rect(mx, my, lo.btn_new)) {
        if (task_adding) {
            task_adding = 0;
            task_input[0] = 0;
            str_copy(task_status, "Cancelled", sizeof(task_status));
        } else {
            tasks_start_add();
        }
        return 1;
    }
    if (tasks_in_rect(mx, my, lo.btn_clear)) { tasks_clear_done(); return 1; }
    if (tasks_in_rect(mx, my, lo.btn_copy))  { app_tasks_copy(); return 1; }

    /* Inline Add Task bar buttons. */
    if (task_adding) {
        if (tasks_in_rect(mx, my, lo.add_ok)) {
            tasks_commit_add();
            return 1;
        }
        if (tasks_in_rect(mx, my, lo.add_cancel)) {
            task_adding = 0;
            task_input[0] = 0;
            str_copy(task_status, "Cancelled", sizeof(task_status));
            return 1;
        }
        if (tasks_in_rect(mx, my, lo.add_input)) {
            return 1;
        }
    }

    int vis[TASKS_MAX];
    int n = tasks_filtered(vis);

    /* Scrollbar click. */
    if (point_in_rect(mx, my, lo.sb_x, lo.sb_y, lo.sb_w, lo.sb_h)) {
        if (n > lo.vis_rows && lo.sb_h > 0) {
            int max_off = n - lo.vis_rows;
            if (my < lo.sb_y + 14) {
                task_scroll--;
            } else if (my >= lo.sb_y + lo.sb_h - 14) {
                task_scroll++;
            } else {
                task_scroll = (my - lo.sb_y) * max_off / lo.sb_h;
            }
            if (task_scroll < 0) task_scroll = 0;
            if (task_scroll > max_off) task_scroll = max_off;
            task_follow_sel = 0;
        }
        return 1;
    }

    /* Task list row clicks (checkbox, priority badge, or row select). */
    if (point_in_rect(mx, my, lo.inner_x, lo.inner_y, lo.inner_w, lo.inner_h)) {
        int row = task_scroll + (my - lo.inner_y) / TASK_ROW_H;
        if (row >= 0 && row < n) {
            int idx = vis[row];
            task_sel = row;
            if (mx >= lo.cb_x - 2 && mx < lo.cb_x + lo.cb_w + 2) {
                tasks_toggle_item(idx);
            } else if (mx >= lo.pri_x && mx < lo.pri_x + lo.pri_hit_w) {
                tasks_cycle_priority(idx);
            }
        }
        return 1;
    }

    return 1;
}
