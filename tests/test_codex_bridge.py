"""End-to-end serial protocol tests with a fully offline app-server stand-in."""
import json
import os
from pathlib import Path
import runpy
import select
import socket
import stat
import subprocess
import sys
import tempfile
import time
import unittest

HERE = Path(__file__).resolve().parent
SCRIPT = HERE.parent / "scripts" / "codex-bridge.py"
STUB = HERE / "codex_stub.py"
ENDPOINT = runpy.run_path(str(SCRIPT))["endpoint"]
SEQ = b"VIBECX1 12ab34cd "


class BridgeTests(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory(prefix="cx-")
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.path = self.root / "com2" / "serial"
        self.log = self.root / "calls"

    def start(self, **env):
        self.proc = subprocess.Popen(
            [sys.executable, SCRIPT, "--codex", STUB, "--socket", self.path],
            env=dict(os.environ, STUB_LOG=str(self.log), **env),
            stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        self.addCleanup(self.shutdown)
        self.assertTrue(select.select([self.proc.stdout], [], [], 4)[0])
        self.assertEqual(self.proc.stdout.readline(), b"VibeOS Codex bridge ready\n")
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(3)
        self.sock.connect(str(self.path))
        self.addCleanup(self.sock.close)
        self.wire = self.sock.makefile("rwb", buffering=0)
        self.addCleanup(self.wire.close)

    def shutdown(self):
        self.proc.terminate()
        try:
            out, err = self.proc.communicate(timeout=4)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.communicate()
            self.fail("bridge did not stop")
        self.assertEqual((self.proc.returncode, out, err), (0, b"", b""))
        self.assertFalse(self.path.exists())

    def request(self, text=b"", mode=b"Q"):
        if isinstance(text, str):
            text = text.encode()
        self.sock.sendall(SEQ + mode + b" " + text.hex().encode() + b"\n")
        self.assertEqual(self.wire.readline(), SEQ + b"ACK\n")

    def result(self):
        reply = b""
        while True:
            line = self.wire.readline()
            self.assertTrue(line.startswith(SEQ), line)
            status, payload = line[len(SEQ):].split()
            self.assertLessEqual(len(payload), 64)
            reply += bytes.fromhex(payload.decode())
            if status != b"MORE":
                return status, reply.decode()
            self.sock.sendall(SEQ + b"NEXT\n")

    def test_private_socket_and_ping(self):
        self.start()
        self.assertEqual(stat.S_IMODE(self.path.parent.stat().st_mode), 0o700)
        self.assertEqual(stat.S_IMODE(self.path.stat().st_mode), 0o600)
        self.sock.sendall(b"\nnoise\r\n" + SEQ + b"Q 6162!\n")
        self.sock.sendall(b"x" * 40000 + SEQ + b"Q 6162\n")
        self.request(mode=b"P")
        self.assertEqual(self.result(), (b"OK", "pong"))
        self.assertFalse(self.log.exists())

    def test_nonprivate_or_existing_path(self):
        self.path.parent.mkdir(mode=0o700)
        self.path.parent.chmod(0o755)
        with self.assertRaises(ValueError), ENDPOINT(self.path):
            self.fail("accepted shared directory")
        self.path.parent.chmod(0o700)
        self.path.write_text("preserve")
        with self.assertRaises(OSError), ENDPOINT(self.path):
            self.fail("replaced private file")
        self.assertEqual(self.path.read_text(), "preserve")

    def test_opaque_prompt_and_generated_sources(self):
        self.start()
        marker = self.root / "unsafe"
        question = f"--model x $(touch {marker})\nsource: int i; // π"
        self.request(question)
        self.assertEqual(self.result(), (b"OK", "VibeOS bridge online"))
        self.assertFalse(marker.exists())
        self.request("hello", mode=b"C")
        self.assertEqual(self.result(), (b"OK", 'int main(void) { puts("Hello from VibeOS!"); return 0; }\n'))
        self.request("hello", mode=b"V")
        self.assertEqual(self.result(), (b"OK", 'fn main() { println!("Hello from Vibe!"); }\n'))
        self.assertEqual(list(map(json.loads, self.log.read_text().splitlines())),
                         [question, "hello", "hello"])

    def test_canvas_api_and_language_mismatch(self):
        self.start()
        for mode, name, call in ((b"C", "C", "color(0xffc040); circle(320, 180, 40)"),
                                 (b"V", "Vibe", "circle(320, 180, 40, 0xffc040)")):
            self.request("canvas", mode)
            status, source = self.result()
            self.assertEqual(status, b"OK")
            self.assertIn(call, source)
            self.assertIn("show();", source)
            self.request("wrong language", mode)
            self.assertEqual(self.result(), (b"ERR", f"Try a simpler {name} program"))

    def test_flow_control_and_id(self):
        self.start()
        self.request("long")
        self.assertEqual(self.wire.readline(), SEQ + b"MORE " + b"61" * 32 + b"\n")
        self.sock.sendall(b"VIBECX1 11223344 NEXT\n")
        self.assertFalse(select.select([self.sock], [], [], 0.08)[0])
        self.sock.sendall(SEQ + b"NEXT\n")
        self.assertEqual(self.result(), (b"OK", "a" * 32 + "é" * 8))

    def test_incompatible_cli_receives_no_prompt(self):
        forbidden = self.root / "leak"
        self.start(STUB_NO_ISOLATION=str(forbidden))
        self.request("private content")
        self.assertEqual(self.result(), (b"ERR", "Codex isolation unavailable"))
        self.assertFalse(forbidden.exists())

    def test_errors_redaction_and_controls(self):
        self.start()
        for prompt in ("fail", "approval", "oversized"):
            self.request(prompt)
            status, message = self.result()
            self.assertEqual(status, b"ERR")
            self.assertNotIn("PRIVATE", message)
        self.request("controls")
        self.assertEqual(self.result(), (b"OK", "Hello\nworld!"))

    def test_input_and_rate_limits(self):
        self.start()
        for prompt in (b"x" * 8193, b"bad\xff", b"\x00", b" "):
            self.request(prompt)
            self.assertEqual(self.result(), (b"ERR", "Invalid prompt"))
        self.assertFalse(self.log.exists())
        for i in range(6):
            self.request("x" * (8192 if i == 0 else 1))
            self.assertEqual(self.result()[0], b"OK")
        self.request("slow down")
        self.assertEqual(self.result(), (b"ERR", "Please wait a minute"))
        self.assertEqual(len(self.log.read_text().splitlines()), 6)

    def test_cancel_in_flight(self):
        self.start()
        self.request("hang")
        deadline = time.monotonic() + 2
        while not self.log.exists() and time.monotonic() < deadline:
            time.sleep(0.01)
        self.assertTrue(self.log.exists())
        self.sock.sendall(SEQ + b"CANCEL\n")
        self.request("after cancellation")
        self.assertEqual(self.result(), (b"OK", "VibeOS bridge online"))

    def test_busy_and_shutdown(self):
        pidfile = self.root / "pid"
        self.start(STUB_PID=str(pidfile))
        self.request("hang")
        deadline = time.monotonic() + 2
        while (not pidfile.exists() or not pidfile.stat().st_size) and time.monotonic() < deadline:
            time.sleep(0.01)
        pid = int(pidfile.read_text())
        self.request("second")
        self.assertEqual(self.result(), (b"ERR", "Codex busy"))
        self.proc.terminate()
        self.assertEqual(self.proc.wait(timeout=4), 0)
        with self.assertRaises(ProcessLookupError):
            os.kill(pid, 0)


if __name__ == "__main__":
    unittest.main()
