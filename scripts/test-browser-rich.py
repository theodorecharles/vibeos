#!/usr/bin/env python3
"""Exercise the rich LibWeb page pipeline in an isolated QEMU snapshot."""

import argparse
from contextlib import contextmanager, nullcontext
import gzip
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import re
import runpy
import subprocess
import tempfile
import threading
import time
from urllib.parse import parse_qsl, urlsplit
import zlib

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]
pointer = runpy.run_path(str(Path(__file__).with_name("test-desktop.py")))["pointer"]
png_fixture = runpy.run_path(str(Path(__file__).with_name("test-browser.py")))["png_fixture"]
copy_test_image = runpy.run_path(str(Path(__file__).with_name("test-vmware.py")))["copy_test_image"]

# The image consists of two colored pixels. Rendering both large swatches
# requires fetching and scaling the PNG, not just painting fallback text.
ARTICLE = b"""<!doctype html><html><head>
<title>Field journal</title>
<link rel="stylesheet" href="/theme.css">
<link rel="stylesheet" href="http://10.0.2.2:PORT/blocked.css">
<style>h1 { text-transform:uppercase; font-size:24px; }</style>
</head><body>
<h1>Orchard census</h1>
<p class="private">hidden_by_stylesheet</p>
<img src="badge.png" alt="Field badge" width="48" height="32">
<div class="summary">
<p id="day">pending_inline</p>
<p id="total">pending_external</p>
<p id="status">Awaiting update</p>
</div>
<script>document.getElementById('day').textContent = 'Field notes ready';</script>
<script src="/app.js"></script>
<p id="change" onclick="document.getElementById('status').textContent='Notes updated'">Update notes</p>
<a href="forms?from=orchard&amp;id=42">Enter a count</a>
</body></html>"""

THEME = b"""
body { background-color:#e7f2fe; color:#183050; }
h1 { background-color:#432d82; color:#ffffff; padding:10px; border-radius:9px; }
.summary { display:flex; gap:10px; }
.summary p { padding:14px; border-radius:8px; font-weight:bold; }
#day { background-color:#d3e2fb; }
#total { background-color:#ffe3aa; }
#status { background-color:#c3e9d8; }
#change { background-color:#0a746c; color:#ffffff; padding:10px; border-radius:8px; }
.private { display:none; }
"""

SCRIPT = b"document.getElementById('total').textContent = 'Count ' + (6 * 7);"

FORM = b"""<!doctype html><h1>Enter a count</h1>
<form action="/save" method="post">
<p>Crop <input type="text" name="query" value="before"></p>
<input type="hidden" name="token" value="a&amp;b">
<p><input type="checkbox" name="agree" checked value="1"> Verified count</p>
<p>Section <input type="radio" name="section" value="east"> East
<input type="radio" name="section" value="west" checked> West</p>
<p>Season <select name="season">
<option value="spring">Spring</option><option value="autumn" selected>Autumn</option>
</select></p>
<p>Notes <textarea name="notes">Picked today</textarea></p>
<p>Locked <input type="text" name="ignore" disabled value="skip"></p>
<button type="submit">Save</button></form>"""

SEARCH = b"""<!doctype html><h1>Saved</h1>
<form action="/lookup" method="get">
<p>Search <input name="term" value="replace"></p>
<p><input type="checkbox" name="tags" checked value="yes"> Include tags</p>
<button type="submit">Find</button></form>"""


class Site(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def respond(self, body, mime="text/html", encoding=None, cookie=False):
        self.send_response(200)
        self.send_header("Content-Type", mime)
        if encoding:
            body = gzip.compress(body, mtime=0) if encoding == "gzip" else zlib.compress(body)
            self.send_header("Content-Encoding", encoding)
        if cookie:
            self.send_header("Set-Cookie", "vibe_test=abc; Path=/; HttpOnly; SameSite=Lax")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def record(self):
        length = int(self.headers.get("Content-Length", 0))
        self.server.events.append({
            "method": self.command, "path": self.path,
            "body": self.rfile.read(length).decode("ascii"),
            "cookie": self.headers.get("Cookie", ""),
            "content_type": self.headers.get_content_type(),
        })

    def do_GET(self):
        self.record()
        path = urlsplit(self.path).path
        if path == "/article":
            port = str(self.server.other_port).encode("ascii")
            self.respond(ARTICLE.replace(b"PORT", port), encoding="gzip", cookie=True)
        elif path == "/theme.css":
            self.respond(THEME, "text/css", encoding="deflate")
        elif path == "/app.js":
            self.respond(SCRIPT, "text/javascript")
        elif path == "/badge.png":
            self.respond(png_fixture(), "image/png")
        elif path == "/forms":
            self.respond(FORM)
        elif path == "/lookup":
            self.respond(b"<h1>Search complete</h1>")
        else:
            self.send_error(404)

    def do_POST(self):
        self.record()
        if self.path == "/save":
            self.respond(SEARCH)
        else:
            self.send_error(404)


@contextmanager
def local_site():
    with ThreadingHTTPServer(("127.0.0.1", 0), Site) as server:
        server.events = []
        thread = threading.Thread(target=server.serve_forever, daemon=True)
        thread.start()
        try:
            yield server
        finally:
            server.shutdown()
            thread.join()


def wait_page(vm, start, *before):
    # A worker may already have finished by the time the keypress returns.
    # Consume markers in order to avoid mistaking the first pass for reflow.
    for marker in (*before, "Rich page:", "LibWeb HTML:"):
        vm.wait_text(marker, seconds=35, start=start)
        start = vm.log().index(marker, start) + len(marker)


def check_screen(path):
    header, size, depth, pixels = path.read_bytes().split(b"\n", 3)
    width, height = map(int, size.split())
    assert header == b"P6" and depth == b"255" and len(pixels) == width * height * 3
    for color, minimum in (("432d82", 1500), ("256fb8", 100), ("fa9c35", 100)):
        count = pixels.count(bytes.fromhex(color))
        assert count >= minimum, f"Missing #{color} pixels in article, observed {count}"

    # Equal-width flex items should start on the same row in source order.
    cards = [pixels.find(bytes.fromhex(color) * 8) for color in ("d3e2fb", "ffe3aa", "c3e9d8")]
    assert 0 <= cards[0] < cards[1] < cards[2], cards
    assert cards[2] // (width * 3) == cards[0] // (width * 3), cards

    # Derive the target from the painted paragraph so the click also checks
    # agreement between DOM hit testing and screen geometry at any mode.
    band = bytes.fromhex("0a746c") * 8
    first, last = pixels.find(band), pixels.rfind(band)
    assert first >= 0 and first % 3 == 0, "Missing styled click target"
    x = first // 3 % width + 16
    y = (first // (3 * width) + last // (3 * width)) // 2
    return (x, y, width, height), pixels.count(bytes.fromhex("432d82"))


def check_clipboard(vm):
    # Round-trip through the guest editor. Looking only at the HTTP body
    # cannot distinguish script execution from literal source text.
    vm.key("ctrl-a")
    vm.key("ctrl-c")
    vm.key("esc")
    vm.shell("edit /home/user/rich-check")
    vm.key("ctrl-a")
    vm.key("ctrl-v")
    vm.key("ctrl-s")
    vm.key("esc")
    start = len(vm.log())
    vm.shell("cat /home/user/rich-check", "Enter a count")
    page = vm.log()[start:]
    for value in ("ORCHARD CENSUS", "Field notes ready", "Count 42", "Notes updated"):
        assert value in page, page
    for value in ("hidden_by_stylesheet", "pending_", "getElementById", "Awaiting update"):
        assert value not in page, page
    vm.shell("browser")


def exercise(vm, server, blocked, capture):
    vm.wait_text("ELF64: ready")
    vm.wait_text("absolute pointer enabled")
    start = len(vm.log())
    vm.shell(f"browser http://10.0.2.2:{server.server_port}/article")
    wait_page(vm, start, "Browser: HTTP 200", "LibWeb resources: 3 loaded, 0 failed")
    paths = [event["path"] for event in server.events]
    assert paths[0] == "/article" and sorted(paths[1:]) == ["/app.js", "/badge.png", "/theme.css"], paths
    assert all("vibe_test=abc" in event["cookie"] for event in server.events[1:]), server.events
    assert not blocked.events, blocked.events
    # Reflow from cached resources. The heading's colored background is a
    # more stable size check than comparing individual antialiased glyphs.
    _, normal = check_screen(capture("article"))
    start = len(vm.log())
    vm.key("equal")
    wait_page(vm, start)
    zoom = capture("zoom").read_bytes().count(bytes.fromhex("432d82"))
    assert zoom > normal * 1.2, (zoom, normal)
    start = len(vm.log())
    vm.key("minus")
    wait_page(vm, start)
    target, reset = check_screen(capture("restored"))
    assert abs(reset - normal) < 100, (reset, normal)
    start = len(vm.log())
    pointer(vm, *target, True)
    pointer(vm, *target, False)
    wait_page(vm, start, "LibWeb: click ")
    capture("updated")
    check_clipboard(vm)
    assert len(server.events) == 4, server.events

    start = len(vm.log())
    vm.key("shift-tab")  # The link is last, after the clickable paragraph.
    vm.key("ret")
    wait_page(vm, start, "Browser: HTTP 200")
    assert server.events[-1]["path"] == "/forms?from=orchard&id=42", server.events
    vm.key("ctrl-g")
    vm.key("ctrl-a")
    vm.text("plum + pear", enter=False)
    capture("form")
    start = len(vm.log())
    vm.key("ret")
    wait_page(vm, start, "Browser: HTTP 200")
    event = server.events[-1]
    assert (event["method"], event["path"]) == ("POST", "/save"), event
    assert event["content_type"] == "application/x-www-form-urlencoded", event
    assert parse_qsl(event["body"], keep_blank_values=True) == [
        ("query", "plum + pear"), ("token", "a&b"), ("agree", "1"),
        ("section", "west"), ("season", "autumn"), ("notes", "Picked today")], event
    assert "vibe_test=abc" in event["cookie"], event

    vm.key("ctrl-g")
    vm.key("ctrl-a")
    vm.text("next harvest", enter=False)
    vm.key("tab")
    vm.key("spc")  # Unchecked fields must be left out of the submission.
    vm.key("tab")
    start = len(vm.log())
    vm.key("ret")
    wait_page(vm, start, "Browser: HTTP 200")
    event = server.events[-1]
    parsed = urlsplit(event["path"])
    assert event["method"] == "GET" and parsed.path == "/lookup", event
    assert parse_qsl(parsed.query, keep_blank_values=True) == [("term", "next harvest")], event
    capture("result")
    assert "vibe_test=abc" in event["cookie"], event
    vm.key("ctrl-shift-delete")
    start = len(vm.log())
    vm.key("ctrl-l")
    vm.text(f"http://10.0.2.2:{server.server_port}/lookup")
    wait_page(vm, start, "Browser: HTTP 200")
    event = server.events[-1]
    assert event["path"] == "/lookup" and not event["cookie"], event
    assert not blocked.events, blocked.events
    for failure in ("ELF64: fault", "ELF64: timed out", "KERNEL FAULT"):
        assert failure not in vm.log(), vm.log()


@contextmanager
def guest(args):
    # QMP screendump works on VGA. On VirGL, inspect the actual QEMU window
    # through the same private Wayland compositor as the graphics benchmark.
    if args.virgl:
        gfx = runpy.run_path(str(Path(__file__).with_name("test-graphics.py")))
        screen = gfx["screen"](args, "sdl", args.output)
    else:
        screen = nullcontext(("none", [], None, None))
    with screen as (display, options, env, scanout), tempfile.TemporaryDirectory(prefix="vibe-rich-") as tmp:
        # Boot a clean copy of the kernel and applications without accounts,
        # browser history, or files from the source disk. QEMU also uses -snapshot.
        image = Path(tmp, "test.img")
        copy_test_image(args.image, image)
        extra = ["-accel", args.accel, "-nic", "user,model=e1000", *options]
        if args.virgl:
            extra += ["-device", "virtio-vga-gl"]
        with VM(image, args.output, name=f"rich-{args.accel}", memory=args.memory,
                qemu="qemu-system-x86_64", cpu="host" if args.accel == "kvm" else "max",
                vga="none" if args.virgl else "std", display=display, env=env, extra_args=extra) as vm:
            if args.virgl:
                vm.wait_text("GPU: VirGL active", 20)
                size = tuple(map(int, re.search(r"Graphics (\d+)x(\d+)", vm.log()).groups()))

                def capture(name):
                    time.sleep(.25)
                    path = vm.output / (name + ".ppm")
                    gfx["capture"](scanout, size, path)
                    subprocess.run(["magick", path, path.with_suffix(".png")], check=True)
                    return path
            else:
                capture = vm.screenshot
            yield vm, capture
            if args.virgl:
                assert "VGA fallback" not in vm.log(), vm.log()
        assert vm.process.returncode == 0, vm.process.returncode


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--output", type=Path, default=Path("build/browser-rich"))
    parser.add_argument("--accel", choices=("kvm", "tcg"),
                        default="kvm" if os.access("/dev/kvm", os.R_OK | os.W_OK) else "tcg")
    parser.add_argument("--memory", type=int, choices=(256, 512), default=512,
                        help="guest RAM in MiB (256 uses a single ELF64 slot)")
    parser.add_argument("--virgl", action="store_true", help="test GPU output in a private SDL session")
    parser.add_argument("--rendernode", default="/dev/dri/renderD128")
    args = parser.parse_args()
    with local_site() as server, local_site() as blocked:
        server.other_port = blocked.server_port
        with guest(args) as (vm, capture):
            try:
                exercise(vm, server, blocked, capture)
            except AssertionError:
                if vm.process.poll() is None:
                    capture("failure")
                raise
            finally:
                trace = {"site": server.events, "cross_origin": blocked.events}
                (vm.output / "requests.json").write_text(json.dumps(trace, indent=2) + "\n")
    print(f"PASS ({args.accel}, {args.memory} MiB) LibWeb page, compressed HTML/CSS, image pixels, "
          "external and interactive JS, link, cookie, GET and POST forms, same-origin filtering")


if __name__ == "__main__":
    main()
