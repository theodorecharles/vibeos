#!/usr/bin/env python3
"""Exercise Workstation on a disposable disk via a loopback-only console.

Requires vmrun, the Linux vmnet8 NAT interface and its DHCP service.
Pass --public for certificate-verified internet access and --doom for gameplay.
"""
import argparse
import http.server
import json
from pathlib import Path
import shutil
import socket
import struct
import subprocess
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[1]
ENTER, ESC, TAB, CTRL, F12 = 0xff0d, 0xff1b, 0xff09, 0xffe3, 0xffc9

class Console:
    def __init__(self, port):
        self.socket = socket.create_connection(("127.0.0.1", port), timeout=8)
        self.stream = self.socket.makefile("rb")
        version = self.stream.read(12)
        if version not in (b"RFB 003.007\n", b"RFB 003.008\n"):
            raise RuntimeError("Unexpected Workstation console protocol")
        self.socket.sendall(version)
        types = self.stream.read(self.stream.read(1)[0])
        if 1 not in types: raise RuntimeError("Test console requires a loopback no-auth connection")
        self.socket.sendall(b"\x01")
        if version == b"RFB 003.008\n" and self.stream.read(4) != bytes(4):
            raise RuntimeError("Console refused connection")
        self.socket.sendall(b"\x01")
        self.width, self.height = struct.unpack("!HH", self.stream.read(4))
        self.stream.read(16)
        self.stream.read(struct.unpack("!I", self.stream.read(4))[0])

    def send(self, key, down):
        self.socket.sendall(struct.pack("!BBHI", 4, down, 0, key))

    def key(self, key):
        self.send(key, 1); time.sleep(.023)
        self.send(key, 0); time.sleep(.025)

    def ctrl(self, key):
        self.send(CTRL, 1); self.key(ord(key)); self.send(CTRL, 0)

    def text(self, value):
        shift_keys = {":": ";", "_": "-", "?": "/", ">": ".", "+": "="}
        for char in value:
            shift = char.isupper() or char in shift_keys
            if shift: self.send(0xffe1, 1)
            self.key(ENTER if char == "\n" else ord(shift_keys.get(char, char.lower())))
            if shift: self.send(0xffe1, 0)

    def close(self):
        self.stream.close(); self.socket.close()

class LocalPage(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"Workstation guest network check.\n"
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args): pass

def wait_for(log, marker, offset=0, seconds=20):
    until = time.monotonic() + seconds
    while time.monotonic() < until:
        if log.exists() and marker in log.read_text(errors="replace")[offset:]: return
        time.sleep(.05)
    raise AssertionError(f"Timed out waiting for {marker!r} in {log}")

def copy_test_image(source, image, doom=False):
    # Copy the boot records, kernel extents and read-only AppFS. Leave all
    # login records, save slots and home directories out of the test disk.
    with source.open("rb") as original, image.open("xb") as disk:
        for start, end in ((0, 2048), (4096, 8191)):
            original.seek(start * 512)
            disk.seek(start * 512)
            disk.write(original.read((end - start) * 512))
        if doom:
            # IWAD header plus at most 64 MiB, ending before the save region.
            disk.write(original.read(512))
            for _ in range(64):
                disk.write(original.read(1024 * 1024))
        disk.truncate(128 * 1024 * 1024)
        original.seek(128 * 1024 * 1024)
        disk.seek(original.tell())
        shutil.copyfileobj(original, disk)

def login(console, log, offset=0, setup_capture=None):
    """Send test credentials only on disposable disks created above."""
    prompt = "Login: password" if offset else "Login: create account"
    until = time.monotonic() + 35
    while time.monotonic() < until:
        boot = log.read_text(errors="replace")[offset:]
        if "Desktop ready" in boot:
            return False  # Older builds without account setup.
        if prompt in boot:
            if not offset:
                if setup_capture:
                    setup_capture()
                console.text("testuser\nvibetest1\n")
            console.text("vibetest1\n")
            wait_for(log, "Login: welcome", offset, 30)
            wait_for(log, "Desktop ready", offset)
            return True
        if "Login: storage error" in boot or "Login: password" in boot or "Login: create account" in boot:
            raise AssertionError(f"Expected {prompt} in {log}")
        time.sleep(.1)
    raise AssertionError(f"No login prompt or desktop in {log}")

def run(args, path, server):
    image = path / "vibeos.img"
    copy_test_image(args.image, image, args.doom)
    vmx = path / "vibeos.vmx"
    subprocess.run(["sh", ROOT / "scripts/mkvmdk.sh", image, path / "vibeos.vmdk"], check=True)
    subprocess.run(["sh", ROOT / "scripts/mkvmx.sh", vmx], check=True)
    with socket.socket() as reserve:
        reserve.bind(("127.0.0.1", 0))
        port = reserve.getsockname()[1]
    with vmx.open("a") as config:
        config.write(f'\nRemoteDisplay.vnc.enabled = "TRUE"\nRemoteDisplay.vnc.ip = "127.0.0.1"\n'
                     f'RemoteDisplay.vnc.port = "{port}"\nmsg.autoAnswer = "TRUE"\n')
    log = path / "vibeos-serial.log"
    prefix = ["vmrun", "-T", "ws"]
    console = None
    def operation(command, *extra):
        subprocess.run([*prefix, command, vmx, *extra], check=True, timeout=60)
    def shell(command, marker):
        offset = len(log.read_text(errors="replace"))
        console.text(command + "\n")
        wait_for(log, marker, offset, 40)
    def capture(label):
        if shutil.which("gvnccapture"):
            subprocess.run(["gvnccapture", "-q", f"127.0.0.1:{port-5900}", args.output / (label+".png")],
                           check=True, timeout=10)
    try:
        operation("start", "nogui")
        wait_for(log, "Graphics ", seconds=40)
        console = Console(port)
        login(console, log)
        wait_for(log, "vmmouse absolute pointer enabled")
        capture("desktop")
        shell("sound test", "Playing test tone")
        shell(f"browser http://{server.server_address[0]}:{server.server_port}/journey.txt", "Browser: HTTP 200")
        capture("local-page")
        console.ctrl("s")
        wait_for(log, "Saved /Downloads/journey.txt")
        console.key(ESC)
        shell("cat /Downloads/journey.txt", "\nWorkstation guest network check.")
        shell("net", "gateway ")
        if args.public:
            shell("browser https://example.com/", "Browser: HTTPS verified 200")
            capture("secure-page")
            console.key(ESC)
        # Resize using the same picker as Settings. Test rollback, then Keep.
        console.text("display\n")
        console.key(ENTER); console.key(TAB); console.key(ENTER)
        wait_for(log, "Display mode ")
        capture("preview")
        console.key(ESC)
        console.text("display\n")
        console.key(ENTER); console.key(TAB); console.key(ENTER); console.key(ENTER)
        before = log.read_text(errors="replace")
        resolution = [line for line in before.splitlines() if line.startswith("Display mode ")][-1]
        shell("sound 40", "Master volume: 40%")
        console.text("edit /home/user/lifecycle.txt\n")
        console.text("before pause ")
        operation("pause"); operation("unpause")
        console.text("after resume"); console.ctrl("s"); console.key(ESC)
        shell("cat /home/user/lifecycle.txt", "\nbefore pause after resume")
        shell(f"browser http://{server.server_address[0]}:{server.server_port}/resumed.txt", "Browser: HTTP 200")
        console.key(ESC)
        shell("sound test", "Playing test tone")
        if args.doom:
            shell("doom", "DOOM active")
            console.key(ESC); time.sleep(.3); console.key(ENTER); time.sleep(.3); console.key(ENTER); time.sleep(2)
            console.key(0xff52); console.key(CTRL); capture("game")
            console.key(F12); time.sleep(.25); console.key(ESC)
            shell("echo desktop-restored", "\ndesktop-restored")
        pos = len(log.read_text(errors="replace"))
        console.text("reboot\n")
        login(console, log, pos)
        wait_for(log, resolution, pos)
        shell("sound", "Master volume: 40%")
        shell("cat /Downloads/journey.txt", "\nWorkstation guest network check.")
        shell("cat /home/user/lifecycle.txt", "\nbefore pause after resume")
        shell("shutdown", "Powering off VibeOS")
        deadline = time.monotonic() + 10
        while str(vmx) in subprocess.check_output([*prefix, "list"], text=True):
            if time.monotonic() > deadline: raise AssertionError("Guest failed to power off")
            time.sleep(.1)
        print("PASS: Workstation desktop, display, network, download, sound device, pause/resume, restart and power off")
    finally:
        if console: console.close()
        if str(vmx) in subprocess.check_output([*prefix, "list"], text=True):
            operation("stop", "hard")
        if log.exists(): shutil.copyfile(log, args.output / "guest.log")

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", type=Path, default=Path("build/vibeos.img"))
    parser.add_argument("--output", type=Path, default=Path("build/vmware-test"))
    parser.add_argument("--public", action="store_true")
    parser.add_argument("--doom", action="store_true")
    parser.add_argument("--port", type=int, default=0, help="Host HTTP test port on vmnet8 (choose an available port allowed by the host firewall)")
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    result = subprocess.run(["ip", "-j", "-4", "addr", "show", "vmnet8"], capture_output=True, text=True)
    interfaces = json.loads(result.stdout or "[]")
    if not interfaces or not interfaces[0]["addr_info"]:
        parser.error("Start the VMware NAT network first (on this host: sudo systemctl start vmware-networks)")
    ip = interfaces[0]["addr_info"][0]["local"]
    with http.server.ThreadingHTTPServer((ip, args.port), LocalPage) as server, tempfile.TemporaryDirectory(prefix="vibeos-ws-") as tmp:
        threading.Thread(target=server.serve_forever, daemon=True).start()
        try: run(args, Path(tmp), server)
        finally: server.shutdown()

if __name__ == "__main__":
    main()
