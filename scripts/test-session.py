#!/usr/bin/env python3
"""Exercise overlapping desktop, network, media and game work on a private disk."""
import argparse
import http.server
import json
from pathlib import Path
import runpy
import shutil
import tempfile
import threading
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]

class Page(http.server.BaseHTTPRequestHandler):
    def do_GET(self):
        body = b"local session document\n" * 500
        self.send_response(200)
        self.send_header("Content-Type", "text/plain")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body[:700])
        time.sleep(4)
        self.wfile.write(body[700:])

    def log_message(self, *args):
        pass

def run(args, disk, port):
    hardware = ["-nic", "user,model=e1000", "-audiodev", "none,id=quiet",
                "-device", "intel-hda", "-device", "hda-output,audiodev=quiet"]
    started = time.monotonic()
    cycles = 0
    with VM(disk, args.output, name="session", snapshot=False, extra_args=hardware) as vm:
        vm.shell("refresh", "Desktop target 60 Hz")
        vm.shell("settings")
        vm.key("up")  # Wrap to Desktop target.
        vm.key("ret")
        vm.key("esc")
        vm.shell("refresh", "Desktop target 120 Hz")
        vm.shell("sound 50", "Master volume: 50%")
        vm.shell("mkdir /work")
        vm.shell("sound demo")
        vm.shell("browser http://10.0.2.2:%d/session.txt" % port)
        vm.key("esc")
        vm.shell("edit /work/session.txt")
        vm.text("draft during transfer", enter=False)
        vm.key("ctrl-s")
        vm.wait_text("EDITOR SAVED")
        vm.wait_text("Browser: HTTP 200")
        vm.key("esc")
        vm.shell("browser")
        vm.key("ctrl-s")
        vm.wait_text("Saved /Downloads/session.txt")
        vm.key("esc")
        vm.shell("cp /Downloads/session.txt /work/copy.txt", "OK")
        vm.shell("analyze /work/copy.txt", "11500 bytes, 1500 words, 500 newlines")
        vm.shell("doom window", "DOOM active")
        vm.key("esc", .3); vm.key("ret", .3); vm.key("ret", 1.5)
        vm.key("up", .5, 220); vm.key("ctrl", .3, 100)
        vm.key("f12", .5)
        vm.key("esc")
        vm.shell("jobcheck loop", "Job started")
        while time.monotonic() - started < args.seconds:
            for app in ("files", "settings"):
                vm.shell(app)
                vm.key("f8"); vm.key("f5"); vm.key("f5")
                vm.key("alt-f4"); vm.key("esc")
            cycles += 1
            label = "cycle-%d" % cycles
            vm.shell("echo " + label, "\n" + label + "\n")
            if cycles % 10 == 0:
                vm.shell("perf", "Desktop frames:")
        vm.shell("system")
        vm.key("left")
        index = len(vm.log())
        vm.key("delete")
        vm.wait_text("Job cancelled", start=index)
        vm.key("esc")
        vm.shell("analyze /work/copy.txt", "11500 bytes, 1500 words, 500 newlines")
        vm.shell("edit /work/session.txt")
        vm.key("ctrl-end")
        vm.text(" after gameplay", enter=False)
        vm.key("esc")
        # Request power with a dirty draft. Escape cancels. Save on the
        # second request powers down only once the editor has committed it.
        vm.shell("shutdown"); vm.key("esc")
        vm.shell("echo still-working", "\nstill-working\n")
        vm.shell("shutdown"); vm.key("tab"); vm.key("ret")
        vm.wait_text("Powering off VibeOS")
        vm.process.wait(timeout=10)
        assert "KERNEL FAULT" not in vm.log()
    with VM(disk, args.output, name="cold-boot", snapshot=False, extra_args=hardware) as vm:
        vm.shell("refresh", "Desktop target 120 Hz")
        vm.shell("refresh 60", "Desktop target 60 Hz")
        vm.shell("cat /work/session.txt", "draft during transfer after gameplay")
        vm.shell("sound", "Master volume: 50%")
        vm.shell("analyze /Downloads/session.txt", "11500 bytes, 1500 words, 500 newlines")
        vm.shell("analyze /work/copy.txt", "11500 bytes, 1500 words, 500 newlines")
        vm.screenshot("recovered-session")
    summary = dict(seconds=round(time.monotonic() - started, 1), window_cycles=cycles * 2,
                   copied_file_bytes=11500, cold_boot=True)
    (args.output / "result.json").write_text(json.dumps(summary, indent=2) + "\n")
    print("PASS", summary)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--output", type=Path, default=Path("build/session-test"))
    parser.add_argument("--seconds", type=int, default=180)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory(prefix="vibe-session-") as temp:
        disk = Path(temp) / "session.img"
        shutil.copyfile(args.image, disk)
        with disk.open("r+b") as f:
            f.seek(2048 * 512)
            f.write(bytes(9 * 512))
        with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Page) as server:
            threading.Thread(target=server.serve_forever, daemon=True).start()
            try:
                run(args, disk, server.server_port)
            finally:
                server.shutdown()

if __name__ == "__main__":
    main()
