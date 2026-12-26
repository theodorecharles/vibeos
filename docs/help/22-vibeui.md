# VibeUI and native apps

VibeUI is VibeOS's shared immediate-mode user interface framework. It provides unified layout, clipping, theming, keyboard focus and pointer handling for desktop windows and exposes a matching widget and pixel-blit API to isolated Ring-3 x86-64 applications running inside Terminal.

## How VibeUI works

In the kernel, VibeUI organizes every window's controls around screen rectangles (`VuiRect`), linear splitters (`vui_row`, `vui_column`, `vui_take`, `vui_flex`) and a nested clip stack.

- **Window-relative targets**: Interactive controls register hit boxes relative to their window origin so cached GPU textures can move without displacing click targets.
- **Logical vs. paint clipping**: Paint clipping intersects damage rectangles for fast partial redraws, while logical clipping preserves full keyboard focus across controls outside the dirty region.
- **Shared roles and themes**: Controls draw from ten semantic roles (background, surface, text, muted, accent, on-accent, border, danger, success and highlight) across Light, Dark and High Contrast themes.
- **Custom surfaces preserved**: Built-in apps such as Files, Settings, System, Studio, Help and Quick settings share VibeUI chrome and widgets, while Browser, Editor text views, DOOM and native canvases retain their dedicated rendering surfaces.

## Keyboard navigation and accessibility

VibeUI panels work equally well with a keyboard or pointer:

- **Tab** and **Shift+Tab** move focus forward and backward across enabled buttons, checkboxes and sliders.
- **Space** or **Enter** activates the focused button or toggles a focused checkbox.
- **Left** and **Right** adjust a focused slider. Clicking or dragging along a slider track sets its value directly.
- **Mouse wheel** scrolls tall VibeUI panels.
- **Esc** or **Ctrl+C** stops a running native VibeUI or canvas program and returns to Terminal.

Enabling **High Contrast** in Settings (Access tab) or with `a11y contrast on` switches VibeUI to its high-contrast palette (pure black and white surfaces with vivid yellow focus and accent highlights) across desktop windows, Studio apps and native VibeUI panels. It combines cleanly with Large Cursor, Bold Text, Sticky Keys and the **Ctrl+Alt+M** 2x screen loupe. See [Accessibility and 2x Loupe](20-studio-apps.md#accessibility-and-2x-loupe).

## Native Ring-3 opcodes (10 through 18)

Isolated x86-64 ELF64 programs invoke VibeUI and canvas services through syscall `9` (`VIBE_CANVAS`) using `int $0x80` with the opcode in `RDI` and arguments in `RSI`, `RDX` and `RCX`.

- Opcodes `0` through `9` manage the 640x360 vector canvas (`OPEN`, `COLOR`, `RECT`, `CIRCLE`, `TEXT`, `SHOW`, `KEY`, `CLICK`, `MOUSE_X`, `MOUSE_Y`), limited to 512 shape or text commands per frame.
- `10` `VIBE_UI_BEGIN` (`0, 0, title`): starts a VibeUI panel frame with a title and single-column layout, opening the canvas automatically.
- `11` `VIBE_UI_LABEL` (`0, 0, label`): adds a text caption (up to 80 printable ASCII bytes).
- `12` `VIBE_UI_BUTTON` (`0, 0, label`): renders a button and returns `1` on the frame it is activated.
- `13` `VIBE_UI_CHECK` (`checked, 0, label`): renders a checkbox and returns the updated state (`0` or `1`).
- `14` `VIBE_UI_SLIDER` (`value, 0, label`): renders a slider and returns the updated value in `0..100`.
- `15` `VIBE_UI_PROGRESS` (`value, 0, 0`): draws a progress bar from `0` to `100`.
- `16` `VIBE_UI_ROW` (`columns, 0, 0`): arranges following controls in `1` to `4` columns until changed.
- `17` `VIBE_UI_END` (`0, 0, 0`): presents the completed VibeUI frame.
- `18` `VIBE_CANVAS_BLIT` (`x | (y << 16)`, `w | (h << 16)`, `pixels`): copies a Ring-3 array of `w * h` packed 24-bit `0x00RRGGBB` 32-bit pixels directly into the 640x360 canvas backbuffer before `VIBE_CANVAS_SHOW`.

> The kernel validates every `VIBE_CANVAS_BLIT` rectangle (`1..640` by `1..360`, inside canvas bounds) and verifies Ring-3 read permissions across all `w * h * 4` bytes, returning `-VIBE_EINVAL` or `-VIBE_EFAULT` on bad arguments.

## Build a VibeUI app in C with cc

The in-guest [VibeCC compiler](14-tools.md#build-a-panel-with-vibeui) provides built-in `ui_*` calls (and `vibe_ui_*` aliases) with no header required. Store widget values in local variables and sleep briefly between frames.

```
int main(void) {
    int gain = 60;
    int boost = 0;
    while (1) {
        if (ui_begin("Tone Control") < 0) return 1;
        ui_label("Use Tab, Arrows, Space or click.");
        gain = ui_slider("Gain", gain);
        boost = ui_check("Boost +20", boost);
        int level = gain + (boost ? 20 : 0);
        if (level > 100) level = 100;
        ui_progress(level);
        ui_row(2);
        if (ui_button("Reset")) {
            gain = 50;
            boost = 0;
        }
        int quit = ui_button("Quit");
        ui_end();
        if (quit) break;
        vibe_sleep(16);
    }
    return 0;
}
```

Save as `/home/user/tone.c` in Editor, then compile and launch from Terminal:

```
cc /home/user/tone.c /home/user/tone
run /home/user/tone
```

In C, panel calls return raw integer results, with negative values signaling an error or closed window.

## Build a VibeUI app in Vibe 0.1

The in-guest [Vibe compiler](19-vibe.md) exposes the same widgets with static types: `ui_button` and `ui_check` return `bool`, `ui_slider` returns `i32`, and layout/display calls return unit `()`.

```
fn main() {
    let mut speed = 40;
    let mut active = true;
    loop {
        ui_begin("Motor Panel");
        ui_label("Adjust speed or pause.");
        active = ui_check("Running", active);
        speed = ui_slider("Speed", speed);
        if active {
            ui_progress(speed);
        } else {
            ui_progress(0);
        }
        ui_row(2);
        if ui_button("Half") {
            speed = 50;
        }
        let close = ui_button("Close");
        ui_end();
        if close { break; }
        sleep(16);
    }
}
```

Check, run in memory, or save a native executable:

```
vibe check /home/user/motor.vibe
vibe run /home/user/motor.vibe
vibe build /home/user/motor.vibe
```

## Full-framebuffer ELF64 apps with vibe.h

For larger C or C++ applications compiled on the host into `/bin` on AppFS (such as the [ArtCraft Creative Suite](21-artcraft.md)), include `user/vibe.h`. Combine `vibe_alloc` for a 640x360 pixel buffer with `vibe_canvas_blit` and `vibe_show` for smooth 32-bit software rendering beyond the 512-command vector limit.

```
#include "vibe.h"

int main(void) {
    unsigned *fb = (unsigned *)vibe_alloc(640u * 360u * 4u);
    if (!fb || vibe_canvas() < 0) return 1;
    for (unsigned y = 0; y < 360; ++y)
        for (unsigned x = 0; x < 640; ++x)
            fb[y * 640 + x] = ((x * 255 / 640) << 16) | ((y * 255 / 360) << 8) | 0x40;
    while (vibe_key() != 'q') {
        vibe_canvas_blit(0, 0, 640, 360, fb);
        vibe_show();
        vibe_sleep(16);
    }
    return 0;
}
```

- **Isolation and budgets**: Ring-3 programs run with separate page tables, W^X memory protection and validated syscalls. Visible canvas apps automatically renew their CPU and syscall budgets every 10 seconds while active.
- **File I/O**: Use `vibe_read_file` or `vibe_pread_file` to read VibeFS, AppFS and `/proc/*` files. `vibe_save_file` creates new files under `/home/user` (up to 64 KiB per VibeFS file) and never silently overwrites an existing file.
