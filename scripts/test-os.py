#!/usr/bin/env python3
"""Black-box QEMU integration test. Never writes to the supplied disk image."""
import argparse
import json
import os
from pathlib import Path
import shutil
import socket
import subprocess
import tempfile
import time

def desktop_visible(frame):
    """Check for the shell's text and dark, translucent viewport in a P6 frame."""
    header, dimensions, depth, pixels = frame.split(b'\n', 3)
    width, height = map(int, dimensions.split())
    if header != b'P6' or depth != b'255' or len(pixels) != width * height * 3:
        return False
    # Both the old opaque shell and the glass shell print three lines at boot.
    if not any(pixels.count(ink) >= 120 for ink in (b'\xbc\xf3\xe7', b'\x8c\xeb\xb9')):
        return False
    dark = 0
    for row in range(8, 18):
        for column in range(5, 15):
            offset = (width * (row * height // 24) + column * width // 30) * 3
            r, g, b = pixels[offset:offset + 3]
            if 0 < r <= 80 and 0 < g <= 90 and 12 < b <= 112:
                dark += 1
    return dark >= 60

class VM:
    def __init__(self, image, output, name='test', snapshot=True, vga='std', memory=128,
                 extra_args=(), allow_reboot=False, measure_desktop=False,
                 qemu='qemu-system-i386', cpu='qemu32,+rdrand', display='none', env=None,
                 login=True):
        # Automated setup must never create an account on a real disk.
        # Persistence tests use private TemporaryDirectory copies, all
        # other tests get an ephemeral QEMU snapshot by default.
        path = Path(image).resolve()
        self.disposable = (path.parent.parent == Path(tempfile.gettempdir()).resolve()
                           and path.parent.name.startswith(('vibe-', 'vibecc-'))
                           and path.parent.stat().st_uid == os.getuid()
                           and not path.parent.stat().st_mode & 0o077
                           and path.is_file() and path.stat().st_nlink == 1)
        if login and not snapshot and not self.disposable:
            raise ValueError('Automatic login needs a snapshot or a private vibe- temporary disk copy')
        self.output = Path(output).resolve()
        self.output.mkdir(parents=True, exist_ok=True)
        self.serial = self.output / (name + '-serial.log')
        self.stderr = self.output / (name + '-qemu.log')
        self.tmp = tempfile.TemporaryDirectory(prefix='vibe-qmp-')
        sock = str(Path(self.tmp.name) / 'qmp.sock')
        args = [qemu, '-cpu', cpu, '-machine', 'pc,vmport=on', '-m', str(memory), '-vga', vga, '-drive',
                f'file={Path(image).resolve()},format=raw,if=ide', '-serial',
                f'file:{self.serial}', '-display', display, '-qmp', f'unix:{sock},server=on,wait=off']
        args.extend(extra_args)
        if not allow_reboot: args.append('-no-reboot')
        if snapshot: args.append('-snapshot')
        self.started = time.monotonic()
        # A chatty renderer can fill an undrained stderr pipe and stall the VM.
        with self.stderr.open('wb') as stderr:
            self.process = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=stderr, env=env)
        self.socket = socket.socket(socket.AF_UNIX)
        self.socket.settimeout(15)
        try:
            self.connect(sock, measure_desktop, login)
        except BaseException:
            self.close()
            raise
    def connect(self, sock, measure_desktop, login):
        deadline = time.monotonic() + 10
        while True:
            try:
                self.socket.connect(sock)
                break
            except (FileNotFoundError, ConnectionRefusedError):
                if self.process.poll() is not None or time.monotonic() > deadline:
                    raise RuntimeError('QEMU failed to start: ' + self.stderr.read_text(errors='replace'))
                time.sleep(.05)
        self.stream = self.socket.makefile('rwb', buffering=0)
        self.read()
        self.command('qmp_capabilities')
        self.wait_text('PIT 1000 Hz', 15)
        if login:
            self.test_login()
        if measure_desktop:
            frame = Path(self.tmp.name) / 'ready.ppm'
            deadline = time.monotonic() + 15
            while time.monotonic() < deadline:
                self.command('screendump', {'filename': str(frame)})
                if desktop_visible(frame.read_bytes()):
                    self.desktop_ms = (time.monotonic() - self.started) * 1000
                    break
                time.sleep(.01)
            else:
                raise AssertionError('Timed out waiting for the first desktop frame')
        time.sleep(.3)
    def test_login(self):
        """Exercise the guest's normal keyboard path on a disposable disk."""
        deadline = time.monotonic() + 20
        while time.monotonic() < deadline:
            log = self.log()
            if 'Desktop ready' in log:
                return  # Earlier builds without a login screen.
            if 'Login: create account' in log:
                fields = ('testuser', 'vibetest1', 'vibetest1')
                break
            if 'Login: password' in log:
                if not self.disposable:
                    raise AssertionError('Expected an unused image. Supply a clean test build.')
                fields = ('vibetest1',)
                break
            if 'Login: storage error' in log or self.process.poll() is not None:
                raise AssertionError('Guest could not start login:\n' + log)
            time.sleep(.05)
        else:
            raise AssertionError('Timed out waiting for login:\n' + self.log())
        # The serial prompt precedes the first wallpaper and font upload.
        # On TCG give PS/2 time to drain between successive field redraws.
        time.sleep(.35)
        for value in fields:
            for key in value:
                self.key(key, .055, 20)
            self.key('ret', .15)
        self.wait_text('Login: welcome', 30)
        self.wait_text('Desktop ready', 20)
    def read(self):
        line = self.stream.readline()
        if not line: raise RuntimeError('QEMU monitor closed')
        return json.loads(line)
    def command(self, execute, arguments=None):
        value = {'execute': execute}
        if arguments is not None: value['arguments'] = arguments
        self.stream.write((json.dumps(value) + '\n').encode())
        while True:
            result = self.read()
            if 'error' in result: raise RuntimeError(result['error'])
            if 'return' in result: return result['return']
    def hmp(self, line):
        return self.command('human-monitor-command', {'command-line': line})
    def key(self, name, delay=.07, hold=30):
        self.hmp(f'sendkey {name} {hold}')
        time.sleep(delay)
    def text(self, value, enter=True):
        plain = {' ': 'spc', '/': 'slash', '.': 'dot', '-': 'minus', '=': 'equal',
                 ';': 'semicolon', "'": 'apostrophe', '\\': 'backslash', ',': 'comma',
                 '[': 'bracket_left', ']': 'bracket_right', '`': 'grave_accent'}
        shifted = {'"': 'apostrophe', ':': 'semicolon', '>': 'dot', '<': 'comma',
                   '_': 'minus', '+': 'equal', '|': 'backslash', '?': 'slash',
                   '!': '1', '@': '2', '#': '3', '$': '4', '%': '5', '^': '6',
                   '&': '7', '*': '8', '(': '9', ')': '0'}
        for char in value:
            if char.isascii() and char.isalnum():
                key = 'shift-' + char.lower() if char.isupper() else char
            elif char in plain: key = plain[char]
            elif char in shifted: key = 'shift-' + shifted[char]
            else: raise ValueError(f'Unsupported key {char!r}')
            self.key(key, .035, 15)
        if enter: self.key('ret', .2)
    def log(self): return self.serial.read_text(errors='replace')
    def wait_text(self, text, seconds=10, start=0):
        deadline = time.monotonic() + seconds
        while time.monotonic() < deadline:
            if text in self.log()[start:]: return
            if self.process.poll() is not None: raise AssertionError('VM stopped: ' + self.log())
            time.sleep(.05)
        raise AssertionError(f'Timed out waiting for {text!r}:\n{self.log()[start:]}')
    def shell(self, line, expected=None):
        offset = len(self.log())
        self.text(line)
        if expected: self.wait_text(expected, start=offset)
    def screenshot(self, name):
        time.sleep(.25)
        path = self.output / (name + '.ppm')
        self.command('screendump', {'filename': str(path)})
        try:
            from PIL import Image
            with Image.open(path) as image: image.save(path.with_suffix('.png'))
        except ImportError: pass
        return path
    def close(self):
        if hasattr(self, 'stream'):
            try: self.command('quit')
            except (OSError, RuntimeError): pass
            self.stream.close()
        elif self.process.poll() is None:
            self.process.terminate()
        try: self.process.wait(timeout=10)
        except subprocess.TimeoutExpired:
            self.process.kill()
            self.process.wait()
        self.socket.close()
        self.tmp.cleanup()
    def __enter__(self): return self
    def __exit__(self, *args): self.close()

def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('image', nargs='?', default='build/vibeos.img')
    parser.add_argument('--output', default='build/test-results')
    parser.add_argument('--doom', action='store_true', help='require IWAD and test gameplay')
    args = parser.parse_args()
    with VM(args.image, args.output) as vm:
        assert 'Graphics ' in vm.log()
        vm.screenshot('desktop')
        vm.shell('uname', 'VibeOS')
        vm.shell('video', '32x32 damage')
        vm.shell('uptime', 'UPTIME SECONDS:')
        vm.shell('mkdir /qa', 'OK')
        vm.shell('echo "Alpha beta" > /qa/test')
        vm.shell('echo "second line" >> /qa/test')
        vm.shell('cat /qa/test', 'Alpha beta\nsecond line')
        vm.shell('grep -i alpha /qa/test', 'Alpha beta')
        vm.shell('wc /qa/test', 'WORDS: 4')
        vm.shell('echo "echo script-ok" > /qa/run')
        vm.shell('source /qa/run', 'script-ok')
        vm.shell('echo one; echo two', 'one\ntwo')
        vm.shell('cp /qa/test /qa/copy; mv /qa/copy /qa/moved')
        vm.shell('find /qa moved', '/qa/moved')
        vm.shell('history', 'source /qa/run')
        vm.shell('echo history-ok', 'history-ok')
        offset = len(vm.log()); vm.key('up'); vm.key('ret'); vm.wait_text('history-ok', start=offset)
        vm.shell('perf', 'Desktop frames:')
        vm.screenshot('shell')
        vm.key('f7'); vm.screenshot('snap-left')
        vm.key('f8'); vm.screenshot('snap-right')
        vm.key('f9'); vm.screenshot('tiled')
        vm.key('f10'); vm.screenshot('cascade')
        vm.key('f11'); vm.screenshot('show-desktop')
        vm.key('f11'); vm.key('esc')
        if args.doom:
            vm.shell('doom')
            vm.wait_text('DOOM active', 60)
            time.sleep(2)
            vm.screenshot('doom-title')
            vm.key('esc', .3); vm.key('ret', .3); vm.key('ret', 3)
            vm.screenshot('doom-game')
            before = vm.screenshot('doom-before-move').read_bytes()
            vm.key('up', 1, 800); vm.key('ctrl', .5, 300)
            after = vm.screenshot('doom-after-move').read_bytes()
            assert before != after, 'DOOM frames did not change'
            vm.key('f12', .5)
            vm.key('esc')
            vm.shell('echo desktop-restored', 'desktop-restored')
            vm.screenshot('doom-return')
            vm.shell('doom'); time.sleep(.5); vm.key('f12', .5)
            vm.shell('perf', 'DOOM frames:')
        assert 'KERNEL FAULT' not in vm.log(), vm.log()
    print(f'PASS: QEMU boot, shell, filesystem, window shortcuts' + (', DOOM gameplay/suspend/resume' if args.doom else '') + f'; evidence: {args.output}')

if __name__ == '__main__': main()
