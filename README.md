# VibeOS

VibeOS is an independent bare-metal x86 operating system built from scratch with
its own BIOS graphical bootloader (**VibeBoot 2.0**), 32-bit C/NASM kernel,
VibeFS2/AppFS storage, cooperative **VibeUI** desktop, **SSH-2** server,
**6-bus multi-track audio mixer**, **10 dynamic themes** (with 14 wallpapers and
6 system fonts), **package & kernel updater** (`vpkg` / `sysupdate` with
3-slot boot rollback), **guided bare-metal/VMware installer**, and **126 static
x86-64 Ring-3 ELF64 applications** (including native `git`, VibeCC, Vibe 0.1,
and the 20-app ArtCraft Creative Suite). The accelerated build adds a native
VirtIO GPU / VirGL 3D compositor and an isolated HTML worker built from pinned
Ladybird source. See [what runs and what is missing](docs/LADYBIRD.md) and the
[operations runbook & future roadmap](docs/RUNBOOK.md).

## Launch the supplied build

From this checkout, run the following for QEMU with OpenGL, an E1000 adapter,
audio and 512 MiB of guest RAM. The new image is in `build/accelerated/`.
The earlier `build/desktop/` disk and its saves are separate.

```sh
make run-ladybird
```

The target uses x86-64 QEMU, KVM when available and SDL with GL. The host
needs a working render node and QEMU with the VirGL and SDL backends.
Set `AUDIO_BACKEND=none` to run silently. If the host lacks GL, use
`make BUILD_DIR=build/accelerated WITH_LADYBIRD=1 LADYBIRD_ENTITIES=1 run`
for standard VGA. Software CPU emulation is slower than KVM.

In a new checkout, fetch only the pinned Ladybird tree and build the image
before launching. The [port notes](docs/LADYBIRD.md) list the Rust, Clang
and Git prerequisites. No external dependency bootstrap runs.

```sh
make ladybird-source
make -j8 ladybird-image
make run-ladybird
```

For a prebuilt VM, extract the portable ZIP (`build/accelerated/vibeos-desktop.zip`)
into a writable folder. Follow `START-HERE.txt` for QEMU or open `vibeos.vmx`
in VMware Workstation. The package contains a fresh disk, the HTML worker, Freedoom
and guest sources with the Ladybird build recipe. Regenerate it with
`make package-ladybird`. The raw image and the VMDK descriptor refer to the
same data. Shut down through **F1 → Power** before switching hypervisors,
backing up the three VM files or rebuilding the disk.

### Try the accelerated desktop

* Enter `video` in Terminal to check the driver. `refresh 120` saves the
  higher desktop target. `refresh 60` restores the default. The desktop
  sleeps while idle. Press **Ctrl+Alt+Right** to turn to the other workspace.
* Run `bench 120` to move cached windows or `bench full 120` to repaint
  and upload every visible layer each frame for five seconds. `perf`
  reports guest timings. [The graphics checks](docs/GRAPHICS-TEST.md) also
  measure QEMU buffer submissions and GPU activity on the host.
* Open **Browser** and press **Ctrl+H** for an offline HTML guide, or enter
  `browser about:vibeos` in Terminal. HTML responses use a separate 64-bit
  LibWeb process. **Ctrl+P** switches to the classic reader for GET forms.
* Type `programs` to list the read-only application volume, `run lady` to
  parse an HTML sample or `run file /bin/lady` to identify the executable.
  See [native applications](user/README.md) for the ABI and examples.

The GPU composites premultiplied window textures, transparency, masked glass
blur, highlights and 3D workspace transforms. It also handles scanout and the
cursor on the tested VirtIO device. The CPU paints text and controls into
the textures. Monitor refresh and tear-free output depend on the host.
Capture desktop screenshots locally with `make screenshots` or
`python3 scripts/test-desktop-gl.py build/accelerated/vibeos.img`.

## System highlights

* **VibeBoot 2.0 & Snapshot Rollback**: Graphical VBE boot manager (`boot/stage2.asm`) with countdown splash, `F2`/`Down` boot menu, safe mode, video-mode selection, and 3-slot verified kernel snapshot rollback (`R` key or `snapshot` / `sysupdate` commands).
* **SSH-2 Server**: Native RFC 4251–4254 `sshd` (`curve25519-sha256`, `ecdsa-sha2-nistp256`, `aes128-ctr`, `hmac-sha2-256`) on port `2222` with VibeOS account authentication, live shell/exec channels, `/proc/*` reads, and telemetry integration (`sshd status`, `ssh -p 2222 user@<ip>`).
* **Themes, Wallpapers & System Fonts**: 10 live themes (`glacier`, `midnight`, `synthwave`, `sakura`, `forest`, `amber`, `cyberpunk`, `nordic`, `espresso`, `paper`), 14 high-resolution `.vwp` wallpapers, 6 system fonts (`sans`, `mono`, `serif`, `retro`, `tech`, `rounded`), `Ctrl+Alt+T` quick cycle, tray controls, and `/bin/vibethemes` visual preview studio.
* **Multi-Track Audio & 6-Bus Mixer**: 48 kHz 16-bit stereo Intel HDA mixer with 4 concurrent WAV tracks, 16 DOOM SFX channels, 4-voice synth, Ring-3 PCM streaming (`VIBE_AUDIO`), and per-bus Volume/Mute/Solo/Pan/VU meters in Settings → Audio Mixer, `mixer`, and `/bin/vibemixer`.
* **All-in-One 8-Tab Settings**: Unified VibeUI control center covering General, Access, Storage, Theme, Audio Mixer, Net/SSH, Updates/Snapshots, and Debug/Logs.
* **Structured Logging, Telemetry & Debugger**: Ring-buffered kernel logger (`klog`), live subsystem counters (`/proc/telemetry`, `/proc/klog`), shell `debug`/`log`/`telemetry` commands, and `/bin/vibedebug`.
* **Package Manager (`vpkg`) & Self-Updates (`sysupdate`)**: Verified `.vpkg` package install/upgrade/remove and `.vku` kernel updates with automatic pre-update snapshots and `/bin/vibeupdate`.
* **Bare-Metal USB & VMware Installer ISO**: Hybrid El Torito CD/DVD + BIOS USB MBR installer (`make iso` / `scripts/build-iso.py`), Live ISO AppFS mounting, `install` shell wizard, and `/bin/vibeinstall`. See [the release runbook](docs/RUNBOOK.md).
* **Native Git, Compilers & 126 Ring-3 ELF64 Apps**: Local `/bin/git` + `/bin/vibegit`, in-guest C compiler (`cc`), typed Rust-like compiler (`vibe`), 20-app [ArtCraft Creative Suite](docs/ARTCRAFT.md), science/audio/dev studios, and CLI utilities (`programs`).
* **AI Agent Docs & Codex Bridge**: Root engineering contract ([`AGENTS.md`](AGENTS.md), [`CLAUDE.md`](CLAUDE.md)), [Agent Handbook](docs/AGENT-HANDBOOK.md), [Troubleshooting Playbooks](docs/TROUBLESHOOTING.md), [Disk & ISO Sector Map](docs/DISK-LAYOUT.md), [Operations Runbook](docs/RUNBOOK.md), and the [Codex COM2 bridge](docs/CODEX-BRIDGE.md).

## Workstation desktop

The new VMX selects BIOS, IDE, 512 MiB of RAM, E1000 on NAT, a stereo HD Audio
output and VMware absolute pointer input. The VMware SVGA II path uses a
2D FIFO for display updates. Use QEMU with VirtIO for VirGL acceleration.
The guest negotiates a desktop
size with Workstation when **View → Autosize → Autofit Guest** is enabled.
Ctrl+Alt+Enter switches Workstation to or from fullscreen. Ctrl+Alt releases
guest input. Open **Settings → Display size** to try a manual mode from
640×480 to 1920×1080. Choose Keep within 12 seconds to save it.

Open Browser and visit `https://example.com/`. Ctrl+S saves the response in
`/Downloads`; choose Files in the browser to reveal it. In Terminal, `net`
shows your guest IP, gateway, resolver and packet counts. A host web service
listening on the host's VMnet8 address can serve files to the guest. On this
Linux host, start Workstation NAT if it is stopped.

```sh
sudo systemctl start vmware-networks
ip -4 address show vmnet8
```

Workstation's graphical console can exchange text with the guest clipboard.
Copy text on the host, run `hostclip get` in guest Terminal, then paste into
Editor or Browser with Ctrl+V. To send text back, copy it inside VibeOS and
run `hostclip put`. Availability depends on the Workstation console and its
guest isolation settings. File transfer currently uses HTTP downloads.

## Build and play

The basic build uses GCC with x86 `-m32` and `-m64` support, G++ with C++23,
binutils, NASM, Make, Python 3 and QEMU (`qemu-system-x86_64` for the
desktop, plus `qemu-system-i386` for compatibility tests). A 32-bit host C
library is not needed for the freestanding kernel build.

```sh
make doom-image
make run
```

`make doom-image` compiles the engine and OS, downloads the official Freedoom
0.13.0 game data with a pinned SHA-256 check, and installs the IWAD into the disk
image. Launch **DOOM** from the desktop icon, applications menu, or `doom` shell
command. Freedoom supplies freely distributable game content for the DOOM
engine. To play the original game, supply your own IWAD instead:

```sh
make doom-image WAD=/absolute/path/doom.wad
# Also supported: doom1.wad, doom2.wad, freedoom2.wad.
make run
```

`make` builds the desktop and engine without downloading game data. A previously
installed IWAD remains installed. `make doom-assets` fetches and verifies
Freedoom separately. Game data lives outside the small desktop filesystem.

[DOOM engine provenance and license](third_party/doomgeneric/VIBEOS.md).

The default boot display is **1280×800 at 32 bits per pixel**. Settings can
change it while the desktop is running. For a different *initial* VBE request,
use `make image VIDEO_WIDTH=1920 VIDEO_HEIGHT=1080` and pass the same variables
to `make run`. Unsupported modes fall back to a smaller display. VGA 320×200
is the minimum compatibility mode.

These paths apply to a default source build without the optional Ladybird components.
Use `make run-gl` for the accelerated compositor in this build.

| Artifact | Use |
| --- | --- |
| `build/vibeos.img` | Bootable raw IDE disk with a 128 MiB base and AppFS tail |
| `build/vibeos.vmdk` | VMware descriptor referring to the raw disk |
| `build/vibeos.vmx` | Open in VMware Workstation |
| `build/kernel.elf` | Linked kernel and DOOM engine with symbols |

Ordinary rebuilds preserve desktop files, the installed IWAD, and DOOM saves.
`make clean` deletes `build/`, including the disk and saved data. Stop the VM
before rebuilding or installing an IWAD into its disk.

## Desktop

Use **F1** or the **vibeOS** button to open the launcher. Type the start of an
application name, use the arrow keys to select a result, and press Enter. Escape
or a click outside dismisses the launcher. Open applications appear on the
taskbar of their workspace.

Drag a title bar to move its window. Double-click it to maximize or restore.
Drag an edge or corner to resize. Drag a title bar to a screen edge to preview
a left or right snap, or to the top to maximize. Dragging a maximized or
snapped window by its title bar restores its previous size.

| Key | Action |
| --- | --- |
| `F1` | Open the application launcher |
| `Alt+Tab` / `Alt+Shift+Tab` | Switch among running windows on this desk, in order of recent use |
| `F2` / `F3` | Next / previous visible window |
| `F4` or `Ctrl+S` in Editor | Save the document |
| `F5` / `F6` | Maximize or restore / minimize |
| `F7` / `F8` | Snap left / right |
| `F9` / `F10` | Tile / cascade windows on the current desk |
| `F11` | Show desktop / restore its windows |
| `Ctrl+Alt+Left` or `Ctrl+Alt+Right` | Switch between Desk 1 and Desk 2 |
| Add `Shift` to the workspace shortcut | Take the active window to the other desk |
| `Alt+F4` | Close the active window |
| `Esc` | Dismiss an editor decision or the launcher, otherwise focus Terminal |

Click **Desk 1** or **Desk 2** in the taskbar to switch desks. Launching an
already-open application takes you to its window. The narrow button at the
right of the taskbar shows or restores windows on the current desk.

In **Editor**, click to place the caret and drag or use Shift+arrows to select
text. Ctrl+A selects the document. Ctrl+C, Ctrl+X and Ctrl+V share text through
the guest clipboard. Ctrl+Z and Ctrl+Y undo and redo recent edits. The mouse
wheel scrolls without moving the caret. Home and End move to line boundaries.
Ctrl+Home and Ctrl+End move to document boundaries. Ctrl+F searches the
document. Enter and Shift+Enter move between matches, and Escape returns to editing.
Press Ctrl+F and type a search term. Enter and Shift+Enter select the next and
previous matches. Escape returns to editing with the match selected.

Closing a modified document or opening a different file offers **Save**,
**Discard**, and **Cancel**. If another application changed the file on disk,
Editor keeps the draft and reports the conflict. To keep both versions, open
Terminal and run `saveas /home/user/new-name.txt`. The name must be unused.

In **Terminal**, Ctrl+V inserts clipboard text into the command line. Pasted
line breaks become spaces, and Enter runs the command. Ctrl+Shift+C copies
the current command, or copies retained output when the command line is
empty. Wheel or Page Up / Page Down scrolls through up to 256 terminal lines.

In **Files**, click a row to select and double-click to open. Up/Down selects,
Enter/Right opens, and Backspace/Left goes up a folder. Click **Name** or
**Size** in the column header to sort. Click the same header again to reverse
the order. Folders stay grouped together.

| Files shortcut | Action |
| --- | --- |
| `Ctrl+N` / `Ctrl+Shift+N` | New file / folder |
| `Ctrl+R` | Rename the selection |
| `Ctrl+F` | Filter this folder by part of a name. Escape clears the applied filter |
| `Ctrl+C`, `Ctrl+X`, `Ctrl+V` | Copy a file or move a file/folder using Cut and Paste |
| `Delete` | Move to Trash. Inside Trash, restore to the original folder |
| `Alt+H`, `Alt+D`, `Alt+T` | Home, Downloads, Trash |

Name conflicts leave both items intact. If a trashed item's original location
is unavailable, cut it in Trash and paste into a folder of your choice. Shell
`rm` permanently deletes a file.

**Ctrl+Alt+S** captures the desktop and reveals the new bitmap in
`/Screenshots`. The `screenshot` shell command prints its path and dimensions.
Captures use a 256-color BMP and retain native resolution when the encoded
image fits in VibeFS. A busier image uses a smaller resolution to fit. Open the
image in Files and press 0 to fit, 1 for actual size, or 2 for double size.
Left/Right opens neighboring images and Escape returns to the folder.

Select a document in Files and press **Ctrl+I**, or run `analyze PATH` in
Terminal, to count bytes, words and newline characters in a private copy.
**System → Jobs** shows the result or lets you cancel a busy job. The document
worker runs in ring 3 with its own code, data and stack. Timer interrupts let
the desktop keep processing input while the worker runs. A processor fault
stops the job and writes details to `/etc/last-job-fault.txt`.

**System** and the `uname` command show the version and a 12-character build ID.
**System** shows the display, available memory, output device, network and
filesystem usage. Its Windows page can switch to a window on either desk or
close it. Events records recent system messages. Copy the diagnostic report
to the guest clipboard to paste into a document. **Power** offers Restart and
Shut down and lets you save, discard or keep editing a modified document.

## Networking and Browser

Open **Browser** in the applications menu, or enter `browser https://example.com/`
in Terminal. The address field accepts URLs and search phrases. Searches open
DuckDuckGo Lite. Browser requests run in the guest through its Intel E1000
adapter, lwIP IPv4 stack, DHCP, DNS and TCP.

The supplied QEMU and VMware configurations use NAT and automatic addressing.
Type `net` for the current address, gateway, DNS resolver, and transmitted and
received packet counts. After a successful request it identifies the last local
or publicly addressed service that replied. In QEMU, a web server on the host loopback interface is
reachable at `http://10.0.2.2:PORT/`. In VMware, use the host's reachable
address on its NAT network. For a LAN with fixed addresses, use your network's
values in the following command. `net auto` restores DHCP. Both choices persist.

```text
net manual 192.168.1.50 255.255.255.0 192.168.1.1 192.168.1.1
```

Browser renders text, links, lists, standalone PNG/JPEG images and simple
GET forms with one text field. Click an image label in a page to load it.
Click a form field, type a value and press Enter to submit. HTTPS verifies
the server's name, certificate chain and validity dates with BearSSL and the
bundled Mozilla roots. It requires TLS 1.2, a working UTC guest clock and
CPU RDRAND. Trust failures stop the request and display the reason.

| Browser control | Action |
| --- | --- |
| Ctrl+H | Open the built-in offline guide |
| Ctrl+L | Edit the address or search terms |
| Ctrl+P on HTML with LibWeb installed | Switch between the LibWeb worker and the classic reader |
| Tab, then Enter | Select and follow a page link |
| Ctrl+click a link | Open it in a new tab |
| Ctrl+T / Ctrl+Tab / Ctrl+W | Open, switch or close a tab |
| Alt+Left / Alt+Right / Ctrl+R | Go back, go forward or reload. Stop cancels the active request |
| Ctrl+F / Ctrl+G | Find text or focus the first supported form field |
| Ctrl+D / Ctrl+B | Save or open the persistent bookmark |
| Ctrl+Shift+Delete | Clear navigation history in all tabs |
| Play or Ctrl+P on a WAV/MIDI response | Play or stop audio at the system volume |
| Ctrl+C / Ctrl+V | Copy page text or paste in the address field |
| Click text, then Shift+click | Select the range to copy |
| Ctrl+S / Files | Save the completed response in `/Downloads` or reveal it |
| + / - on a text page | Double text size or restore normal size across restarts |
| 0 / 1 / 2 on an image | Fit, actual size or double size |

Up to three tabs share one transfer queue. A page can finish loading while you
type in another app. The guest stores the last 12 addresses per tab. After a
restart, Browser restores your tabs and navigation position. Choose Reload to
visit a recovered address. Ctrl+Shift+Delete clears their saved histories.
Save accepts successful responses up to 64 KiB and reports
filename conflicts. The reader accepts responses up to 128 KiB and displays
PNG/JPEG images up to 512 Ki pixels on guests with at least 104 MiB RAM.
Sites requiring JavaScript, CSS layouts, POST forms, uploads, video, cookies,
or TLS 1.3 require further browser work.

The network integration test runs a local HTTP service and checks browser
navigation, file persistence, form submissions and recovery after a live
disconnect. Its optional public checks visit Example Domain, RFC 768, a
DuckDuckGo Lite result page and a site with a mismatched certificate.

```sh
make test-network
python3 scripts/test-browser.py build/vibeos.img --public
```

## Shell

Type `help` for the command overview. Commands and filesystem paths are case
insensitive. Utilities execute inside the kernel.

| Area | Commands |
| --- | --- |
| Navigation | `pwd`, `cd`, `ls`, `tree`, `find`, `stat` |
| Files | `cat`, `touch`, `write`, `append`, `cp`, `mv`, `rm`, `mkdir`, `rmdir` |
| Text | `echo`, `grep [-i] PATTERN FILE`, `wc FILE`, `head FILE [LINES]`, `tail FILE [LINES]`, `hexdump FILE` |
| Storage | `nodes`, `df`, `du [PATH]`, `sync`, `format confirm` |
| System | `uname`, `uptime`, `free`, `video`, `perf`, `display`, `net`, `sound`, `hostclip`, `reboot`, `shutdown` |
| Apps | `edit PATH`, `open PATH`, `files`, `apps`, `settings`, `system`, `about`, `doom`, `gui` |
| Windows | `snap left`, `snap right`, `snap restore`, `tile`, `cascade` |
| Shell | `help`, `clear`, `history`, `source FILE` (or `. FILE`) |

The shell supports single/double quotes, escaped spaces, `;` command sequences,
`>` overwrite redirection, `>>` append redirection, and scripts with `#`
comments. Double-quoted strings accept `\n`, `\r`, and `\t` escapes.

```text
mkdir /projects
write /projects/notes.txt "First line\nSecond line\n"
grep -i second /projects/notes.txt
cat /projects/notes.txt > /projects/copy.txt
echo "Third line" >> /projects/copy.txt
wc /projects/copy.txt; stat /projects/copy.txt
write /projects/demo.sh "pwd\nls /projects\necho Done\n"
source /projects/demo.sh
snap left
```

Up/Down recall the last 16 commands; Left/Right move the insertion caret; Tab
completes commands and unquoted paths; Ctrl+A/E go to the start/end; Ctrl+U
clears input; Ctrl+C cancels it; Ctrl+L clears output.

## DOOM controls

DOOM scales its 320×200 framebuffer to the guest display and runs its original
35 Hz game simulation. The native sound mixer plays positional IWAD effects and
synthesizes MIDI and MUS game scores.

| Key | Action |
| --- | --- |
| Arrows | Move and turn |
| `W`, `A`, `S`, `D` | Move and strafe |
| Ctrl | Fire |
| Space / `E` | Use a door or switch |
| Shift | Run |
| `1`–`7` | Select weapon |
| Tab | Automap |
| Esc | Game menu |
| `F2` / `F3` | Save / load game |
| `F4` | Adjust game effects and music volumes |
| `F10`, then `Y` | Quit the game and release its memory |
| `F11` | Switch between fullscreen and a resizable desktop window |
| Alt+Tab | Switch to another desktop window and pause the game |
| `F12` | Suspend gameplay and sound. Launch DOOM again to resume |

The launcher starts the game in fullscreen on its first launch. Use
`doom window` or `doom fullscreen` in Terminal to choose a presentation.
The window keeps its last game frame when you switch away. Clicking the
window or restoring it from the taskbar resumes gameplay and sound. Its close
button opens DOOM's quit confirmation. Savegames and configuration persist
separately from VibeFS. After Quit you can launch a fresh game immediately
and load a saved game.

## Sound and media

In **Settings**, scroll or press Down to reach **Master volume**, **Mute
output**, **Test sound**, and **Music player**. Use Left/Right or click the
minus/plus ends of the volume value. The guest saves volume and mute to VibeFS.
The test plays two notes. The music player includes a short MIDI demo.

Open a WAV or MIDI file in **Files** to play it. Browser downloads appear in
`/Downloads`. The player supports 8-bit and 16-bit mono and stereo PCM WAV
files between 1 and 96 kHz, and MIDI files with quarter-note timing. Guest
files can be up to 64 KiB. **Stop** and **Replay** act on the selected file.
Closing Settings stops playback. Opening DOOM stops desktop playback and
uses the game's own mixer settings.

The terminal provides the same controls.

```text
sound
sound test
sound 40
sound mute
sound unmute
sound demo
sound play /Downloads/song.mid
sound stop
```

`sound` reports the detected guest output and master volume. Both VM launch
configurations use an HD Audio controller. The QEMU desktop launcher sends
audio to PipeWire by default. On a host using PulseAudio, run
`make run AUDIO_BACKEND=pa`. Headless `make run-qemu` uses a silent backend.


## Verification

```sh
make test
make test-doom
make test-doom-save
make screenshots
```

Additional checks for the accelerated image use disposable guest state.
The SDL desktop test requires the [graphics test prerequisites](docs/GRAPHICS-TEST.md)
and ImageMagick. The VirGL encoder test uses the host virglrenderer library.

```sh
make test-unit test-user test-virgl test-svga
make test-libweb test-libweb-dual
python3 scripts/test-desktop-gl.py build/accelerated/vibeos.img
python3 scripts/test-graphics.py build/accelerated/vibeos.img --backend virgl --display sdl --memory 512 --full --min-ratio .95
```

The following suites exercise native networking, audio, files, protected jobs,
the window manager and Workstation. Each uses a private disk or a snapshot.

```sh
make test-unit test-desktop test-files test-jobs
make test-audio test-network
python3 scripts/test-doom-window.py build/desktop/vibeos.img
python3 scripts/test-browser.py build/desktop/vibeos.img --public
python3 scripts/test-vmware.py build/desktop/vibeos.img --public --doom --port 53317
python3 scripts/test-session.py build/desktop/vibeos.img
python3 scripts/benchmark.py build/desktop/vibeos.img --runs 5
```

QEMU integration checks boot, shell, desktop, and game behavior and writes
results under `build/test-results/`. Test/screenshot runs use disposable or
snapshot disk state. The shell suite exercises the actual parser/filesystem
with memory-backed sectors, sanitizer checks, and malformed-input fuzzing.
The DOOM runtime test executes the exact freestanding 32-bit runtime on Linux.
`make test-unit` runs shell, disk-image, window-manager, and DOOM-runtime checks
without QEMU. `make test-doom` also installs game data and tests gameplay.
After installing an IWAD, `make test-doom-save` saves a game to a temporary disk,
cold boots, reloads it, and verifies the preserved ammunition value.

Window geometry, focus, snapping, restoration, and layout checks also run
without a VM or a 32-bit host C library:

```sh
gcc -m32 -Os -ffreestanding -fno-builtin -fno-pie -no-pie -nostdlib \
  -fno-stack-protector -ffunction-sections -fdata-sections \
  -Wl,--gc-sections tests/wm-check.c -o /tmp/vibeos-wm-check
/tmp/vibeos-wm-check
```

`make run-qemu` boots without a graphical display and sends kernel/shell output
to the host terminal. Use `make run` for interactive keyboard/mouse input.

## Current limits

The desktop and DOOM use built-in, trusted kernel code. Protected, preemptible
execution supports the document analysis worker and two static x86-64
tasks, one for Terminal and one for Browser. Dynamic linking, arbitrary
process creation, general IPC and a POSIX browser runtime remain open. Each desktop app has one window. Browser offers three tabs. Its HTML reader
supports a subset of today's web, described above.

VibeFS supports 64 nodes including folders, names up to 27 bytes and files up
to 64 KiB. Original 4 KiB slots remain readable. The editor, shell redirection,
screenshots and downloads share the 64 KiB file limit. The shell accepts
127-character commands, up to 32 arguments and up to four nested scripts.
Use the Browser address field for longer URLs. DOOM uses separate larger slots
for saves and game data.

The accelerated and fallback paths support one display. Input uses PS/2 and VMware absolute
pointer events. International text editing, multi-monitor, UEFI/AHCI/NVMe bare-metal
drivers, remote signed `vpkg` repositories, SSH public-key/SFTP, `git` network transport,
and compressed audio/video codecs remain on the roadmap.

See the [observed workflows and measurements](docs/VERIFICATION.md),
[architecture and milestones](docs/PLAN.md), and the
[operations runbook & future roadmap](docs/RUNBOOK.md).
