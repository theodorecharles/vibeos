#!/usr/bin/env python3
"""Package a fresh Workstation/QEMU guest with Freedoom and its build sources."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]

def run(*command):
    subprocess.run(command, cwd=ROOT, check=True)

def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--build", type=Path, default=ROOT / "build")
    parser.add_argument("--apps", nargs="+", type=Path, help="Built programs to install under /bin")
    args = parser.parse_args()
    build = args.build.resolve()
    archive = build / "vibeos-desktop.zip"
    with tempfile.TemporaryDirectory(prefix="package-", dir=build) as tmp:
        guest = Path(tmp)
        disk = guest / "vibeos.img"
        # Only ship the selected build outputs. An older optional port or
        # private file in the user's appdir must not slip into the archive.
        appdir = guest / "appdir"
        (appdir / "bin").mkdir(parents=True)
        programs = args.apps or sorted(
            p for p in (build / "appdir" / "bin").iterdir()
            if p.is_file() and not p.is_symlink()
        )
        for app in programs:
            destination = appdir / "bin" / app.name
            if not app.is_file() or app.is_symlink() or destination.exists():
                parser.error(f"Missing, invalid or duplicate application: {app}")
            shutil.copyfile(app, destination)
        (appdir / "share").mkdir(exist_ok=True)
        for name in ("help.vhb", "palette.c", "orbit.vibe", "ui_demo.c",
                     "ui_demo.vibe", "life.vibe", "synth.vibe", "pong.vibe", "mandel.vibe"):
            src = build / "appdir" / "share" / name
            if not src.is_file() or src.is_symlink():
                parser.error(f"Missing or invalid share asset: {src}")
            shutil.copyfile(src, appdir / "share" / name)
        for subdir in ("wallpapers", "repo", "agent"):
            src_dir = build / "appdir" / "share" / subdir
            if src_dir.is_dir():
                dst_dir = appdir / "share" / subdir
                dst_dir.mkdir(parents=True, exist_ok=True)
                for item in sorted(src_dir.iterdir()):
                    if item.is_file() and not item.is_symlink():
                        shutil.copyfile(item, dst_dir / item.name)
        font = Path("share/fonts/reader.vf")
        (appdir / font).parent.mkdir(parents=True)
        shutil.copyfile(build / "appdir" / font, appdir / font)
        entities = build / "ladybird-entities.cfg"
        notice = appdir / "share" / "ladybird" / "LICENSE"
        if (appdir / "bin" / "lady").exists() or (entities.exists() and entities.read_text().strip() == "1"):
            notice.parent.mkdir(parents=True)
            shutil.copyfile(ROOT / "docs" / "LADYBIRD-LICENSE.txt", notice)
        run("python3", "scripts/build-image.py", disk, "--build", build, "--appdir", appdir)
        run("python3", "scripts/doom-assets.py", "install", disk, ROOT / "assets/freedoom2.wad")
        run("sh", "scripts/mkvmdk.sh", disk, guest / "vibeos.vmdk")
        run("sh", "scripts/mkvmx.sh", guest / "vibeos.vmx")
        with zipfile.ZipFile(guest / archive.name, "w", zipfile.ZIP_DEFLATED, compresslevel=4) as out:
            for name in ("vibeos.vmx", "vibeos.vmdk", "vibeos.img"):
                out.write(guest / name, name)
            if notice.exists():
                out.write(notice, "LADYBIRD-LICENSE.txt")
            out.writestr("START-HERE.txt",
                "Extract this entire folder before launching.\n\n"
                "VMware Workstation (Primary Target):\n"
                "  Choose File > Open > vibeos.vmx, then Power On.\n"
                "  Uses 2D SVGA + auto-fit resolution + Intel HD Audio + E1000 NAT.\n"
                "  First boot prompts to create your local administrator account (up to 3 accounts;\n"
                "  the disk is unencrypted; Ctrl+Alt+L or Ctrl+Shift+L locks your session).\n\n"
                "Desktop & System Highlights:\n"
                "  - VibeBoot 2.0 graphical bootloader with 3-slot snapshot rollback (press a key at boot).\n"
                "  - F1 Apps launcher | Alt+Q Quick Settings (theme/font/volume) | Ctrl+Alt+H Offline Help.\n"
                "  - Settings Control Center: General, Access, Storage, 10 Themes/14 Wallpapers/6 Fonts,\n"
                "    6-Bus Multi-Track Audio Mixer, Net/SSH-2 Server, Updates/Packages/Snapshots, Debug/Logs.\n"
                "  - Ctrl+Alt+T cycles themes live | Ctrl+Alt+F Spotlight Search | Ctrl+Alt+M 2x Loupe.\n"
                "  - Native ArtCraft Creative Suite (20 apps): run artsuite  |  All apps: run vibehub\n"
                "  - Compilers & Git: vibe run /share/orbit.vibe | cc /share/palette.c /home/user/p | git status\n"
                "  - Packages & Updates: vpkg list | snapshot list | sysupdate status | run vibeupdate\n"
                "  - SSH-2 Server: sshd status (auto-starts on port 22 when network is up).\n"
                "  - Optional Host Codex Bridge (admin only): source/scripts/run-workstation.py vibeos.vmx --codex\n"
                "  - Open Browser and press Ctrl+H for the offline HTML guide.\n"
                "  - Use guest Power > Shut down before opening this disk in another VM.\n"
                "  - Your files, packages, snapshots, and DOOM saves live in vibeos.img.\n\n"
                "On Linux with KVM, VirGL 3D, PipeWire, and SSH on localhost:2222:\n\n"
                "qemu-system-x86_64 -accel kvm -cpu host -machine pc,vmport=on -m 512 "
                "-vga none -device virtio-vga-gl -display sdl,gl=on "
                "-drive file=vibeos.img,format=raw,if=ide "
                "-nic user,model=e1000,hostfwd=tcp:127.0.0.1:2222-:22 "
                "-audiodev pipewire,id=vibe -device intel-hda -device hda-output,audiodev=vibe\n\n"
                "Without KVM, replace -accel kvm -cpu host with -accel tcg -cpu max.\n"
                "Without host GL, replace -vga none -device virtio-vga-gl -display sdl,gl=on with -vga std.\n\n"
                "The source/ folder contains the guest build sources, AI agent docs, and notices.\n"
                + ("The VibeOS browser uses Ladybird HTML components. The full Ladybird app is unported.\n"
                   "See source/docs/LADYBIRD.md to fetch the pinned source and rebuild the components.\n"
                   if (appdir / "bin" / "lady").exists() else ""))
            for name in ("Makefile", "README.md", "AGENTS.md", "CLAUDE.md"):
                if (ROOT / name).is_file():
                    out.write(ROOT / name, "source/" + name)
            for folder in ("boot", "kernel", "user", "ports", "third_party", "scripts", "tests", "docs"):
                for path in sorted((ROOT / folder).rglob("*")):
                    if (path.is_file() and not path.is_symlink()
                            and "__pycache__" not in path.parts and ".git" not in path.parts
                            and path.suffix not in (".pyc", ".pyo", ".swp", ".tmp")):
                        out.write(path, "source/" + path.relative_to(ROOT).as_posix())
            for wp in sorted((ROOT / "assets" / "wallpapers").glob("*")):
                if wp.is_file() and not wp.is_symlink():
                    out.write(wp, "source/assets/wallpapers/" + wp.name)
            for notice in sorted((ROOT / "assets").glob("FREEDOOM-*.txt")):
                out.write(notice, "source/assets/" + notice.name)
        os.replace(guest / archive.name, archive)
    print(archive)

if __name__ == "__main__":
    main()
