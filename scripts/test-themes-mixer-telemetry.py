#!/usr/bin/env python3
"""Automated end-to-end QEMU verification suite for VibeOS Themes, Wallpapers,
System Fonts, Multi-Track Audio Mixer, and Logging/Telemetry/Debugging.

Boots a disposable copy of the VibeOS disk image in qemu-system-x86_64 with
Intel HDA audio (`-audiodev none,id=vibe -device intel-hda
-device hda-output,audiodev=vibe`) and verifies end-to-end:

  1. 10 Themes + Nano Banana Wallpapers + 6 System Fonts:
     - `/share/wallpapers/*.vwp` asset presence.
     - `theme set <name>` across glacier, midnight, synthwave, sakura,
       cyberpunk, and forest with verified non-zero desktop pixel deltas.
     - `wallpaper mode gradient|solid|grid|image` with full-desktop (`F11`)
       visual verification and non-zero pixel deltas between modes.
     - `font list` and `font set mono|serif|tech|sans` with live pixel diff
       verification on static non-Terminal UI text regions.
     - Cold-reboot persistence of selected theme, wallpaper mode, and font.
  2. Multi-Track Multi-Channel Audio Mixer:
     - `mixer status`, `mixer set music 80`, `mixer set synth 60`,
       `mixer mute doom_sfx on`, `mixer solo synth on`, `mixer pan music -50`,
       `mixer chord`, and `/proc/mixer` live state verification.
     - Native ELF64 `vibemixer --self-test` (exit 0 + BMP export check) and
       live GUI `vibemixer` canvas render, screenshot capture, and clean exit.
  3. Logging, Telemetry & Debugging:
     - `log`, `log tag ssh`, `telemetry`, `debug status`, `debug level debug`,
       `debug selftest`, `cat /proc/klog`, and `cat /proc/telemetry` with
       verified non-zero counters and zero kernel/ELF64 faults.

Never modifies the supplied disk image.
"""

import argparse
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import sys
import tempfile
import time

DEFAULT_IMAGE = "build/antigravity/vibeos.img"
DEFAULT_OUTPUT = "build/antigravity/themes-mixer-telemetry-tests"
DEFAULT_MEMORY_MIB = 512

# Kernel desktop layout constants (matches kernel/kernel.c wm_init()).
WM_TOP = 38
TASKBAR_H = 38

THEMES_TO_TEST = ("glacier", "midnight", "synthwave", "sakura", "cyberpunk", "forest")
WALLPAPER_MODES = ("gradient", "solid", "grid", "image")
FONTS_TO_TEST = ("mono", "serif", "tech", "sans")
EXPECTED_ALL_FONTS = ("sans", "mono", "serif", "retro", "tech", "rounded")

PERSIST_THEME = "cyberpunk"
PERSIST_WP_MODE = "grid"
PERSIST_FONT = "tech"

FATAL_LOG_MARKERS = ("KERNEL FAULT", "ELF64: fault", "ELF64: timed out", "PANIC:", "Triple fault")

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def step(msg: str) -> None:
    print(f"[test-tmt] {msg}", flush=True)


def parse_ppm(path: Path) -> tuple[int, int, bytes]:
    raw = path.read_bytes()
    parts = raw.split(b"\n", 3)
    if len(parts) != 4:
        raise AssertionError(f"Malformed PPM screenshot: {path}")
    magic, dims, depth, pixels = parts
    width, height = map(int, dims.split())
    if magic != b"P6" or depth != b"255" or len(pixels) != width * height * 3:
        raise AssertionError(
            f"Invalid P6 PPM frame {path}: magic={magic!r} dims={dims!r} "
            f"depth={depth!r} len={len(pixels)}"
        )
    return width, height, pixels


def crop_rect(pixels: bytes, width: int, x: int, y: int, w: int, h: int) -> bytes:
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
    return b"".join(
        pixels[row * row_stride + c0 : row * row_stride + c1]
        for row in range(y0, y1)
    )


def work_area_crop(pixels: bytes, width: int, height: int) -> bytes:
    """Crop full desktop work area, excluding top-bar RTC clock and taskbar."""
    top = WM_TOP if height > WM_TOP + TASKBAR_H + 100 else 0
    bottom = height - TASKBAR_H if height > top + TASKBAR_H + 40 else height
    return crop_rect(pixels, width, 0, top, width, bottom - top)


def non_terminal_desktop_crop(pixels: bytes, width: int, height: int) -> bytes:
    """Crop regions outside Terminal text and top-bar clock (wallpaper + chrome + Files)."""
    work_h = height - TASKBAR_H - WM_TOP
    margin = 96 if width >= 1000 else 24
    right_w = width // 3
    pieces = [
        # Left wallpaper strip outside Terminal.
        crop_rect(pixels, width, 0, WM_TOP, margin, max(1, work_h)),
        # Bottom wallpaper strip below Terminal + taskbar chrome.
        crop_rect(pixels, width, 0, height - TASKBAR_H - max(32, work_h // 6),
                  width, TASKBAR_H + max(32, work_h // 6)),
        # Right third (Files + System glass windows + right wallpaper margin).
        crop_rect(pixels, width, width - right_w - 20, WM_TOP, right_w + 20, max(1, work_h)),
    ]
    return b"".join(pieces)


def static_ui_text_crop(pixels: bytes, width: int, height: int) -> bytes:
    """Crop static UI text regions (Files window + taskbar + top-left brand) untouched by Terminal/clock."""
    work_h = height - TASKBAR_H - WM_TOP
    right_w = width // 3
    pieces = [
        # Bottom taskbar window buttons ("Terminal", "Files", "System").
        crop_rect(pixels, width, 0, height - TASKBAR_H, width, TASKBAR_H),
        # Top-left bar ("VibeOS" / menu button; excludes right-aligned RTC clock).
        crop_rect(pixels, width, 0, 0, width // 3, WM_TOP),
    ]
    if width >= 800:
        # Top-right Files window (static titlebar + directory text).
        pieces.append(
            crop_rect(
                pixels,
                width,
                width - right_w - 20,
                WM_TOP + 16,
                right_w,
                max(80, work_h // 2 - 12),
            )
        )
    return b"".join(pieces)


def count_changed_pixels(a: bytes, b: bytes, stride: int = 1) -> int:
    if len(a) != len(b):
        raise ValueError(f"Frame region size mismatch: {len(a)} vs {len(b)}")
    if a == b:
        return 0
    step_bytes = 3 * max(1, stride)
    mv_a = memoryview(a)
    mv_b = memoryview(b)
    diff = 0
    for i in range(0, len(a), step_bytes):
        if mv_a[i : i + 3] != mv_b[i : i + 3]:
            diff += 1
    return diff * max(1, stride)


def verify_non_blank(
    rgb: bytes,
    label: str,
    min_colors: int = 4,
    min_nonblack_ratio: float = 0.08,
) -> dict[str, float | int]:
    total_px = len(rgb) // 3
    if total_px == 0:
        raise AssertionError(f"{label}: empty frame region")
    sample_stride = max(1, total_px // 4096)
    colors: set[tuple[int, int, int]] = set()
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
            f"distinct_colors={len(colors)}, required>={min_colors})"
        )
    return {"nonblack_ratio": round(ratio, 4), "distinct_colors": len(colors)}


class TmtVM(VM):
    """VM helper with deterministic marker-based shell execution, ELF64 waits & screenshots."""

    EXTRA_SHIFTED = {
        "{": "bracket_left",
        "}": "bracket_right",
        "~": "grave_accent",
    }

    def __init__(self, *args, accel: str = "kvm", verbose: bool = False, **kwargs):
        self._marker_seq = 0
        self.accel = accel
        self.verbose = verbose
        super().__init__(*args, **kwargs)

    def text(self, value: str, enter: bool = True) -> None:
        for part in re.split(r"([{}~\n])", value):
            if part == "\n":
                self.key("ret", 0.08, 15)
            elif part in self.EXTRA_SHIFTED:
                self.key("shift-" + self.EXTRA_SHIFTED[part], 0.035, 15)
            elif part:
                super().text(part, enter=False)
        if enter:
            self.key("ret", 0.2)

    def run_shell(
        self,
        command: str,
        timeout: float = 15.0,
        allow_unknown: bool = False,
    ) -> str:
        """Execute a synchronous shell command and return its exact captured output."""
        if len(command) >= 127:
            raise ValueError(f"Shell command exceeds INPUT_MAX (127): {command!r}")
        self._marker_seq += 1
        marker = f"TMT_DONE_{self._marker_seq}"
        offset = len(self.log())
        self.text(command, enter=True)
        self.text(f"echo {marker}", enter=True)
        self.wait_text(f"\n{marker}\n", seconds=timeout, start=offset)
        raw = self.log()[offset:]

        echo_cmd = f"echo {marker}"
        end_idx = raw.rfind(echo_cmd)
        if end_idx != -1:
            line_start = raw.rfind("\n", 0, end_idx)
            body = raw[: line_start + 1 if line_start != -1 else end_idx]
        else:
            body = raw.split(f"\n{marker}\n", 1)[0]

        lines = body.splitlines()
        for idx, ln in enumerate(lines):
            if ln.endswith("> " + command) or ln.strip() == command:
                lines = lines[idx + 1 :]
                break
        output = "\n".join(lines).strip()

        if self.verbose:
            print(f"  $ {command}\n    {output.replace(chr(10), chr(10) + '    ')}", flush=True)

        if not allow_unknown and "UNKNOWN COMMAND" in output.upper():
            raise AssertionError(f"Guest shell reported UNKNOWN COMMAND for `{command}`:\n{output}")
        self.assert_no_fault(f"shell `{command}`")
        return output

    def run_elf64(self, command: str, expected_exit: int = 0, timeout: float = 30.0) -> str:
        """Launch a native ELF64 binary via `run` and wait for its exit marker."""
        start = len(self.log())
        self.text("run " + command, enter=True)
        self.wait_text(f"ELF64: exit {expected_exit}\n", seconds=timeout, start=start)
        out = self.log()[start:]
        self.assert_no_fault(f"ELF64 `{command}`")
        return out

    def capture(self, name: str, settle_s: float | None = None) -> tuple[int, int, bytes, Path]:
        delay = settle_s if settle_s is not None else (0.35 if self.accel == "kvm" else 0.60)
        time.sleep(delay)
        path = self.screenshot(name)
        w, h, rgb = parse_ppm(path)
        return w, h, rgb, path

    def assert_no_fault(self, stage: str) -> None:
        log = self.log()
        for marker in FATAL_LOG_MARKERS:
            if marker in log:
                raise AssertionError(
                    f"Fatal marker {marker!r} detected during {stage}:\n{log[-4000:]}"
                )


def query_setting_text(vm: TmtVM, noun: str, expected: str | None = None) -> str:
    """Query status output for `theme`, `wallpaper`, or `font` cleanly."""
    out1 = vm.run_shell(f"{noun} status")
    if expected and expected.lower() in out1.lower():
        return out1
    if out1 and "usage" not in out1.lower() and not expected:
        return out1
    out2 = vm.run_shell(noun)
    return (out1 + "\n" + out2).strip()


def test_themes_wallpapers_fonts(vm: TmtVM) -> dict[str, object]:
    """Section 1: 10 Themes, Nano Banana .vwp Wallpapers, Wallpaper Modes, 6 Fonts."""
    step("1/3 Testing Themes, Nano Banana .vwp Wallpapers, Wallpaper Modes & 6 System Fonts")

    # 1a. Verify /share/wallpapers/*.vwp files exist in AppFS (via `wallpaper list`
    #     and/or `ls /share/wallpapers`) and that the active theme wallpaper is ready.
    wp_list = vm.run_shell("wallpaper list")
    vwp_files = sorted(set(re.findall(r"[A-Za-z0-9_-]+\.vwp", wp_list, re.IGNORECASE)))
    if len(vwp_files) < 6:
        wp_ls = vm.run_shell("ls /share/wallpapers")
        vwp_files = sorted(
            set(vwp_files) | set(re.findall(r"[A-Za-z0-9_-]+\.vwp", wp_ls, re.IGNORECASE))
        )
    vwp_lower = {f.lower() for f in vwp_files}
    missing_vwp = [f"{name}.vwp" for name in THEMES_TO_TEST if f"{name}.vwp" not in vwp_lower]
    if len(vwp_files) < 6 or missing_vwp:
        raise AssertionError(
            f"/share/wallpapers/ missing expected .vwp files (found={vwp_files}, "
            f"missing={missing_vwp}):\n{wp_list}"
        )
    wp_status = vm.run_shell("wallpaper status")
    if "missing" in wp_status.lower() or "fallback" in wp_status.lower():
        raise AssertionError(
            f"Active theme wallpaper fell back instead of loading .vwp from AppFS:\n{wp_status}"
        )
    step(f"  Verified {len(vwp_files)} .vwp wallpapers in /share/wallpapers/: {vwp_files}")

    # 1b. Check `theme list` and switch across all 6 required themes.
    theme_list_out = vm.run_shell("theme list")
    tl_low = theme_list_out.lower()
    missing_themes = [t for t in THEMES_TO_TEST if t not in tl_low]
    if missing_themes:
        raise AssertionError(
            f"`theme list` missing expected themes {missing_themes}:\n{theme_list_out}"
        )

    theme_crops: dict[str, bytes] = {}
    theme_deltas: dict[str, int] = {}
    prev_theme: str | None = None
    for name in THEMES_TO_TEST:
        out = vm.run_shell(f"theme set {name}")
        if "error" in out.lower() or "unknown theme" in out.lower():
            raise AssertionError(f"`theme set {name}` failed:\n{out}")
        w, h, rgb, _ = vm.capture(f"theme-{name}")
        verify_non_blank(work_area_crop(rgb, w, h), f"theme-{name}", min_colors=6)
        crop = non_terminal_desktop_crop(rgb, w, h)
        theme_crops[name] = crop
        if prev_theme is not None:
            diff = count_changed_pixels(theme_crops[prev_theme], crop, stride=2)
            theme_deltas[f"{prev_theme}->{name}"] = diff
            if diff < 2000:
                raise AssertionError(
                    f"Theme switch {prev_theme} -> {name} did not meaningfully change "
                    f"desktop pixels (changed={diff}, required>=2000)"
                )
        prev_theme = name

    # Also verify wrap-around (forest vs glacier) so every tested theme is distinct.
    wrap_diff = count_changed_pixels(theme_crops["forest"], theme_crops["glacier"], stride=2)
    theme_deltas["forest->glacier"] = wrap_diff
    if wrap_diff < 2000:
        raise AssertionError(
            f"Themes forest and glacier rendered nearly identically (changed={wrap_diff})"
        )
    step(f"  Verified 6 themes with non-zero desktop deltas: {theme_deltas}")

    # 1c. Test `wallpaper mode gradient/solid/grid/image` on full unobstructed desktop (F11).
    wp_mode_frames: dict[str, bytes] = {}
    wp_mode_deltas: dict[str, int] = {}
    prev_mode: str | None = None
    for mode in WALLPAPER_MODES:
        out = vm.run_shell(f"wallpaper mode {mode}")
        if "error" in out.lower() or "unknown" in out.lower():
            raise AssertionError(f"`wallpaper mode {mode}` failed:\n{out}")
        vm.key("f11", 0.25)
        try:
            w, h, rgb, _ = vm.capture(f"wallpaper-mode-{mode}")
        finally:
            vm.key("f11", 0.25)
        work = work_area_crop(rgb, w, h)
        min_colors = 1 if mode == "solid" else 4
        verify_non_blank(work, f"wallpaper-mode-{mode}", min_colors=min_colors)
        wp_mode_frames[mode] = work
        if prev_mode is not None:
            diff = count_changed_pixels(wp_mode_frames[prev_mode], work, stride=2)
            wp_mode_deltas[f"{prev_mode}->{mode}"] = diff
            if diff < 5000:
                raise AssertionError(
                    f"Wallpaper mode {prev_mode} -> {mode} did not change desktop wallpaper "
                    f"pixels (changed={diff}, required>=5000)"
                )
        prev_mode = mode

    img_vs_grad = count_changed_pixels(wp_mode_frames["image"], wp_mode_frames["gradient"], stride=2)
    wp_mode_deltas["image->gradient"] = img_vs_grad
    if img_vs_grad < 5000:
        raise AssertionError(
            f"Wallpaper mode image did not differ from gradient (changed={img_vs_grad})"
        )
    step(f"  Verified 4 wallpaper modes with non-zero pixel deltas: {wp_mode_deltas}")

    # 1d. Test 6 System Fonts (`font list`, `font set mono|serif|tech|sans`).
    font_list_out = vm.run_shell("font list")
    fl_low = font_list_out.lower()
    missing_fonts = [f for f in EXPECTED_ALL_FONTS if f not in fl_low]
    if missing_fonts:
        raise AssertionError(
            f"`font list` missing expected system fonts {missing_fonts}:\n{font_list_out}"
        )

    font_crops: dict[str, bytes] = {}
    font_deltas: dict[str, int] = {}
    prev_font: str | None = None
    for fname in FONTS_TO_TEST:
        out = vm.run_shell(f"font set {fname}")
        if "error" in out.lower() or "unknown" in out.lower():
            raise AssertionError(f"`font set {fname}` failed:\n{out}")
        w, h, rgb, _ = vm.capture(f"font-{fname}")
        crop = static_ui_text_crop(rgb, w, h)
        font_crops[fname] = crop
        if prev_font is not None:
            diff = count_changed_pixels(font_crops[prev_font], crop, stride=1)
            font_deltas[f"{prev_font}->{fname}"] = diff
            if diff < 40:
                raise AssertionError(
                    f"Font switch {prev_font} -> {fname} produced insufficient live glyph "
                    f"pixel diff on static UI text (changed={diff}, required>=40)"
                )
        prev_font = fname

    sans_vs_mono = count_changed_pixels(font_crops["sans"], font_crops["mono"], stride=1)
    font_deltas["sans->mono"] = sans_vs_mono
    if sans_vs_mono < 40:
        raise AssertionError(
            f"Fonts sans and mono did not differ on static UI text (changed={sans_vs_mono})"
        )
    step(f"  Verified system font live pixel diffs: {font_deltas}")

    # 1e. Set distinctive non-default theme/wallpaper/font for cold-reboot persistence check.
    vm.run_shell(f"theme set {PERSIST_THEME}")
    vm.run_shell(f"wallpaper mode {PERSIST_WP_MODE}")
    vm.run_shell(f"font set {PERSIST_FONT}")
    vm.capture("pre-reboot-appearance")

    return {
        "vwp_wallpapers": vwp_files,
        "themes_tested": list(THEMES_TO_TEST),
        "theme_deltas": theme_deltas,
        "wallpaper_modes_tested": list(WALLPAPER_MODES),
        "wallpaper_mode_deltas": wp_mode_deltas,
        "fonts_listed": list(EXPECTED_ALL_FONTS),
        "fonts_tested": list(FONTS_TO_TEST),
        "font_deltas": font_deltas,
        "persist_target": {
            "theme": PERSIST_THEME,
            "wallpaper_mode": PERSIST_WP_MODE,
            "font": PERSIST_FONT,
        },
    }


def parse_proc_mixer(text: str) -> tuple[dict[str, str], dict[str, dict[str, int]]]:
    """Parse `/proc/mixer` scalar fields and per-bus attributes."""
    scalars: dict[str, str] = {}
    buses: dict[str, dict[str, int]] = {}
    bus_re = re.compile(
        r'^bus\s+(\d+)\s+name="([^"]+)"\s+vol=(\d+)\s+muted=(\d+)\s+solo=(\d+)\s+pan=(-?\d+)'
    )
    id_to_slug = {
        0: "music",
        1: "doom_sfx",
        2: "doom_music",
        3: "alerts",
        4: "synth",
        5: "native",
    }
    for raw_line in text.splitlines():
        line = raw_line.strip()
        if not line:
            continue
        m = bus_re.match(line)
        if m:
            entry = {
                "id": int(m.group(1)),
                "vol": int(m.group(3)),
                "muted": int(m.group(4)),
                "solo": int(m.group(5)),
                "pan": int(m.group(6)),
            }
            buses[m.group(2).lower()] = entry
            if entry["id"] in id_to_slug:
                buses[id_to_slug[entry["id"]]] = entry
            continue
        if "=" in line and not line.startswith("track "):
            k, v = line.split("=", 1)
            scalars[k.strip().lower()] = v.strip()
    return scalars, buses


def test_audio_mixer(vm: TmtVM) -> dict[str, object]:
    """Section 2: Multi-track multi-channel audio mixer CLI, /proc/mixer, and vibemixer."""
    step("2/3 Testing Multi-Track Multi-Channel Audio Mixer & Native `vibemixer`")

    status_out = vm.run_shell("mixer status")
    status_norm = status_out.lower().replace(" ", "_")
    for bus_tok in ("music", "doom_sfx", "synth"):
        if bus_tok not in status_norm:
            raise AssertionError(
                f"`mixer status` missing bus {bus_tok!r}:\n{status_out}"
            )

    vm.run_shell("mixer set music 80")
    vm.run_shell("mixer set synth 60")
    vm.run_shell("mixer mute doom_sfx on")
    vm.run_shell("mixer solo synth on")
    vm.run_shell("mixer pan music -50")
    chord_out = vm.run_shell("mixer chord")
    if "error" in chord_out.lower() or "unavailable" in chord_out.lower():
        raise AssertionError(f"`mixer chord` failed with Intel HDA attached:\n{chord_out}")
    time.sleep(0.25)

    proc_mixer = vm.run_shell("cat /proc/mixer")
    if "NOT FOUND" in proc_mixer.upper() or not proc_mixer:
        raise AssertionError(f"`cat /proc/mixer` failed:\n{proc_mixer}")

    scalars, buses = parse_proc_mixer(proc_mixer)
    if scalars.get("available") != "1":
        raise AssertionError(
            f"/proc/mixer expected available=1 with Intel HDA, got {scalars!r}\n{proc_mixer}"
        )
    for req_bus in ("music", "doom_sfx", "synth"):
        if req_bus not in buses:
            raise AssertionError(f"/proc/mixer missing bus {req_bus!r}:\n{proc_mixer}")

    if buses["music"]["vol"] != 80 or buses["music"]["pan"] != -50:
        raise AssertionError(
            f"/proc/mixer music bus mismatch (expected vol=80 pan=-50): {buses['music']}\n{proc_mixer}"
        )
    if buses["synth"]["vol"] != 60 or buses["synth"]["solo"] != 1:
        raise AssertionError(
            f"/proc/mixer synth bus mismatch (expected vol=60 solo=1): {buses['synth']}\n{proc_mixer}"
        )
    if buses["doom_sfx"]["muted"] != 1:
        raise AssertionError(
            f"/proc/mixer doom_sfx bus mismatch (expected muted=1): {buses['doom_sfx']}\n{proc_mixer}"
        )
    if "track 0" not in proc_mixer.lower():
        raise AssertionError(f"/proc/mixer missing multi-track lines:\n{proc_mixer}")
    step(
        f"  Verified /proc/mixer buses: music={buses['music']} "
        f"synth={buses['synth']} doom_sfx={buses['doom_sfx']}"
    )

    # Clear solo/mute before running vibemixer so audio paths are open (keep vol/pan for persistence).
    vm.run_shell("mixer solo synth off")
    vm.run_shell("mixer mute doom_sfx off")

    # Run native ELF64 `vibemixer --self-test`.
    step("  Running native ELF64 `vibemixer --self-test`")
    st_out = vm.run_elf64("vibemixer --self-test", expected_exit=0, timeout=30.0)
    if "vibemixer: OK" not in st_out:
        raise AssertionError(f"`run vibemixer --self-test` missing `vibemixer: OK`:\n{st_out}")
    home_ls = vm.run_shell("ls /home/user")
    if "vibemixer-test.bmp" not in home_ls.lower():
        raise AssertionError(
            f"`vibemixer --self-test` did not save /home/user/vibemixer-test.bmp:\n{home_ls}"
        )

    # Launch live GUI `vibemixer`, verify canvas render, screenshot, and clean exit.
    step("  Launching live GUI `vibemixer` and capturing screenshot")
    bw, bh, before_rgb, _ = vm.capture("vibemixer-before", settle_s=0.25)
    start_off = len(vm.log())
    vm.text("run vibemixer", enter=True)
    vm.wait_text("Canvas: 640x360\n", seconds=20.0, start=start_off)

    aw, ah, after_rgb, gui_path = vm.capture(
        "vibemixer-gui",
        settle_s=0.65 if vm.accel == "kvm" else 1.2,
    )
    if (aw, ah) != (bw, bh):
        raise AssertionError(f"Resolution changed during vibemixer GUI: {bw}x{bh} -> {aw}x{ah}")

    gui_diff = count_changed_pixels(
        work_area_crop(before_rgb, bw, bh),
        work_area_crop(after_rgb, aw, ah),
        stride=2,
    )
    if gui_diff < 10000:
        raise AssertionError(
            f"Live `vibemixer` GUI canvas did not visually render (changed={gui_diff}, required>=10000)"
        )
    gui_stats = verify_non_blank(work_area_crop(after_rgb, aw, ah), "vibemixer-gui", min_colors=8)

    # Cleanly close live GUI `vibemixer` with 'q' (or Esc fallback).
    exit_off = len(vm.log())
    vm.key("q", 0.25)
    deadline = time.monotonic() + 10.0
    exited = False
    while time.monotonic() < deadline:
        chunk = vm.log()[exit_off:]
        if "ELF64: exit 0\n" in chunk or "ELF64: cancelled\n" in chunk:
            exited = True
            break
        time.sleep(0.1)
    if not exited:
        vm.key("esc", 0.25)
        vm.wait_text("ELF64: ", seconds=8.0, start=exit_off)
    vm.assert_no_fault("live GUI vibemixer")
    # Confirm shell is responsive again.
    ping = vm.run_shell("echo mixer-gui-done")
    if "mixer-gui-done" not in ping:
        raise AssertionError(f"Shell unresponsive after exiting vibemixer GUI:\n{ping}")

    step(f"  Verified `vibemixer --self-test` + live GUI (diff={gui_diff} px, shot={gui_path.name})")
    return {
        "available": scalars.get("available"),
        "buses_checked": {k: buses[k] for k in ("music", "synth", "doom_sfx")},
        "vibemixer_self_test": True,
        "vibemixer_gui_diff_pixels": gui_diff,
        "vibemixer_gui_stats": gui_stats,
        "vibemixer_gui_screenshot": str(gui_path),
    }


def parse_kv_integers(text: str) -> dict[str, int]:
    out: dict[str, int] = {}
    for m in re.finditer(r"\b([a-z][a-z0-9_]*)\s*[:=]\s*(\d+)\b", text, re.IGNORECASE):
        out[m.group(1).lower()] = int(m.group(2))
    return out


def test_logging_telemetry_debug(vm: TmtVM) -> dict[str, object]:
    """Section 3: Logging, Telemetry & Debugging commands and /proc endpoints."""
    step("3/3 Testing Logging, Telemetry & Debugging (`log`, `telemetry`, `debug`, `/proc/*`)")

    log_out = vm.run_shell("log")
    if not log_out or len(log_out.splitlines()) < 1:
        raise AssertionError("`log` returned empty output")

    log_ssh_out = vm.run_shell("log tag ssh")
    # Command must execute cleanly without error even if sshd has few/no events.
    if "usage:" in log_ssh_out.lower() or "invalid" in log_ssh_out.lower():
        raise AssertionError(f"`log tag ssh` rejected valid tag filter:\n{log_ssh_out}")

    telem_out = vm.run_shell("telemetry")
    if not telem_out:
        raise AssertionError("`telemetry` returned empty output")

    dbg_status_before = vm.run_shell("debug status")
    if not dbg_status_before:
        raise AssertionError("`debug status` returned empty output")

    dbg_lvl_out = vm.run_shell("debug level debug")
    if "invalid" in dbg_lvl_out.lower() or "usage" in dbg_lvl_out.lower():
        raise AssertionError(f"`debug level debug` failed:\n{dbg_lvl_out}")

    dbg_status_after = vm.run_shell("debug status")
    if "debug" not in (dbg_lvl_out + "\n" + dbg_status_after).lower():
        raise AssertionError(
            f"`debug level debug` did not activate DEBUG level:\n"
            f"set: {dbg_lvl_out}\nstatus: {dbg_status_after}"
        )

    selftest_out = vm.run_shell("debug selftest", timeout=20.0)
    if "PASS" not in selftest_out.upper() or "[FAIL]" in selftest_out.upper():
        raise AssertionError(f"`debug selftest` failed:\n{selftest_out}")
    if re.search(r"\bFAIL\b", selftest_out):
        raise AssertionError(f"`debug selftest` reported FAIL:\n{selftest_out}")

    proc_klog = vm.run_shell("cat /proc/klog")
    if "NOT FOUND" in proc_klog.upper() or not proc_klog.strip():
        raise AssertionError(f"`cat /proc/klog` empty or missing:\n{proc_klog}")
    klog_lines = [ln for ln in proc_klog.splitlines() if ln.strip()]
    if len(klog_lines) < 2:
        raise AssertionError(f"`cat /proc/klog` has too few entries ({len(klog_lines)}):\n{proc_klog}")

    proc_telem = vm.run_shell("cat /proc/telemetry")
    if "NOT FOUND" in proc_telem.upper() or not proc_telem.strip():
        raise AssertionError(f"`cat /proc/telemetry` empty or missing:\n{proc_telem}")

    counters = parse_kv_integers(proc_telem)
    cmd_counters = parse_kv_integers(telem_out)
    nonzero_counters = {k: v for k, v in counters.items() if v > 0}
    if len(nonzero_counters) < 3:
        raise AssertionError(
            f"`cat /proc/telemetry` did not report real non-zero counters "
            f"(nonzero={nonzero_counters}):\n{proc_telem}"
        )
    if "klog_serial_level=debug" not in proc_telem.lower():
        # Allow minor spacing/formatting variations if key is present.
        if not re.search(r"klog_serial_level\s*[:=]\s*debug", proc_telem, re.IGNORECASE):
            raise AssertionError(
                f"`cat /proc/telemetry` did not reflect debug level:\n{proc_telem}"
            )

    vm.capture("telemetry-debug-verified")
    vm.assert_no_fault("section 3 (logging/telemetry/debug)")

    step(
        f"  Verified klog ({len(klog_lines)} lines), debug selftest PASS, "
        f"/proc/telemetry ({len(nonzero_counters)} non-zero counters)"
    )
    return {
        "klog_lines": len(klog_lines),
        "telemetry_cmd_counters": len(cmd_counters),
        "proc_telemetry_nonzero_count": len(nonzero_counters),
        "sample_nonzero_counters": dict(list(nonzero_counters.items())[:12]),
        "debug_selftest_pass": True,
    }


def verify_reboot_persistence(vm: TmtVM) -> dict[str, object]:
    """Cold-boot verification: confirm theme, wallpaper mode, font & mixer survived reboot."""
    step("Cold reboot: verifying Theme, Wallpaper mode, Font & Mixer persistence")

    theme_state = query_setting_text(vm, "theme", expected=PERSIST_THEME)
    if PERSIST_THEME not in theme_state.lower():
        raise AssertionError(
            f"Theme `{PERSIST_THEME}` did not persist across reboot:\n{theme_state}"
        )

    font_state = query_setting_text(vm, "font", expected=PERSIST_FONT)
    if PERSIST_FONT not in font_state.lower():
        raise AssertionError(
            f"Font `{PERSIST_FONT}` did not persist across reboot:\n{font_state}"
        )

    wp_state = query_setting_text(vm, "wallpaper", expected=PERSIST_WP_MODE)
    if PERSIST_WP_MODE not in wp_state.lower():
        raise AssertionError(
            f"Wallpaper mode `{PERSIST_WP_MODE}` did not persist across reboot:\n{wp_state}"
        )

    proc_mixer = vm.run_shell("cat /proc/mixer")
    _, buses = parse_proc_mixer(proc_mixer)
    if buses.get("music", {}).get("vol") != 80 or buses.get("music", {}).get("pan") != -50:
        raise AssertionError(
            f"Mixer music bus (vol=80 pan=-50) did not persist across reboot: {buses.get('music')}"
        )
    if buses.get("synth", {}).get("vol") != 60:
        raise AssertionError(
            f"Mixer synth bus (vol=60) did not persist across reboot: {buses.get('synth')}"
        )

    w, h, rgb, shot_path = vm.capture("post-reboot-verified")
    verify_non_blank(work_area_crop(rgb, w, h), "post-reboot-verified", min_colors=4)
    vm.assert_no_fault("cold-reboot persistence")

    step(
        f"  Confirmed persistence across reboot: theme={PERSIST_THEME}, "
        f"wallpaper_mode={PERSIST_WP_MODE}, font={PERSIST_FONT}, mixer music/synth"
    )
    return {
        "theme": PERSIST_THEME,
        "wallpaper_mode": PERSIST_WP_MODE,
        "font": PERSIST_FONT,
        "mixer_music": buses.get("music"),
        "mixer_synth": buses.get("synth"),
        "screenshot": str(shot_path),
    }


def run_suite(args: argparse.Namespace) -> None:
    image_path = Path(args.image or args.image_pos or DEFAULT_IMAGE).resolve()
    if not image_path.is_file():
        raise SystemExit(f"ERROR: disk image not found: {image_path}")

    output_dir = Path(args.output).resolve()
    output_dir.mkdir(parents=True, exist_ok=True)

    step(f"Image={image_path} accel={args.accel} audio=intel-hda output={output_dir}")
    started = time.monotonic()

    extra_args = [
        "-accel", args.accel,
        "-audiodev", "none,id=vibe",
        "-device", "intel-hda",
        "-device", "hda-output,audiodev=vibe",
    ]
    vm_kwargs = dict(
        memory=args.memory,
        qemu="qemu-system-x86_64",
        cpu="host" if args.accel == "kvm" else "max",
        extra_args=extra_args,
        snapshot=False,
        login=True,
        accel=args.accel,
        verbose=args.verbose,
    )

    summary: dict[str, object] = {
        "image": str(image_path),
        "accel": args.accel,
        "memory_mib": args.memory,
        "audio": "intel-hda (audiodev=none)",
    }

    with tempfile.TemporaryDirectory(prefix="vibe-tmt-") as tmp:
        disk = Path(tmp) / "vibeos.img"
        shutil.copyfile(image_path, disk)

        with TmtVM(disk, output_dir, name="tmt-boot1", **vm_kwargs) as vm:
            summary["themes_wallpapers_fonts"] = test_themes_wallpapers_fonts(vm)
            summary["audio_mixer"] = test_audio_mixer(vm)
            summary["logging_telemetry_debug"] = test_logging_telemetry_debug(vm)

            if not args.no_reboot:
                sync_out = vm.run_shell("sync")
                if "SYNCED" not in sync_out.upper():
                    raise AssertionError(f"`sync` did not report SYNCED:\n{sync_out}")
                vm.assert_no_fault("pre-reboot sync")

        if not args.no_reboot:
            with TmtVM(disk, output_dir, name="tmt-boot2-reboot", **vm_kwargs) as vm:
                summary["reboot_persistence"] = verify_reboot_persistence(vm)
        else:
            summary["reboot_persistence"] = "skipped (--no-reboot)"

    elapsed = round(time.monotonic() - started, 1)
    summary["status"] = "PASS"
    summary["elapsed_seconds"] = elapsed
    summary["output"] = str(output_dir)
    (output_dir / "result.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="utf-8")

    print(
        f"PASS ({args.accel}, {elapsed}s): Themes/Wallpapers/6-Fonts pixel diffs, "
        f"Multi-Track Audio Mixer + vibemixer (--self-test & live GUI), "
        f"Logging/Telemetry/Debug (/proc/klog, /proc/telemetry, selftest)"
        + (", cold-reboot persistence" if not args.no_reboot else "")
        + f"; evidence: {output_dir}"
    )


def build_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description=__doc__,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument(
        "--image",
        default=None,
        help=f"path to VibeOS raw disk image (default: {DEFAULT_IMAGE}; never modified)",
    )
    parser.add_argument(
        "image_pos",
        nargs="?",
        default=None,
        help="optional positional path to VibeOS disk image (same as --image)",
    )
    parser.add_argument(
        "--output",
        default=DEFAULT_OUTPUT,
        help=f"directory for serial logs, screenshots, and result.json (default: {DEFAULT_OUTPUT})",
    )
    parser.add_argument(
        "--accel",
        choices=("kvm", "tcg"),
        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg",
        help="QEMU accelerator (defaults to kvm when /dev/kvm is accessible, else tcg)",
    )
    parser.add_argument(
        "--memory",
        type=int,
        default=DEFAULT_MEMORY_MIB,
        help=f"guest RAM in MiB (default: {DEFAULT_MEMORY_MIB})",
    )
    parser.add_argument(
        "--no-reboot",
        action="store_true",
        help="skip the second cold-boot persistence pass",
    )
    parser.add_argument(
        "--verbose",
        action="store_true",
        help="print every guest shell command response",
    )
    return parser


def main() -> None:
    parser = build_parser()
    args = parser.parse_args()
    run_suite(args)


if __name__ == "__main__":
    try:
        main()
    except KeyboardInterrupt:
        sys.exit(130)
