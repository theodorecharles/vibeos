#!/usr/bin/env python3
"""Automated QEMU x86-64 verification suite for VibeUI.

Verifies both:
1. Desktop VibeUI windows (Help, Studio, Settings, Files, System Monitor)
   after booting through the normal login path.
2. Native ELF64 VibeUI opcodes (VIBE_UI_BEGIN..VIBE_UI_END) by compiling
   /share/ui_demo.c with `cc` and /share/ui_demo.vibe with `vibe` inside
   VibeOS, running the resulting ELF64 binaries on the 640x360 canvas,
   interacting via keyboard (Tab, Space, Right, Left, Enter, Esc) and
   pointer clicks, verifying non-blank frames + live visual updates +
   parsed exit summary state + clean Esc cancellation.

Never writes to the supplied disk image; always runs on a private
disposable copy.
"""

import argparse
import json
import os
from pathlib import Path
import re
import runpy
import secrets
import shutil
import sys
import tempfile
import time

_TEST_OS = runpy.run_path(str(Path(__file__).with_name("test-os.py")))
VM = _TEST_OS["VM"]
pointer = runpy.run_path(str(Path(__file__).with_name("test-desktop.py")))["pointer"]

# Must match kernel/kernel.c and kernel/x64/canvas.inc geometry constants.
TASKBAR_H = 38
TITLEBAR_H = 24
WM_TOP = 38
CANVAS_W = 640
CANVAS_H = 360

SUMMARY_RE = re.compile(
    r"ui_demo: done count=(\d+) level=(\d+) threshold=(\d+) "
    r"boost=(\d+) auto=(\d+) progress=(\d+)"
)


class VibeUIVM(VM):
    """VM helper with extended ASCII typing, ELF64 waits, and PPM verification."""

    EXTRA_SHIFTED = {
        "{": "bracket_left",
        "}": "bracket_right",
        "~": "grave_accent",
    }

    def text(self, value, enter=True):
        """Send printable ASCII text including {, }, ~, and newlines."""
        for part in re.split(r"([{}~\n])", value):
            if part == "\n":
                self.key("ret", .08, 15)
            elif part in self.EXTRA_SHIFTED:
                self.key("shift-" + self.EXTRA_SHIFTED[part], .035, 15)
            elif part:
                super().text(part, enter=False)
        if enter:
            self.key("ret", .2)

    def shell(self, line, expected=None, timeout=15):
        """Execute a Terminal command (within INPUT_MAX) and wait for output."""
        if len(line) >= 127:
            raise ValueError(f"Shell command exceeds INPUT_MAX (127): {line!r}")
        offset = len(self.log())
        self.text(line, enter=True)
        if expected is not None:
            checks = (expected,) if isinstance(expected, str) else tuple(expected)
            for needle in checks:
                self.wait_text(needle, seconds=timeout, start=offset)
        return self.log()[offset:]

    def native(self, command, expected=None, code=0, timeout=30):
        """Run a native ELF64 command and verify exit code and output."""
        start = len(self.log())
        self.shell(command)
        self.wait_text(f"ELF64: exit {code}\n", seconds=timeout, start=start)
        out = self.log()[start:]
        if expected is not None:
            checks = (expected,) if isinstance(expected, str) else tuple(expected)
            for needle in checks:
                if needle not in out:
                    raise AssertionError(
                        f"{command!r} missing {needle!r} in guest output:\n{out}"
                    )
        return out

    def capture(self, name):
        """Capture a P6 PPM screenshot and validate its dimensions and size."""
        path = self.screenshot(name)
        raw = path.read_bytes()
        parts = raw.split(b"\n", 3)
        if len(parts) != 4:
            raise AssertionError(f"Malformed PPM screenshot {path}")
        magic, dims, depth, pixels = parts
        width, height = map(int, dims.split())
        if magic != b"P6" or depth != b"255" or len(pixels) != width * height * 3:
            raise AssertionError(
                f"Invalid PPM frame {path}: magic={magic!r} dims={dims!r} "
                f"depth={depth!r} len={len(pixels)}"
            )
        return width, height, pixels, path

    def assert_no_fault(self, stage):
        """Abort immediately if the kernel or ELF64 runtime faulted."""
        log = self.log()
        for err in ("KERNEL FAULT", "ELF64: fault", "ELF64: timed out"):
            if err in log:
                raise AssertionError(f"{err} detected during {stage}:\n{log[-4000:]}")


def step(msg):
    print(f"[test-vibeui] {msg}", flush=True)


def crop_rect(pixels, width, x, y, w, h):
    """Extract raw RGB bytes for rectangle (x, y, w, h) from a P6 buffer."""
    row_stride = width * 3
    img_h = len(pixels) // row_stride if row_stride > 0 else 0
    x0 = max(0, x)
    y0 = max(0, y)
    x1 = min(width, x + w)
    y1 = min(img_h, y + h)
    if x1 <= x0 or y1 <= y0:
        return b""
    c0 = x0 * 3
    c1 = x1 * 3
    return b"".join(pixels[row * row_stride + c0:row * row_stride + c1]
                    for row in range(y0, y1))


def work_area(pixels, width, height):
    """Crop the desktop work area, excluding top bar clock and taskbar."""
    top = WM_TOP if height > WM_TOP + TASKBAR_H + 100 else 0
    bottom = height - TASKBAR_H if height > TASKBAR_H + top + 40 else height
    return crop_rect(pixels, width, 0, top, width, bottom - top)


def changed_pixels(a, b, stride=1):
    """Count differing RGB pixels between two equal-sized RGB buffers."""
    if len(a) != len(b):
        raise ValueError(f"Frame size mismatch: {len(a)} vs {len(b)}")
    if a == b:
        return 0
    step_bytes = 3 * max(1, stride)
    mv_a = memoryview(a)
    mv_b = memoryview(b)
    diff = 0
    for i in range(0, len(a), step_bytes):
        if mv_a[i:i + 3] != mv_b[i:i + 3]:
            diff += 1
    return diff * max(1, stride)


def verify_non_blank(rgb, label, min_colors=4, min_nonblack_ratio=0.10):
    """Verify an RGB region is actively rendered (not blank or flat)."""
    total_px = len(rgb) // 3
    if total_px == 0:
        raise AssertionError(f"{label}: empty frame region")
    sample_stride = max(1, total_px // 4096)
    colors = set()
    nonblack = 0
    sampled = 0
    step_bytes = sample_stride * 3
    for i in range(0, len(rgb) - 2, step_bytes):
        r, g, b = rgb[i], rgb[i + 1], rgb[i + 2]
        colors.add((r, g, b))
        if r + g + b > 18:
            nonblack += 1
        sampled += 1
    ratio = nonblack / sampled if sampled else 0.0
    if ratio < min_nonblack_ratio or len(colors) < min_colors:
        raise AssertionError(
            f"{label}: frame looks blank/flat (nonblack={ratio:.2%}, "
            f"distinct_colors={len(colors)})"
        )


def terminal_canvas_rect(screen_w, screen_h):
    """Compute exact Terminal canvas_view() rectangle matching wm_init()."""
    work_h = screen_h - TASKBAR_H - WM_TOP
    margin = 96 if screen_w >= 1000 else 24
    right_w = screen_w // 3
    term_w = screen_w - right_w - margin - 36
    term_h = work_h - (work_h // 4 if work_h >= 620 else 48)
    term_x = margin
    term_y = WM_TOP + 16

    # Replicate constrain_window() for windows[0] (min_w=220, min_h=130).
    bottom = screen_h - TASKBAR_H
    top = WM_TOP if bottom >= WM_TOP + 100 else 0
    term_w = max(220, min(screen_w, term_w))
    term_h = max(130, min(bottom - top, term_h))
    term_x = max(0, min(screen_w - term_w, term_x))
    term_y = max(top, min(bottom - term_h, term_y))

    # Replicate canvas_view() from kernel/x64/canvas.inc.
    avail_w = term_w - 20
    avail_h = term_h - TITLEBAR_H - 32
    cw = min(avail_w, CANVAS_W)
    if cw * CANVAS_H > avail_h * CANVAS_W:
        cw = avail_h * CANVAS_W // CANVAS_H
    ch = cw * CANVAS_H // CANVAS_W
    cx = term_x + 10 + (avail_w - cw) // 2
    cy = term_y + TITLEBAR_H + 6 + (avail_h - ch) // 2
    return cx, cy, cw, ch


def park_pointer(vm, width, height):
    """Move absolute pointer to the far bottom-right corner if supported."""
    if "absolute pointer" in vm.log().lower():
        pointer(vm, width - 2, height - 2, width, height)


def click_canvas(vm, canvas_rect, lx, ly, width, height):
    """Click logical 640x360 canvas coordinates (lx, ly) with left button."""
    cx, cy, cw, ch = canvas_rect
    sx = max(cx + 1, min(cx + cw - 2, cx + lx * cw // CANVAS_W))
    sy = max(cy + 1, min(cy + ch - 2, cy + ly * ch // CANVAS_H))
    pointer(vm, sx, sy, width, height, True)
    pointer(vm, sx, sy, width, height, False)
    park_pointer(vm, width, height)


def test_desktop_windows(vm, width, height, delay):
    """Verify desktop VibeUI windows render and respond cleanly."""
    step("1/3 Desktop VibeUI windows (Help, Studio, Settings, Files, System Monitor)")
    park_pointer(vm, width, height)

    w, h, base_px, _ = vm.capture("01-desktop")
    assert (w, h) == (width, height), ((w, h), (width, height))
    base_work = work_area(base_px, width, height)
    verify_non_blank(base_work, "01-desktop", min_colors=12, min_nonblack_ratio=0.25)

    # 1. Help (APP_ABOUT in Help mode).
    help_start = len(vm.log())
    vm.shell("helpapp")
    vm.wait_text("Help: loaded ", seconds=15, start=help_start)
    time.sleep(delay * 2)
    _, _, px, _ = vm.capture("02-desktop-help")
    help_work = work_area(px, width, height)
    verify_non_blank(help_work, "02-desktop-help", min_colors=8)
    assert changed_pixels(base_work, help_work, stride=2) > 4000, "Help window did not paint"
    vm.key("ctrl-h", delay * 2)
    _, _, px, _ = vm.capture("03-desktop-help-contents")
    help_contents = work_area(px, width, height)
    assert changed_pixels(help_work, help_contents, stride=2) > 100, "Help Ctrl+H did not update"
    vm.key("alt-f4", delay * 2)
    vm.key("esc", delay * 2)

    # 2. Studio (Calculator + tab switch to Calendar on APP_ABOUT host).
    vm.shell("calc")
    time.sleep(delay * 3)
    _, _, px, _ = vm.capture("04-desktop-studio-calc")
    calc_work = work_area(px, width, height)
    verify_non_blank(calc_work, "04-desktop-studio-calc", min_colors=8)
    assert changed_pixels(base_work, calc_work, stride=2) > 4000, "Studio Calc did not paint"
    vm.text("6*7", enter=True)
    time.sleep(delay * 2)
    _, _, px, _ = vm.capture("05-desktop-studio-calc-eval")
    calc_eval = work_area(px, width, height)
    assert changed_pixels(calc_work, calc_eval, stride=2) > 10, "Studio Calc input did not render"
    vm.key("alt-2", delay * 3)
    _, _, px, _ = vm.capture("06-desktop-studio-calendar")
    cal_work = work_area(px, width, height)
    verify_non_blank(cal_work, "06-desktop-studio-calendar", min_colors=8)
    assert changed_pixels(calc_eval, cal_work, stride=2) > 500, "Studio tab switch did not update"
    vm.key("alt-f4", delay * 2)
    vm.key("esc", delay * 2)

    # 3. Settings (General -> Access -> Storage tabs).
    vm.shell("settings")
    time.sleep(delay * 3)
    _, _, px, _ = vm.capture("07-desktop-settings-general")
    set_gen = work_area(px, width, height)
    verify_non_blank(set_gen, "07-desktop-settings-general", min_colors=8)
    assert changed_pixels(base_work, set_gen, stride=2) > 2000, "Settings window did not paint"
    vm.key("tab", delay * 2)
    _, _, px, _ = vm.capture("08-desktop-settings-access")
    set_acc = work_area(px, width, height)
    assert changed_pixels(set_gen, set_acc, stride=2) > 200, "Settings Access tab did not render"
    vm.key("tab", delay * 2)
    _, _, px, _ = vm.capture("09-desktop-settings-storage")
    set_sto = work_area(px, width, height)
    assert changed_pixels(set_acc, set_sto, stride=2) > 200, "Settings Storage tab did not render"
    vm.key("tab", delay * 2)  # Wrap back to General tab.
    vm.key("alt-f4", delay * 2)
    vm.key("esc", delay * 2)

    # 4. Files (open/focus + row selection navigation).
    vm.shell("files")
    time.sleep(delay * 3)
    _, _, px, _ = vm.capture("10-desktop-files")
    files_initial = work_area(px, width, height)
    verify_non_blank(files_initial, "10-desktop-files", min_colors=8)
    vm.key("down", delay * 2)
    _, _, px, _ = vm.capture("11-desktop-files-nav")
    files_nav = work_area(px, width, height)
    assert changed_pixels(files_initial, files_nav, stride=2) > 50, "Files navigation did not update"
    vm.key("alt-f4", delay * 2)
    vm.key("esc", delay * 2)

    # 5. System Monitor (Overview -> Monitor -> Diagnostics).
    vm.shell("system")
    time.sleep(delay * 3)
    _, _, px, _ = vm.capture("12-desktop-system-overview")
    sys_overview = work_area(px, width, height)
    verify_non_blank(sys_overview, "12-desktop-system-overview", min_colors=8)
    for _ in range(3):
        vm.key("right", delay * 2)
    _, _, px, _ = vm.capture("13-desktop-system-monitor")
    sys_monitor = work_area(px, width, height)
    assert changed_pixels(sys_overview, sys_monitor, stride=2) > 500, "System Monitor tab did not render"
    vm.key("right", delay * 2)
    _, _, px, _ = vm.capture("14-desktop-system-diag")
    sys_diag = work_area(px, width, height)
    assert changed_pixels(sys_monitor, sys_diag, stride=2) > 500, "System Diagnostics tab did not render"
    vm.key("alt-f4", delay * 2)
    vm.key("esc", delay * 2)

    vm.shell("echo desktop-vibeui-ok", "\ndesktop-vibeui-ok\n")
    vm.assert_no_fault("desktop VibeUI windows")


def exercise_ui_demo(vm, binary, tag, width, height, canvas_rect, delay):
    """Run a compiled ui_demo binary, test keyboard/mouse controls and Esc cancel."""
    cx, cy, cw, ch = canvas_rect
    park_pointer(vm, width, height)

    def grab_canvas(name):
        _, _, px, _ = vm.capture(name)
        return crop_rect(px, width, cx, cy, cw, ch)

    # Capture Terminal interior before launching canvas app.
    before_canvas = grab_canvas(f"{tag}-00-before")

    run_start = len(vm.log())
    vm.shell("run " + binary, "ELF64: started " + binary, timeout=15)
    vm.wait_text("Canvas: 640x360", seconds=15, start=run_start)
    time.sleep(delay * 3)

    initial = grab_canvas(f"{tag}-01-initial")
    verify_non_blank(initial, f"{tag}-01-initial", min_colors=4, min_nonblack_ratio=0.15)
    assert changed_pixels(before_canvas, initial, stride=2) > 2000, (
        f"{tag}: VibeUI 640x360 canvas did not visibly paint over Terminal"
    )

    # Control order in /share/ui_demo.{c,vibe} (focus starts at -1 in native.inc):
    #  0:-1  1:+1  2:+10  3:Reset  4:Eco  5:Balanced  6:Turbo
    #  7:Boost +20%  8:Auto-Advance  9:Output Level  10:Threshold  11:Quit
    # Tab #1 focuses control 0 (-1), visibly drawing the focus outline.
    vm.key("tab", delay * 2)
    after_tab1 = grab_canvas(f"{tag}-02-tab1-focus")
    assert changed_pixels(initial, after_tab1) > 20, (
        f"{tag}: first Tab did not draw a focus ring on control 0"
    )

    # Tab #2 focuses control 1 (+1); press Space twice (count = 2).
    vm.key("tab", delay * 2)
    after_tab2 = grab_canvas(f"{tag}-03-tab2-plus1")
    assert changed_pixels(after_tab1, after_tab2) > 20, (
        f"{tag}: second Tab did not move focus ring to +1"
    )
    vm.key("spc", delay * 2)
    vm.key("spc", delay * 2)

    # Tab #3 focuses control 2 (+10); Enter activates it (count = 12,
    # progress = 64 >= threshold 60 -> visible Meter label switches to ACTIVE).
    vm.key("tab", delay * 2)
    before_plus10 = grab_canvas(f"{tag}-04-before-plus10")
    vm.key("ret", delay * 2.5)
    after_plus10 = grab_canvas(f"{tag}-05-after-plus10")
    assert changed_pixels(before_plus10, after_plus10) > 100, (
        f"{tag}: +10 button activation with Enter did not update canvas"
    )

    # Advance 5 controls: Reset(3), Eco(4), Balanced(5), Turbo(6) -> Boost +20%(7).
    for _ in range(5):
        vm.key("tab", delay * 1.5)
    before_check = grab_canvas(f"{tag}-06-before-check")
    vm.key("spc", delay * 2.5)
    after_check = grab_canvas(f"{tag}-07-after-check")
    assert changed_pixels(before_check, after_check) > 60, (
        f"{tag}: Boost checkbox toggle with Space did not update canvas"
    )

    # Advance 2 controls: Auto-Advance(8) -> Output Level slider(9).
    for _ in range(2):
        vm.key("tab", delay * 1.5)
    before_slider = grab_canvas(f"{tag}-08-before-slider")
    for _ in range(4):
        vm.key("right", delay * 1.5)
    after_slider_right = grab_canvas(f"{tag}-09-slider-right")
    assert changed_pixels(before_slider, after_slider_right) > 30, (
        f"{tag}: Output Level slider Right key did not update canvas"
    )
    vm.key("left", delay * 1.5)
    after_slider_left = grab_canvas(f"{tag}-10-slider-left")
    assert changed_pixels(after_slider_right, after_slider_left) > 10, (
        f"{tag}: Output Level slider Left key did not update canvas"
    )

    # Advance 2 controls: Threshold(10) -> Quit button(11), auto-scrolling the
    # progress bar and Quit row into view, then activate Quit via Enter.
    for _ in range(2):
        vm.key("tab", delay * 1.5)
    scrolled_quit = grab_canvas(f"{tag}-11-quit-focused")
    assert changed_pixels(after_slider_left, scrolled_quit) > 200, (
        f"{tag}: Tab to Quit did not scroll/focus the bottom row"
    )
    vm.key("ret", delay * 2.5)
    vm.wait_text("ELF64: exit 0\n", seconds=15, start=run_start)

    out = vm.log()[run_start:]
    match = SUMMARY_RE.search(out)
    if not match:
        raise AssertionError(
            f"{tag}: expected ui_demo exit summary in guest output:\n{out}"
        )
    count, level, threshold, boost, auto_step, progress = map(int, match.groups())
    expected_progress = min(100, level + count * 2 + boost * 20)
    assert count == 12, f"{tag}: expected count=12 from +1 x2 and +10, got {count} ({out})"
    assert boost == 1, f"{tag}: expected boost=1 from checkbox Space, got {boost} ({out})"
    assert level > 40, f"{tag}: expected level>40 from slider Right/Left, got {level} ({out})"
    assert threshold == 60, f"{tag}: unexpected threshold={threshold} ({out})"
    assert auto_step == 0, f"{tag}: unexpected auto={auto_step} ({out})"
    assert progress == expected_progress and progress > 40, (
        f"{tag}: progress={progress} expected={expected_progress} ({out})"
    )

    vm.shell(f"echo {tag}-exit-ok", f"\n{tag}-exit-ok\n")

    # Second launch: exercise mouse click interaction (when absolute pointer
    # is available) and verify Esc cleanly cancels the native VibeUI app.
    cancel_start = len(vm.log())
    vm.shell("run " + binary, "ELF64: started " + binary, timeout=15)
    vm.wait_text("Canvas: 640x360", seconds=15, start=cancel_start)
    time.sleep(delay * 3)
    mouse_before = grab_canvas(f"{tag}-12-mouse-before")
    verify_non_blank(mouse_before, f"{tag}-12-mouse-before", min_colors=4)

    exited_on_click = False
    if "absolute pointer" in vm.log().lower():
        # Click verified visible control centers at scroll_y=0:
        #  (396, 101) -> +10 button
        #  (167, 189) -> Boost +20% checkbox
        #  (440, 244) -> Output Level slider track (~70%)
        for lx, ly in ((396, 101), (167, 189), (440, 244)):
            if "ELF64: exit " in vm.log()[cancel_start:]:
                exited_on_click = True
                break
            click_canvas(vm, canvas_rect, lx, ly, width, height)
            time.sleep(delay * 1.5)
        mouse_after = grab_canvas(f"{tag}-13-mouse-after")
        if "ELF64: exit " in vm.log()[cancel_start:]:
            exited_on_click = True
        if not exited_on_click:
            assert changed_pixels(mouse_before, mouse_after) > 100, (
                f"{tag}: mouse clicks inside VibeUI canvas did not change display"
            )

    if exited_on_click:
        vm.wait_text("ELF64: exit 0\n", seconds=10, start=cancel_start)
        # Relaunch briefly so Esc cancellation is always verified.
        cancel_start = len(vm.log())
        vm.shell("run " + binary, "ELF64: started " + binary, timeout=15)
        vm.wait_text("Canvas: 640x360", seconds=15, start=cancel_start)
        time.sleep(delay * 2)

    esc_start = len(vm.log())
    vm.key("esc", delay * 2)
    vm.wait_text("ELF64: cancelled", seconds=15, start=esc_start)
    vm.shell(f"echo {tag}-cancel-ok", f"\n{tag}-cancel-ok\n")
    vm.assert_no_fault(f"{tag} VibeUI canvas test")

    return {
        "binary": binary,
        "count": count,
        "level": level,
        "threshold": threshold,
        "boost": boost,
        "auto": auto_step,
        "progress": progress,
    }


def resolve_default_image():
    ag = Path("build/antigravity/vibeos.img")
    if ag.is_file():
        return str(ag)
    return "build/vibeos.img"


def run_suite(args):
    image_arg = args.image_opt or args.image or resolve_default_image()
    image_path = Path(image_arg).resolve()
    if not image_path.is_file():
        raise SystemExit(f"ERROR: disk image not found: {image_path}")

    output_dir = Path(args.output).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)

    accel = "tcg" if args.tcg else args.accel
    delay = 0.10 if accel == "kvm" else 0.18
    started = time.monotonic()

    with tempfile.TemporaryDirectory(prefix="vibe-ui-") as work:
        disk = Path(work) / "vibeos.img"
        shutil.copyfile(image_path, disk)

        with VibeUIVM(
            disk,
            output_dir,
            name="vibeui",
            snapshot=False,
            memory=args.memory,
            qemu="qemu-system-x86_64",
            cpu="host" if accel == "kvm" else "max",
            extra_args=["-accel", accel, "-nic", "none"],
            login=True,
        ) as vm:
            log = vm.log()
            gfx = re.search(r"Graphics (\d+)x(\d+)", log)
            if not gfx:
                raise AssertionError("Graphics resolution not reported in boot log:\n" + log)
            width, height = map(int, gfx.groups())
            assert "ELF64: ready" in log, "ELF64 runtime not ready:\n" + log
            canvas_rect = terminal_canvas_rect(width, height)

            # 1. Desktop VibeUI windows.
            test_desktop_windows(vm, width, height, delay)

            # 2. Native C VibeUI sample: /share/ui_demo.c compiled with `cc`.
            step("2/3 Compiling and running /share/ui_demo.c via cc")
            c_bin = "/home/user/uidemoc-" + secrets.token_hex(3)
            vm.native(f"cc /share/ui_demo.c {c_bin}", f"cc: wrote {c_bin}")
            vm.native(f"run file {c_bin}", f"{c_bin}: ELF64 x86-64 executable")
            c_summary = exercise_ui_demo(vm, c_bin, "ui-c", width, height, canvas_rect, delay)

            # 3. Native Vibe VibeUI sample: /share/ui_demo.vibe compiled with `vibe`.
            step("3/3 Checking, compiling, and running /share/ui_demo.vibe via vibe")
            v_bin = "/home/user/uidemov-" + secrets.token_hex(3)
            vm.native("vibe check /share/ui_demo.vibe", "vibe: check passed")
            vm.native(f"vibe build /share/ui_demo.vibe {v_bin}", f"vibe: wrote {v_bin}")
            vm.native(f"run file {v_bin}", f"{v_bin}: ELF64 x86-64 executable")
            vibe_summary = exercise_ui_demo(vm, v_bin, "ui-vibe", width, height, canvas_rect, delay)

            vm.assert_no_fault("final check")

    elapsed = round(time.monotonic() - started, 1)
    summary = {
        "status": "PASS",
        "image": str(image_path),
        "accel": accel,
        "memory_mib": args.memory,
        "resolution": f"{width}x{height}",
        "desktop_windows": ["help", "studio", "settings", "files", "system"],
        "c_demo": c_summary,
        "vibe_demo": vibe_summary,
        "elapsed_seconds": elapsed,
        "output": str(output_dir),
    }
    (output_dir / "result.json").write_text(json.dumps(summary, indent=2) + "\n")
    print(
        f"PASS ({accel}, {elapsed}s): desktop VibeUI windows (Help, Studio, Settings, Files, System), "
        f"/share/ui_demo.c (cc) + /share/ui_demo.vibe (vibe) 640x360 canvas widgets, "
        f"keyboard/mouse interaction, exit summary, and Esc cancellation; evidence: {output_dir}"
    )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "image",
        nargs="?",
        default=None,
        help="path to VibeOS disk image (defaults to build/antigravity/vibeos.img or build/vibeos.img)",
    )
    parser.add_argument(
        "--image",
        dest="image_opt",
        default=None,
        help="alternative flag form for the VibeOS disk image path (never modified)",
    )
    parser.add_argument(
        "--output",
        default="build/test-vibeui",
        help="directory for screenshots, serial logs, and result.json",
    )
    parser.add_argument(
        "--accel",
        choices=("kvm", "tcg"),
        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg",
        help="QEMU accelerator (defaults to kvm when /dev/kvm is accessible, else tcg)",
    )
    parser.add_argument(
        "--tcg",
        action="store_true",
        help="force software CPU emulation (overrides --accel)",
    )
    parser.add_argument(
        "--memory",
        type=int,
        default=256,
        help="guest memory in MiB (default: 256)",
    )
    args = parser.parse_args()
    run_suite(args)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
