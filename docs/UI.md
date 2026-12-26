# VibeUI Architecture and Developer Guide

VibeUI is VibeOS's immediate-mode user interface framework. It unifies theme tokens, accessibility contrast, box layout, dual-plane clipping, input capture, keyboard focus, smooth wheel scrolling, and desktop window dispatch inside the 32-bit i386 kernel, while exposing a matching widget protocol (`VIBE_UI_BEGIN`..`VIBE_UI_END`, opcodes `10`–`17`) and full-speed true-color pixel blitting (`VIBE_CANVAS_BLIT`, opcode `18`) to isolated 64-bit Ring-3 ELF64 applications running inside Terminal.

For the concise offline guest guide, see [`docs/help/22-vibeui.md`](help/22-vibeui.md). For in-guest compilers, see [VibeCC](VIBECC.md) and [Vibe 0.1](VIBE.md). For the 19-binary creative suite built on `VIBE_CANVAS_BLIT`, see [ArtCraft Creative Suite](ARTCRAFT.md).

## Module architecture

VibeUI separates core state, widget rendering, window-client dispatch, scrolling, and Ring-3 native presentation into compact freestanding modules with minimal kernel BSS:

| Module | Role | Static BSS footprint |
| --- | --- | --- |
| [`kernel/ui/core.inc`](../kernel/ui/core.inc) | Geometry (`VuiRect`, `VuiLayout`, `VuiScroll`), 13-role theme & a11y tokens, dual paint/logical clip stack, shared control pool (`VUI_POOL_MAX = 160`), event ring (`VUI_EVENT_POOL = 16`), pointer/drag capture, and keyboard navigation. | Bounded pool + `vui_states[MAX_WINDOWS]` |
| [`kernel/ui/widgets.inc`](../kernel/ui/widgets.inc) | Immediate-mode desktop widgets (panels, cards, headers, badges, labels, buttons, toggles, checkboxes, sliders, progress bars, tabs, list rows, scrollbars, single-line text inputs, toast cards, and 18 built-in 9×9 pixel icons). | **0 bytes** (all state in caller or `core.inc`) |
| [`kernel/ui/clients.inc`](../kernel/ui/clients.inc) | `.rodata` descriptor table (`vibe_ui_clients[8]`) unifying draw, click, key, hover, drag, scroll, close-guard, and overlay-rect dispatch across all 8 desktop apps. | **4 bytes** (`vibe_ui_post_draw_hook`) |
| [`kernel/ui/native.inc`](../kernel/ui/native.inc) | Ring-3 native ELF64 VibeUI widget runtime for `VIBE_CANVAS` opcodes `10`–`17`, rendering rounded controls, focus rings, and a vertical scrollbar directly into the 640×360 canvas page. Supports host unit tests via `VIBE_UI_HOST_TEST`. | `<= 16 KiB` (`_Static_assert` enforced) |
| [`kernel/scroll.inc`](../kernel/scroll.inc) | 160 ms constant-deceleration mouse-wheel integrator shared across desktop windows and synchronized with 60/120 Hz frame pacing. | Single `wheel_motion` struct |
| [`kernel/x64/abi.h`](../kernel/x64/abi.h), [`syscall.c`](../kernel/x64/syscall.c), [`canvas.inc`](../kernel/x64/canvas.inc) | Ring-3 `int $0x80` syscall `VIBE_CANVAS` (`9`) validation, vector primitives (`0`–`9`), VibeUI dispatch (`10`–`17`), and direct RGB blitting (`18`, `VIBE_CANVAS_BLIT`). | Fixed 2 × 1 MiB physical canvas pages (`0x07C00000`–`0x07DFFFFF`) |

## Core tokens, themes, and accessibility contrast

[`kernel/ui/core.inc`](../kernel/ui/core.inc) defines three palettes—`VUI_LIGHT` (`0`), `VUI_DARK` (`1`), and `VUI_CONTRAST` (`2`)—switched per frame or subtree via `vui_theme(palette)` (automatically restored by `vui_end()`). Whenever system-wide high contrast is active (`a11y_high_contrast` in [`kernel/a11y.inc`](../kernel/a11y.inc), persisted in `/etc/a11y.cfg` and toggled via Settings → Access or `a11y contrast on`), `vui_effective_theme()` forces `VUI_CONTRAST` across all VibeUI widgets.

| Role enum | `VUI_LIGHT` | `VUI_DARK` | `VUI_CONTRAST` | Usage |
| --- | --- | --- | --- | --- |
| `VUI_BG` | `#F3F6F7` | `#101C30` | `#000000` | Window or panel backdrop |
| `VUI_SURFACE` | `#FFFFFF` | `#202F49` | `#000000` | Cards, inputs, buttons, list rows |
| `VUI_TEXT` | `#142A3A` | `#F4F8FF` | `#FFFFFF` | Primary text (21:1 in contrast mode) |
| `VUI_MUTED` | `#506172` | `#B7C9DF` | `#E5E5E5` | Captions, placeholders, disabled text |
| `VUI_ACCENT` | `accent_color()` | `accent_color()` | `#FFFF00` | Active tabs, primary actions, slider fills |
| `VUI_ON_ACCENT` | `#FFFFFF` | `#FFFFFF` | `#000000` | Foreground drawn over `VUI_ACCENT` |
| `VUI_BORDER` | `#B6C6D4` | `#526884` | `#FFFFFF` | Control outlines and dividers |
| `VUI_DANGER` | `#AF3240` | `#FF8997` | `#FF9999` | Destructive actions and errors |
| `VUI_SUCCESS` | `#176C48` | `#7FE2B4` | `#7AFFB7` | Positive status badges and meters |
| `VUI_HIGHLIGHT` | `#DDEBF8` | `#354C6D` | `#004780` | Hover backgrounds and flat selection |
| `VUI_WARNING` | `#B87412` | `#FFCE5C` | `#FFEE44` | Warning badges, meters, and toasts |
| `VUI_SURFACE_ALT` | `#E8EEF1` | `#17243B` | `#141414` | Striped rows, tracks, header strips |
| `VUI_FOCUS_RING` | `accent_color()` | `ui_shade(accent, +64)` | `#FFFF00` | Keyboard focus indicator |

Accessibility contracts enforced by `core.inc` and `widgets.inc`:

- **Dynamic ink contrast**: `vui_text_on(bg)` computes `(3R + 6G + B) / 10` and picks legible light or dark foreground ink (threshold `120` in `VUI_CONTRAST`, `150` otherwise).
- **High-contrast borders & solid surfaces**: Under `vui_high_contrast()`, `VUI_GLASS` panels and buttons fall back to solid black/white surfaces with double borders (`vui_draw_focus_ring` draws a 2 px yellow ring).
- **Bold text & reduced motion**: `vui_bold_active(flags)` honors both `VUI_BOLD` and `a11y_bold_text`. `vui_input_box()` keeps the text caret steady instead of blinking when `a11y_reduced_motion` is enabled.
- **Sticky keys**: `vui_key()` checks `keyboard_shift || a11y_sticky_shift` for `Shift+Tab` and coarse slider steps.

## Kernel immediate-mode core and widgets

### Frame lifecycle, layout, and dual clipping (`kernel/ui/core.inc`)

1. **Begin / end frame**: Call `VuiRect body = vui_begin(w);` at the start of window painting and `vui_end();` at the end. `vui_begin()` identifies the window slot in `windows[0..MAX_WINDOWS-1]`, clears that window's entries in `vui_pool`, saves the clip and theme, and clips to `vui_client(w)` (`x + 2`, `y + TITLEBAR_H`, `w - 4`, `h - TITLEBAR_H - 2`). `vui_end()` drops focus/hover/capture for any control that vanished or became disabled, then restores clip and palette. Call `vui_reset(index)` when closing or resetting a window.
2. **Dual paint vs. logical clipping**: `vui_clip(r)` / `vui_unclip()` (up to `VUI_DEPTH = 12`) maintain separate `paint` and `logical` rectangles. `paint` intersects compositor damage bounds (`clip_x..clip_right`, `clip_y..clip_bottom`) so partial redraws stay fast; `logical` intersects only client and scroll viewport bounds so controls outside a dirty tile remain registered for keyboard focus and hit testing.
3. **Window-relative hit geometry**: `vui_register_ex()` stores each control's hit box `(x, y, w, h)` and slider/scrollbar track `(track_x, track_w)` **relative to `(windows[owner].x, windows[owner].y)`**. When VirGL or SVGA translates a cached window texture during drags, `vui_target(index, c)` resolves accurate screen coordinates without repainting.
4. **Shared control pool**: Up to `VUI_CONTROLS = 64` controls per window share `vui_pool[VUI_POOL_MAX]` (`160` total across `MAX_WINDOWS = 8`), evicting hidden or inactive windows on pressure. Duplicate IDs or overflow return `flags | VUI_DISABLED`.
5. **Box layout**: Build rows and columns with `vui_row(r, gap)`, `vui_column(r, gap)`, `vui_take(&l, px)` (or `VUI_FILL = -1`), `vui_take_end(&l, px)`, `vui_flex(&l, remaining_cells)` (count down to `1` so the last cell absorbs integer rounding), `vui_split()`, `vui_inset()`, `vui_pad()`, `vui_offset()`, and `vui_center_rect()`.
6. **Event queue**: Pointer and keyboard handlers push `VuiEvent { id, type, value, x, y }` (`VUI_CLICK = 1`, `VUI_CHANGE = 2`, `VUI_SUBMIT = 3`, `VUI_KEY_EVENT = 4`) into `vui_evq[VUI_EVENT_POOL]` (`16` entries; consecutive `VUI_CHANGE` updates for a dragged slider/scrollbar coalesce). Widgets consume their events via `vui_consume_event()`; callers can also inspect `vui_pending()`, `vui_peek()`, and `vui_poll()`.

### Widget catalog (`kernel/ui/widgets.inc`)

All widget helpers are `static` (`VUI_API`) with **0 bytes of static BSS**. Common visual/behavior flags include `VUI_ACTIVE`, `VUI_HOVER`, `VUI_DISABLED`, `VUI_FOCUS`, `VUI_PRESSED`, `VUI_CENTER`, `VUI_RIGHT`, `VUI_FLAT`, `VUI_GLASS`, `VUI_PRIMARY`, `VUI_DESTRUCTIVE`, `VUI_BOLD`, `VUI_STRIPED`, `VUI_READONLY`, `VUI_SHOW_VALUE`, `VUI_HORIZONTAL_BAR`, `VUI_TONE_SUCCESS`, `VUI_TONE_WARN`, and `VUI_INPUT_SEARCH`.

| Category | Function signature | Behavior / Return |
| --- | --- | --- |
| Containers & chrome | `vui_panel(r, flags)` / `vui_panel_tinted(r, bg, border, flags)` | Opaque or translucent (`VUI_GLASS`) framed panel |
| | `vui_card(r, title, flags)` | Framed card with optional bold title & divider; returns inner `VuiRect` |
| | `vui_header(r, title, subtitle, flags)` | Accent-striped section header with optional right-aligned subtitle |
| | `vui_separator(r, flags)` | Horizontal (`w >= h`) or vertical 1 px divider |
| | `vui_badge(r, text, role, flags)` | Semantic pill badge (auto-width if `r.w == 0`); returns drawn width |
| | `vui_label(r, text, flags)` / `vui_label_role(r, text, role, flags)` | Clipped text with `..` ellipsis truncation (`vui_draw_text_fit`) |
| | `vui_icon(r, icon, color)` | Draws one of 18 built-in 9×9 glyphs (`VUI_ICON_CLOSE`..`VUI_ICON_ALERT`) |
| | `vui_progress(r, value, max, label, flags)` | Progress meter with semantic tone flags and optional `%` via `VUI_SHOW_VALUE` |
| | `vui_toast_card(r, title, body, role, flags)` / `vui_toast_card_dismissible(id, ...)` | 2-line wrapped notification card with accent stripe & optional close button (`1` on dismiss) |
| Actions | `vui_button(id, r, label, flags)` / `vui_icon_button(id, r, icon, label, flags)` | Registers `VUI_ACTION`; returns `1` on click or `Enter`/`Space` |
| Switches | `vui_toggle(id, r, label, *on, flags)` / `vui_checkbox(id, r, label, *checked, flags)` | Registers `VUI_SWITCH`; mutates state and returns `1` on change |
| Ranges | `vui_slider(id, r, label, *value, min, max, flags)` | Registers `VUI_RANGE` (stacked if `r.h >= 30`, inline otherwise); click, drag capture, arrows; returns `1` on change |
| Navigation | `vui_tab(id, r, label, selected, flags)` / `vui_tab_bar(id_base, r, labels, count, *active, flags)` | Registers `VUI_TAB_CTRL`; `Left`/`Right` step tabs; returns `1` on selection |
| | `vui_list_row(id, r, primary, secondary, icon, selected, flags)` | Registers `VUI_LIST_CTRL`; `VUI_STRIPED`, `VUI_FLAT`; returns `1` on click |
| Scrolling | `vui_scrollbar(id, r, total, visible, *offset, flags)` / `vui_scrollbar_metrics(id, r, *sc, flags)` | Registers `VUI_SCROLL_CTRL` (vertical or `VUI_HORIZONTAL_BAR`); thumb drag & track page jump; returns `1` on change |
| Text input | `vui_input_box(id, r, buf, cap, placeholder, *cursor, flags)` | Registers `VUI_INPUT_CTRL`; click caret placement, horizontal scroll, `Ctrl+A`/`E`/`U`/`K`, `VUI_INPUT_SEARCH`; returns `VUI_INPUT_NONE`, `VUI_INPUT_CHANGED`, or `VUI_INPUT_SUBMIT` |

## Desktop window-client registry (`kernel/ui/clients.inc`)

[`kernel/ui/clients.inc`](../kernel/ui/clients.inc) replaces scattered `switch (w->app)` branches with a single `.rodata` descriptor table `vibe_ui_clients[VIBE_UI_CLIENT_COUNT]` (`_Static_assert` verified to equal `MAX_WINDOWS == 8`), providing `O(1)` lookup via `vibe_ui_client_for_app()` and `vibe_ui_client_for_window()`.

Each `struct VibeUiClient` defines capability flags (`VIBE_UI_CLIENT_GLASS_BODY`, `CUSTOM_CANVAS`, `HAS_OVERLAY`, `PARTIAL_TYPE`, `RAW_SCANCODES`, `STUDIO_HOST`) and hooks (`draw`, `click`, `key`, `scroll_units`, `scroll`, `drag`, `release`, `hover`, `wheel_immediate`, `can_close`, `on_close`, `overlay_rect`):

| Window `app` | Flags | Integration notes |
| --- | --- | --- |
| `APP_TERMINAL` | `GLASS_BODY \| CUSTOM_CANVAS \| PARTIAL_TYPE` | Switches automatically between shell text and live 640×360 canvas/VibeUI (`canvas.visible`); closing sets `canvas.stop = 1`. |
| `APP_FILES` | `OPAQUE \| HAS_OVERLAY` | File browser, image/text/hex preview, modal dialogs (`FILES_PROPS` and action prompts). |
| `APP_EDITOR` | `CUSTOM_CANVAS \| HAS_OVERLAY \| PARTIAL_TYPE` | Custom text surface + `editor_extra` overlays; `can_close` guards unsaved changes; `drag` updates text selection. |
| `APP_SETTINGS` | `OPAQUE` | 3-tab Settings (`General`, `Access`, `Storage`) via `settings_extra`; `on_close` stops media preview. |
| `APP_SYSTEM` | `OPAQUE` | Multi-tab Overview, Windows, Events, Jobs, Monitor, and Diagnostics views. |
| `APP_ABOUT` | `OPAQUE \| STUDIO_HOST` | Full-bleed Help (`STUDIO_ABOUT`) plus 8-tab Studio host (`Calc`, `Cal`, `Draw`, `Clock`, `Tasks`, `Utils`, `Find`, `Help`) via [`kernel/studio.inc`](../kernel/studio.inc) aliases `draw_studio_or_help`, `studio_or_help_click`, `studio_or_help_key`, plus Draw drag/release. |
| `APP_BROWSER` | `CUSTOM_CANVAS` | Preserves LibWeb display-list / classic reader viewport; hooks `chrome_hover` and immediate `chrome_wheel`. |
| `APP_DOOM` | `CUSTOM_CANVAS \| RAW_SCANCODES` | Windowed/fullscreen DOOM renderer; `can_close` routes to `doom_request_quit()`. |

Shared dispatch helpers include `vibe_ui_client_draw_surface()`, `vibe_ui_draw_window_client()`, `vibe_ui_set_overlay_hook()`, `vibe_ui_client_click()`, `vibe_ui_client_key()`, `vibe_ui_client_scroll_units()`, `vibe_ui_client_scroll()`, `vibe_ui_client_wheel_immediate()`, `vibe_ui_client_can_close()`, `vibe_ui_client_on_close()`, and `vibe_ui_client_overlay_rect()`.

## Smooth scroll integration (`kernel/scroll.inc`)

[`kernel/scroll.inc`](../kernel/scroll.inc) provides pointer-hover wheel scrolling without stealing keyboard focus (`active_window` does not change):

- **Discrete vs. momentum**: `mouse_scroll(steps)` dispatches immediate discrete actions first (system tray volume via `tray_scroll` and Browser chrome popups via `chrome_wheel`), then feeds remaining impulses into `scroll_impulse(index, steps, now)`.
- **Quadratic ease-out**: Over `SCROLL_MS = 160` ms (capped at `SCROLL_LIMIT = 256 * 3 * PAINT_STEP`), `scroll_tick(now)` computes `left = distance * t * t / (SCROLL_MS * SCROLL_MS)` (`t = SCROLL_MS - elapsed`) and applies `delta = remaining - left`. Subtracting successive integer remainders prevents rounding drift at both 60 Hz and 120 Hz pacing (verified by [`tests/scroll-check.c`](../tests/scroll-check.c)).
- **Per-app units**: Text views advance `3` rows per notch (Browser rich painter advances `3 * PAINT_STEP` pixels; Help delegates to `help_scroll_units()`); list views (`Settings`, `System`, and Studio `Tasks`/`Search`/`Calendar`) advance `1` item per notch.
- **Automatic cancellation**: `scroll_target_valid()` cancels unspent motion immediately whenever `active_window`, `current_workspace`, hovered window, `scroll_units`, active Browser tab, or modal desktop state changes.
- **VibeUI scrollbar metrics**: `VuiScroll { total, visible, offset, step }` and helpers (`vui_scroll_max`, `vui_scroll_clamp`, `vui_scroll_thumb`, `vui_scroll_offset_from_pos`, `vui_scroll_apply_wheel`, `vui_scroll_ensure_visible`) in `core.inc` share the same 3-unit default notch contract with `vui_scrollbar()` in `widgets.inc` and `canvas_ui_scroll()` in `native.inc`.

## Ring-3 native ELF64 VibeUI protocol and `VIBE_CANVAS_BLIT`

Isolated x86-64 applications invoke canvas and VibeUI services via `int $0x80` with `RAX = VIBE_CANVAS` (`9`), `RDI = opcode`, and arguments in `RSI`, `RDX`, and `RCX` ([`kernel/x64/abi.h`](../kernel/x64/abi.h)). Only Terminal's service table ([`kernel/x64/services.inc`](../kernel/x64/services.inc)) exposes `canvas`; Browser's LibWeb worker always receives `-VIBE_ENOSYS`.

### Complete `VIBE_CANVAS` opcode table (`0`–`18`)

| Opcode | Constant | `RSI` (`a`) | `RDX` (`b`) | `RCX` (`c`) | Return value / Behavior |
| ---: | --- | --- | --- | --- | --- |
| `0` | `VIBE_CANVAS_OPEN` | `0` | `0` | `0` | Opens 640×360 canvas (`0` or `-VIBE_EINVAL` / `-VIBE_ENOMEM`) |
| `1` | `VIBE_CANVAS_COLOR` | `0x00RRGGBB` | `0` | `0` | Sets current RGB ink (`> 0xFFFFFF` → `-VIBE_EINVAL`) |
| `2` | `VIBE_CANVAS_RECT` | `x` (`u16`) | `y` (`u16`) | `w \| (h << 16)` | Filled rectangle (counts toward 512 draws/frame) |
| `3` | `VIBE_CANVAS_CIRCLE` | `x` (`u16`) | `y` (`u16`) | `radius` (`u16`) | Filled circle (counts toward 512 draws/frame) |
| `4` | `VIBE_CANVAS_TEXT` | `x` (`u16`) | `y` (`u16`) | `const char *` | Printable ASCII `<= 80` bytes (counts toward 512 draws/frame) |
| `5` | `VIBE_CANVAS_SHOW` | `0` | `0` | `0` | Presents frame, flips canvas page, resets draws to `0`, clears next page |
| `6` | `VIBE_CANVAS_KEY` | `0` | `0` | `0` | Pops one ASCII byte from 32-entry key queue, or `0` |
| `7` | `VIBE_CANVAS_CLICK` | `0` | `0` | `0` | Pops one press from 16-entry click queue (`1`) or `0` |
| `8` | `VIBE_CANVAS_MOUSE_X` | `0` | `0` | `0` | Latched logical X (`0..639`) from last `VIBE_CANVAS_CLICK` |
| `9` | `VIBE_CANVAS_MOUSE_Y` | `0` | `0` | `0` | Latched logical Y (`0..359`) from last `VIBE_CANVAS_CLICK` |
| `10` | `VIBE_UI_BEGIN` | flags / cols | `0` | `title` | Starts VibeUI frame (auto-opens canvas if needed); `0` or negative error |
| `11` | `VIBE_UI_LABEL` | style (`0..3`) | `0` | `label` | Renders text line (`0`, `-VIBE_ENOSPC` past 256 widgets) |
| `12` | `VIBE_UI_BUTTON` | `0` | `0` | `label` | Renders button; returns `1` on frame activated, `0` otherwise, or `< 0` |
| `13` | `VIBE_UI_CHECK` | `checked` (`i32`) | `0` | `label` | Renders checkbox; returns updated `0` or `1`, or `< 0` |
| `14` | `VIBE_UI_SLIDER` | `value` (`i32`) | `0` | `label` | Renders slider; returns updated value clamped to `0..100`, or `< 0` |
| `15` | `VIBE_UI_PROGRESS` | `value` (`i32`) | `0` | `0` | Renders progress bar (`0..100`) with percentage readout |
| `16` | `VIBE_UI_ROW` | `columns` (`1..4`) | `0` | `0` | Finishes current row and switches layout to `1..4` columns |
| `17` | `VIBE_UI_END` | `0` | `0` | `0` | Draws focus ring & scrollbar, flips canvas page, clears latches |
| `18` | `VIBE_CANVAS_BLIT` | `x \| (y << 16)` | `w \| (h << 16)` | `const u32 *pixels` | Copies `w × h` packed `0x00RRGGBB` pixels into canvas backbuffer |

### Native VibeUI runtime details (`kernel/ui/native.inc`)

- **Canvas geometry**: Fixed 38 px accent-bordered header (`VIBE_UI_HEADER_H = 38`) above a 322 px scrollable viewport (`VIBE_UI_VIEW_H = 322`). The 600 px content area (`x = 20..620`) divides evenly across `1`, `2`, `3`, or `4` columns with 12 px horizontal gaps (`600`, `294`, `192`, `141` px cells) and 10 px vertical row gaps. When content height exceeds 322 px, an interactive 8 px vertical scrollbar appears at `x = 628`.
- **Widget heights & limits**: Labels `22` px (`26` px for headings), buttons `34` px, checkboxes `34` px, sliders `46` px, progress bars `30` px. Limits: `VIBE_UI_MAX_CONTROLS = 96` interactive controls, `VIBE_UI_MAX_WIDGETS = 256` total widgets per frame, `VIBE_CANVAS_TEXT_MAX = 80` printable ASCII bytes per title/label.
- **Optional styling flags**: `VIBE_UI_BEGIN` accepts optional `a` bits (`0..2`: initial column count `1..4`; `VIBE_UI_FLAG_LIGHT = 0x10`; `VIBE_UI_FLAG_CONTRAST = 0x20`; default matches `VUI_DARK`). `VIBE_UI_LABEL` accepts optional `a` styles (`VIBE_UI_LABEL_BODY = 0`, `HEADING = 1`, `MUTED = 2`, `ACCENT = 3`). Standard [`user/vibe.h`](../user/vibe.h) helpers pass `0` for defaults.
- **Syscall validation ([`kernel/x64/syscall.c`](../kernel/x64/syscall.c))**: Strings are copied page-by-page across Ring-3 mappings (`-VIBE_EFAULT` on unmapped pages, `-VIBE_ENAMETOOLONG` over 80 bytes, `-VIBE_EINVAL` on non-printable bytes outside `0x20..0x7E`). Scalar inputs for opcodes `13`–`16` must fit in 32 bits (`RSI <= 0xFFFFFFFF`).
- **C vs. Vibe 0.1 return values**: In C (`user/vibe.h` and VibeCC `ui_*`), panel syscalls return the raw signed result so callers can detect `< 0` errors or cancellation. In Vibe 0.1 (`user/cc.c` under `VIBE_LANG`), `ui_button` and `ui_check` return `bool` and `ui_slider` returns `i32` with negative results clamped to `0` (`cmovs`).
- **Rolling execution budget ([`kernel/x64/process.inc`](../kernel/x64/process.inc))**: Normal Terminal programs have 10 seconds of wall time (excluding sleep), 2,000 PIT ticks, and 100,000 syscalls. Once a canvas or VibeUI frame is visible (`canvas.visible`), the kernel renews its tick and syscall budgets every 10 seconds while open—sleep between frames (e.g., `vibe_sleep(16)`) to keep CPU usage low.

### `VIBE_CANVAS_BLIT` (opcode 18)

`VIBE_CANVAS_BLIT` enables full-frame or dirty-rectangle 24-bit RGB software rendering from Ring-3 without consuming the 512-command vector quota:

```c
static inline long vibe_canvas_blit(unsigned x, unsigned y, unsigned w, unsigned h,
                                    const unsigned *pixels);
```

Kernel enforcement in [`kernel/x64/syscall.c`](../kernel/x64/syscall.c) and [`kernel/x64/canvas.inc`](../kernel/x64/canvas.inc):

1. Upper 32 bits of `RSI` and `RDX` must be `0` (`-VIBE_EINVAL`).
2. `w >= 1`, `h >= 1`, `w <= 640`, `h <= 360`, `x <= 640 - w`, and `y <= 360 - h` (`-VIBE_EINVAL` otherwise).
3. `user_buffer(rcx, w * h * 4, X64_READ)` validates read permission across every page spanned by the pixel array (`-VIBE_EFAULT` if any byte is unmapped).
4. Each `u32` pixel is masked with `& 0x00FFFFFF` and copied scanline-by-scanline directly into `CANVAS_PAGE(canvas.page) + y * 640 + x`.
5. Call `vibe_show()` (`VIBE_CANVAS_SHOW`) after one or more blits to present the frame. `VIBE_CANVAS_BLIT` requires `vibe_canvas()` (`VIBE_CANVAS_OPEN`) to have been called first (`-VIBE_EINVAL` if inactive).

## Keyboard and mouse contracts

### Kernel desktop VibeUI (`core.inc` + `widgets.inc`)

| Input | Contract |
| --- | --- |
| Pointer move (`vui_mouse_move`) | While captured (`vui_captured >= 0`), drags `VUI_RANGE` / `VUI_SCROLL_CTRL` and emits coalesced `VUI_CHANGE` events; otherwise updates `hover` back-to-front (`vui_hit`) and invalidates changed control rects. |
| Pointer down (`vui_mouse_down`) | Sets `focus`, `hover`, `pressed`, and `vui_captured`. Sliders jump immediately to cursor; scrollbars begin thumb drag or page-jump by `visible`; text inputs emit `VUI_CLICK` for caret placement. |
| Pointer up (`vui_mouse_up`) | Releases capture; if released inside the pressed control, fires `VUI_CLICK` (`VUI_ACTION`, `VUI_TAB_CTRL`, `VUI_LIST_CTRL`) or toggles `VUI_SWITCH` (`VUI_CHANGE` + `VUI_CLICK`). |
| Mouse wheel (`vui_mouse_wheel`) | Targets hovered `VUI_SCROLL_CTRL` or `VUI_RANGE` (or falls back to the window's first enabled scrollbar). |
| `Tab` / `Shift+Tab` | Cycles focus forward/backward across enabled controls in registration order (`vui_focus_step`). |
| `Enter` / `Space` | Activates focused button, tab, list row, or toggles switch (`Enter` submits `VUI_INPUT_CTRL`). |
| Arrows / `Home` / `End` / `PgUp` / `PgDn` | Sliders step by `max(1, span / 20)` (4× with `Shift`), jump to min/max (`Home`/`End`), or page; tabs step with `Left`/`Right`; list rows step with `Up`/`Down`/`Home`/`End`; switches set off/on with `Left`/`Right`; inputs edit and move caret (`Ctrl+A`/`E`/`U`/`K`). |
| `Esc` | Cancels active pointer capture if held; otherwise returns `0` for window/desktop handling. |

### Ring-3 native VibeUI (`native.inc` + `canvas.inc`)

| Input | Contract |
| --- | --- |
| Left click / drag | Clicks activate buttons, toggle checkboxes, set/drag sliders, and click/drag the right-edge scrollbar inside the aspect-preserved viewport (`canvas_view`). |
| `Tab` / `Shift+Tab`, `Up` / `Down` | Moves focus across interactive controls (wrapping cleanly) and auto-scrolls the focused control into view (`vibe_ui_ensure_visible`). |
| `Enter` / `Space` | Activates the focused button or toggles the focused checkbox on the next frame. |
| `Left` / `Right`, `Home` / `End` | On a focused slider: adjusts by `5` (`1` with `Shift`) or jumps to `0` / `100`. On other controls: `Left`/`Right` step focus; `Home`/`End` jump to first/last control and top/bottom scroll. |
| `PgUp` / `PgDn` / Mouse wheel | Scrolls the viewport vertically when content exceeds `322` px (`canvas_ui_scroll`). |
| Other printable ASCII keys | Unhandled keys remain available to the application via `vibe_key()` / `key()` (for app shortcuts such as `q` to quit or `1`–`3` presets). |
| `Esc` or `Ctrl+C` | Sets `canvas.stop = 1`, cancels the Ring-3 process cleanly (`ELF64: cancelled`), and restores Terminal. |

## Examples

### 1. In-guest C panel (VibeCC)

A complete multi-row demo ships at [`user/samples/ui_demo.c`](../user/samples/ui_demo.c) (installed at `/share/ui_demo.c`; build with `cc /share/ui_demo.c /home/user/ui_demo` and run `run /home/user/ui_demo`). A minimal self-contained VibeCC panel needs no headers:

```c
int main(void) {
    int level = 40;
    int boost = 0;
    while (1) {
        if (ui_begin("Signal Meter") < 0) return 1;
        ui_label("Tab/Click controls, Left/Right sliders, Esc stops.");
        level = ui_slider("Output", level);
        boost = ui_check("Boost +20%", boost);
        int pct = level + boost * 20;
        if (pct > 100) pct = 100;
        ui_progress(pct);
        ui_row(2);
        if (ui_button("Reset")) {
            level = 40;
            boost = 0;
        }
        int quit = ui_button("Quit");
        if (ui_end() < 0 || quit) break;
        if (key() == 'q') break;
        vibe_sleep(16);
    }
    return 0;
}
```

### 2. In-guest Vibe 0.1 panel

A complete typed demo using `Buffer` presets ships at [`user/samples/ui_demo.vibe`](../user/samples/ui_demo.vibe) (`vibe run /share/ui_demo.vibe` or `vibe build /share/ui_demo.vibe /home/user/ui_demo`). A minimal panel:

```vibe
fn main() {
    let mut level = 40;
    let mut boost = false;
    loop {
        ui_begin("Signal Meter");
        ui_label("Tab/Click controls, Left/Right sliders, Q or Quit exits.");
        level = ui_slider("Output", level);
        boost = ui_check("Boost +20%", boost);
        let mut pct = level;
        if boost { pct += 20; }
        if pct > 100 { pct = 100; }
        ui_progress(pct);
        ui_row(2);
        if ui_button("Reset") {
            level = 40;
            boost = false;
        }
        let quit = ui_button("Quit");
        ui_end();
        if quit || key() == 'q' { break; }
        sleep(16);
    }
}
```

### 3. Freestanding ELF64 C framebuffer app using `VIBE_CANVAS_BLIT`

Host-compiled `/bin` executables include [`user/vibe.h`](../user/vibe.h) (or [`user/art_gfx.h`](../user/art_gfx.h) for the full 5×7 font, raster primitives, widgets, and BMP/WAV codecs):

```c
#include "vibe.h"

int main(void) {
    unsigned *fb = (unsigned *)vibe_alloc(640u * 360u * 4u);
    if (!fb || vibe_canvas() < 0) return 1;

    unsigned phase = 0;
    for (;;) {
        long ch = vibe_key();
        if (ch == 'q' || ch == 'Q') break;
        for (unsigned y = 0; y < 360; ++y) {
            for (unsigned x = 0; x < 640; ++x) {
                unsigned r = (x * 255u) / 640u;
                unsigned g = (y * 255u) / 360u;
                unsigned b = (phase + x + y) & 0xffu;
                fb[y * 640u + x] = (r << 16) | (g << 8) | b;
            }
        }
        if (vibe_canvas_blit(0, 0, 640, 360, fb) < 0) break;
        if (vibe_show() < 0) break;
        phase = (phase + 4u) & 0xffu;
        vibe_sleep(16);
    }
    return 0;
}
```

## Verification

- `make test-native`: Validates ELF64 userland binaries (`tests/test-elf64.c`) and runs the freestanding i386 syscall suite ([`tests/test-syscall.c`](../tests/test-syscall.c)) covering `VIBE_UI_BEGIN`..`VIBE_UI_END` text/scalar checks and `VIBE_CANVAS_BLIT` bounds/page-fault validation.
- `make test-unit`: Runs `test-native`, the freestanding scroll integrator check ([`tests/scroll-check.c`](../tests/scroll-check.c)), window-manager checks ([`tests/wm-check.c`](../tests/wm-check.c)), and VibeCC UI opcode tests ([`tests/test-vibecc.c`](../tests/test-vibecc.c)).
- `make test-canvas` & `make test-vibecc` & `make test-user`: Boot disposable QEMU snapshots to verify live 640×360 canvas rendering, pointer/keyboard interaction, exit, and `Esc` cancellation.
