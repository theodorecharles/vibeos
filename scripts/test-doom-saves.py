#!/usr/bin/env python3
"""Play DOOM, fire, save a named game, cold boot, and verify loaded ammunition.

Only a temporary copy of the supplied image is modified. Requires installed
Freedoom2 data, QEMU, and the Python standard library (Pillow is optional).
"""
import argparse
import importlib.util
from pathlib import Path
import shutil
import struct
import tempfile
import time

SPEC = importlib.util.spec_from_file_location("vibeos_test_vm", Path(__file__).with_name("test-os.py"))
MODULE = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(MODULE)
VM = MODULE.VM
SAVE_LBA = 196608


def read_saves(image):
    result = {}
    with image.open("rb") as disk:
        disk.seek(SAVE_LBA * 512)
        header = disk.read(1536)
        assert header[:8] == b"VIBESAV1", "No persistent save directory was written"
        for index in range(16):
            used, size, name = struct.unpack_from("<II56s", header, 512 + index * 64)
            if not used:
                continue
            assert size <= 256 * 1024, "Save exceeds allocated slot"
            name = name.split(b"\0")[0].decode("ascii")
            disk.seek((SAVE_LBA + 3 + index * 512) * 512)
            result[name] = disk.read(size)
    return result


def player_ammo(saved):
    # Vanilla DOOM save header: 24-byte description, 16-byte version,
    # skill/episode/map, four player flags, 3-byte level time, then alignment.
    # Player's ammo array is byte 156 in saveg_write_player_t, p_saveg.c.
    assert saved[24:35] == b"version 109", "Expected vanilla DOOM 1.9 save format"
    assert saved[43:47] == b"\x01\x00\x00\x00", "Expected single-player save"
    return struct.unpack_from("<4I", saved, 52 + 156)


def launch(vm):
    vm.shell("doom")
    vm.wait_text("DOOM active", 60)
    time.sleep(1)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", nargs="?", type=Path, default=Path("build/vibeos.img"))
    parser.add_argument("--output", type=Path, default=Path("build/doom-save-test"))
    args = parser.parse_args()
    with args.image.open("rb") as source:
        source.seek(8191 * 512)
        assert source.read(8) == b"VIBEWAD1", "Install game data with make doom-image first"
    with tempfile.TemporaryDirectory(prefix="vibe-doom-save-") as temporary:
        disk = Path(temporary) / "test.img"
        shutil.copyfile(args.image, disk)
        # Deterministic empty slots on the test copy; preserve the user's image.
        with disk.open("r+b") as image:
            image.seek(SAVE_LBA * 512)
            image.write(bytes((3 + 16 * 512) * 512))
        with VM(disk, args.output, "save", snapshot=False) as vm:
            launch(vm)
            vm.key("esc", .3)
            vm.key("ret", .3)
            vm.key("ret", 3)
            vm.key("ctrl", .8, 300)
            vm.key("f2", .5)
            vm.key("ret", .4)
            vm.text("save test", enter=False)
            vm.screenshot("save-name")
            vm.key("ret", 2)
            vm.screenshot("saved-game")
            assert "KERNEL FAULT" not in vm.log(), vm.log()
        saved = read_saves(disk)["doomsav0.dsg"]
        assert saved[:24].split(b"\0")[0] == b"SAVE TEST", "WASD/Space save-name input failed"
        ammunition = player_ammo(saved)
        assert 0 < ammunition[0] < 50, f"Ctrl did not consume initial bullets: {ammunition}"
        with VM(disk, args.output, "reload", snapshot=False) as vm:
            launch(vm)
            vm.key("f3", .6)
            vm.screenshot("load-menu")
            vm.key("ret", 3)
            vm.screenshot("loaded-after-reboot")
            # Save loaded state in a different slot: inspect the serialized
            # player, avoiding a screenshot-only assertion about load success.
            vm.key("f2", .5)
            vm.key("down", .3)
            vm.key("ret", .3)
            vm.text("reload test")
            time.sleep(2)
            assert "KERNEL FAULT" not in vm.log(), vm.log()
        loaded = read_saves(disk)["doomsav1.dsg"]
        assert loaded[:24].split(b"\0")[0] == b"RELOAD TEST"
        assert player_ammo(loaded) == ammunition, "Ammunition did not survive save/load/reboot"
        assert loaded[40:47] == saved[40:47], "Game skill, map, or player state changed"
    print(f"PASS: Ctrl fires, SAVE TEST text input, persistent save, cold-boot load; "
          f"ammunition retained at {ammunition[0]} bullets; evidence: {args.output}")


if __name__ == "__main__":
    main()
