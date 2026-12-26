#!/usr/bin/env python3
"""Exercise the VibeOS scanout and measure guest redraws against host time."""
import argparse
from collections import Counter
from contextlib import contextmanager
import json
import os
from pathlib import Path
import re
import runpy
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def require(condition, message):
    if not condition:
        raise AssertionError(message)


def vnc_scanout(address, size):
    # QMP screendump reports "no surface" for native GL textures in QEMU.
    # Its VNC display listener sees the final scanout, including shader results.
    # Only our disposable VM listens, on a socket inside a private directory.
    with socket.socket(socket.AF_UNIX) as sock, sock.makefile("rb") as stream:
        sock.settimeout(4)
        sock.connect(address)
        require(stream.read(12) == b"RFB 003.008\n", "Expected QEMU RFB 3.8")
        sock.sendall(b"RFB 003.008\n")
        require(1 in stream.read(stream.read(1)[0]), "Unexpected RFB security mode")
        sock.sendall(b"\x01")
        require(stream.read(4) == bytes(4), "RFB connection refused")
        sock.sendall(b"\x01")
        width, height = struct.unpack("!HH", stream.read(4))
        require((width, height) == size, f"Scanout {width}x{height} differs from guest {size}")
        stream.read(16)
        stream.read(struct.unpack("!I", stream.read(4))[0])
        # 32-bit little-endian BGRX, true colour, raw encoding, full update.
        sock.sendall(struct.pack("!B3x4B3H3B3x", 0, 32, 24, 0, 1, 255, 255, 255, 16, 8, 0))
        sock.sendall(struct.pack("!BxHI", 2, 1, 0))
        sock.sendall(struct.pack("!BBHHHH", 3, 0, 0, 0, width, height))
        kind, rectangles = struct.unpack("!BxH", stream.read(4))
        require(kind == 0 and rectangles == 1, "Expected one complete RFB update")
        rect = struct.unpack("!HHHHi", stream.read(12))
        require(rect == (0, 0, width, height, 0), f"Unexpected RFB rectangle {rect}")
        raw = stream.read(width * height * 4)
        require(len(raw) == width * height * 4, "Truncated scanout")
    rgb = bytearray(width * height * 3)
    rgb[0::3], rgb[1::3], rgb[2::3] = raw[2::4], raw[1::4], raw[0::4]
    return rgb


@contextmanager
def screen(args, mode, output):
    """Create a private virtual display. Never use the user's desktop or bus."""
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="vibe-gfx-") as tmp:
        if mode in ("vga", "egl"):
            address = str(Path(tmp) / "display.sock")
            display = "none" if mode == "vga" else f"egl-headless,rendernode={args.rendernode}"
            yield display, ["-vnc", "unix:" + address], None, lambda size: vnc_scanout(address, size)
            return

        # Explicit headless backend, blank HOME, isolated runtime and a config
        # without includes, startup programs or Xwayland. Pass the two socket
        # names to our tools only after locating them inside this directory.
        env = dict(PATH=os.environ["PATH"], HOME=tmp, XDG_RUNTIME_DIR=tmp,
                   DBUS_SESSION_BUS_ADDRESS="unix:path=" + tmp + "/no-bus",
                   LANG="C.UTF-8", NO_AT_BRIDGE="1", WLR_BACKENDS="headless",
                   WLR_HEADLESS_OUTPUTS="1", WLR_RENDERER="gles2",
                   WLR_RENDER_DRM_DEVICE=args.rendernode, WLR_LIBINPUT_NO_DEVICES="1")
        config = Path(tmp) / "sway.conf"
        config.write_text("swaynag_command -\nswaybg_command -\nxwayland disable\n"
                          "default_border none\noutput HEADLESS-1 mode 1280x800@120Hz\n")
        with (output / "sway.log").open("wb") as log:
            process = subprocess.Popen(["sway", "-c", config], stdout=log, stderr=log, env=env)
        try:
            deadline = time.monotonic() + 8
            while process.poll() is None and time.monotonic() < deadline:
                display = next((p for p in Path(tmp).glob("wayland-*") if p.is_socket()), None)
                ipc = next((p for p in Path(tmp).glob("sway-ipc.*.sock") if p.is_socket()), None)
                if display and ipc:
                    break
                time.sleep(.05)
            else:
                raise RuntimeError(f"Private compositor failed to start. See {output / 'sway.log'}")
            env["WAYLAND_DISPLAY"] = display.name
            configured = None

            def wayland_scanout(size):
                nonlocal configured
                width, height = size
                if configured != size:
                    subprocess.run(["swaymsg", "-s", ipc, "output", "HEADLESS-1", "mode",
                                    f"{width}x{height}@120Hz"], env=env, check=True,
                                   stdout=subprocess.DEVNULL, timeout=5)
                    configured = size
                    time.sleep(.35)
                frame = subprocess.check_output(["grim", "-o", "HEADLESS-1", "-t", "ppm", "-"],
                                                env=env, timeout=5)
                header = f"P6\n{width} {height}\n255\n".encode()
                require(frame.startswith(header) and len(frame) == len(header) + width*height*3,
                        f"Unexpected virtual screen size. Expected {width}x{height}")
                return frame[len(header):]

            guest_env = dict(env, GDK_BACKEND="wayland", SDL_VIDEODRIVER="wayland",
                             SDL_VIDEO_DRIVER="wayland", WAYLAND_DEBUG="client")
            yield mode + ",gl=on", ["-full-screen"], guest_env, wayland_scanout
        finally:
            process.terminate()
            try:
                process.wait(5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait()


def capture(scanout, size, path, still=False):
    rgb = scanout(size)
    width, height = size
    path.write_bytes(f"P6\n{width} {height}\n255\n".encode() + rgb)
    # A colourful firmware screen should still fail the launcher and motion tests.
    samples = [tuple(rgb[i:i+3]) for i in range(0, len(rgb), 3 * 83)]
    require(len(set(samples)) >= 16 and max(map(max, samples)) > 140,
            f"Blank or low-detail scanout: {path}")
    # A flipped layer scissor can leave black rectangles while retaining
    # the full wallpaper, animated tilt and a completely functional shell.
    require(sum(max(p) < 4 for p in samples) < len(samples) * .01,
            f"Black regions in desktop layers: {path}")
    if still and width >= 800:
        # Files and System start minimized on narrow desktops. The moving
        # Terminal covers both during the workload, so check stationary frames.
        for name, row in (("Files", 30), ("System", 70)):
            points = [3 * (y * width + x)
                      for y in range(height * (row-5)//100, height * (row+5)//100, 5)
                      for x in range(width * 78//100, width * 95//100, 5)]
            require(sum(min(rgb[i:i+3]) > 190 for i in points) > len(points) * .25,
                    f"Missing {name} window contents: {path}")
    return rgb


def changed(a, b, size, launcher=False):
    width, height = size
    # The launcher opens over the lower left. This catches flipped scanouts too.
    x0, y0, x1, y1 = (16, height-142, 204, height-52) if launcher else (0, 0, width, height)
    total = count = 0
    for y in range(y0, y1, 6):
        for x in range(x0, x1, 6):
            i = 3 * (y * width + x)
            count += any(abs(a[j]-b[j]) > 12 for j in range(i, i+3))
            total += 1
    return round(count / total, 4)


def top_edge_slope(frame, size):
    # During a GPU turn, the uniform backdrop ends at a different height
    # on either side of the image. A sliding window alone cannot do this.
    width, height = size

    def inset(x):
        for y in range(height // 4):
            i = 3 * (x + width * y)
            if frame[i:i+3] != frame[:3]:
                return y
        return height // 4

    return inset(width * 3 // 4) - inset(width // 4)


def drm_counters(pid):
    """Per-QEMU DRM engine nanoseconds. Duplicate descriptors share a client."""
    counters = {}
    for path in Path(f"/proc/{pid}/fdinfo").glob("*"):
        try:
            text = path.read_text()
        except OSError:
            continue
        data = dict(re.findall(r"^drm-([\w-]+):\s*([^\n]+)", text, re.M))
        if "client-id" not in data or "driver" not in data:
            continue
        client = (data["driver"], data.get("pdev", ""), data["client-id"])
        for key, value in data.items():
            if key.startswith("engine-") and value.endswith(" ns"):
                counters[client, key] = int(value.split()[0])
    return counters


def engine_delta(before, after):
    totals = {}
    for (client, key), ns in after.items():
        delta = ns - before.get((client, key), 0)
        if delta > 0:
            label = client[0] + "/" + key.removeprefix("engine-")
            totals[label] = totals.get(label, 0) + delta
    return {label: round(ns/1e6, 3) for label, ns in totals.items()}


def wait_line(vm, offset, prefix, seconds):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        text = vm.log()[offset:]
        require("KERNEL FAULT" not in text and vm.process.poll() is None, text)
        match = re.search("^" + re.escape(prefix) + r".*\n", text, re.M)
        if match:
            return match[0].strip()
        time.sleep(.004)
    raise AssertionError(f"Timed out waiting for {prefix!r} in {vm.serial}\n{text}")


def submissions(log, offset):
    # Count QEMU's buffer attachments to its busiest Wayland surface. These
    # can include duplicate content and need not reach a physical monitor.
    with log.open("rb") as stream:
        stream.seek(offset)
        ids = re.findall(rb"wl_surface[#@](\d+)\.attach\(wl_buffer", stream.read())
    return max(Counter(ids).values(), default=0)


def benchmark(vm, scanout, size, rate, mode, full):
    vm.text(f"bench full {rate}" if full else f"bench {rate}", enter=False)
    offset = len(vm.log())
    before = drm_counters(vm.process.pid)
    log_offset = vm.stderr.stat().st_size
    start = time.monotonic()
    vm.hmp("sendkey ret 15")
    marker = wait_line(vm, offset, f"BENCH START hz={rate}", 5)
    require((" full=1" in marker) == full, marker)
    frames = []
    for delay, label in ((.16, "start"), (.65, "middle"), (1.14, "sweep")):
        time.sleep(max(0, start + delay - time.monotonic()))
        frames.append(capture(scanout, size, vm.output / f"{rate}-{label}.ppm"))
    line = wait_line(vm, offset, "BENCH DONE ", 30)
    elapsed = time.monotonic() - start
    buffers = submissions(vm.stderr, log_offset) if mode in ("sdl", "gtk") else None
    if buffers is not None:
        require(buffers > 1, f"Missing Wayland submissions in {vm.stderr}")
    engines = engine_delta(before, drm_counters(vm.process.pid))
    stats = dict((key, int(value)) for key, value in re.findall(r"(\w+)=(\d+)", line))
    ms, count = stats["elapsed_ms"], stats["frames"]
    require(stats["hz"] == rate and ms >= 5000 and count > 1, line)
    require(stats.get("full", 0) == int(full), line)
    if full and mode != "vga":
        require(stats["presented_kib"] >= size[0]*size[1]*4//1024*count,
                f"Missing complete uploads in full repaint run: {line}")
    require(stats["max_ms"] <= stats["work_ms"] <= ms, line)
    require(stats["fps_x10"] == (count*10000 + ms//2)//ms, line)
    require(stats["missed"] == max(0, ms*rate//1000 - count), line)
    fraction = changed(frames[0], frames[-1], size)
    require(fraction > .01, f"{rate} Hz sweep did not move the visible desktop")
    slopes = [top_edge_slope(frame, size) for frame in frames]
    if mode != "vga":
        require(max(slopes)-min(slopes) > size[1] * .01, "Missing perspective effect")
    return dict(**stats, host_ms=round(elapsed*1000, 1), host_fps=round(count/elapsed, 2),
                wayland_buffers=buffers, wayland_hz=round(buffers/elapsed, 2) if buffers else None,
                motion_fraction=fraction, edge_delta_px=slopes, drm_engine_ms=engines)


def exercise(args, backend, accel):
    gpu = backend == "virgl"
    output = args.output / backend
    mode = args.display if gpu else "vga"
    with screen(args, mode, output) as (display, options, env, scanout):
        extra = ["-accel", accel, "-nic", "none", *options]
        if gpu:
            extra.extend(["-device", "virtio-vga-gl"])
        with VM(args.image, output, name=backend, qemu="qemu-system-x86_64",
                cpu="host" if accel == "kvm" else "max", extra_args=extra,
                vga="none" if gpu else "std", memory=args.memory, display=display, env=env) as vm:
            vm.wait_text("Desktop ready", 20)
            vm.shell("uname", "VibeOS")
            build = re.search(r"^VibeOS .* / build ([0-9a-fA-F]+)$", vm.log(), re.M)
            vm.shell("video", "VIDEO ")
            dimensions = re.search(r"VIDEO (\d+)x(\d+)x32", vm.log())
            require(dimensions, f"No 32-bit desktop in {vm.serial}")
            size = tuple(map(int, dimensions.groups()))
            desktop = capture(scanout, size, output / "desktop.ppm", still=True)
            marker = "GPU: VirGL active" if gpu else "GPU: VGA fallback"
            require(marker in vm.log(), f"Missing {marker!r} in {vm.serial}")
            layered = "GPU window layers and cached motion." in vm.log()
            if gpu and args.memory >= 128:
                require(layered, f"Expected per-window GPU layers in {vm.serial}")
            vm.key("f1", .4)
            launcher = capture(scanout, size, output / "launcher.ppm", still=True)
            fraction = changed(desktop, launcher, size, launcher=True)
            require(fraction > .10, "Launcher did not appear at the bottom left")
            vm.key("esc", .35)
            runs = []
            for rate in args.rates:
                row = benchmark(vm, scanout, size, rate, mode, args.full)
                runs.append(row)
                host = f"{row['wayland_hz']:.2f} Wayland buffers/s, " if row['wayland_hz'] else ""
                print(f"{mode} {rate} Hz target: {row['frames']} frames, "
                      f"{row['fps_x10']/10:.1f} guest FPS, {row['host_fps']:.2f} host-timed FPS, "
                      f"{host}{row['missed']} missed guest slots, DRM engine ms {row['drm_engine_ms']}",
                      flush=True)
            vm.shell("echo graphics-ok", "\ngraphics-ok\n")
            capture(scanout, size, output / "restored.ppm", still=True)
            require("KERNEL FAULT" not in vm.log(), vm.log())
            if gpu:
                require("GPU: VGA fallback" not in vm.log(), vm.log())
            require(vm.process.poll() is None, f"QEMU stopped during {backend}")
        if vm.process.returncode:
            print(f"WARNING: QEMU exited with {vm.process.returncode} during {backend} teardown "
                  f"after the last capture. See {vm.stderr}", file=sys.stderr)
        return dict(backend=backend, display=mode, size=size, acceleration=accel, memory_mib=args.memory,
                    guest_build=build[1] if build else None,
                    rendernode=args.rendernode if gpu else None, launcher_fraction=fraction,
                    window_layers=layered, runs=runs, qemu_exit=vm.process.returncode)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", type=Path, default=Path("build/graphics-test"))
    parser.add_argument("--backend", choices=("auto", "all", "virgl", "vga"), default="auto")
    parser.add_argument("--display", choices=("auto", "sdl", "gtk", "egl"), default="auto",
                        help="VirGL display. SDL and GTK use an isolated headless Wayland compositor")
    parser.add_argument("--rates", type=int, nargs="+", choices=(60, 120), default=[60, 120])
    parser.add_argument("--rendernode", default="/dev/dri/renderD128")
    parser.add_argument("--memory", type=int, default=256)
    parser.add_argument("--full", action="store_true",
                        help="Force a full desktop repaint on every animation frame")
    parser.add_argument("--min-ratio", type=float, default=0,
                        help="Minimum fraction of target for host-timed FPS and Wayland submissions")
    args = parser.parse_args()
    accel = "kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg"
    if args.backend == "auto":
        if accel == "kvm" and os.access(args.rendernode, os.R_OK | os.W_OK):
            args.backend = "all"
        else:
            print("Skipping VirGL because KVM or the specified DRM render node is unavailable")
            args.backend = "vga"
    if args.backend != "vga" and accel != "kvm":
        parser.error("VirGL measurements require KVM")
    if args.display == "auto":
        wayland_tools = all(shutil.which(x) for x in ("sway", "swaymsg", "grim"))
        args.display = "sdl" if wayland_tools else "egl"
    args.output.mkdir(parents=True, exist_ok=True)
    report = args.output / "results.json"
    version = subprocess.check_output(["qemu-system-x86_64", "--version"], text=True).splitlines()[0]
    result = dict(qemu=version, tests=[], passed=False)
    report.write_text(json.dumps(result, indent=2) + "\n")
    for backend in (["vga", "virgl"] if args.backend == "all" else [args.backend]):
        result["tests"].append(exercise(args, backend, accel))
        report.write_text(json.dumps(result, indent=2) + "\n")
    for record in result["tests"]:
        require(record["qemu_exit"] == 0, f"QEMU failed during {record['display']} teardown")
        for row in record["runs"]:
            measured = min(row["host_fps"], row["wayland_hz"] or row["host_fps"])
            require(measured >= row["hz"] * args.min_ratio,
                    f"{record['backend']} at {row['hz']} Hz below requested minimum")
    result["passed"] = True
    report.write_text(json.dumps(result, indent=2) + "\n")
    print(f"PASS: scanout observations and timing data in {report}")


if __name__ == "__main__":
    main()
