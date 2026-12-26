#!/usr/bin/env python3
"""Boot a disposable VibeOS disk in VMware Workstation and exercise about:vibeos.

Uses vmrun, gvnccapture and ImageMagick. The temporary console listens only
on host loopback. A static HTML/CSS/JS fixture is bound to vmnet8 unless
--offline is selected. No VMware Tools installation is needed.
"""

import argparse
from contextlib import contextmanager, nullcontext
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
from pathlib import Path
import re
import runpy
import shutil
import signal
import socket
import struct
import subprocess
import tempfile
import threading
import time
import zipfile

ROOT = Path(__file__).resolve().parents[1]
ws = runpy.run_path(str(ROOT / "scripts/test-vmware.py"))
wait_for = ws["wait_for"]

FILES = {
    "/guide.html": ("text/html", b"""<!doctype html><html><head>
    <title>Workstation test</title><link rel="stylesheet" href="theme.css"></head>
    <body><h1>VibeOS on VMware Workstation</h1><p id="score">Waiting for script</p>
    <p>HTML, styling and script served on the VMware NAT network.</p>
    <script src="app.js"></script></body></html>"""),
    "/theme.css": ("text/css", b"h1 { background-color:#213d69; color:#ffffff; padding:14px }"),
    "/app.js": ("text/javascript", b"document.getElementById('score').textContent = 'Browser value ' + (6 * 7);"),
}


class Fixture(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        if self.path not in FILES:
            self.send_error(404)
            return
        mime, body = FILES[self.path]
        self.server.requests.append(self.path)
        self.send_response(200)
        self.send_header("Content-Type", mime)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)


@contextmanager
def site(port):
    result = subprocess.run(["ip", "-j", "-4", "addr", "show", "vmnet8"], capture_output=True)
    interfaces = json.loads(result.stdout or "[]")
    if not interfaces or not interfaces[0]["addr_info"]:
        raise RuntimeError("VMware NAT is unavailable. Use --offline to exercise the local guide.")
    ip = interfaces[0]["addr_info"][0]["local"]
    with ThreadingHTTPServer((ip, port), Fixture) as server:
        server.requests = []
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield server
        finally:
            server.shutdown()
            thread.join()


def running(vmx):
    output = subprocess.check_output(["vmrun", "-T", "ws", "list"], text=True, timeout=20)
    return str(vmx) in output.splitlines()


def configure(source, vmx, port, offline):
    image = vmx.with_suffix(".img")
    vmdk = vmx.with_suffix(".vmdk")
    packaged = source.suffix.lower() == ".zip"
    if packaged:
        # Boot the complete packaged disk, including the game volume. Never
        # extract arbitrary paths or let a package point at host devices.
        with zipfile.ZipFile(source) as archive:
            with archive.open(image.name) as original, image.open("xb") as disk:
                shutil.copyfileobj(original, disk)
            expected = {file: archive.read(file.name) for file in (vmx, vmdk)}
        with image.open("rb") as disk:
            disk.seek(2048 * 512)
            if any(disk.read(2048 * 512)):
                raise AssertionError("Expected a fresh package with empty account and filesystem metadata")
    else:
        ws["copy_test_image"](source, image)
    subprocess.run(["sh", ROOT / "scripts/mkvmdk.sh", image, vmdk], check=True)
    subprocess.run(["sh", ROOT / "scripts/mkvmx.sh", vmx], check=True)
    if packaged and any(path.read_bytes() != content for path, content in expected.items()):
        raise AssertionError("Packaged VMX or VMDK differs from the Workstation template for this build")
    config = vmx.read_text()
    for item in ('guestOS = "other-64"', 'memsize = "512"', 'ide0:0.fileName = "vibeos.vmdk"'):
        if item not in config.splitlines():
            raise AssertionError(f"Expected VMX setting {item}")
    config = re.sub(r"(?im)^sound\.present\s*=.*$", 'sound.present = "FALSE"', config)
    config = re.sub(r"(?im)^\s*serial1\..*\n", "", config)
    if offline:
        config = re.sub(r"(?im)^ethernet0\.startConnected\s*=.*$", 'ethernet0.startConnected = "FALSE"', config)
    vmx.write_text(config + '\nRemoteDisplay.vnc.enabled = "TRUE"\n'
                  'RemoteDisplay.vnc.ip = "127.0.0.1"\n'
                  f'RemoteDisplay.vnc.port = "{port}"\nmsg.autoAnswer = "TRUE"\n')


@contextmanager
def mock_codex(vmx):
    host = runpy.run_path(str(ROOT / "scripts/run-workstation.py"))
    with tempfile.TemporaryDirectory(prefix="vibeos-test-", dir="/tmp") as folder:
        endpoint = Path(folder) / "bridge.sock"
        with host["bridge"](endpoint, codex=ROOT / "tests/codex_stub.py"):
            with vmx.open("a") as config:
                config.write("\n".join(host["settings"](endpoint)) + "\n")
            yield


def capture(port, path, size):
    # vmrun captureScreen requires a Tools login on Workstation 26. Its
    # built-in RFB console exposes the host's actual scanout without Tools.
    time.sleep(.35)
    subprocess.run(["gvnccapture", "-q", f"127.0.0.1:{port-5900}", path],
                   check=True, timeout=10)
    with path.open("rb") as file:
        if struct.unpack("!II", file.read(24)[16:24]) != size:
            raise AssertionError(f"Console size differs from guest {size}")
    pixels = subprocess.check_output(["magick", path, "-depth", "8", "rgb:-"], timeout=10)
    if len(pixels) != size[0] * size[1] * 3 or len(set(pixels[::251])) < 32:
        raise AssertionError(f"Blank or truncated screen in {path}")
    return pixels


def click_demo(console, pixels, width):
    # Find the green button in the rendered guide rather than relying on
    # a particular font size or window placement.
    green = bytes.fromhex("126854") * 8
    first, last = pixels.find(green), pixels.rfind(green)
    if first < 0 or first % 3:
        raise AssertionError("Missing JavaScript demo button in guide")
    x = first // 3 % width + 20
    y = (first // (3 * width) + last // (3 * width)) // 2
    for buttons in (0, 1, 0):
        console.socket.sendall(struct.pack("!BBHH", 5, buttons, x, y))
        time.sleep(.12)


def exercise(args, vmx, port):
    log = vmx.with_name("vibeos-serial.log")

    def serial():
        return log.read_text(errors="replace")

    def shell(line, expected):
        position = len(serial())
        console.text(line + "\n")
        wait_for(log, expected, position, 20)
        return serial()[position:]

    def copy_page(expected):
        console.ctrl("a")
        console.ctrl("c")
        console.key(ws["ESC"])
        start = len(serial())
        console.text("edit /home/user/ws-guide\n")
        console.ctrl("a")
        console.ctrl("v")
        console.ctrl("s")
        wait_for(log, "EDITOR SAVED", start)
        console.key(ws["ESC"])
        return shell("cat /home/user/ws-guide", expected)

    wait_for(log, "x32 buffered", seconds=40)
    size = tuple(map(int, re.search(r"Graphics (\d+)x(\d+)x32", serial()).groups()))
    console = ws["Console"](port)
    try:
        login = ws["login"](console, log, setup_capture=lambda: capture(port, args.output / "setup.png", size))
        for marker in ("SVGA II FIFO:", "vmmouse absolute pointer enabled", "ELF64: 2 slots", "ELF64: ready"):
            if marker not in serial():
                raise AssertionError(f"Missing {marker} in {log}")
        desktop = capture(port, args.output / "desktop.png", size)
        shell("uname", " / build ")
        shell("video", "SVGA II 2D FIFO updates:")
        redraws = []
        if args.bench:
            for target in (60, 120):
                report = shell(f"bench full {target}", f"Last full redraw at {target} Hz")
                line = next(line for line in report.splitlines() if line.startswith("BENCH DONE "))
                metrics = {key: int(value) for key, value in re.findall(r"(\w+)=(\d+)", line)}
                if metrics["hz"] != target or not metrics["full"] or metrics["elapsed_ms"] < 5000:
                    raise AssertionError(f"Invalid full-redraw benchmark {line}")
                redraws.append(metrics)
            shell("perf", "PIT: 1000 Hz")
            capture(port, args.output / "bench.png", size)
        transcript = shell("browser about:vibeos", " links\n")
        if "ELF64: started /bin/lady" not in transcript or "ELF64: exit 0" not in transcript:
            raise AssertionError(f"Native reader did not exit successfully\n{transcript}")
        page = re.search(r"LibWeb HTML: (\d+) bytes, (\d+) links", transcript)
        if not page or int(page[1]) < 100 or int(page[2]) < 1:
            raise AssertionError(f"Missing guide text or links\n{transcript}")
        guide = capture(port, args.output / "guide.png", size)
        samples = range(0, len(guide), 97)
        changed = sum(abs(desktop[i] - guide[i]) > 15 for i in samples) / len(samples)
        if changed < .1:
            raise AssertionError("Guide did not appear on the Workstation console")
        rich = "Rich page:" in transcript
        if not args.allow_text and (not rich or guide.count(bytes.fromhex("183451")) < 1000):
            raise AssertionError("Missing rich layout or styled header")
        if args.click:
            start = len(serial())
            click_demo(console, guide, size[0])
            wait_for(log, "LibWeb: click ", start)
            wait_for(log, "LibWeb HTML:", start)
            capture(port, args.output / "clicked.png", size)
        # Copy the rendered text into Editor and read it back through the
        # guest shell, so a successful parse alone cannot pass the check.
        saved = copy_page("Times clicked: 1" if args.click else "Welcome to VibeOS")
        if "Welcome to VibeOS" not in saved or "getElementById" in saved:
            raise AssertionError(f"Unexpected guide contents\n{saved}")
        requests = []
        if not args.offline:
            with site(args.port) as server:
                ip, http_port = server.server_address
                start = len(serial())
                shell(f"browser http://{ip}:{http_port}/guide.html", "Browser: HTTP 200")
                if rich:
                    wait_for(log, "LibWeb resources: 2 loaded, 0 failed", start, 35)
                    start = serial().index("LibWeb resources:", start)
                wait_for(log, "LibWeb HTML:", start)
                net = capture(port, args.output / "network.png", size)
                requests = server.requests
                if rich and (sorted(requests) != sorted(FILES) or net.count(bytes.fromhex("213d69")) < 500):
                    raise AssertionError(f"Missing network stylesheet or resource, got {requests}")
                saved = copy_page("Browser value 42" if rich else "VibeOS on VMware Workstation")
                if rich and "Waiting for script" in saved:
                    raise AssertionError("The downloaded script did not update the page")
        if args.codex_stub:
            shell("codex status", "Codex: host bridge online.")
            shell("codex hello", "VibeOS bridge online")
            shell("codex new demo.c hello", "Codex: saved /home/user/demo.c")
            shell("cat /home/user/demo.c", 'puts("Hello from VibeOS!")')
            compiled = shell("cc /home/user/demo.c /home/user/demo", "ELF64: exit 0")
            output = shell("run /home/user/demo", "ELF64: exit 0")
            if "cc: wrote /home/user/demo" not in compiled or "\nHello from VibeOS!\n" not in output:
                raise AssertionError("The guest did not compile and run the local stub's program")
            capture(port, args.output / "codex-stub.png", size)
            if args.vibe:
                shell("codex new hello.vibe hello", "Codex: saved /home/user/hello.vibe")
                checked = shell("vibe check /home/user/hello.vibe", "ELF64: exit 0")
                if "vibe: check passed" not in checked:
                    raise AssertionError(f"Guest Vibe source check failed\n{checked}")
                start = len(serial())
                shell("vibe run /home/user/hello.vibe", "\nHello from Vibe!\n")
                wait_for(log, "ELF64: exit 0", start)
                capture(port, args.output / "codex-vibe.png", size)
        if args.canvas:
            shell("cc /share/palette.c /home/user/palette", "ELF64: exit 0")
            shell("run /home/user/palette", "Canvas: 640x360")
            ember = capture(port, args.output / "palette.png", size)
            console.key(ord("2"))
            lagoon = capture(port, args.output / "palette-lagoon.png", size)
            if ember.count(bytes.fromhex("d85f54")) < 1000 or lagoon.count(bytes.fromhex("087d86")) < 1000:
                raise AssertionError("Palette did not display both scenes on the Terminal canvas")
            start = len(serial())
            console.key(ord("q"))
            wait_for(log, "ELF64: exit 0", start)
        if args.vibe:
            shell("vibe run /share/orbit.vibe", "Canvas: 640x360")
            solar = capture(port, args.output / "orbit.png", size)
            console.key(ord("2"))
            aurora = capture(port, args.output / "orbit-aurora.png", size)
            planet = bytes.fromhex("79e9ef") * 4
            if (solar.count(bytes.fromhex("091327")) < 1000 or
                    aurora.count(bytes.fromhex("06232c")) < 1000 or
                    planet not in solar or planet not in aurora or solar.find(planet) == aurora.find(planet)):
                raise AssertionError("Expected Orbit to move its planet and change the sky color")
            start = len(serial())
            console.key(ord("q"))
            wait_for(log, "ELF64: exit 0", start)
        shell("shutdown", "Powering off VibeOS")
    finally:
        console.close()
    deadline = time.monotonic() + 15
    while running(vmx):
        if time.monotonic() > deadline:
            raise AssertionError("Guest did not shut down through ACPI")
        time.sleep(.15)
    if "KERNEL FAULT" in serial() or "ELF64: fault" in serial():
        raise AssertionError("Guest or native process faulted")
    return dict(guest_build=re.search(r" / build ([0-9a-f]+)", serial())[1],
                display=size, memory_mib=512, text_bytes=int(page[1]), links=int(page[2]),
                changed_fraction=round(changed, 4), login=login, rich=rich, click=args.click,
                requests=requests, codex_stub=args.codex_stub, canvas=args.canvas, vibe=args.vibe,
                full_redraws=redraws, shutdown=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path, help="VibeOS raw disk or freshly packaged vibeos-desktop.zip")
    parser.add_argument("--output", type=Path, default=Path("build/workstation-check"))
    parser.add_argument("--offline", action="store_true", help="Disconnect the temporary VM and skip vmnet8 checks")
    parser.add_argument("--codex-stub", action="store_true",
                        help="Test the COM2 bridge and guest C compiler with the offline Codex fixture")
    parser.add_argument("--bench", action="store_true",
                        help="Measure five seconds of guest full redraws each at the 60 and 120 Hz targets")
    parser.add_argument("--canvas", action="store_true",
                        help="Compile Palette in the guest, change its scene and check both displayed frames")
    parser.add_argument("--vibe", action="store_true",
                        help="Run Orbit in Vibe and, with --codex-stub, check and run generated Vibe source")
    parser.add_argument("--port", type=int, default=53317, help="Host HTTP fixture port on vmnet8")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--allow-text", action="store_true", help="Also accept the earlier text-only LibWeb guide")
    mode.add_argument("--click", action="store_true", help="Click the guide's JavaScript demo and verify its result")
    args = parser.parse_args()
    commands = ["vmrun", "vmware", "gvnccapture", "magick"]
    if not args.offline:
        commands.append("ip")
    for tool in commands:
        if not shutil.which(tool):
            parser.error(f"Missing command {tool}")
    version = subprocess.check_output(["vmware", "--version"], text=True, timeout=15).strip()
    args.output.mkdir(parents=True, exist_ok=True)
    # A closed terminal should still release the mock bridge and test VM.
    def interrupted(*unused):
        raise KeyboardInterrupt
    signal.signal(signal.SIGTERM, interrupted)
    signal.signal(signal.SIGHUP, interrupted)
    folder = Path(tempfile.mkdtemp(prefix="guest-", dir=args.output.resolve()))
    vmx = folder / "vibeos.vmx"
    try:
        with socket.socket() as reserve:
            reserve.bind(("127.0.0.1", 0))
            port = reserve.getsockname()[1]
            configure(args.image, vmx, port, args.offline)
        with mock_codex(vmx) if args.codex_stub else nullcontext():
            subprocess.run(["vmrun", "-T", "ws", "start", vmx, "nogui"], check=True, timeout=60)
            report = dict(workstation=version, source=str(args.image), **exercise(args, vmx, port))
        (args.output / "results.json").write_text(json.dumps(report, indent=2) + "\n")
        print("PASS", report)
    finally:
        if vmx.exists() and running(vmx):
            subprocess.run(["vmrun", "-T", "ws", "stop", vmx, "hard"], check=True, timeout=30)
        if (folder / "vibeos-serial.log").exists():
            shutil.copyfile(folder / "vibeos-serial.log", args.output / "guest.log")
        if not vmx.exists() or not running(vmx):
            shutil.rmtree(folder)


if __name__ == "__main__":
    main()
