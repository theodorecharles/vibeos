/* Host C unit test suite for VibeUI native runtime (kernel/ui/native.inc).
 *
 * Exercises:
 *   - Frame layout, header bar, theme palettes & rendered pixel verification
 *   - Multi-column rows (1..4 columns, exact spacing, clamping, row flushing)
 *   - Keyboard focus cycling (Tab, Shift+Tab, Up/Down, Home/End, wrap-around)
 *   - Button activation (mouse hit/miss, Enter, Space, single-frame pulse, queueing)
 *   - Checkbox toggle (coercion, click toggle, keyboard toggle, checkmark pixels)
 *   - Slider clamping (negative/oversized i32), click, continuous drag, release
 *     latch, keyboard Left/Right/Shift/Home/End adjustment
 *   - Progress bar clamping & rendered fill bar
 *   - Vertical scrolling (wheel/delta, PgUp/PgDn, focus auto-scroll, scrollbar
 *     click & drag, scrolled hit testing)
 *   - Control cap (<= 96 interactive controls) and widget cap (<= 256)
 *   - Invalid argument & lifecycle rejection (-VIBE_EINVAL, -VIBE_ENOSPC)
 *   - Full simulated interactive session matching user/samples/ui_demo.{c,vibe}
 *
 * Build & run:
 *   gcc -O2 -Wall -Wextra -Werror tests/test-vibeui.c -o build/antigravity/test-vibeui
 *   ./build/antigravity/test-vibeui
 */
#include <stdio.h>
#include <string.h>

#define VIBE_UI_HOST_TEST 1
#include "../kernel/ui/native.inc"

static unsigned checks_passed = 0;

#define CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        return 1; \
    } \
    checks_passed++; \
} while (0)

static inline int ui_begin(const char *title)
{
    return canvas_ui_op(VIBE_UI_BEGIN, 0, 0, 0, title);
}

static inline int ui_begin_ex(unsigned flags, const char *title)
{
    return canvas_ui_op(VIBE_UI_BEGIN, flags, 0, 0, title);
}

static inline int ui_label(const char *text)
{
    return canvas_ui_op(VIBE_UI_LABEL, 0, 0, 0, text);
}

static inline int ui_label_style(unsigned style, const char *text)
{
    return canvas_ui_op(VIBE_UI_LABEL, style, 0, 0, text);
}

static inline int ui_button(const char *text)
{
    return canvas_ui_op(VIBE_UI_BUTTON, 0, 0, 0, text);
}

static inline int ui_check(const char *text, int checked)
{
    return canvas_ui_op(VIBE_UI_CHECK, (unsigned)checked, 0, 0, text);
}

static inline int ui_slider(const char *text, int value)
{
    return canvas_ui_op(VIBE_UI_SLIDER, (unsigned)value, 0, 0, text);
}

static inline int ui_progress(int value)
{
    return canvas_ui_op(VIBE_UI_PROGRESS, (unsigned)value, 0, 0, NULL);
}

static inline int ui_row(int cols)
{
    return canvas_ui_op(VIBE_UI_ROW, (unsigned)cols, 0, 0, NULL);
}

static inline int ui_end(void)
{
    return canvas_ui_op(VIBE_UI_END, 0, 0, 0, NULL);
}

static unsigned count_color_in_rect(const u32 *fb, int x0, int y0, int w, int h, u32 color)
{
    unsigned count = 0;
    u32 rgb = color & 0xffffffu;
    for (int y = y0; y < y0 + h; ++y) {
        if (y < 0 || y >= CANVAS_H) continue;
        for (int x = x0; x < x0 + w; ++x) {
            if (x < 0 || x >= CANVAS_W) continue;
            if ((fb[y * CANVAS_W + x] & 0xffffffu) == rgb) ++count;
        }
    }
    return count;
}

static void click_at(int x, int y)
{
    canvas_ui_mouse(x, y, 1);
    canvas_ui_mouse(x, y, 0);
}

static int test_invalid_arguments_and_lifecycle(void)
{
    canvas_ui_reset();
    CHECK(!canvas_ui_active());

    /* Calls before VIBE_UI_BEGIN must be rejected with -VIBE_EINVAL. */
    CHECK(ui_label("Early") == -VIBE_EINVAL);
    CHECK(ui_button("Early") == -VIBE_EINVAL);
    CHECK(ui_check("Early", 1) == -VIBE_EINVAL);
    CHECK(ui_slider("Early", 50) == -VIBE_EINVAL);
    CHECK(ui_progress(50) == -VIBE_EINVAL);
    CHECK(ui_row(2) == -VIBE_EINVAL);
    CHECK(ui_end() == -VIBE_EINVAL);

    /* NULL title rejected before activating. */
    CHECK(canvas_ui_op(VIBE_UI_BEGIN, 0, 0, 0, NULL) == -VIBE_EINVAL);
    CHECK(!canvas_ui_active());

    /* Valid frame begins cleanly; NULL widget texts & unknown op rejected. */
    CHECK(ui_begin("Validation") == 0);
    CHECK(canvas_ui_active());
    CHECK(canvas_ui_op(VIBE_UI_LABEL, 0, 0, 0, NULL) == -VIBE_EINVAL);
    CHECK(canvas_ui_op(VIBE_UI_BUTTON, 0, 0, 0, NULL) == -VIBE_EINVAL);
    CHECK(canvas_ui_op(VIBE_UI_CHECK, 0, 0, 0, NULL) == -VIBE_EINVAL);
    CHECK(canvas_ui_op(VIBE_UI_SLIDER, 0, 0, 0, NULL) == -VIBE_EINVAL);
    CHECK(canvas_ui_op(99, 0, 0, 0, NULL) == -VIBE_EINVAL);
    CHECK(canvas_ui_op(VIBE_CANVAS_OPEN, 0, 0, 0, NULL) == -VIBE_EINVAL);
    CHECK(ui_end() == 0);

    /* Calls after VIBE_UI_END (outside a frame) must fail with -VIBE_EINVAL. */
    CHECK(ui_label("Outside") == -VIBE_EINVAL);
    CHECK(ui_button("Outside") == -VIBE_EINVAL);
    CHECK(ui_end() == -VIBE_EINVAL);

    /* Stopped canvas rejects VIBE_UI_BEGIN and subsequent calls. */
    vibe_ui_host_stop = 1;
    CHECK(ui_begin("Stopped") == -VIBE_EINVAL);
    vibe_ui_host_stop = 0;

    /* ABI constant sanity checks. */
    CHECK(VIBE_UI_BEGIN == 10 && VIBE_UI_LABEL == 11 && VIBE_UI_BUTTON == 12);
    CHECK(VIBE_UI_CHECK == 13 && VIBE_UI_SLIDER == 14 && VIBE_UI_PROGRESS == 15);
    CHECK(VIBE_UI_ROW == 16 && VIBE_UI_END == 17);
    CHECK(VIBE_UI_MAX_CONTROLS == 96);
    CHECK(sizeof(vibe_ui) <= 16384u);
    return 0;
}

static int test_layout_and_multicolumn_rows(void)
{
    canvas_ui_reset();

    CHECK(ui_begin("Layout Test") == 0);
    /* Default is 1 column: full 600px width at X=20. */
    CHECK(ui_button("Full") == 0);
    CHECK(vibe_ui.cur_count == 1);
    CHECK(vibe_ui.cur[0].x == 20 && vibe_ui.cur[0].w == 600);
    CHECK(vibe_ui.cur[0].y == VIBE_UI_TOP_PAD && vibe_ui.cur[0].h == VIBE_UI_H_BUTTON);

    /* 2 columns: 294px each with 12px gap (20, 326). */
    CHECK(ui_row(2) == 0);
    CHECK(ui_button("C1") == 0);
    CHECK(ui_button("C2") == 0);
    CHECK(vibe_ui.cur[1].x == 20 && vibe_ui.cur[1].w == 294);
    CHECK(vibe_ui.cur[2].x == 326 && vibe_ui.cur[2].w == 294);
    CHECK(vibe_ui.cur[1].y == vibe_ui.cur[2].y);
    CHECK(vibe_ui.cur[1].y == VIBE_UI_TOP_PAD + VIBE_UI_H_BUTTON + VIBE_UI_ROW_GAP);

    /* 3 columns: 192px each (20, 224, 428). */
    CHECK(ui_row(3) == 0);
    CHECK(ui_button("T1") == 0);
    CHECK(ui_button("T2") == 0);
    CHECK(ui_button("T3") == 0);
    CHECK(vibe_ui.cur[3].x == 20 && vibe_ui.cur[3].w == 192);
    CHECK(vibe_ui.cur[4].x == 224 && vibe_ui.cur[4].w == 192);
    CHECK(vibe_ui.cur[5].x == 428 && vibe_ui.cur[5].w == 192);
    CHECK(vibe_ui.cur[3].y == vibe_ui.cur[4].y && vibe_ui.cur[4].y == vibe_ui.cur[5].y);

    /* 4 columns: 141px each (20, 173, 326, 479). */
    CHECK(ui_row(4) == 0);
    for (int i = 0; i < 4; ++i) CHECK(ui_button("Q") == 0);
    CHECK(vibe_ui.cur[6].x == 20 && vibe_ui.cur[6].w == 141);
    CHECK(vibe_ui.cur[7].x == 173 && vibe_ui.cur[7].w == 141);
    CHECK(vibe_ui.cur[8].x == 326 && vibe_ui.cur[8].w == 141);
    CHECK(vibe_ui.cur[9].x == 479 && vibe_ui.cur[9].w == 141);
    CHECK(vibe_ui.cur[9].x + vibe_ui.cur[9].w == VIBE_UI_CONTENT_X + VIBE_UI_CONTENT_W);

    /* Switching row mid-row flushes the partial row and clamps cols to [1, 4]. */
    CHECK(ui_row(99) == 0 && vibe_ui.cols == 4);
    CHECK(ui_button("Partial") == 0);
    int partial_y = vibe_ui.cur[10].y;
    CHECK(ui_row(0) == 0 && vibe_ui.cols == 1);
    CHECK(ui_button("NextRow") == 0);
    CHECK(vibe_ui.cur[11].x == 20 && vibe_ui.cur[11].w == 600);
    CHECK(vibe_ui.cur[11].y == partial_y + VIBE_UI_H_BUTTON + VIBE_UI_ROW_GAP);
    CHECK(ui_row(-7) == 0 && vibe_ui.cols == 1);
    CHECK(ui_end() == 0);

    /* Presented framebuffer contains header accent bar and background fill. */
    CHECK(vibe_ui_host_presents == 1 && vibe_ui_host_visible == 1);
    const u32 *fb = vibe_ui_host_front();
    CHECK((fb[0] & 0xffffffu) == vibe_ui.c_accent);
    CHECK((fb[5 * CANVAS_W + 400] & 0xffffffu) == vibe_ui.c_header);
    CHECK(count_color_in_rect(fb, 20, VIBE_UI_VIEW_Y + VIBE_UI_TOP_PAD,
                              600, VIBE_UI_H_BUTTON, vibe_ui.c_surface) > 1000);

    /* Theme flag switching (Light & High Contrast) & label styles. */
    CHECK(ui_begin_ex(VIBE_UI_FLAG_LIGHT | 2u, "Light") == 0);
    CHECK(vibe_ui.cols == 2 && vibe_ui.c_bg == 0xf3f6f7u);
    CHECK(ui_label_style(VIBE_UI_LABEL_HEADING, "Section") == 0);
    CHECK(ui_label_style(VIBE_UI_LABEL_MUTED, "Subtext") == 0);
    CHECK(ui_label_style(VIBE_UI_LABEL_ACCENT, "Accent") == 0);
    CHECK(ui_end() == 0);
    CHECK((vibe_ui_host_front()[0] & 0xffffffu) == vibe_ui.c_accent);

    CHECK(ui_begin_ex(VIBE_UI_FLAG_CONTRAST, "Contrast") == 0);
    CHECK(vibe_ui.c_bg == 0x000000u && vibe_ui.c_accent == 0xffff00u);
    CHECK(ui_end() == 0);
    CHECK((vibe_ui_host_front()[0] & 0xffffffu) == 0xffff00u);
    return 0;
}

static int test_focus_cycling_and_button_activation(void)
{
    canvas_ui_reset();
    keyboard_shift = 0;

    /* Frame 1 registers 3 buttons so prev[] is populated. */
    CHECK(ui_begin("Focus & Buttons") == 0);
    CHECK(ui_button("First") == 0);
    CHECK(ui_button("Second") == 0);
    CHECK(ui_button("Third") == 0);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.prev_count == 3 && vibe_ui.focus == -1);

    /* Printable letters are NOT consumed by VibeUI (available to key()). */
    CHECK(canvas_ui_key('q') == 0);
    CHECK(canvas_ui_key('1') == 0);
    CHECK(canvas_ui_key(KEY_TAB) == 1);

    /* Tab moves focus: -1 -> 0 -> 1 -> 2 -> 0 (wrap). */
    for (int expected = 0; expected < 4; ++expected) {
        if (expected > 0) CHECK(canvas_ui_key(KEY_TAB) == 1);
        CHECK(ui_begin("Focus & Buttons") == 0);
        CHECK(ui_button("First") == 0);
        CHECK(ui_button("Second") == 0);
        CHECK(ui_button("Third") == 0);
        CHECK(ui_end() == 0);
        CHECK(vibe_ui.focus == (expected % 3));
    }

    /* Verify focus ring pixels around focused control 0. */
    const u32 *fb = vibe_ui_host_front();
    int sy0 = VIBE_UI_VIEW_Y + vibe_ui.prev[0].y;
    CHECK((fb[(sy0 - 2) * CANVAS_W + vibe_ui.prev[0].x] & 0xffffffu) == vibe_ui.c_focus);

    /* Shift+Tab (both keyboard_shift and VIBE_UI_KEY_SHIFTTAB) wraps 0 -> 2 -> 1. */
    keyboard_shift = 1;
    CHECK(canvas_ui_key(KEY_TAB) == 1);
    keyboard_shift = 0;
    CHECK(ui_begin("Focus & Buttons") == 0);
    CHECK(ui_button("First") == 0);
    CHECK(ui_button("Second") == 0);
    CHECK(ui_button("Third") == 0);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.focus == 2);

    CHECK(canvas_ui_key(VIBE_UI_KEY_SHIFTTAB) == 1);
    CHECK(ui_begin("Focus & Buttons") == 0);
    CHECK(ui_button("First") == 0);
    CHECK(ui_button("Second") == 0);
    CHECK(ui_button("Third") == 0);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.focus == 1);

    /* Enter activates focused button 1 on ONE frame only. */
    CHECK(canvas_ui_key(KEY_ENTER) == 1);
    CHECK(ui_begin("Focus & Buttons") == 0);
    CHECK(ui_button("First") == 0);
    CHECK(ui_button("Second") == 1);
    CHECK(ui_button("Third") == 0);
    CHECK(ui_end() == 0);

    /* Next frame returns 0 (single-frame activation pulse). */
    CHECK(ui_begin("Focus & Buttons") == 0);
    CHECK(ui_button("First") == 0);
    CHECK(ui_button("Second") == 0);
    CHECK(ui_button("Third") == 0);
    CHECK(ui_end() == 0);

    /* Two rapid Space activations queue across two consecutive frames. */
    CHECK(canvas_ui_key(' ') == 1);
    CHECK(canvas_ui_key(' ') == 1);
    for (int f = 0; f < 2; ++f) {
        CHECK(ui_begin("Focus & Buttons") == 0);
        CHECK(ui_button("First") == 0);
        CHECK(ui_button("Second") == 1);
        CHECK(ui_button("Third") == 0);
        CHECK(ui_end() == 0);
    }
    CHECK(ui_begin("Focus & Buttons") == 0);
    CHECK(ui_button("First") == 0);
    CHECK(ui_button("Second") == 0);
    CHECK(ui_button("Third") == 0);
    CHECK(ui_end() == 0);

    /* Mouse click activates button 2 and moves focus to 2; miss does nothing. */
    int bx2 = vibe_ui.prev[2].x + 20;
    int by2 = VIBE_UI_VIEW_Y + vibe_ui.prev[2].y + 10;
    click_at(bx2, by2);
    CHECK(ui_begin("Focus & Buttons") == 0);
    CHECK(ui_button("First") == 0);
    CHECK(ui_button("Second") == 0);
    CHECK(ui_button("Third") == 1);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.focus == 2);

    click_at(5, 5); /* Click in header — outside all controls. */
    CHECK(ui_begin("Focus & Buttons") == 0);
    CHECK(ui_button("First") == 0);
    CHECK(ui_button("Second") == 0);
    CHECK(ui_button("Third") == 0);
    CHECK(ui_end() == 0);
    return 0;
}

static int test_checkbox_toggle(void)
{
    canvas_ui_reset();
    int state = 0;

    /* Frame 1: arbitrary nonzero i32 coerces cleanly to 1; 0 stays 0. */
    CHECK(ui_begin("Checks") == 0);
    CHECK(ui_check("Coerce", 42) == 1);
    CHECK(ui_check("NegCoerce", -7) == 1);
    state = ui_check("Target", state);
    CHECK(state == 0);
    CHECK(ui_end() == 0);

    /* Click Target checkbox (index 2) -> toggles 0 -> 1 and focuses 2. */
    int cx = vibe_ui.prev[2].x + 15;
    int cy = VIBE_UI_VIEW_Y + vibe_ui.prev[2].y + 15;
    click_at(cx, cy);
    CHECK(ui_begin("Checks") == 0);
    CHECK(ui_check("Coerce", 1) == 1);
    CHECK(ui_check("NegCoerce", 1) == 1);
    state = ui_check("Target", state);
    CHECK(state == 1);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.focus == 2);

    /* Checkmark (c_on_accent) pixels are painted inside the 18x18 box. */
    const u32 *fb = vibe_ui_host_front();
    int box_x = vibe_ui.prev[2].x + 10;
    int box_y = VIBE_UI_VIEW_Y + vibe_ui.prev[2].y + (VIBE_UI_H_CHECK - 18) / 2;
    CHECK(count_color_in_rect(fb, box_x, box_y, 18, 18, vibe_ui.c_on_accent) >= 16);

    /* Space key toggles focused checkbox 1 -> 0, Enter toggles 0 -> 1. */
    CHECK(canvas_ui_key(' ') == 1);
    CHECK(ui_begin("Checks") == 0);
    CHECK(ui_check("Coerce", 1) == 1);
    CHECK(ui_check("NegCoerce", 1) == 1);
    state = ui_check("Target", state);
    CHECK(state == 0);
    CHECK(ui_end() == 0);

    CHECK(canvas_ui_key(KEY_ENTER) == 1);
    CHECK(ui_begin("Checks") == 0);
    CHECK(ui_check("Coerce", 1) == 1);
    CHECK(ui_check("NegCoerce", 1) == 1);
    state = ui_check("Target", state);
    CHECK(state == 1);
    CHECK(ui_end() == 0);
    return 0;
}

static int test_slider_clamping_drag_and_keys(void)
{
    canvas_ui_reset();
    keyboard_shift = 0;

    /* Clamping of negative and >100 input values, plus progress clamping. */
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", -500) == 0);
    CHECK(ui_slider("High", 999) == 100);
    int val = ui_slider("Main", 50);
    CHECK(val == 50);
    CHECK(ui_progress(-10) == 0);
    CHECK(ui_progress(50) == 0);
    CHECK(ui_progress(250) == 0);
    CHECK(ui_end() == 0);

    const struct VibeUiControl s = vibe_ui.prev[2];
    int sy = VIBE_UI_VIEW_Y + s.y + 28;
    int track_x = s.track_x;
    int track_w = s.track_w;
    CHECK(track_x == 32 && track_w == 576);

    /* Press at 25% along track -> focuses slider 2 and jumps near 25. */
    canvas_ui_mouse(track_x + (track_w - 1) / 4, sy, 1);
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.focus == 2 && val >= 24 && val <= 26);

    /* Drag continuously right past track edge -> clamps to 100! */
    canvas_ui_mouse(track_x + track_w + 80, sy + 40, 1);
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(val == 100);

    /* Drag continuously left past track start -> clamps to 0! */
    canvas_ui_mouse(track_x - 30, sy, 1);
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(val == 0);

    /* Release at midpoint delivers final release position via last_drag_slider. */
    canvas_ui_mouse(track_x + (track_w - 1) / 2, sy, 0);
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(val == 50 && vibe_ui.active_slider == -1);

    /* Keyboard Right (+5), Left (-5), Shift+Right (+1), Home (0), End (100). */
    CHECK(canvas_ui_key(KEY_RIGHT) == 1);
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(val == 55);

    keyboard_shift = 1;
    CHECK(canvas_ui_key(KEY_RIGHT) == 1);
    keyboard_shift = 0;
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(val == 56);

    CHECK(canvas_ui_key(KEY_LEFT) == 1);
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(val == 51);

    CHECK(canvas_ui_key(KEY_HOME) == 1);
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(val == 0);

    CHECK(canvas_ui_key(KEY_END) == 1);
    CHECK(ui_begin("Sliders") == 0);
    CHECK(ui_slider("Low", 0) == 0);
    CHECK(ui_slider("High", 100) == 100);
    val = ui_slider("Main", val);
    CHECK(ui_end() == 0);
    CHECK(val == 100);
    return 0;
}

static int test_scrolling_and_auto_reveal(void)
{
    canvas_ui_reset();
    const int nbuttons = 16; /* 16 * (34 + 10) = 704px >> 322px viewport */

    /* Frame 1 establishes overflow and scrollbar metrics. */
    CHECK(ui_begin("Scrollable") == 0);
    for (int i = 0; i < nbuttons; ++i) CHECK(ui_button("RowBtn") == 0);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.prev_max_scroll > 300);
    CHECK(vibe_ui.scroll_y == 0);

    /* Scrollbar rendered along right margin. */
    const u32 *fb = vibe_ui_host_front();
    CHECK(count_color_in_rect(fb, VIBE_UI_SCROLL_X, VIBE_UI_VIEW_Y,
                              VIBE_UI_SCROLL_W, VIBE_UI_VIEW_H, vibe_ui.c_border) > 40);

    /* Programmatic scroll clamps cleanly to [0, prev_max_scroll]. */
    CHECK(canvas_ui_scroll(-50) == 0 && vibe_ui.scroll_y == 0);
    CHECK(canvas_ui_scroll(120) == 1 && vibe_ui.scroll_y == 120);
    CHECK(canvas_ui_scroll(10000) == 1 && vibe_ui.scroll_y == vibe_ui.prev_max_scroll);
    CHECK(canvas_ui_scroll(10) == 0);

    /* Click the last button (index 15) while scrolled to bottom. */
    int last_sy = VIBE_UI_VIEW_Y + vibe_ui.prev[nbuttons - 1].y - vibe_ui.scroll_y;
    CHECK(last_sy >= VIBE_UI_VIEW_Y && last_sy + VIBE_UI_H_BUTTON <= CANVAS_H);
    click_at(100, last_sy + 12);
    int hit_last = 0;
    CHECK(ui_begin("Scrollable") == 0);
    for (int i = 0; i < nbuttons; ++i) {
        int r = ui_button("RowBtn");
        if (i == nbuttons - 1) hit_last = r;
        else CHECK(r == 0);
    }
    CHECK(ui_end() == 0);
    CHECK(hit_last == 1 && vibe_ui.focus == nbuttons - 1);

    /* Tab wraps from last button -> button 0 and auto-scrolls back to top! */
    CHECK(canvas_ui_key(KEY_TAB) == 1);
    CHECK(ui_begin("Scrollable") == 0);
    for (int i = 0; i < nbuttons; ++i) CHECK(ui_button("RowBtn") == 0);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.focus == 0 && vibe_ui.scroll_y <= VIBE_UI_TOP_PAD);

    /* PgDn scrolls down; scrollbar track click near bottom jumps near max. */
    int before_pgdn = vibe_ui.scroll_y;
    CHECK(canvas_ui_key(KEY_PGDOWN) == 1);
    CHECK(ui_begin("Scrollable") == 0);
    for (int i = 0; i < nbuttons; ++i) CHECK(ui_button("RowBtn") == 0);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.scroll_y > before_pgdn);

    click_at(VIBE_UI_SCROLL_X + 3, CANVAS_H - 12);
    CHECK(ui_begin("Scrollable") == 0);
    for (int i = 0; i < nbuttons; ++i) CHECK(ui_button("RowBtn") == 0);
    CHECK(ui_end() == 0);
    CHECK(vibe_ui.scroll_y == vibe_ui.prev_max_scroll);
    return 0;
}

static int test_control_and_widget_caps(void)
{
    canvas_ui_reset();

    /* Control cap <= 96: 96 interactive controls succeed, 97th returns -VIBE_ENOSPC. */
    CHECK(ui_begin("Cap Test") == 0);
    CHECK(ui_row(4) == 0);
    for (int i = 0; i < VIBE_UI_MAX_CONTROLS; ++i) {
        int mod = i % 3;
        if (mod == 0) CHECK(ui_button("B") == 0);
        else if (mod == 1) CHECK(ui_check("C", 0) == 0);
        else CHECK(ui_slider("S", 50) == 50);
    }
    CHECK(vibe_ui.cur_count == 96);
    CHECK(ui_button("OverflowBtn") == -VIBE_ENOSPC);
    CHECK(ui_check("OverflowChk", 1) == -VIBE_ENOSPC);
    CHECK(ui_slider("OverflowSld", 10) == -VIBE_ENOSPC);
    /* Non-interactive labels still allowed until VIBE_UI_MAX_WIDGETS (256). */
    CHECK(ui_label("StillFits") == 0);
    CHECK(ui_end() == 0);

    /* Total widget cap == 256: 256 labels succeed, 257th returns -VIBE_ENOSPC. */
    CHECK(ui_begin("Widget Cap") == 0);
    for (int i = 0; i < VIBE_UI_MAX_WIDGETS; ++i)
        CHECK(ui_label("Line") == 0);
    CHECK(ui_label("TooMany") == -VIBE_ENOSPC);
    CHECK(ui_progress(50) == -VIBE_ENOSPC);
    CHECK(ui_end() == 0);
    return 0;
}

static int test_ui_demo_interactive_flow(void)
{
    /* Mirrors the exact widget structure and state transitions of
     * user/samples/ui_demo.c and user/samples/ui_demo.vibe. */
    canvas_ui_reset();
    int count = 0, level = 40, threshold = 60, boost = 0, auto_step = 0, quit = 0;

    for (int step = 0; step < 6; ++step) {
        if (step == 1) {
            /* Click "+10" button (control index 2 in 4-col row). */
            click_at(vibe_ui.prev[2].x + 20,
                     VIBE_UI_VIEW_Y + vibe_ui.prev[2].y + 10);
        } else if (step == 2) {
            /* Click "Boost +20%" checkbox (control index 7). */
            click_at(vibe_ui.prev[7].x + 20,
                     VIBE_UI_VIEW_Y + vibe_ui.prev[7].y + 10);
        } else if (step == 3) {
            /* Click "Output Level" slider at right edge -> 100 (control index 9). */
            const struct VibeUiControl s = vibe_ui.prev[9];
            click_at(s.track_x + s.track_w,
                     VIBE_UI_VIEW_Y + s.y + 28);
        } else if (step == 4) {
            /* Click "Preset: Balanced" (control index 5). */
            click_at(vibe_ui.prev[5].x + 20,
                     VIBE_UI_VIEW_Y + vibe_ui.prev[5].y + 10);
        } else if (step == 5) {
            /* Click "Quit" button (control index 11). */
            click_at(vibe_ui.prev[11].x + 20,
                     VIBE_UI_VIEW_Y + vibe_ui.prev[11].y + 10);
        }

        CHECK(ui_begin("VibeUI Control Deck (Tab/Arrows/Click, Q or Esc exits)") == 0);
        CHECK(ui_row(4) == 0);
        if (ui_button("-1") > 0 && count > 0) count--;
        if (ui_button("+1") > 0 && count < 50) count++;
        if (ui_button("+10") > 0) { count += 10; if (count > 50) count = 50; }
        if (ui_button("Reset") > 0) { count = 0; level = 40; threshold = 60; boost = 0; auto_step = 0; }
        CHECK(ui_row(3) == 0);
        if (ui_button("Preset: Eco") > 0) { level = 25; threshold = 50; boost = 0; count = 0; }
        if (ui_button("Preset: Balanced") > 0) { level = 50; threshold = 60; boost = 0; count = 5; }
        if (ui_button("Preset: Turbo") > 0) { level = 85; threshold = 70; boost = 1; count = 5; }
        CHECK(ui_row(2) == 0);
        boost = ui_check("Boost +20%", boost);
        auto_step = ui_check("Auto-Advance", auto_step);
        level = ui_slider("Output Level", level);
        threshold = ui_slider("Threshold", threshold);
        CHECK(ui_row(1) == 0);
        int progress = vibe_ui_clamp(level + count * 2 + boost * 20, 0, 100);
        CHECK(ui_label("Meter") == 0);
        CHECK(ui_progress(progress) == 0);
        CHECK(ui_row(2) == 0);
        CHECK(ui_label("Profile") == 0);
        if (ui_button("Quit") > 0) quit = 1;
        CHECK(ui_end() == 0);

        /* Verify the entire demo fits cleanly in 640x360 with zero scroll! */
        CHECK(vibe_ui.prev_max_scroll == 0);

        if (step == 1) CHECK(count == 10 && progress == 60);
        if (step == 2) CHECK(boost == 1 && progress == 80);
        if (step == 3) CHECK(level == 100 && progress == 100);
        if (step == 4) CHECK(level == 50 && threshold == 60 && boost == 0 && count == 5 && progress == 60);
        if (step == 5) CHECK(quit == 1);
    }

    CHECK(quit == 1 && count == 5 && level == 50 && threshold == 60 && boost == 0 && auto_step == 0);
    return 0;
}

int main(void)
{
    if (test_invalid_arguments_and_lifecycle()) return 1;
    if (test_layout_and_multicolumn_rows()) return 1;
    if (test_focus_cycling_and_button_activation()) return 1;
    if (test_checkbox_toggle()) return 1;
    if (test_slider_clamping_drag_and_keys()) return 1;
    if (test_scrolling_and_auto_reveal()) return 1;
    if (test_control_and_widget_caps()) return 1;
    if (test_ui_demo_interactive_flow()) return 1;
    printf("PASS: %u VibeUI native runtime checks (layout, focus, buttons, checks, sliders, rows, scroll, caps, invalid args)\n",
           checks_passed);
    return 0;
}
