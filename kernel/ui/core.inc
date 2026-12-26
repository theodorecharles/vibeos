/* VibeUI core: immediate drawing, theme tokens, geometry/layout, scroll
 * metrics, per-window focus/hover/capture/drag state, event queue, and
 * keyboard/pointer dispatch. Rectangles are in screen coordinates; retained
 * hit geometry is window-relative so cached surfaces can move freely. */

#ifndef VUI_API
#define VUI_API static __attribute__((unused))
#endif

typedef struct VuiRect { int x, y, w, h; } VuiRect;
typedef struct VuiLayout { VuiRect rest; int vertical, gap; } VuiLayout;
typedef struct VuiEvent { int id, type, value, x, y; } VuiEvent;
typedef struct VuiScroll { int total, visible, offset, step; } VuiScroll;

/* Theme palettes */
enum { VUI_LIGHT, VUI_DARK, VUI_CONTRAST };

/* Semantic color roles */
enum {
    VUI_BG,
    VUI_SURFACE,
    VUI_TEXT,
    VUI_MUTED,
    VUI_ACCENT,
    VUI_ON_ACCENT,
    VUI_BORDER,
    VUI_DANGER,
    VUI_SUCCESS,
    VUI_HIGHLIGHT,
    VUI_WARNING,
    VUI_SURFACE_ALT,
    VUI_FOCUS_RING,
    VUI_ROLE_COUNT
};

/* Control & visual flags (bits 1..256 preserved for existing callers) */
enum {
    VUI_ACTIVE         = 1,
    VUI_HOVER          = 2,
    VUI_DISABLED       = 4,
    VUI_FOCUS          = 8,
    VUI_PRESSED        = 16,
    VUI_CENTER         = 32,
    VUI_RIGHT          = 64,
    VUI_FLAT           = 128,
    VUI_GLASS          = 256,
    VUI_PRIMARY        = 512,
    VUI_DESTRUCTIVE    = 1024,
    VUI_BOLD           = 2048,
    VUI_STRIPED        = 4096,
    VUI_READONLY       = 8192,
    VUI_SHOW_VALUE     = 16384,
    VUI_HORIZONTAL_BAR = 32768,
    VUI_TONE_SUCCESS   = 65536,
    VUI_TONE_WARN      = 131072,
    VUI_INPUT_SEARCH   = 262144
};

/* Built-in pixel icons */
enum {
    VUI_ICON_NONE = -1,
    VUI_ICON_CLOSE = 0,
    VUI_ICON_CHECK,
    VUI_ICON_PLUS,
    VUI_ICON_MINUS,
    VUI_ICON_RIGHT,
    VUI_ICON_LEFT,
    VUI_ICON_UP,
    VUI_ICON_DOWN,
    VUI_ICON_FOLDER,
    VUI_ICON_FILE,
    VUI_ICON_SEARCH,
    VUI_ICON_PLAY,
    VUI_ICON_PAUSE,
    VUI_ICON_STOP,
    VUI_ICON_MENU,
    VUI_ICON_INFO,
    VUI_ICON_WARN,
    VUI_ICON_ALERT,
    VUI_ICON_BACK = VUI_ICON_LEFT,
    VUI_ICON_NEXT = VUI_ICON_RIGHT
};

/* Event types */
enum {
    VUI_CLICK = 1,
    VUI_CHANGE = 2,
    VUI_SUBMIT = 3,
    VUI_KEY_EVENT = 4
};

/* Layout constants */
enum { VUI_FILL = -1, VUI_HORIZONTAL = 0, VUI_VERTICAL = 1 };

/* Input box return codes */
enum { VUI_INPUT_NONE = 0, VUI_INPUT_CHANGED = 1, VUI_INPUT_SUBMIT = 2 };

/* Control categories */
enum {
    VUI_ACTION = 0,
    VUI_SWITCH = 1,
    VUI_RANGE = 2,
    VUI_TAB_CTRL = 3,
    VUI_LIST_CTRL = 4,
    VUI_SCROLL_CTRL = 5,
    VUI_INPUT_CTRL = 6
};

/* Per-control internal flags */
enum {
    VUI_CTRL_VERT = 1,
    VUI_CTRL_READONLY = 2
};

/* ---- Scalar & geometry primitives ---- */

static inline int vui_min(int a, int b) { return a < b ? a : b; }
static inline int vui_max(int a, int b) { return a > b ? a : b; }
static inline int vui_clamp(int v, int lo, int hi) { return vui_min(vui_max(v, lo), hi); }

static inline VuiRect vui_rect(int x, int y, int w, int h)
{
    return (VuiRect){x, y, vui_max(0, w), vui_max(0, h)};
}

static inline int vui_rect_empty(VuiRect r)
{
    return r.w <= 0 || r.h <= 0;
}

static inline VuiRect vui_client(const struct Window *w)
{
    return vui_rect(w->x + 2, w->y + TITLEBAR_H, w->w - 4, w->h - TITLEBAR_H - 2);
}

static inline VuiRect vui_inset(VuiRect r, int dx, int dy)
{
    dx = vui_min(dx, r.w / 2 + (r.w & 1));
    dy = vui_min(dy, r.h / 2 + (r.h & 1));
    return vui_rect(r.x + dx, r.y + dy, r.w - dx * 2, r.h - dy * 2);
}

static inline VuiRect vui_pad(VuiRect r, int left, int top, int right, int bottom)
{
    int x = r.x + left;
    int y = r.y + top;
    int w = r.w - left - right;
    int h = r.h - top - bottom;
    return vui_rect(x, y, w, h);
}

static inline VuiRect vui_offset(VuiRect r, int dx, int dy)
{
    return vui_rect(r.x + dx, r.y + dy, r.w, r.h);
}

static inline VuiRect vui_center_rect(VuiRect outer, int w, int h)
{
    w = vui_clamp(w, 0, outer.w);
    h = vui_clamp(h, 0, outer.h);
    return vui_rect(outer.x + (outer.w - w) / 2, outer.y + (outer.h - h) / 2, w, h);
}

static inline int vui_contains(VuiRect r, int x, int y)
{
    return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

static inline int vui_in_rect(VuiRect r, int x, int y)
{
    return vui_contains(r, x, y);
}

VUI_API VuiRect vui_intersect(VuiRect a, VuiRect b)
{
    int x = vui_max(a.x, b.x), y = vui_max(a.y, b.y);
    return vui_rect(x, y, vui_min(a.x + a.w, b.x + b.w) - x,
                         vui_min(a.y + a.h, b.y + b.h) - y);
}

/* ---- Box layout helpers ---- */

static inline VuiLayout vui_row(VuiRect r, int gap)
{
    return (VuiLayout){r, VUI_HORIZONTAL, vui_max(gap, 0)};
}

static inline VuiLayout vui_column(VuiRect r, int gap)
{
    return (VuiLayout){r, VUI_VERTICAL, vui_max(gap, 0)};
}

static inline VuiRect vui_take(VuiLayout *layout, int pixels)
{
    VuiRect part = layout->rest;
    int available = layout->vertical ? part.h : part.w;
    int n = pixels == VUI_FILL ? available : vui_clamp(pixels, 0, available);
    int step = n + vui_min(layout->gap, available - n);
    if (layout->vertical) {
        part.h = n;
        layout->rest.y += step;
        layout->rest.h -= step;
    } else {
        part.w = n;
        layout->rest.x += step;
        layout->rest.w -= step;
    }
    return part;
}

static inline VuiRect vui_take_end(VuiLayout *layout, int pixels)
{
    VuiRect part = layout->rest;
    int available = layout->vertical ? part.h : part.w;
    int n = pixels == VUI_FILL ? available : vui_clamp(pixels, 0, available);
    int step = n + vui_min(layout->gap, available - n);
    if (layout->vertical) {
        part.y = layout->rest.y + layout->rest.h - n;
        part.h = n;
        layout->rest.h -= step;
    } else {
        part.x = layout->rest.x + layout->rest.w - n;
        part.w = n;
        layout->rest.w -= step;
    }
    return part;
}

/* Divide the remainder including all inter-item gaps. Call with the
 * number of cells still to place, ending with one to consume rounding. */
static inline VuiRect vui_flex(VuiLayout *layout, int count)
{
    if (count <= 0) return vui_rect(layout->rest.x, layout->rest.y, 0, 0);
    int available = layout->vertical ? layout->rest.h : layout->rest.w;
    int gaps = count - 1;
    int gap = gaps ? vui_min(layout->gap, available / gaps) : 0;
    return vui_take(layout, (available - gaps * gap) / count);
}

static inline void vui_split(VuiRect r, int vertical, int pixels, int gap,
                             VuiRect *first, VuiRect *second)
{
    VuiLayout l = vertical ? vui_column(r, gap) : vui_row(r, gap);
    *first = vui_take(&l, pixels);
    *second = l.rest;
}

/* ---- Scroll metrics (compatible with scroll.inc viewport/notch model) ---- */

static inline int vui_scroll_max(int total, int visible)
{
    return (total > visible && visible > 0) ? (total - visible) : 0;
}

static inline int vui_scroll_clamp(int offset, int total, int visible)
{
    return vui_clamp(offset, 0, vui_scroll_max(total, visible));
}

static inline void vui_scroll_thumb(int track_len, int total, int visible, int offset,
                                    int min_thumb, int *thumb_pos, int *thumb_len)
{
    if (track_len <= 0) {
        *thumb_pos = 0;
        *thumb_len = 0;
        return;
    }
    if (total <= 0 || visible <= 0 || total <= visible) {
        *thumb_pos = 0;
        *thumb_len = track_len;
        return;
    }
    int max_off = total - visible;
    int off = vui_clamp(offset, 0, max_off);
    int min_t = vui_clamp(min_thumb, 4, track_len);
    int len;
    if ((u32)visible <= 1000000u && (u32)track_len <= 2000u) {
        len = (track_len * visible + total / 2) / total;
    } else {
        len = track_len / (total / vui_max(1, visible));
    }
    len = vui_clamp(len, min_t, track_len);
    int travel = track_len - len;
    int pos = 0;
    if (travel > 0 && max_off > 0) {
        if ((u32)off <= 1000000u && (u32)travel <= 2000u) {
            pos = (travel * off + max_off / 2) / max_off;
        } else {
            pos = off / vui_max(1, max_off / travel);
        }
        pos = vui_clamp(pos, 0, travel);
    }
    *thumb_pos = pos;
    *thumb_len = len;
}

static inline int vui_scroll_offset_from_pos(int rel_pos, int track_len, int thumb_len,
                                             int total, int visible)
{
    int max_off = vui_scroll_max(total, visible);
    int travel = track_len - thumb_len;
    if (max_off <= 0 || travel <= 0) return 0;
    int clamped = vui_clamp(rel_pos, 0, travel);
    if ((u32)max_off <= 1000000u) {
        return vui_clamp((clamped * max_off + travel / 2) / travel, 0, max_off);
    }
    return vui_clamp((max_off / travel) * clamped, 0, max_off);
}

static inline int vui_scroll_apply_wheel(VuiScroll *sc, int steps)
{
    if (!sc || !steps) return 0;
    int step = sc->step > 0 ? sc->step : 3;
    int next = vui_scroll_clamp(sc->offset + steps * step, sc->total, sc->visible);
    if (next == sc->offset) return 0;
    sc->offset = next;
    return 1;
}

static inline int vui_scroll_ensure_visible(VuiScroll *sc, int item_start, int item_size)
{
    if (!sc || sc->visible <= 0) return 0;
    int prev = sc->offset;
    if (item_size < 1) item_size = 1;
    if (item_start < sc->offset) {
        sc->offset = item_start;
    } else if (item_start + item_size > sc->offset + sc->visible) {
        sc->offset = item_start + item_size - sc->visible;
    }
    sc->offset = vui_scroll_clamp(sc->offset, sc->total, sc->visible);
    return sc->offset != prev;
}

/* ---- Damage, clipping, and theme tokens ---- */

VUI_API void vui_invalidate(VuiRect r)
{
    r = vui_intersect(r, vui_rect(0, 0, (int)screen_w, (int)screen_h));
    if (r.w && r.h) damage_rect(r.x, r.y, r.w, r.h);
}

/* The logical clip limits pointer targets. The paint clip also intersects
 * damage, which must never remove a control from keyboard navigation. */
enum {
    VUI_DEPTH = 12,
    VUI_CONTROLS = 64,
    VUI_EVENTS = 8,
    VUI_POOL_MAX = 160,
    VUI_EVENT_POOL = 16
};

typedef struct { VuiRect paint, logical; } VuiClip;
static VuiClip vui_clips[VUI_DEPTH], vui_saved;
static VuiRect vui_logical;
static int vui_depth, vui_owner = -1, vui_palette, vui_saved_palette;

static VuiClip vui_bounds(void)
{
    return (VuiClip){vui_rect(clip_x, clip_y, clip_right - clip_x, clip_bottom - clip_y),
                     vui_logical};
}

static void vui_restore(VuiClip c)
{
    clip_x = c.paint.x; clip_y = c.paint.y;
    clip_right = clip_x + c.paint.w; clip_bottom = clip_y + c.paint.h;
    vui_logical = c.logical;
}

static inline VuiRect vui_clip_rect(void)
{
    return vui_logical;
}

VUI_API int vui_clip(VuiRect r)
{
    if (vui_depth >= VUI_DEPTH) return 0;
    VuiClip old = vui_bounds();
    vui_clips[vui_depth++] = old;
    vui_restore((VuiClip){vui_intersect(old.paint, r), vui_intersect(old.logical, r)});
    return 1;
}

VUI_API void vui_unclip(void)
{
    if (vui_depth) vui_restore(vui_clips[--vui_depth]);
}

static inline int vui_theme(int palette)
{
    int old = vui_palette;
    if (palette >= VUI_LIGHT && palette <= VUI_CONTRAST) vui_palette = palette;
    return old;
}

static inline int vui_effective_theme(void)
{
    if (a11y_high_contrast) return VUI_CONTRAST;
#ifdef SYSTEM_THEME_COUNT
    if (vui_palette == VUI_CONTRAST) return VUI_CONTRAST;
    return theme_active()->is_dark ? VUI_DARK : VUI_LIGHT;
#else
    return vui_palette;
#endif
}

static inline int vui_high_contrast(void)
{
    return vui_effective_theme() == VUI_CONTRAST;
}

static inline int vui_bold_active(unsigned flags)
{
    return ((flags & VUI_BOLD) != 0) || (a11y_bold_text != 0);
}

static inline u32 vui_color_mix(u32 a, u32 b, unsigned opacity)
{
    return glass_mix(a, b, opacity);
}

static inline u32 vui_color_shade(u32 color, int delta)
{
    return ui_shade(color, delta);
}

static inline u32 vui_text_on(u32 bg)
{
    u32 r = (bg >> 16) & 0xffu;
    u32 g = (bg >> 8) & 0xffu;
    u32 b = bg & 0xffu;
    u32 lum = (r * 3u + g * 6u + b) / 10u;
    if (vui_high_contrast()) return lum >= 120u ? RGB(0, 0, 0) : RGB(255, 255, 255);
    return lum >= 150u ? RGB(20, 42, 58) : RGB(255, 255, 255);
}

VUI_API u32 vui_color(unsigned role)
{
    static const u32 colors[3][VUI_ROLE_COUNT] = {
        /* VUI_LIGHT */
        {0xf3f6f7, 0xffffff, 0x142a3a, 0x506172, 0, 0xffffff,
         0xb6c6d4, 0xaf3240, 0x176c48, 0xddebf8, 0xb87412, 0xe8eef1, 0},
        /* VUI_DARK */
        {0x101c30, 0x202f49, 0xf4f8ff, 0xb7c9df, 0, 0xffffff,
         0x526884, 0xff8997, 0x7fe2b4, 0x354c6d, 0xffce5c, 0x17243b, 0},
        /* VUI_CONTRAST */
        {0x000000, 0x000000, 0xffffff, 0xe5e5e5, 0xffff00, 0x000000,
         0xffffff, 0xff9999, 0x7affb7, 0x004780, 0xffee44, 0x141414, 0xffff00}
    };
    int theme = vui_effective_theme();
#ifdef SYSTEM_THEME_COUNT
    if (theme != VUI_CONTRAST) {
        const struct SystemTheme *t = theme_active();
        switch (role) {
        case VUI_BG:          return t->surface;
        case VUI_SURFACE:     return t->is_dark ? ui_shade(t->surface_alt, 10) : ui_shade(t->surface, 12);
        case VUI_SURFACE_ALT: return t->surface_alt;
        case VUI_TEXT:        return t->text;
        case VUI_MUTED:       return t->muted;
        case VUI_ACCENT:      return t->accent;
        case VUI_ON_ACCENT:   return vui_text_on(t->accent);
        case VUI_BORDER:      return t->border_inactive;
        case VUI_HIGHLIGHT:   return glass_mix(t->surface, t->accent, t->is_dark ? 72u : 48u);
        case VUI_FOCUS_RING:  return t->is_dark ? ui_shade(t->accent, 48) : t->accent;
        default: break;
        }
    }
#else
    if (role == VUI_ACCENT && theme != VUI_CONTRAST) return accent_color();
    if (role == VUI_FOCUS_RING && theme != VUI_CONTRAST) {
        return theme == VUI_DARK ? ui_shade(accent_color(), 64) : accent_color();
    }
#endif
    return colors[theme][role < VUI_ROLE_COUNT ? role : VUI_TEXT];
}

/* ---- Compact control pool, per-window state, and event queue ---- */

typedef struct {
    int id, value, min, max;
    short x, y, w, h, track_x, track_w;
    u8 owner, type, disabled, cflags;
} VuiControl;

typedef struct {
    int count, focus, hover, pressed, last_ptr_down;
} VuiState;

typedef struct {
    VuiEvent ev;
    int win;
} VuiQueuedEvent;

static VuiControl vui_pool[VUI_POOL_MAX];
static int vui_pool_count;
static VuiState vui_states[MAX_WINDOWS];
static VuiQueuedEvent vui_evq[VUI_EVENT_POOL];
static int vui_evq_count;
static int vui_captured = -1, vui_hovered = -1;
static int vui_drag_anchor, vui_drag_base_val, vui_drag_thumb_len, vui_drag_page;

static inline int vui_valid(int index) { return (unsigned)index < MAX_WINDOWS; }
static inline int vui_owner_window(void) { return vui_owner; }
static inline int vui_capture(void) { return vui_captured; }
static inline int vui_focus_id(int index) { return vui_valid(index) ? vui_states[index].focus : 0; }
static inline int vui_hover_id(int index) { return vui_valid(index) ? vui_states[index].hover : 0; }
static inline int vui_pressed_id(int index) { return vui_valid(index) ? vui_states[index].pressed : 0; }
static inline int vui_active_id(int index) { return vui_pressed_id(index); }

static inline int vui_is_hovered(int id)
{
    return id > 0 && vui_valid(vui_owner) && vui_states[vui_owner].hover == id;
}

static inline int vui_is_pressed(int id)
{
    return id > 0 && vui_valid(vui_owner) && vui_states[vui_owner].pressed == id;
}

static inline int vui_is_focused(int id)
{
    return id > 0 && vui_valid(vui_owner) && active_window == vui_owner &&
           vui_states[vui_owner].focus == id;
}

static void vui_pool_clear_window(int index)
{
    int dst = 0;
    for (int i = 0; i < vui_pool_count; i++) {
        if (vui_pool[i].owner != (u8)index) {
            if (dst != i) vui_pool[dst] = vui_pool[i];
            dst++;
        }
    }
    vui_pool_count = dst;
    if (vui_valid(index)) vui_states[index].count = 0;
}

static void vui_pool_evict_hidden(int keep_index)
{
    for (int i = 0; i < MAX_WINDOWS && vui_pool_count >= VUI_POOL_MAX; i++) {
        if (i == keep_index || !vui_states[i].count) continue;
        if (!windows[i].used || windows[i].closed || windows[i].minimized) {
            vui_pool_clear_window(i);
        }
    }
    for (int i = 0; i < MAX_WINDOWS && vui_pool_count >= VUI_POOL_MAX; i++) {
        if (i == keep_index || i == active_window || i == vui_captured) continue;
        if (vui_states[i].count) vui_pool_clear_window(i);
    }
}

static VuiControl *vui_find(int index, int id)
{
    if (!vui_valid(index) || id < 1) return NULL;
    for (int i = 0; i < vui_pool_count; i++) {
        if (vui_pool[i].owner == (u8)index && vui_pool[i].id == id) {
            return &vui_pool[i];
        }
    }
    return NULL;
}

static VuiRect vui_target(int index, const VuiControl *c)
{
    return vui_rect(windows[index].x + c->x, windows[index].y + c->y, c->w, c->h);
}

VUI_API int vui_hit(int index, int x, int y)
{
    if (!vui_valid(index)) return 0;
    for (int i = vui_pool_count - 1; i >= 0; i--) {
        const VuiControl *c = &vui_pool[i];
        if (c->owner != (u8)index) continue;
        if (vui_contains(vui_target(index, c), x, y)) return c->id;
    }
    return 0;
}

static int vui_change_id(int index, int *slot, int id)
{
    if (*slot == id) return 0;
    VuiControl *old = vui_find(index, *slot), *next = vui_find(index, id);
    if (old) vui_invalidate(vui_target(index, old));
    if (next) vui_invalidate(vui_target(index, next));
    *slot = id;
    return 1;
}

VUI_API int vui_focus(int index, int id)
{
    VuiControl *c = vui_find(index, id);
    if (!vui_valid(index) || (id && (!c || c->disabled))) return 0;
    return vui_change_id(index, &vui_states[index].focus, id);
}

VUI_API void vui_cancel_capture(void)
{
    if (vui_valid(vui_captured)) {
        vui_change_id(vui_captured, &vui_states[vui_captured].pressed, 0);
    }
    vui_captured = -1;
    vui_drag_page = 0;
}

/* ---- Event queue ---- */

VUI_API void vui_clear_events(int index)
{
    if (!vui_valid(index)) return;
    int dst = 0;
    for (int i = 0; i < vui_evq_count; i++) {
        if (vui_evq[i].win != index) {
            if (dst != i) vui_evq[dst] = vui_evq[i];
            dst++;
        }
    }
    vui_evq_count = dst;
}

static void vui_push_event(int index, int id, int type, int value, int x, int y)
{
    if (!vui_valid(index) || id <= 0) return;
    /* Coalesce consecutive VUI_CHANGE events for the same dragged control. */
    if (type == VUI_CHANGE) {
        for (int i = vui_evq_count - 1; i >= 0; i--) {
            if (vui_evq[i].win == index && vui_evq[i].ev.id == id &&
                vui_evq[i].ev.type == VUI_CHANGE) {
                vui_evq[i].ev.value = value;
                vui_evq[i].ev.x = x;
                vui_evq[i].ev.y = y;
                return;
            }
        }
    }
    if (vui_evq_count >= VUI_EVENT_POOL) {
        for (int i = 1; i < vui_evq_count; i++) vui_evq[i - 1] = vui_evq[i];
        vui_evq_count--;
    }
    vui_evq[vui_evq_count++] = (VuiQueuedEvent){{id, type, value, x, y}, index};
}

VUI_API int vui_pending(int index)
{
    if (!vui_valid(index)) return 0;
    int n = 0;
    for (int i = 0; i < vui_evq_count; i++) {
        if (vui_evq[i].win == index) n++;
    }
    return n;
}

VUI_API int vui_peek(int index, VuiEvent *out)
{
    if (!vui_valid(index)) return 0;
    for (int i = 0; i < vui_evq_count; i++) {
        if (vui_evq[i].win == index) {
            if (out) *out = vui_evq[i].ev;
            return 1;
        }
    }
    return 0;
}

VUI_API int vui_poll(int index, VuiEvent *out)
{
    if (!vui_valid(index)) return 0;
    for (int i = 0; i < vui_evq_count; i++) {
        if (vui_evq[i].win == index) {
            if (out) *out = vui_evq[i].ev;
            for (int j = i + 1; j < vui_evq_count; j++) vui_evq[j - 1] = vui_evq[j];
            vui_evq_count--;
            return 1;
        }
    }
    return 0;
}

VUI_API int vui_consume_event(int index, int id, int type, VuiEvent *out)
{
    if (!vui_valid(index) || id <= 0) return 0;
    for (int i = 0; i < vui_evq_count; i++) {
        if (vui_evq[i].win == index && vui_evq[i].ev.id == id &&
            (type == 0 || vui_evq[i].ev.type == type)) {
            if (out) *out = vui_evq[i].ev;
            for (int j = i + 1; j < vui_evq_count; j++) vui_evq[j - 1] = vui_evq[j];
            vui_evq_count--;
            return 1;
        }
    }
    return 0;
}

VUI_API void vui_reset(int index)
{
    if (!vui_valid(index)) return;
    if (vui_captured == index) {
        vui_captured = -1;
        vui_drag_page = 0;
    }
    if (vui_hovered == index) vui_hovered = -1;
    vui_pool_clear_window(index);
    vui_clear_events(index);
    k_memset(&vui_states[index], 0, sizeof(VuiState));
}

/* ---- Frame lifecycle & control registration ---- */

VUI_API VuiRect vui_begin(struct Window *w)
{
    vui_saved = vui_bounds();
    vui_saved_palette = vui_palette;
    vui_owner = -1;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (w == &windows[i]) {
            vui_owner = i;
            vui_pool_clear_window(i);
            break;
        }
    }
    vui_depth = 0;
    vui_logical = vui_client(w);
    vui_restore((VuiClip){vui_intersect(vui_saved.paint, vui_logical), vui_logical});
    return vui_logical;
}

VUI_API void vui_end(void)
{
    if (vui_valid(vui_owner)) {
        VuiState *s = &vui_states[vui_owner];
        VuiControl *c = vui_find(vui_owner, s->focus);
        if (!c || c->disabled) s->focus = 0;
        c = vui_find(vui_owner, s->pressed);
        if ((!c || c->disabled) && vui_captured == vui_owner) vui_cancel_capture();
        c = vui_find(vui_owner, s->hover);
        if (!c || c->disabled) {
            s->hover = 0;
            if (vui_hovered == vui_owner) vui_hovered = -1;
        }
    }
    vui_owner = -1;
    vui_depth = 0;
    vui_palette = vui_saved_palette;
    vui_restore(vui_saved);
}

VUI_API unsigned vui_register_ex(int id, VuiRect r, VuiRect track, unsigned flags,
                                 int type, int value, int min, int max, u8 cflags)
{
    if (id <= 0 || !vui_valid(vui_owner)) return flags;
    VuiState *s = &vui_states[vui_owner];
    VuiRect target = vui_intersect(r, vui_logical);
    if (!target.w || !target.h) return flags;
    if (s->count >= VUI_CONTROLS || vui_find(vui_owner, id)) return flags | VUI_DISABLED;
    if (vui_pool_count >= VUI_POOL_MAX) {
        vui_pool_evict_hidden(vui_owner);
        if (vui_pool_count >= VUI_POOL_MAX) return flags | VUI_DISABLED;
    }
    int wx = windows[vui_owner].x, wy = windows[vui_owner].y;
    int tpos = (cflags & VUI_CTRL_VERT) ? (track.y - wy) : (track.x - wx);
    int tlen = (cflags & VUI_CTRL_VERT) ? track.h : track.w;
    vui_pool[vui_pool_count++] = (VuiControl){
        id, value, min, max,
        (short)(target.x - wx), (short)(target.y - wy),
        (short)target.w, (short)target.h,
        (short)tpos, (short)tlen,
        (u8)vui_owner, (u8)type, (u8)!!(flags & VUI_DISABLED), cflags
    };
    s->count++;
    if (!(flags & VUI_DISABLED)) {
        if (s->hover == id) flags |= VUI_HOVER;
        if (s->pressed == id &&
            (s->hover == id || type == VUI_RANGE || type == VUI_SCROLL_CTRL)) {
            flags |= VUI_PRESSED;
        }
        if (s->focus == id && active_window == vui_owner) flags |= VUI_FOCUS;
    }
    return flags;
}

VUI_API unsigned vui_register(int id, VuiRect r, unsigned flags, int type, int value, int max)
{
    return vui_register_ex(id, r, r, flags, type, value, 0, max, 0);
}

/* ---- Pointer dispatch (hover, press, capture, drag, wheel) ---- */

static int vui_range_from_coord(const VuiControl *c, int index, int x, int y)
{
    int vert = (c->cflags & VUI_CTRL_VERT) != 0;
    int origin = (vert ? windows[index].y : windows[index].x) + c->track_x;
    int len = c->track_w;
    int coord = vert ? y : x;
    int span = c->max - c->min;
    if (span <= 0 || len <= 1) return c->min;
    int rel = vui_clamp(coord - origin, 0, len - 1);
    int denom = len - 1;
    if ((u32)span <= 1000000u) {
        return vui_clamp(c->min + (rel * span + denom / 2) / denom, c->min, c->max);
    }
    return vui_clamp(c->min + (span / denom) * rel, c->min, c->max);
}

static int vui_scroll_from_drag(const VuiControl *c, int x, int y)
{
    int vert = (c->cflags & VUI_CTRL_VERT) != 0;
    int coord = vert ? y : x;
    int track_len = c->track_w;
    int max_off = vui_scroll_max(c->max, c->min);
    int travel = track_len - vui_drag_thumb_len;
    if (max_off <= 0 || travel <= 0) return 0;
    int delta_px = coord - vui_drag_anchor;
    int delta_off;
    if ((u32)max_off <= 1000000u) {
        int half = delta_px >= 0 ? (travel / 2) : -(travel / 2);
        delta_off = (delta_px * max_off + half) / travel;
    } else {
        delta_off = (max_off / travel) * delta_px;
    }
    return vui_clamp(vui_drag_base_val + delta_off, 0, max_off);
}

VUI_API void vui_leave(void)
{
    if (vui_captured >= 0) return;
    if (vui_hovered >= 0 && vui_valid(vui_hovered)) {
        vui_change_id(vui_hovered, &vui_states[vui_hovered].hover, 0);
    }
    vui_hovered = -1;
}

VUI_API int vui_mouse_move(int index, int x, int y)
{
    if (vui_valid(vui_captured)) {
        int owner = vui_captured;
        VuiState *s = &vui_states[owner];
        VuiControl *c = vui_find(owner, s->pressed);
        if (!c || c->disabled) {
            vui_cancel_capture();
            return 0;
        }
        if (c->type == VUI_RANGE) {
            int nv = vui_range_from_coord(c, owner, x, y);
            if (nv != c->value) {
                c->value = nv;
                vui_push_event(owner, c->id, VUI_CHANGE, nv, x, y);
                vui_invalidate(vui_target(owner, c));
            }
            return 1;
        }
        if (c->type == VUI_SCROLL_CTRL) {
            if (!vui_drag_page) {
                int nv = vui_scroll_from_drag(c, x, y);
                if (nv != c->value) {
                    c->value = nv;
                    vui_push_event(owner, c->id, VUI_CHANGE, nv, x, y);
                    vui_invalidate(vui_target(owner, c));
                }
            }
            return 1;
        }
        int over = vui_contains(vui_target(owner, c), x, y) ? c->id : 0;
        vui_change_id(owner, &s->hover, over);
        vui_hovered = over ? owner : -1;
        return 1;
    }

    if (vui_hovered >= 0 && vui_hovered != index && vui_valid(vui_hovered)) {
        vui_change_id(vui_hovered, &vui_states[vui_hovered].hover, 0);
        vui_hovered = -1;
    }
    if (!vui_valid(index)) return 0;

    int hit = vui_hit(index, x, y);
    VuiControl *hc = vui_find(index, hit);
    if (hc && hc->disabled) hit = 0;
    int changed = vui_change_id(index, &vui_states[index].hover, hit);
    vui_hovered = hit ? index : -1;
    return changed;
}

VUI_API int vui_mouse_down(int index, int x, int y)
{
    if (!vui_valid(index)) return 0;
    if (vui_hovered >= 0 && vui_hovered != index && vui_valid(vui_hovered)) {
        vui_change_id(vui_hovered, &vui_states[vui_hovered].hover, 0);
        vui_hovered = -1;
    }
    int hit = vui_hit(index, x, y);
    VuiControl *c = vui_find(index, hit);
    if (!c || c->disabled) {
        vui_focus(index, 0);
        return 0;
    }
    VuiState *s = &vui_states[index];
    vui_focus(index, c->id);
    vui_change_id(index, &s->hover, c->id);
    vui_hovered = index;
    vui_change_id(index, &s->pressed, c->id);
    vui_captured = index;
    vui_drag_page = 0;

    if (c->type == VUI_RANGE) {
        int nv = vui_range_from_coord(c, index, x, y);
        if (nv != c->value) {
            c->value = nv;
            vui_push_event(index, c->id, VUI_CHANGE, nv, x, y);
            vui_invalidate(vui_target(index, c));
        }
    } else if (c->type == VUI_SCROLL_CTRL) {
        int vert = (c->cflags & VUI_CTRL_VERT) != 0;
        int origin = (vert ? windows[index].y : windows[index].x) + c->track_x;
        int coord = vert ? y : x;
        int track_len = c->track_w;
        int tpos = 0, tlen = 0;
        vui_scroll_thumb(track_len, c->max, c->min, c->value, 16, &tpos, &tlen);
        int rel = coord - origin;
        if (rel >= tpos && rel < tpos + tlen) {
            vui_drag_anchor = coord;
            vui_drag_base_val = c->value;
            vui_drag_thumb_len = tlen;
            vui_drag_page = 0;
        } else {
            int page = vui_max(1, c->min);
            int nv = vui_scroll_clamp(rel < tpos ? c->value - page : c->value + page,
                                      c->max, c->min);
            vui_drag_page = 1;
            if (nv != c->value) {
                c->value = nv;
                vui_push_event(index, c->id, VUI_CHANGE, nv, x, y);
                vui_invalidate(vui_target(index, c));
            }
        }
    } else if (c->type == VUI_INPUT_CTRL) {
        vui_push_event(index, c->id, VUI_CLICK, c->value, x, y);
    }
    return 1;
}

VUI_API int vui_mouse_up(int index, int x, int y)
{
    if (!vui_valid(vui_captured)) return 0;
    int owner = vui_captured;
    VuiState *s = &vui_states[owner];
    int pid = s->pressed;
    VuiControl *c = vui_find(owner, pid);
    vui_captured = -1;
    vui_drag_page = 0;
    vui_change_id(owner, &s->pressed, 0);

    if (c && !c->disabled && vui_contains(vui_target(owner, c), x, y)) {
        if (c->type == VUI_ACTION || c->type == VUI_TAB_CTRL || c->type == VUI_LIST_CTRL) {
            vui_push_event(owner, c->id, VUI_CLICK, c->value, x, y);
        } else if (c->type == VUI_SWITCH) {
            c->value = !c->value;
            vui_push_event(owner, c->id, VUI_CHANGE, c->value, x, y);
            vui_push_event(owner, c->id, VUI_CLICK, c->value, x, y);
            vui_invalidate(vui_target(owner, c));
        }
    }
    vui_mouse_move(index, x, y);
    return 1;
}

VUI_API int vui_pointer(int index, int x, int y, int down)
{
    int prev = vui_valid(index) ? vui_states[index].last_ptr_down : (vui_captured >= 0);
    if (vui_valid(index)) vui_states[index].last_ptr_down = down ? 1 : 0;
    if (down && !prev) return vui_mouse_down(index, x, y);
    if (!down && prev) return vui_mouse_up(index, x, y);
    return vui_mouse_move(index, x, y);
}

VUI_API int vui_mouse_wheel(int index, int x, int y, int steps)
{
    if (!vui_valid(index) || !steps) return 0;
    int hit = vui_hit(index, x, y);
    VuiControl *c = vui_find(index, hit);
    if (!c || c->disabled || (c->type != VUI_SCROLL_CTRL && c->type != VUI_RANGE)) {
        /* Fall back to the first enabled scrollbar registered in this window. */
        c = NULL;
        for (int i = 0; i < vui_pool_count; i++) {
            if (vui_pool[i].owner == (u8)index && !vui_pool[i].disabled &&
                vui_pool[i].type == VUI_SCROLL_CTRL) {
                c = &vui_pool[i];
                break;
            }
        }
    }
    if (!c) return 0;
    if (c->type == VUI_SCROLL_CTRL) {
        int step = 3;
        int nv = vui_scroll_clamp(c->value + steps * step, c->max, c->min);
        if (nv == c->value) return 0;
        c->value = nv;
        vui_push_event(index, c->id, VUI_CHANGE, nv, x, y);
        vui_invalidate(vui_target(index, c));
        return 1;
    }
    int span = c->max - c->min;
    int step = span >= 100 ? span / 20 : 1;
    if (step < 1) step = 1;
    int nv = vui_clamp(c->value - steps * step, c->min, c->max);
    if (nv == c->value) return 0;
    c->value = nv;
    vui_push_event(index, c->id, VUI_CHANGE, nv, x, y);
    vui_invalidate(vui_target(index, c));
    return 1;
}

/* ---- Keyboard focus navigation & control activation ---- */

static int vui_focus_step(int index, int dir, int match_type)
{
    if (!vui_valid(index)) return 0;
    int cur = vui_states[index].focus;
    int first = 0, last = 0, prev_id = 0, next_id = 0, seen = 0;
    for (int i = 0; i < vui_pool_count; i++) {
        const VuiControl *c = &vui_pool[i];
        if (c->owner != (u8)index || c->disabled) continue;
        if (match_type >= 0 && c->type != (u8)match_type) continue;
        if (!first) first = c->id;
        last = c->id;
        if (seen && !next_id) next_id = c->id;
        if (c->id == cur) seen = 1;
        else if (!seen) prev_id = c->id;
    }
    if (!first) return 0;
    int target;
    if (!seen) target = dir >= 0 ? first : last;
    else if (dir >= 0) target = next_id ? next_id : first;
    else target = prev_id ? prev_id : last;
    vui_focus(index, target);
    return target;
}

VUI_API int vui_key(int index, int key)
{
    if (!vui_valid(index) || !key) return 0;
    VuiState *s = &vui_states[index];
    int shift = keyboard_shift || a11y_sticky_shift;

    if (key == KEY_ESC) {
        if (vui_captured == index) {
            vui_cancel_capture();
            return 1;
        }
        return 0;
    }

    if (key == KEY_TAB) {
        return vui_focus_step(index, shift ? -1 : 1, -1) != 0;
    }

    VuiControl *c = vui_find(index, s->focus);
    if (!c || c->disabled) return 0;

    if (c->type == VUI_INPUT_CTRL) {
        if (key == KEY_ENTER) {
            vui_push_event(index, c->id, VUI_KEY_EVENT, key, 0, 0);
            vui_push_event(index, c->id, VUI_SUBMIT, c->id, 0, 0);
            vui_invalidate(vui_target(index, c));
            return 1;
        }
        if ((key >= 32 && key <= 126) || key == KEY_BACKSPACE || key == KEY_DELETE ||
            key == KEY_LEFT || key == KEY_RIGHT || key == KEY_HOME || key == KEY_END ||
            key == 1 || key == 5 || key == 11 || key == 21) {
            vui_push_event(index, c->id, VUI_KEY_EVENT, key, 0, 0);
            vui_invalidate(vui_target(index, c));
            return 1;
        }
        return 0;
    }

    if (c->type == VUI_ACTION) {
        if (key == KEY_ENTER || key == ' ') {
            vui_push_event(index, c->id, VUI_CLICK, c->value, 0, 0);
            vui_invalidate(vui_target(index, c));
            return 1;
        }
        return 0;
    }

    if (c->type == VUI_SWITCH) {
        if (key == KEY_ENTER || key == ' ') {
            c->value = !c->value;
            vui_push_event(index, c->id, VUI_CHANGE, c->value, 0, 0);
            vui_push_event(index, c->id, VUI_CLICK, c->value, 0, 0);
            vui_invalidate(vui_target(index, c));
            return 1;
        }
        if (key == KEY_LEFT || key == KEY_RIGHT) {
            int nv = (key == KEY_RIGHT) ? 1 : 0;
            if (nv != c->value) {
                c->value = nv;
                vui_push_event(index, c->id, VUI_CHANGE, nv, 0, 0);
                vui_invalidate(vui_target(index, c));
            }
            return 1;
        }
        return 0;
    }

    if (c->type == VUI_RANGE) {
        int span = c->max - c->min;
        int step = span >= 100 ? span / 20 : 1;
        if (step < 1) step = 1;
        if (shift && span >= 10) step = vui_max(step * 4, span / 5);
        int page = vui_max(step * 2, span / 10);
        if (page < 1) page = 1;
        int nv = c->value;
        if (key == KEY_LEFT || key == KEY_DOWN) nv = vui_clamp(c->value - step, c->min, c->max);
        else if (key == KEY_RIGHT || key == KEY_UP) nv = vui_clamp(c->value + step, c->min, c->max);
        else if (key == KEY_PGDOWN) nv = vui_clamp(c->value - page, c->min, c->max);
        else if (key == KEY_PGUP) nv = vui_clamp(c->value + page, c->min, c->max);
        else if (key == KEY_HOME) nv = c->min;
        else if (key == KEY_END) nv = c->max;
        else return 0;
        if (nv != c->value) {
            c->value = nv;
            vui_push_event(index, c->id, VUI_CHANGE, nv, 0, 0);
            vui_invalidate(vui_target(index, c));
        }
        return 1;
    }

    if (c->type == VUI_SCROLL_CTRL) {
        int max_off = vui_scroll_max(c->max, c->min);
        int step = vui_max(1, c->min / 8);
        int page = vui_max(1, c->min - 1);
        int nv = c->value;
        if (key == KEY_UP || key == KEY_LEFT) nv = vui_clamp(c->value - step, 0, max_off);
        else if (key == KEY_DOWN || key == KEY_RIGHT) nv = vui_clamp(c->value + step, 0, max_off);
        else if (key == KEY_PGUP) nv = vui_clamp(c->value - page, 0, max_off);
        else if (key == KEY_PGDOWN) nv = vui_clamp(c->value + page, 0, max_off);
        else if (key == KEY_HOME) nv = 0;
        else if (key == KEY_END) nv = max_off;
        else return 0;
        if (nv != c->value) {
            c->value = nv;
            vui_push_event(index, c->id, VUI_CHANGE, nv, 0, 0);
            vui_invalidate(vui_target(index, c));
        }
        return 1;
    }

    if (c->type == VUI_TAB_CTRL) {
        if (key == KEY_LEFT || key == KEY_RIGHT) {
            int nid = vui_focus_step(index, key == KEY_RIGHT ? 1 : -1, VUI_TAB_CTRL);
            if (nid) vui_push_event(index, nid, VUI_CLICK, 0, 0, 0);
            return nid != 0;
        }
        if (key == KEY_ENTER || key == ' ') {
            vui_push_event(index, c->id, VUI_CLICK, c->value, 0, 0);
            vui_invalidate(vui_target(index, c));
            return 1;
        }
        return 0;
    }

    if (c->type == VUI_LIST_CTRL) {
        if (key == KEY_UP || key == KEY_DOWN) {
            int nid = vui_focus_step(index, key == KEY_DOWN ? 1 : -1, VUI_LIST_CTRL);
            if (nid) vui_push_event(index, nid, VUI_CHANGE, nid, 0, 0);
            return nid != 0;
        }
        if (key == KEY_HOME || key == KEY_END) {
            int target = 0;
            for (int i = 0; i < vui_pool_count; i++) {
                const VuiControl *item = &vui_pool[i];
                if (item->owner == (u8)index && !item->disabled &&
                    item->type == VUI_LIST_CTRL) {
                    if (key == KEY_HOME) { target = item->id; break; }
                    target = item->id;
                }
            }
            if (target) {
                vui_focus(index, target);
                vui_push_event(index, target, VUI_CHANGE, target, 0, 0);
                return 1;
            }
            return 0;
        }
        if (key == KEY_ENTER || key == ' ') {
            vui_push_event(index, c->id, VUI_CLICK, c->value, 0, 0);
            vui_invalidate(vui_target(index, c));
            return 1;
        }
        return 0;
    }

    return 0;
}
