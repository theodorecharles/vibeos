#!/usr/bin/env python3
"""Exercise real HDA DMA, game playback and relaunch on a disposable disk."""
from array import array
import argparse
import http.server
from pathlib import Path
import runpy
import shutil
import struct
import sys
import tempfile
import threading
import time

VM = runpy.run_path(str(Path(__file__).with_name("test-os.py")))["VM"]


def sound_vm(disk, output, name, network=False):
    wav = output / (name + ".wav")
    return VM(disk, output, name=name, snapshot=False, extra_args=[
        *(["-nic", "user,model=e1000"] if network else []),
        "-device", "intel-hda", "-device", "hda-output,audiodev=capture",
        "-audiodev", f"wav,id=capture,path={wav},out.frequency=48000"
    ])


def samples(path):
    data = path.read_bytes()
    assert data[:4] == b"RIFF" and data[36:40] == b"data", "Expected QEMU PCM WAV"
    assert struct.unpack_from("<HHI", data, 20) == (1, 2, 48000), "Expected 48 kHz stereo PCM"
    assert struct.unpack_from("<H", data, 34)[0] == 16, "Expected signed 16-bit PCM"
    pcm = array("h", data[44:len(data) - (len(data)-44) % 4])
    if sys.byteorder != "little":
        pcm.byteswap()
    return pcm


def finalize(path):
    # Some QEMU WAV backends leave RIFF/data lengths unset on monitor quit.
    # Fix these two metadata fields so the captured audio plays in standard tools.
    size = path.stat().st_size
    with path.open("r+b") as stream:
        stream.seek(4)
        stream.write(struct.pack("<I", size - 8))
        stream.seek(40)
        stream.write(struct.pack("<I", size - 44))


def peak(data):
    return max(map(abs, data), default=0)


def recent_peak(path, ms=350):
    return peak(samples(path)[-ms*96:])


def test_media(disk, output):
    # Browser -> Downloads -> Open -> Settings player. The stereo channels
    # intentionally have opposite polarities and a 2:1 amplitude ratio.
    pcm = b"".join(struct.pack("<hh", (8000 if i % 32 < 16 else -8000),
                                (-4000 if i % 32 < 16 else 4000)) for i in range(6000))
    clip = b"RIFF" + struct.pack("<I", 36 + len(pcm)) + b"WAVEfmt "
    clip += struct.pack("<IHHIIHH", 16, 1, 2, 8000, 32000, 4, 16)
    clip += b"data" + struct.pack("<I", len(pcm)) + pcm
    midi_events = bytes([0, 0x90, 60, 105, 0x85, 0x50, 0x80, 60, 0, 0, 0xff, 0x2f, 0])
    midi = b"MThd" + struct.pack(">IHHH", 6, 0, 1, 96) + b"MTrk"
    midi += struct.pack(">I", len(midi_events)) + midi_events

    class Service(http.server.BaseHTTPRequestHandler):
        def log_message(self, *args): pass
        def do_GET(self):
            body = midi if self.path.endswith(".mid") else clip
            self.send_response(200)
            self.send_header("Content-Type", "application/octet-stream")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    with http.server.ThreadingHTTPServer(("127.0.0.1", 0), Service) as service:
        threading.Thread(target=service.serve_forever, daemon=True).start()
        try:
            with sound_vm(disk, output, "media", network=True) as vm:
                vm.shell("sound unmute", "Master volume: 40%")
                for name in ("tone.wav", "melody.mid"):
                    start = len(vm.log())
                    vm.shell(f"browser http://10.0.2.2:{service.server_port}/{name}")
                    vm.wait_text("Browser: HTTP 200", 35, start=start)
                    vm.key("ctrl-s")
                    vm.wait_text("Saved /Downloads/" + name, start=start)
                    vm.key("esc")
                    vm.shell("open /Downloads/" + name)
                    time.sleep(1)
                    if name.endswith(".wav"):
                        wav = samples(output / "media.wav")
                        assert peak(wav[::2]) == 3200 and peak(wav[1::2]) == 1600, "WAV stereo gain incorrect"
                        assert sum(l == -2*r and l != 0 for l, r in zip(wav[::2], wav[1::2])) > 20000
                    else:
                        assert recent_peak(output / "media.wav") > 200, "MIDI file silent"
                    vm.key("alt-f4", .4)  # Close the playback window; output must drain.
                    size = (output / "media.wav").stat().st_size
                    time.sleep(.5)
                    assert (output / "media.wav").stat().st_size == size, "Closing player failed to stop sound"
                    vm.key("esc")
                vm.shell("write /broken.wav unsupported")
                vm.shell("sound play /broken.wav", "Use 8/16-bit mono or stereo PCM WAV.")
                vm.shell("sound demo", "Playing Blue Hour")
                time.sleep(.8)
                vm.shell("sound stop", "Playback stopped.")
                vm.shell("sound mute", "(muted)")
        finally:
            service.shutdown()
    finalize(output / "media.wav")


def test(disk, output):
    with sound_vm(disk, output, "full") as vm:
        vm.shell("sound unmute")
        vm.shell("sound 100", "Master volume: 100%")
        vm.shell("sound test", "Playing test tone")
        time.sleep(.8)
        vm.shell("sound 40", "Master volume: 40%")
    full = samples(output / "full.wav")
    assert 18000 < sum(v != 0 for v in full[::2]) < 26000, "Missing or truncated half-second tone"

    with sound_vm(disk, output, "quiet") as vm:
        vm.shell("sound", "Master volume: 40%")
        vm.shell("sound test", "Playing test tone")
        time.sleep(.8)
        vm.shell("sound mute", "(muted)")
    low = samples(output / "quiet.wav")
    assert .39 <= peak(low) / peak(full) <= .41, "Master gain did not scale the emitted PCM"

    test_media(disk, output)
    game = output / "game.wav"
    with sound_vm(disk, output, "game") as vm:
        vm.shell("sound", "40% (muted)")
        vm.shell("sound unmute")
        vm.shell("doom", "DOOM active")
        time.sleep(2)
        music = recent_peak(game, 900)
        assert music > 100, "No title score captured"
        vm.key("esc", .3)
        vm.key("ret", .3)
        vm.key("ret", 1.5)
        # Turn in-game music down, then fire. This isolates actual IWAD SFX.
        vm.key("f4", .3)
        vm.key("down", .2)
        for _ in range(16):
            vm.key("left", .09, 35)
        vm.key("esc", .5)
        start = len(samples(game))
        vm.key("ctrl", .45, 240)
        time.sleep(.3)
        effects = peak(samples(game)[start:])
        assert effects > 200, "No gameplay sound effect captured"

        vm.key("f12", .4)
        vm.shell("sound mute", "(muted)")
        vm.shell("doom", "DOOM active")
        vm.key("ctrl", .4, 220)
        time.sleep(.4)
        assert recent_peak(game) == 0, "Muted game still emits audio"
        vm.key("f12", .4)
        vm.shell("sound unmute", "Master volume: 40%")
        vm.shell("doom", "DOOM active")
        time.sleep(.4)  # Let the weapon finish its last firing animation.
        start = len(samples(game))
        vm.key("ctrl", .4, 300)
        deadline = time.monotonic() + 2
        while peak(samples(game)[start:]) <= 100 and time.monotonic() < deadline:
            time.sleep(.1)
        assert peak(samples(game)[start:]) > 100, "Resumed game audio did not recover"

        for _ in range(2):
            start = len(vm.log())
            vm.key("f10", .3)
            vm.key("y", .3)
            vm.wait_text("DOOM closed.", start=start)
            vm.shell("free", "DOOM heap used / reserved KiB: 0 / 65536")
            vm.shell("echo desktop-ready", "desktop-ready")
            vm.shell("doom", "DOOM active")
            vm.wait_text("P_Init: Init Playloop state.", start=start)
        vm.key("f12", .4)
        vm.shell("sound test", "Playing test tone")
        time.sleep(.8)
        assert "KERNEL FAULT" not in vm.log()
    for name in ("full", "quiet", "game"):
        finalize(output / (name + ".wav"))
    print(f"PASS: 48 kHz stereo PCM. Test peaks {peak(full)} at 100% and {peak(low)} at 40%. "
          f"Freedoom score peak {music}, gameplay effect peak {effects}, muted peak 0. "
          "Downloaded WAV/MIDI playback, stop and unsupported-file recovery passed. "
          "Volume and mute survived boots. Two clean Quit/relaunch cycles.")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", help="VibeOS raw disk with Freedoom installed")
    parser.add_argument("--output", default="build/audio-tests")
    args = parser.parse_args()
    output = Path(args.output).resolve()
    output.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="vibe-audio-") as tmp:
        disk = Path(tmp) / "session.img"
        shutil.copyfile(args.image, disk)
        test(disk, output)
