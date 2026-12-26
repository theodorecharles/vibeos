#!/usr/bin/env python3
"""Exercise real guest HTTP, forms, tabs, downloads, disconnects and optional public TLS."""
import argparse
import base64
import http.server
from pathlib import Path
import runpy
import shutil
import struct
import wave
import io
import zlib
import tempfile
import threading
import time
import urllib.parse

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]
PAGE = (b"<html><head><title>Local service</title></head><body><h1>Local service</h1>"
        b'<a href="/notice.txt">Open notice</a><form method="GET" action="/lookup">'
        b'<input type="hidden" name="lang" value="en"><input type="search" name="q">'
        b"</form></body></html>")
NOTICE = b"Community network notice.\nNext meeting Friday.\n"
# A 16x8 blue JPEG fixture. Pixel comparisons permit normal JPEG rounding.
JPEG = base64.b64decode(
    "/9j/4AAQSkZJRgABAQAAAQABAAD/2wBDAAMCAgMCAgMDAwMEAwMEBQgFBQQEBQoHBwYIDAoMDAsK"
    "CwsNDhIQDQ4RDgsLEBYQERMUFRUVDA8XGBYUGBIUFRT/2wBDAQMEBAUEBQkFBQkUDQsNFBQUFBQU"
    "FBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBQUFBT/wAARCAAIABADAREA"
    "AhEBAxEB/8QAFQABAQAAAAAAAAAAAAAAAAAAAAf/xAAUEAEAAAAAAAAAAAAAAAAAAAAA/8QAFgEB"
    "AQEAAAAAAAAAAAAAAAAAAAcI/8QAFBEBAAAAAAAAAAAAAAAAAAAAAP/aAAwDAQACEQMRAD8AljQa"
    "GAP/2Q=="
)



def png_fixture():
    def chunk(kind, data):
        return struct.pack(">I", len(data)) + kind + data + struct.pack(">I", zlib.crc32(kind + data))
    return (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 2, 1, 8, 2, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(b"\0\x25\x6f\xb8\xfa\x9c\x35")) + chunk(b"IEND", b""))


def wave_fixture():
    payload = io.BytesIO()
    with wave.open(payload, "wb") as audio:
        audio.setnchannels(1)
        audio.setsampwidth(2)
        audio.setframerate(8000)
        audio.writeframes(b"".join(struct.pack("<h", 11000 if i % 32 < 16 else -11000) for i in range(4000)))
    return payload.getvalue()


def assert_image(vm, name, jpeg=False):
    with vm.screenshot(name).open("rb") as ppm:
        assert ppm.readline().strip() == b"P6"
        w, h = map(int, ppm.readline().split())
        assert ppm.readline().strip() == b"255"
        pixels = ppm.read()
    for x, expected in [(w // 3, b"\x25\x6f\xb8"), (2 * w // 3, b"\xfa\x9c\x35")]:
        pos = (h // 2 * w + x) * 3
        observed = pixels[pos:pos + 3]
        if jpeg: expected = b"\x25\x6f\xb8"
        assert max(abs(a-b) for a,b in zip(observed, expected)) <= (3 if jpeg else 0), (name, x, observed, expected)


class Service(http.server.BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        self.server.requests.append(self.path)
        route = urllib.parse.urlsplit(self.path)
        if route.path == "/slow":
            self.send_response(200)
            self.send_header("Content-Length", "20")
            self.end_headers()
            self.wfile.write(b"x")
            self.server.slow_started.set()
            self.server.finish_slow.wait(20)
            return
        if route.path == "/short":
            self.send_response(200)
            self.send_header("Content-Length", "1000")
            self.end_headers()
            self.wfile.write(b"incomplete")
            return
        if route.path == "/redirect":
            self.send_response(302)
            self.send_header("Location", "/notice.txt")
            self.send_header("Content-Length", "0")
            self.end_headers()
            return
        if route.path == "/":
            data, content = PAGE, "text/html"
        elif route.path == "/chime.wav":
            data, content = wave_fixture(), "audio/wav"
        elif route.path == "/badge.jpg":
            data, content = JPEG, "image/jpeg"
        elif route.path == "/badge.png":
            data, content = png_fixture(), "image/png"
        elif route.path == "/lookup":
            query = urllib.parse.parse_qs(route.query)
            data = f"Result for {query.get('q', [''])[0]} language {query.get('lang', [''])[0]}\n".encode()
            content = "text/plain"
        else:
            data, content = NOTICE, "text/plain"
        self.send_response(200)
        self.send_header("Content-Type", content)
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        chunk_size = 23 if len(data) < 1024 else 1024
        for i in range(0, len(data), chunk_size):
            chunk = data[i:i + chunk_size]
            self.wfile.write(f"{len(chunk):x}\r\n".encode() + chunk + b"\r\n")
        self.wfile.write(b"0\r\n\r\n")


def navigate(vm, address, expected="Browser: HTTP 200"):
    offset = len(vm.log())
    vm.key("ctrl-l")
    vm.text(address)
    vm.wait_text(expected, 35, start=offset)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", default="build/vibeos.img")
    parser.add_argument("--output", default="build/browser-test")
    parser.add_argument("--public", action="store_true", help="also require live internet and public certificates")
    args = parser.parse_args()
    net = ["-nic", "user,model=e1000,id=lan", "-cpu", "qemu32,+rdrand", "-rtc", "base=utc"]
    server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Service)
    server.requests = []
    server.slow_started, server.finish_slow = threading.Event(), threading.Event()
    base = f"http://10.0.2.2:{server.server_port}"
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    try:
        with tempfile.TemporaryDirectory(prefix="vibe-browser-") as tmp:
            disk = Path(tmp, "disk.img")
            shutil.copyfile(args.image, disk)
            wav_path = Path(args.output).resolve() / "browser-output.wav"
            audio_args = ["-audiodev", f"wav,id=capture,path={wav_path},out.frequency=48000", "-device", "intel-hda",
                          "-device", "hda-output,audiodev=capture"]
            with VM(disk, args.output, name="reader", snapshot=False, extra_args=net + audio_args) as vm:
                vm.shell("sound 70"); vm.shell("sound unmute")
                vm.shell("rm /Downloads/notice.txt /Downloads/lookup /Downloads/badge.png /home/user/copy.txt")
                vm.shell("browser " + base + "/")
                vm.wait_text("Browser: HTTP 200", 35)
                vm.screenshot("reader-local")
                offset = len(vm.log())
                if "absolute pointer enabled" in vm.log():
                    vm.key("f5")
                    with vm.screenshot("reader-before-link").open("rb") as screenshot:
                        screenshot.readline()
                        width, height = map(int, screenshot.readline().split())
                    pointer = runpy.run_path(str(Path(__file__).with_name("test-desktop.py")))["pointer"]
                    pointer(vm, 46, 157, width, height, True)
                    pointer(vm, 46, 157, width, height, False)
                    vm.key("f5")
                else:
                    vm.key("tab"); vm.key("ret")
                vm.wait_text("Browser: HTTP 200", start=offset)
                assert "/notice.txt" in server.requests
                vm.key("ctrl-s")
                vm.wait_text("Saved /Downloads/notice.txt")
                vm.key("ctrl-d")
                vm.key("ctrl-c")
                vm.key("esc")
                vm.shell("edit /home/user/copy.txt")
                vm.key("ctrl-v"); vm.key("ctrl-s"); vm.key("esc")
                vm.shell("cat /home/user/copy.txt", "Community network notice.\nNext meeting Friday.")
                vm.shell("browser")
                navigate(vm, base + "/")
                vm.key("ctrl-g")
                offset = len(vm.log()); vm.text("hello world")
                vm.wait_text("Browser: HTTP 200", start=offset)
                assert "/lookup?lang=en&q=hello+world" in server.requests, server.requests
                vm.key("ctrl-t")
                navigate(vm, base + "/redirect")
                vm.wait_text("Browser: HTTP 200")
                vm.key("ctrl-w")
                vm.key("ctrl-s"); vm.wait_text("Saved /Downloads/lookup")
                vm.key("esc"); vm.shell("cat /Downloads/lookup", "Result for hello world language en")
                vm.shell("browser " + base + "/slow")
                assert server.slow_started.wait(10)
                vm.key("esc"); vm.shell("echo desktop-alive", "\ndesktop-alive\n")
                offset = len(vm.log())
                vm.command("set_link", {"name": "lan", "up": False})
                vm.wait_text("Ethernet cable disconnected", start=offset)
                server.finish_slow.set()
                vm.command("set_link", {"name": "lan", "up": True})
                vm.shell("browser")
                navigate(vm, base + "/short", expected="before the response was complete")
                vm.key("ctrl-s"); vm.key("esc")
                vm.shell("ls /Downloads", "notice.txt")
                vm.shell("browser")
                navigate(vm, base + "/notice.txt")
                navigate(vm, base + "/badge.png")
                vm.key("f5")
                assert_image(vm, "reader-png")
                vm.key("ctrl-s"); vm.wait_text("Saved /Downloads/badge.png")
                vm.key("f5"); vm.key("esc"); vm.shell("open /Downloads/badge.png")
                vm.key("f5")
                assert_image(vm, "files-png")
                vm.key("f5"); vm.key("esc"); vm.key("esc"); vm.shell("browser")
                navigate(vm, base + "/badge.jpg")
                vm.key("f5"); assert_image(vm, "reader-jpeg", jpeg=True); vm.key("f5")
                navigate(vm, base + "/chime.wav")
                vm.key("ctrl-p")
                time.sleep(1)
                if args.public:
                    navigate(vm, "https://example.com/", "Browser: HTTPS verified 200")
                    vm.screenshot("reader-https")
                    navigate(vm, "https://www.rfc-editor.org/rfc/rfc768.txt", "Browser: HTTPS verified 200")
                    vm.screenshot("reader-rfc")
                    navigate(vm, "VibeOS kernel", "Browser: HTTPS verified 200")
                    vm.screenshot("reader-search")
                    navigate(vm, "https://wrong.host.badssl.com/", "Certificate does not match this host")
                # Leave two local tabs ready for an interruption and cold boot.
                navigate(vm, base + "/")
                vm.key("ctrl-t")
                navigate(vm, base + "/badge.jpg")
                navigate(vm, base + "/notice.txt")
                vm.key("esc")
                vm.shell("net manual 10.0.2.27 255.0.255.0 10.0.2.2 10.0.2.3", "Netmask bits must be contiguous")
                vm.shell("net manual 10.0.2.27 255.255.255.0 10.0.2.2 10.0.2.3", "Network configuration saved")
                vm.shell("net", "IP 10.0.2.27")
                assert "KERNEL FAULT" not in vm.log()
            sample_reader = runpy.run_path(str(Path(__file__).with_name("test-audio.py")))["samples"]
            pcm = sample_reader(wav_path)
            assert max(pcm, default=0) - min(pcm, default=0) > 4000, "Guest browser Play produced no measured sound"
            with VM(disk, args.output, name="reader-restart", snapshot=False, extra_args=net) as vm:
                vm.shell("net", "IP 10.0.2.27")
                vm.shell("cat /Downloads/notice.txt", "Community network notice.\nNext meeting Friday.")
                vm.shell("cat /home/user/copy.txt", "Community network notice.")
                before = len(server.requests)
                vm.shell("browser")
                assert len(server.requests) == before, "Restoring a browser session made an unsolicited request"
                for shortcut, expected in [("ctrl-r", "/notice.txt"), ("alt-left", "/badge.jpg"),
                        ("alt-right", "/notice.txt"), ("ctrl-tab", "/"), ("ctrl-r", "/")]:
                    offset = len(vm.log())
                    vm.key(shortcut)
                    if shortcut == "ctrl-tab":
                        continue
                    vm.wait_text("Browser: HTTP 200", 35, start=offset)
                    assert server.requests[-1] == expected, (shortcut, server.requests)
                offset = len(vm.log()); vm.key("ctrl-b")
                vm.wait_text("Browser: HTTP 200", 35, start=offset)
                assert server.requests[-1] == "/notice.txt"
                vm.key("ctrl-shift-delete")
            with VM(disk, args.output, name="reader-cleared", extra_args=net) as vm:
                before = len(server.requests)
                vm.shell("browser")
                vm.key("ctrl-r"); vm.key("alt-left")
                vm.key("ctrl-tab"); vm.key("ctrl-r")
                vm.key("ret")  # Enter on an empty address leaves the reader idle.
                assert len(server.requests) == before, "Cleared history survived cold boot"
    finally:
        server.finish_slow.set()
        server.shutdown()
        server.server_close()
    print("PASS: guest HTTP, link navigation, chunked downloads, forms, tabs, clipboard, PNG/JPEG rendering, PNG in Files, measured browser PCM, disconnect/reconnect, manual IP, tab/history recovery and clearing across cold boots" +
          (", including public HTTPS, RFC, search and rejected certificate" if args.public else ""))


if __name__ == "__main__":
    main()
