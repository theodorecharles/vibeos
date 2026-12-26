#ifndef VIBEOS_UI_CLIENTS_INC
#define VIBEOS_UI_CLIENTS_INC

/* Unified VibeUI window-client registry for all 8 VibeOS desktop applications
 * (Terminal + native Canvas, Files, Editor + editor_extra, Settings + settings_extra,
 * System, Help/Studio host, Browser, and DOOM).
 *
 * Designed for freestanding 32-bit i386 C99 (-m32 -ffreestanding -fno-builtin
 * -Wall -Wextra -Werror) with minimal static storage (4 bytes BSS; descriptor
 * table resides in .rodata).
 *
 * Expected include order in kernel/kernel.c:
 *   Include AFTER x64/canvas.inc, files.inc, editor_extra.inc,
 *   settings_extra.inc, help.inc, studio.inc, activity.inc, and net/browser.inc
 *   (e.g. immediately before draw_window()). Optional kernel/ui/core.inc may be
 *   included before or after this file with zero symbol conflicts.
 */

/* Forward declarations for handlers defined later in kernel/kernel.c or
 * later .inc modules (game-window.inc, scroll.inc). */
static void draw_game_window(struct Window *w);
static void scroll_cancel(void);
static int shell_handle_input(int key);
static int handle_editor_key(int key);
static int settings_click(struct Window *w, int x, int y);
static int handle_settings_key(int key);

#define VIBE_UI_CLIENT_COUNT 8

enum {
    VIBE_UI_CLIENT_OPAQUE        = 0u,
    VIBE_UI_CLIENT_GLASS_BODY    = 1u << 0, /* Translucent glass client body (Terminal) */
    VIBE_UI_CLIENT_CUSTOM_CANVAS = 1u << 1, /* Custom pixel/viewport renderer (Terminal/Canvas, Editor, Browser, DOOM) */
    VIBE_UI_CLIENT_HAS_OVERLAY   = 1u << 2, /* Renders in-window modal glass overlays */
    VIBE_UI_CLIENT_PARTIAL_TYPE  = 1u << 3, /* Ordinary typing can damage only this window */
    VIBE_UI_CLIENT_RAW_SCANCODES = 1u << 4, /* Focused window receives raw PS/2 scancodes */
    VIBE_UI_CLIENT_STUDIO_HOST   = 1u << 5  /* Dual-mode Help (full-bleed) + 8-tab Studio host */
};

struct VibeUiClient {
    u8 app;
    const char *name;
    u32 flags;
    void (*draw)(struct Window *w);
    int  (*click)(struct Window *w, int x, int y);
    int  (*key)(int key);
    int  (*scroll_units)(struct Window *w);
    int  (*scroll)(struct Window *w, int delta, int x, int y);
    void (*drag)(struct Window *w, int x, int y);
    void (*release)(struct Window *w, int x, int y);
    int  (*hover)(struct Window *w, int x, int y);
    int  (*wheel_immediate)(struct Window *w, int steps, int x, int y);
    int  (*can_close)(struct Window *w);
    void (*on_close)(struct Window *w);
    int  (*overlay_rect)(struct Window *w, int *x, int *y, int *width, int *height);
};

/* Optional post-draw overlay hook (4 bytes BSS). */
static void (*vibe_ui_post_draw_hook)(struct Window *w);

static inline int vibe_ui_window_index(const struct Window *w)
{
    if (!w) return -1;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (w == &windows[i]) return i;
    }
    return -1;
}

static inline void vibe_ui_client_rect(const struct Window *w,
                                       int *cx, int *cy, int *cw, int *ch)
{
    if (!w) {
        if (cx) *cx = 0;
        if (cy) *cy = 0;
        if (cw) *cw = 0;
        if (ch) *ch = 0;
        return;
    }
    int width = w->w - 4;
    int height = w->h - TITLEBAR_H - 2;
    if (width < 0) width = 0;
    if (height < 0) height = 0;
    if (cx) *cx = w->x + 2;
    if (cy) *cy = w->y + TITLEBAR_H;
    if (cw) *cw = width;
    if (ch) *ch = height;
}

static inline int vibe_ui_canvas_visible(const struct Window *w)
{
    return w != NULL && w->app == APP_TERMINAL && canvas.visible != 0;
}

/* =====================================================================
 * APP_TERMINAL (Terminal + native ELF64 640x360 Canvas)
 * ===================================================================== */

static void vibe_ui_terminal_draw(struct Window *w)
{
    if (canvas.visible) {
        canvas_draw(w);
        return;
    }
    draw_terminal_content(w);
}

static int vibe_ui_terminal_click(struct Window *w, int x, int y)
{
    if (canvas.visible) {
        canvas_click(w, x, y);
        return 1;
    }
    return 0;
}

static int vibe_ui_terminal_key(int key)
{
    if (canvas.visible) {
        if (canvas_key(key)) return 1;
        /* Allow WM window-management keys while preventing arrow keys from
         * sliding the Terminal window or mutating hidden shell history. */
        if (key == KEY_F2 || key == KEY_F3 || key == KEY_F5 || key == KEY_F6) {
            return 0;
        }
        return 1;
    }
    return shell_handle_input(key);
}

static int vibe_ui_terminal_scroll_units(struct Window *w)
{
    (void)w;
    if (canvas.visible) return canvas_ui_active() ? 36 : 0;
    return 3;
}

static int vibe_ui_terminal_scroll(struct Window *w, int delta, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    if (canvas.visible) return canvas_ui_scroll(delta);
    term_scroll_rows -= delta;
    return 1;
}

static void vibe_ui_terminal_on_close(struct Window *w)
{
    (void)w;
    if (canvas.active) canvas.stop = 1;
}

/* =====================================================================
 * APP_FILES (Files browser, picture/text/hex viewer, modal dialogs)
 * ===================================================================== */

static void vibe_ui_files_draw(struct Window *w)
{
    draw_files_content(w);
}

static int vibe_ui_files_click(struct Window *w, int x, int y)
{
    return files_click(w, x, y);
}

static int vibe_ui_files_key(int key)
{
    return handle_files_key(key);
}

static int vibe_ui_files_scroll_units(struct Window *w)
{
    (void)w;
    if (files_action != FILES_BROWSE || files_picture >= 0) return 0;
    return 3;
}

static int vibe_ui_files_scroll(struct Window *w, int delta, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    if (files_action != FILES_BROWSE || files_picture >= 0) return 0;
    if (files_preview >= 0) {
        files_preview_scroll += delta;
        if (files_preview_scroll < 0) files_preview_scroll = 0;
        return 1;
    }
    int count = fs_child_count(files_dir);
    files_selection += delta;
    if (files_selection >= count) files_selection = count - 1;
    if (files_selection < 0) files_selection = 0;
    return 1;
}

static void vibe_ui_files_on_close(struct Window *w)
{
    (void)w;
    files_closed();
}

static int vibe_ui_files_overlay_rect(struct Window *w,
                                      int *x, int *y, int *width, int *height)
{
    if (files_action == FILES_BROWSE) return 0;
    if (files_action == FILES_PROPS) {
        int avail_w = w->w - 16;
        int avail_h = w->h - TITLEBAR_H - 12;
        int dw = avail_w < 368 ? avail_w : 368;
        if (dw < 190) dw = w->w - 8;
        int dh = 194;
        if (dh > avail_h) dh = avail_h;
        if (dh < 96) dh = 96;
        int dx = w->x + (w->w - dw) / 2;
        int dy = w->y + TITLEBAR_H + (w->h - TITLEBAR_H - dh) / 2;
        if (dy < w->y + TITLEBAR_H + 4) dy = w->y + TITLEBAR_H + 4;
        *x = dx;
        *y = dy;
        *width = dw;
        *height = dh;
        return 1;
    }
    files_dialog_rect(w, x, y, width);
    *height = 84;
    return 1;
}

/* =====================================================================
 * APP_EDITOR (Text Editor + editor_extra gutter/metrics/overlays)
 * ===================================================================== */

static void vibe_ui_editor_draw(struct Window *w)
{
    draw_editor_content(w);
}

static int vibe_ui_editor_click(struct Window *w, int x, int y)
{
    if (editor_pending != EDITOR_NO_ACTION) {
        int bx, by, width;
        editor_dialog_geometry(w, &bx, &by, &width);
        int bw = (width - 16) / 3;
        for (int i = 0; i < 3; i++) {
            if (point_in_rect(x, y, bx + 6 + i * bw, by + 48, bw - 3, 24)) {
                editor_decide(i);
                break;
            }
        }
        return 1;
    }
    if (editor_extra_click(w, x, y)) return 1;
    if (editor_text_area(w, x, y)) {
        editor_finding = 0;
        int pos = editor_position(w, x, y);
        if (!keyboard_shift) editor_anchor = pos;
        else if (editor_anchor < 0) editor_anchor = editor_cursor;
        editor_cursor = pos;
        editor_preferred_col = -1;
        editor_follow_cursor = 1;
        int idx = vibe_ui_window_index(w);
        if (idx >= 0) {
            drag_window = idx;
            drag_mode = 3;
        }
        return 1;
    }
    return 0;
}

static int vibe_ui_editor_key(int key)
{
    if (editor_pending != EDITOR_NO_ACTION) {
        if (key == KEY_ESC) {
            editor_decide(2);
            return 1;
        }
        if (key == KEY_ENTER) {
            editor_decide(editor_choice);
            return 1;
        }
        if (key == KEY_TAB || key == KEY_RIGHT || key == KEY_LEFT) {
            editor_choice = (editor_choice + (key == KEY_LEFT || keyboard_shift ? 2 : 1)) % 3;
            return 1;
        }
        if (key == KEY_F2 || key == KEY_F3 || key == KEY_F5 || key == KEY_F6) {
            return 0;
        }
        return 1;
    }
    return handle_editor_key(key);
}

static int vibe_ui_editor_scroll_units(struct Window *w)
{
    (void)w;
    if (editor_pending != EDITOR_NO_ACTION || editor_extra_mode != EDITOR_EXTRA_NONE) {
        return 0;
    }
    return 3;
}

static int vibe_ui_editor_scroll(struct Window *w, int delta, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    if (editor_pending != EDITOR_NO_ACTION || editor_extra_mode != EDITOR_EXTRA_NONE) {
        return 0;
    }
    editor_scroll_row += delta;
    editor_follow_cursor = 0;
    return 1;
}

static void vibe_ui_editor_drag(struct Window *w, int x, int y)
{
    editor_cursor = editor_position(w, x, y);
    editor_follow_cursor = 1;
}

static int vibe_ui_editor_can_close(struct Window *w)
{
    editor_finding = 0;
    editor_extra_close();
    if (editor_dirty) {
        int idx = vibe_ui_window_index(w);
        editor_pending = EDITOR_CLOSE;
        editor_choice = 0;
        editor_status = NULL;
        editor_reveal_decision(w);
        if (idx >= 0) bring_to_front(idx);
        return 0;
    }
    return 1;
}

static void vibe_ui_editor_on_close(struct Window *w)
{
    (void)w;
    editor_finding = 0;
    editor_extra_close();
}

static int vibe_ui_editor_overlay_rect(struct Window *w,
                                       int *x, int *y, int *width, int *height)
{
    if (editor_pending != EDITOR_NO_ACTION) {
        editor_dialog_geometry(w, x, y, width);
        *height = 80;
        return 1;
    }
    if (editor_extra_mode != EDITOR_EXTRA_NONE) {
        editor_extra_dialog_rect(w, x, y, width, height);
        return 1;
    }
    return 0;
}

/* =====================================================================
 * APP_SETTINGS (Tabbed Settings UI: General | Access | Storage)
 * ===================================================================== */

static void vibe_ui_settings_draw(struct Window *w)
{
    /* draw_settings_content() invokes settings_extra_draw(w) first so the
     * 3-tab bar and Access/Storage tabs render before General fallback. */
    draw_settings_content(w);
}

static int vibe_ui_settings_click(struct Window *w, int x, int y)
{
    return settings_click(w, x, y);
}

static int vibe_ui_settings_key(int key)
{
    return handle_settings_key(key);
}

static int vibe_ui_settings_scroll_units(struct Window *w)
{
    (void)w;
    return 1;
}

static int vibe_ui_settings_scroll(struct Window *w, int delta, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    if (settings_tab == SETTINGS_TAB_ACCESS) {
        settings_a11y_sel += delta;
        if (settings_a11y_sel < 0) settings_a11y_sel = 0;
        if (settings_a11y_sel >= SETTINGS_A11Y_ROWS) settings_a11y_sel = SETTINGS_A11Y_ROWS - 1;
        return 1;
    }
    if (settings_tab == SETTINGS_TAB_STORAGE) {
        settings_stor_sel += delta;
        if (settings_stor_sel < 0) settings_stor_sel = 0;
        if (settings_stor_sel >= SETTINGS_STOR_ROWS) settings_stor_sel = SETTINGS_STOR_ROWS - 1;
        return 1;
    }
    settings_selection += delta;
    if (settings_selection < 0) settings_selection = 0;
    if (settings_selection >= WM_SETTINGS_COUNT) settings_selection = WM_SETTINGS_COUNT - 1;
    return 1;
}

static void vibe_ui_settings_on_close(struct Window *w)
{
    (void)w;
    sound_media_stop();
}

/* =====================================================================
 * APP_SYSTEM (System Monitor, Activity, Jobs, Windows, Diagnostics, Dmesg)
 * ===================================================================== */

static void vibe_ui_system_draw(struct Window *w)
{
    draw_system_content(w);
}

static int vibe_ui_system_click(struct Window *w, int x, int y)
{
    return system_click(w, x, y);
}

static int vibe_ui_system_key(int key)
{
    return system_key(key);
}

static int vibe_ui_system_scroll_units(struct Window *w)
{
    (void)w;
    return 1;
}

static int vibe_ui_system_scroll(struct Window *w, int delta, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    system_scroll(delta);
    return 1;
}

/* =====================================================================
 * APP_ABOUT (Full-bleed Help when studio_current == STUDIO_ABOUT,
 *            plus 8-tab Studio host for Calc/Cal/Draw/Clock/Tasks/Utils/Find)
 * ===================================================================== */

static void vibe_ui_about_draw(struct Window *w)
{
    draw_studio_or_help(w);
}

static int vibe_ui_about_click(struct Window *w, int x, int y)
{
    return studio_or_help_click(w, x, y);
}

static int vibe_ui_about_key(int key)
{
    return studio_or_help_key(key);
}

static int vibe_ui_about_scroll_units(struct Window *w)
{
    if (studio_current == STUDIO_ABOUT) {
        return help_scroll_units(w);
    }
    if (studio_current == STUDIO_TASKS ||
        studio_current == STUDIO_SEARCH ||
        studio_current == STUDIO_CALENDAR) {
        return 1;
    }
    return 0;
}

static int vibe_ui_about_scroll(struct Window *w, int delta, int x, int y)
{
    (void)x;
    (void)y;
    if (!delta) return 0;
    if (studio_current == STUDIO_ABOUT) {
        help_scroll(w, delta);
        return 1;
    }
    if (studio_current == STUDIO_TASKS ||
        studio_current == STUDIO_SEARCH ||
        studio_current == STUDIO_CALENDAR) {
        int steps = delta < 0 ? -delta : delta;
        int key = delta > 0 ? KEY_DOWN : KEY_UP;
        if (steps > 16) steps = 16;
        for (int i = 0; i < steps; i++) {
            studio_or_help_key(key);
        }
        return 1;
    }
    return 0;
}

static void vibe_ui_about_drag(struct Window *w, int x, int y)
{
    studio_drag(w, x, y);
}

static void vibe_ui_about_release(struct Window *w, int x, int y)
{
    studio_release(w, x, y);
}

/* =====================================================================
 * APP_BROWSER (LibWeb / Classic Reader / Image Viewer + Browser Chrome)
 * ===================================================================== */

static void vibe_ui_browser_draw(struct Window *w)
{
    draw_browser_content(w);
}

static int vibe_ui_browser_click(struct Window *w, int x, int y)
{
    return browser_click(w, x, y);
}

static int vibe_ui_browser_key(int key)
{
    return handle_browser_key(key);
}

static int vibe_ui_browser_hover(struct Window *w, int x, int y)
{
    return chrome_hover(w, x, y);
}

static int vibe_ui_browser_wheel_immediate(struct Window *w, int steps, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    return chrome_wheel(steps);
}

static int vibe_ui_browser_scroll_units(struct Window *w)
{
    (void)w;
    return chrome_panel ? 0 : paint_active ? 3 * PAINT_STEP : 3;
}

static int vibe_ui_browser_scroll(struct Window *w, int delta, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    if (chrome_panel) return 0;
    if (paint_active) {
        if (!paint_scroll_pixels(delta)) {
            scroll_cancel();
            return 0;
        }
        return 1;
    }
    tab->scroll += delta;
    return 1;
}

static void vibe_ui_browser_on_close(struct Window *w)
{
    (void)w;
    browser_window_closed();
}

/* =====================================================================
 * APP_DOOM (Windowed/Fullscreen DOOM Viewport)
 * ===================================================================== */

static void vibe_ui_doom_draw(struct Window *w)
{
    draw_game_window(w);
}

static int vibe_ui_doom_click(struct Window *w, int x, int y)
{
    (void)w;
    (void)x;
    (void)y;
    return 0;
}

static int vibe_ui_doom_key(int key)
{
    (void)key;
    return 0;
}

static int vibe_ui_doom_scroll_units(struct Window *w)
{
    (void)w;
    return 0;
}

static int vibe_ui_doom_scroll(struct Window *w, int delta, int x, int y)
{
    (void)w;
    (void)delta;
    (void)x;
    (void)y;
    return 0;
}

static int vibe_ui_doom_can_close(struct Window *w)
{
    if (doom_has_session()) {
        int idx = vibe_ui_window_index(w);
        doom_windowed = 1;
        if (idx >= 0) bring_to_front(idx);
        doom_request_quit();
        return 0;
    }
    return 1;
}

/* =====================================================================
 * Unified Client Descriptor Table (.rodata, 0 bytes BSS)
 * Ordered by APP_* (1..8) for O(1) indexed lookup.
 * ===================================================================== */

static const struct VibeUiClient vibe_ui_clients[VIBE_UI_CLIENT_COUNT] = {
    {
        .app = APP_TERMINAL,
        .name = "Terminal",
        .flags = VIBE_UI_CLIENT_GLASS_BODY | VIBE_UI_CLIENT_CUSTOM_CANVAS |
                 VIBE_UI_CLIENT_PARTIAL_TYPE,
        .draw = vibe_ui_terminal_draw,
        .click = vibe_ui_terminal_click,
        .key = vibe_ui_terminal_key,
        .scroll_units = vibe_ui_terminal_scroll_units,
        .scroll = vibe_ui_terminal_scroll,
        .drag = NULL,
        .release = NULL,
        .hover = NULL,
        .wheel_immediate = NULL,
        .can_close = NULL,
        .on_close = vibe_ui_terminal_on_close,
        .overlay_rect = NULL
    },
    {
        .app = APP_FILES,
        .name = "Files",
        .flags = VIBE_UI_CLIENT_OPAQUE | VIBE_UI_CLIENT_HAS_OVERLAY,
        .draw = vibe_ui_files_draw,
        .click = vibe_ui_files_click,
        .key = vibe_ui_files_key,
        .scroll_units = vibe_ui_files_scroll_units,
        .scroll = vibe_ui_files_scroll,
        .drag = NULL,
        .release = NULL,
        .hover = NULL,
        .wheel_immediate = NULL,
        .can_close = NULL,
        .on_close = vibe_ui_files_on_close,
        .overlay_rect = vibe_ui_files_overlay_rect
    },
    {
        .app = APP_EDITOR,
        .name = "Editor",
        .flags = VIBE_UI_CLIENT_CUSTOM_CANVAS | VIBE_UI_CLIENT_HAS_OVERLAY |
                 VIBE_UI_CLIENT_PARTIAL_TYPE,
        .draw = vibe_ui_editor_draw,
        .click = vibe_ui_editor_click,
        .key = vibe_ui_editor_key,
        .scroll_units = vibe_ui_editor_scroll_units,
        .scroll = vibe_ui_editor_scroll,
        .drag = vibe_ui_editor_drag,
        .release = NULL,
        .hover = NULL,
        .wheel_immediate = NULL,
        .can_close = vibe_ui_editor_can_close,
        .on_close = vibe_ui_editor_on_close,
        .overlay_rect = vibe_ui_editor_overlay_rect
    },
    {
        .app = APP_SETTINGS,
        .name = "Settings",
        .flags = VIBE_UI_CLIENT_OPAQUE,
        .draw = vibe_ui_settings_draw,
        .click = vibe_ui_settings_click,
        .key = vibe_ui_settings_key,
        .scroll_units = vibe_ui_settings_scroll_units,
        .scroll = vibe_ui_settings_scroll,
        .drag = NULL,
        .release = NULL,
        .hover = NULL,
        .wheel_immediate = NULL,
        .can_close = NULL,
        .on_close = vibe_ui_settings_on_close,
        .overlay_rect = NULL
    },
    {
        .app = APP_SYSTEM,
        .name = "System",
        .flags = VIBE_UI_CLIENT_OPAQUE,
        .draw = vibe_ui_system_draw,
        .click = vibe_ui_system_click,
        .key = vibe_ui_system_key,
        .scroll_units = vibe_ui_system_scroll_units,
        .scroll = vibe_ui_system_scroll,
        .drag = NULL,
        .release = NULL,
        .hover = NULL,
        .wheel_immediate = NULL,
        .can_close = NULL,
        .on_close = NULL,
        .overlay_rect = NULL
    },
    {
        .app = APP_ABOUT,
        .name = "Help",
        .flags = VIBE_UI_CLIENT_OPAQUE | VIBE_UI_CLIENT_STUDIO_HOST,
        .draw = vibe_ui_about_draw,
        .click = vibe_ui_about_click,
        .key = vibe_ui_about_key,
        .scroll_units = vibe_ui_about_scroll_units,
        .scroll = vibe_ui_about_scroll,
        .drag = vibe_ui_about_drag,
        .release = vibe_ui_about_release,
        .hover = NULL,
        .wheel_immediate = NULL,
        .can_close = NULL,
        .on_close = NULL,
        .overlay_rect = NULL
    },
    {
        .app = APP_BROWSER,
        .name = "Browser",
        .flags = VIBE_UI_CLIENT_CUSTOM_CANVAS,
        .draw = vibe_ui_browser_draw,
        .click = vibe_ui_browser_click,
        .key = vibe_ui_browser_key,
        .scroll_units = vibe_ui_browser_scroll_units,
        .scroll = vibe_ui_browser_scroll,
        .drag = NULL,
        .release = NULL,
        .hover = vibe_ui_browser_hover,
        .wheel_immediate = vibe_ui_browser_wheel_immediate,
        .can_close = NULL,
        .on_close = vibe_ui_browser_on_close,
        .overlay_rect = NULL
    },
    {
        .app = APP_DOOM,
        .name = "DOOM",
        .flags = VIBE_UI_CLIENT_CUSTOM_CANVAS | VIBE_UI_CLIENT_RAW_SCANCODES,
        .draw = vibe_ui_doom_draw,
        .click = vibe_ui_doom_click,
        .key = vibe_ui_doom_key,
        .scroll_units = vibe_ui_doom_scroll_units,
        .scroll = vibe_ui_doom_scroll,
        .drag = NULL,
        .release = NULL,
        .hover = NULL,
        .wheel_immediate = NULL,
        .can_close = vibe_ui_doom_can_close,
        .on_close = NULL,
        .overlay_rect = NULL
    }
};

_Static_assert(sizeof(vibe_ui_clients) / sizeof(vibe_ui_clients[0]) == VIBE_UI_CLIENT_COUNT,
               "vibe_ui_clients count mismatch");
_Static_assert(VIBE_UI_CLIENT_COUNT == MAX_WINDOWS,
               "vibe_ui_clients must cover all MAX_WINDOWS desktop apps");

/* =====================================================================
 * Registry Lookup & Unified Dispatch Helpers
 * ===================================================================== */

static inline const struct VibeUiClient *vibe_ui_client_for_app(int app)
{
    if (app >= 1 && app <= VIBE_UI_CLIENT_COUNT) {
        const struct VibeUiClient *c = &vibe_ui_clients[app - 1];
        if ((int)c->app == app) return c;
    }
    for (int i = 0; i < VIBE_UI_CLIENT_COUNT; i++) {
        if ((int)vibe_ui_clients[i].app == app) return &vibe_ui_clients[i];
    }
    return NULL;
}

static inline const struct VibeUiClient *vibe_ui_client_for_window(const struct Window *w)
{
    return w ? vibe_ui_client_for_app((int)w->app) : NULL;
}

static inline int vibe_ui_client_is_glass_body(const struct Window *w)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    return c != NULL && (c->flags & VIBE_UI_CLIENT_GLASS_BODY) != 0u;
}

static inline int vibe_ui_client_is_custom_canvas(const struct Window *w)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    return c != NULL && (c->flags & VIBE_UI_CLIENT_CUSTOM_CANVAS) != 0u;
}

static inline int vibe_ui_client_partial_typing(const struct Window *w)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    return c != NULL && (c->flags & VIBE_UI_CLIENT_PARTIAL_TYPE) != 0u;
}

static inline int vibe_ui_client_raw_scancodes(const struct Window *w)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    return c != NULL && (c->flags & VIBE_UI_CLIENT_RAW_SCANCODES) != 0u;
}

static inline void vibe_ui_set_overlay_hook(void (*hook)(struct Window *w))
{
    vibe_ui_post_draw_hook = hook;
}

/* Shared VibeUI window body surface painter (matches draw_window_frame). */
static inline void vibe_ui_client_draw_surface(struct Window *w, int active)
{
    if (!w) return;
    int x = w->x, y = w->y, width = w->w;
    int body = y + TITLEBAR_H, bh = w->h - TITLEBAR_H;
    if (width <= 0 || bh <= 0) return;
    if (vibe_ui_client_is_glass_body(w)) {
#ifdef SYSTEM_THEME_COUNT
        u32 tbg = theme_active()->term_bg;
#else
        u32 tbg = 0x070f22u;
#endif
        glass_panel(x, body, width, bh, 0, 7, tbg, 199);
        return;
    }
#ifdef SYSTEM_THEME_COUNT
    const struct SystemTheme *th = theme_active();
    u32 border = active ? th->border_active : th->border_inactive;
    u32 surface = th->surface;
#else
    u32 accent = accent_color();
    u32 border = active ? glass_mix(accent, 0xffffff, 110) : 0xaabdd4;
    u32 surface = 0xf3f6f7;
#endif
    fill_rect(x, body, 1, bh - 3, border);
    fill_rect(x + width - 1, body, 1, bh - 3, border);
    fill_rect(x + 1, body, width - 2, bh - 1, surface);
    for (int j = 0; j < 3; j++) {
        int inset = glass_inset(j, 4);
        int py = y + w->h - 1 - j;
        if (!j) fill_rect(x + inset, py, width - 2 * inset, 1, border);
        else {
            put_pixel(x + inset, py, border);
            put_pixel(x + width - inset - 1, py, border);
        }
    }
}

static inline void vibe_ui_client_draw(struct Window *w)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (!c || !c->draw) return;
    c->draw(w);
    if (vibe_ui_post_draw_hook) {
        vibe_ui_post_draw_hook(w);
    }
}

static inline void vibe_ui_draw_window_client(struct Window *w)
{
    int cx, cy, cw, ch;
    vibe_ui_client_rect(w, &cx, &cy, &cw, &ch);
    if (cw <= 0 || ch <= 0) return;
    graphics_set_clip(cx, cy, cw, ch);
    vibe_ui_client_draw(w);
    graphics_reset_clip();
}

static inline int vibe_ui_client_click(struct Window *w, int x, int y)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (!c || !c->click) return 0;
    return c->click(w, x, y);
}

static inline int vibe_ui_client_key_app(int app, int key)
{
    const struct VibeUiClient *c = vibe_ui_client_for_app(app);
    if (!c || !c->key) return 0;
    return c->key(key);
}

static inline int vibe_ui_client_key(struct Window *w, int key)
{
    if (!w || w->closed || w->minimized) return 0;
    return vibe_ui_client_key_app((int)w->app, key);
}

static inline int vibe_ui_client_scroll_units(struct Window *w)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (!c || !c->scroll_units) return 0;
    return c->scroll_units(w);
}

static inline int vibe_ui_client_scroll(struct Window *w, int delta, int x, int y)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (!c || !c->scroll) return 0;
    return c->scroll(w, delta, x, y);
}

static inline int vibe_ui_client_wheel_immediate(struct Window *w, int steps, int x, int y)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (!c || !c->wheel_immediate) return 0;
    return c->wheel_immediate(w, steps, x, y);
}

static inline void vibe_ui_client_drag(struct Window *w, int x, int y)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (c && c->drag) c->drag(w, x, y);
}

static inline void vibe_ui_client_release(struct Window *w, int x, int y)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (c && c->release) c->release(w, x, y);
}

static inline int vibe_ui_client_hover(struct Window *w, int x, int y)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (!c || !c->hover) return 0;
    return c->hover(w, x, y);
}

static inline int vibe_ui_client_can_close(struct Window *w)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (!c || !c->can_close) return 1;
    return c->can_close(w);
}

static inline void vibe_ui_client_on_close(struct Window *w)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (c && c->on_close) c->on_close(w);
#ifdef VUI_API
    int idx = vibe_ui_window_index(w);
    if (idx >= 0) vui_reset(idx);
#endif
}

static inline int vibe_ui_client_overlay_rect(struct Window *w,
                                              int *x, int *y, int *width, int *height)
{
    const struct VibeUiClient *c = vibe_ui_client_for_window(w);
    if (!c || !c->overlay_rect) return 0;
    return c->overlay_rect(w, x, y, width, height);
}

static inline int vibe_ui_client_text_cursor(struct Window *w, int x, int y)
{
    if (!w) return 0;
    if (w->app == APP_EDITOR &&
        editor_pending == EDITOR_NO_ACTION &&
        editor_extra_mode == EDITOR_EXTRA_NONE &&
        editor_text_area(w, x, y)) {
        return 1;
    }
    return 0;
}

#endif /* VIBEOS_UI_CLIENTS_INC */
