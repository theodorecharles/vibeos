# VibeOS

VibeOS is an independent x86 operating system with its own BIOS bootloader, kernel, desktop and development tools. The same desktop lets you paint a scene, inspect a running process and compile a graphical app from source.

![The VibeOS desktop with Terminal, Files, a rocket painted in Draw and the live System Monitor tiled together](docs/screenshots/desktop.png)

[First boot](#first-boot) · [Desktop tour](#desktop-tour) · [Applications](#applications) · [Build options](#build-options) · [Inside VibeOS](#inside-vibeos)

## First boot

On a Linux host, install Git, GNU Make, GCC with `-m32` and `-m64` support, G++ with C++23, binutils, NASM, Python 3 and QEMU for x86-64. The wallpaper builder needs one of Pillow, ImageMagick or FFmpeg.

```sh
git clone https://github.com/theodorecharles/vibeos.git
cd vibeos
make -j4 image
make run AUDIO_BACKEND=none
```

This starts QEMU with standard VGA, 512 MiB of RAM and sound muted. Use `make run` for PipeWire audio. QEMU uses KVM when `/dev/kvm` is present. To force software emulation, add `QEMU_ACCEL="-accel tcg -cpu max"` to the run command.

1. Choose a username and enter a password twice. The [first account](docs/ACCOUNTS.md) becomes the administrator.
2. Press **F1** to open Applications. Try **Draw**, then open **Files** and press **F9** to tile the windows.
3. When you're done, save your work and choose **F1 → Power → Shut down**.

> [!IMPORTANT]
> Your accounts, files and saves live in `build/vibeos.img`. Shut down the guest before rebuilding or switching hypervisors. A normal `make image` preserves your data. **`make clean` deletes the entire build directory, including the disk.**

## Desktop tour

The VibeUI desktop has two workspaces. Try a different wallpaper on the **Theme** tab in Settings, then switch desks with **Ctrl+Alt+Right**. Appearance settings persist across boots.

| Applications on the Synthwave desktop | Midnight theme in Settings |
| :---: | :---: |
| ![The F1 launcher against a purple mountain sunset](docs/screenshots/launcher.png) | ![Theme preferences with ten themes, six fonts and wallpaper options](docs/screenshots/themes.png) |

| To do this | Press |
| --- | --- |
| Switch windows | **Alt+Tab** |
| Maximize or restore | **F5** |
| Snap left or right | **F7** or **F8** |
| Move a window to the next desk | **Ctrl+Alt+Shift+Right** |
| Show the desktop | **F11** |
| Open the offline handbook | **Ctrl+Shift+H** |

The [handbook](docs/help) includes a [keyboard guide](docs/help/18-shortcuts.md), a [shell command reference](docs/help/07-commands.md) and instructions for [networking](docs/help/10-network.md) and [audio](docs/help/12-media.md).

## Applications

Type `programs` in Terminal to see what's installed. These screenshots come from a standard build running in QEMU. Enter the command above each screenshot to open that app. In the standard build, the four apps below draw on a canvas inside Terminal. Press **Esc** to return to the prompt.

| ArtCraft Studio · `run artcraft` | VibeTracer · `run vibetracer` |
| :---: | :---: |
| ![Alpine Twilight open in ArtCraft Studio with a layer stack and palette](docs/screenshots/artcraft.png) | ![Ray-traced chrome and glass spheres on a checkerboard in VibeTracer](docs/screenshots/vibetracer.png) |
| **VibeCity** · `run vibecity` | **VibeFractal** · `run vibefractal` |
| ![A small isometric town, roads and a river in VibeCity](docs/screenshots/vibecity.png) | ![A purple and orange Julia set rendered in VibeFractal](docs/screenshots/vibefractal.png) |

### Explore offline

| Orbit · `vibe run /share/orbit.vibe` | Classic Browser · `browser about:vibeos` |
| :---: | :---: |
| ![Three planets and a moon in Orbit with the Aurora palette selected](docs/screenshots/orbit.png) | ![The offline VibeOS guide in the classic Browser reader](docs/screenshots/browser.png) |

### Compile your first app

The [Orbit example](user/samples/orbit.vibe) ships as source on the guest disk. Run it from Terminal with the built-in [Vibe compiler](docs/VIBE.md).

```text
vibe run /share/orbit.vibe
```

Press **1**, **2** or **3** to change colors, **S** to change speed and **Space** to pause. Press **Q** to quit. To keep a compiled copy in your home directory, run these two commands.

```text
vibe build /share/orbit.vibe /home/user/orbit
run /home/user/orbit
```

You can also [compile C in VibeOS](docs/VIBECC.md), explore the [ArtCraft suite](docs/ARTCRAFT.md) or [write a native app](user/README.md).

## Build options

Run these commands on the **host** with the guest powered off.

| Goal | Host command | What you get |
| --- | --- | --- |
| VMware Workstation | `make vmware` | Open `build/vibeos.vmx`. Its VMDK points to the same raw disk as QEMU. |
| Accelerated desktop | `make run-gl` | VirtIO GPU and VirGL on a host with SDL, OpenGL and a working render node. |
| Play Freedoom | `make doom-image` then `make run` | Downloads and verifies Freedoom Phase 2, then installs it on the guest disk. Open **DOOM** from the desktop. |
| Build an installer | `make iso` | Creates `build/vibeos-installer.iso` from your disk. Read the [installer guide](docs/INSTALLER.md) first. |

A fresh standard build includes the [DOOM engine](third_party/doomgeneric/VIBEOS.md) without game data. The [optional Freedoom download](docs/help/13-doom.md) is pinned to version 0.13.0 and checked against its SHA-256 digest. Keep personal VM disks and ISOs private.

### Browser with Ladybird components

The optional build uses Ladybird's HTML parser, CSS lexer, URL library and JavaScript parser in a separate process. VibeOS handles networking, layout and painting. Check the [extra build dependencies and web platform limits](docs/LADYBIRD.md) before starting.

```sh
make ladybird-source
make -j4 ladybird-image
make run-ladybird
```

The Ladybird build uses a separate disk in `build/accelerated/`. Open **Browser** and press **Ctrl+H** to try the offline guide.

## Inside VibeOS

- [VibeBoot](boot/stage2.asm) sets the graphics mode and loads a freestanding [32-bit kernel](kernel/kernel.c) written in C and assembly. The boot menu offers safe mode and kernel snapshot rollback.
- [VibeUI](docs/UI.md) manages windows and input. The [graphics drivers](kernel/gpu) support software rendering, VMware SVGA II and VirtIO GPU.
- [Native applications](user/) are static x86-64 ELF executables. They run in ring 3 and use the [VibeOS system call interface](kernel/x64/abi.h).
- [AppFS and VibeFS2](docs/DISK-LAYOUT.md) separate read-only programs and samples from writable user files. Each account has 64 filesystem nodes including the root, with a 64 KiB limit per file.

VibeOS is experimental. Start with a VM. The current desktop supports one display, and the browser implements a subset of the web platform.

Run `make test-unit` for host checks or `make test` to include a QEMU boot test. For deeper work, see the [verification notes](docs/VERIFICATION.md), [graphics tests](docs/GRAPHICS-TEST.md), [troubleshooting guide](docs/TROUBLESHOOTING.md) and [project roadmap](docs/PLAN.md).
