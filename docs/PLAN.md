# VibeOS architecture and roadmap

## What runs in the guest

VibeOS boots its own 32-bit x86 kernel via **VibeBoot 2.0** from an IDE disk
or hybrid El Torito/USB installer ISO. It uses BIOS services during startup,
then drives the display, storage, keyboard, pointer, network and audio devices
directly. The default VM has 512 MiB of RAM and requests a 1280×800 desktop.
VMware Workstation uses SVGA II 2D acceleration. QEMU with a GL display and
`virtio-vga-gl` can offload 3D composition to VirGL.

The VibeUI desktop, Terminal shell, Files, Editor, 8-tab Settings, Help, System,
SSH-2 server (`sshd`), `vpkg`/`sysupdate`, snapshot manager, guided installer,
6-bus audio mixer, structured telemetry/klog, and DOOM run cooperatively in
kernel space. The 126 static x86-64 Ring-3 ELF64 apps (including `git`, `cc`,
`vibe`, the 20-app ArtCraft suite, system studios, and CLI tools) execute in
isolated long-mode userland slots. In the [Ladybird build](LADYBIRD.md), a
separate native x86-64 task parses and lays out HTML and runs supported scripts.
The full upstream Ladybird application and remaining bare-metal/network items
are tracked in the [operations runbook & future backlog](RUNBOOK.md).

## Boot and interrupts

1. BIOS loads the custom 512-byte boot sector at physical `0x7C00`.
2. Stage one reads eight sectors starting at LBA 1 into `0x8000`.
3. Stage two records up to 64 E820 entries, selects a video mode, enables
   A20 and enters protected mode with a flat GDT. It initializes the x87 FPU
   and sets the kernel stack pointer to `0x01F00000`.
4. ATA PIO reads the kernel in batches of up to 128 sectors, checking DRQ
   for each sector. It starts at LBA 16, skips from 2047 to 4096 if needed,
   and writes the payload contiguously starting at physical `0x00100000`.
5. The assembly entry clears BSS and calls `kmain`. The kernel starts COM1
   logging, records available RAM, initializes graphics and input, detects
   power controls, installs the IDT and PIC, and starts a 1,000 Hz PIT.
6. The kernel probes ELF64 support, mounts AppFS and selects a compositor.
   After account setup or sign-in it mounts the selected VibeFS volume,
   restores preferences, starts networking and audio, and enters the desktop
   event loop.

Timer interrupts supply monotonic milliseconds, preempt user code and wake
an idle CPU. The kernel polls PS/2 input and device queues between tasks.
DOOM uses its own 35 Hz simulation clock. Supported BIOS VMs expose ACPI
power-off through the RSDT and a static S5 sleep package. The boot disk
must be the primary IDE master. UEFI, AHCI, NVMe and USB input need more
drivers.

## Native applications and isolation

The kernel enters long mode for static ELF64 applications on an x86-64
processor with NX and SSE2. Traps, system calls and timer ticks return control
to the 32-bit scheduler. Terminal and Browser use the same virtual addresses
with separate page tables, physical RAM, heaps, guarded stacks and saved
registers. The loader rejects overlapping segments, writable executable
mappings and dynamic dependencies. Each task has CPU and system call budgets.
The kernel validates addresses before copying data across the boundary.

- **Terminal** resolves bare program names in `/bin` on AppFS. An explicit
  path can launch an executable from the signed-in user's `/home/user` tree.
  Programs can read VibeFS and AppFS files and create new files under that
  home directory. [VibeCC](VIBECC.md) compiles a subset of C into static
  ELF64 executables entirely in the guest.
- **[Vibe](VIBE.md)** uses the same x86-64 code generator with a typed
  language front end. `vibe build` saves an executable on VibeFS. For
  `vibe run`, the kernel lets the installed `/bin/vibe` compiler publish
  one image to `/dev/launch`. After a successful compiler exit the loader
  validates that image and starts it in the same slot with a fresh stack.
  The kernel clears the staging buffer on completion or cancellation.
- **Graphics programs** can use a double-buffered 640×360 canvas in Terminal.
  The kernel clips drawing commands, swaps buffers on presentation and
  delivers queued keys and clicks. Esc stops the program. See the
  [native ABI and examples](../user/README.md).
- **Browser** launches `/bin/lady` with a restricted service table. It reads
  the document, base URL, viewport, click history and selected page resources
  through read-only pseudo-files. It cannot open a socket, access the user's
  disk or draw directly. Navigation, a tab change or closing the window
  cancels the current worker.
- **Document analysis** uses a separate 32-bit ring-3 job. The kernel copies
  the input into a private mapping, grants access to the job's code, data
  and stack, and collects counts or reports a fault. System can stop or
  restart the job.

## Physical memory layout

Ranges below are inclusive. The kernel checks optional work areas against the
BIOS memory map before use. The default layout has two native execution slots.

| Region | Purpose |
| --- | --- |
| `0x5000` | Boot information, including framebuffer and memory-map count |
| `0x5200`, `0x5400` | VBE scratch buffers |
| `0x6000` | E820 entries |
| `0x7C00` | BIOS boot sector |
| `0x8000` | Second-stage loader |
| `0x00100000`–`0x007FFFFF` | Kernel and DOOM code, data and BSS |
| `0x00800000`–`0x00FFFFFF` | Desktop backbuffer, up to 1920×1080×4 bytes |
| `0x01000000`–`0x017FFFFF` | Previous frame for tile comparison |
| `0x01F00000` | Initial kernel stack top, growing downward |
| `0x02000000`–`0x05FFFFFF` | 64 MiB DOOM heap |
| `0x06000000`–`0x067FFFFF` | Two 2 MiB image surfaces and 4 MiB of decoder scratch space |
| `0x06800000`–`0x06FFFFFF` | Wallpaper cache |
| `0x07000000`–`0x077FFFFF` | Window texture staging |
| `0x07800000`–`0x078FFFFF` | Reader typeface and glyph mask cache for Browser and Help |
| `0x07900000`–`0x079FFFFF` | Incoming browser layout |
| `0x07A00000`–`0x07AFFFFF` | Displayed browser layout and its text payloads |
| `0x07B00000`–`0x07BFFFFF` | Decoded paint commands |
| `0x07C00000`–`0x07DFFFFF` | Two Terminal canvas buffers, 1 MiB each |
| `0x07E00000`–`0x07E0FFFF` | 64 KiB for the executable produced by `vibe run` |
| `0x08000000`–`0x081FFFFF` | First slot page tables and reserved space |
| `0x08200000`–`0x0BFFFFFF` | First 62 MiB user arena |
| `0x0C000000`–`0x0CFFFFFF` | Shared ELF loader staging area |
| `0x0D000000`–`0x0D1FFFFF` | Second slot page tables and reserved space |
| `0x0D200000`–`0x10FFFFFF` | Second 62 MiB user arena for Browser |
| `0x11000000`–`0x11FFFFFF` | 16 MiB resource cache for the active web page |
| BIOS-provided framebuffer address | Video device memory |

The linker rejects kernel and BSS growth into the backbuffer at 8 MiB.
User mappings use 4 KiB pages. Each task has a bump allocator, with memory
reclaimed on exit. The kernel can run one application at a time on a 256 MiB
VM. In that configuration the resource cache uses `0x0D000000`–`0x0DFFFFFF`
in place of the absent second slot. The classic reader works without ELF64.

## Disk and persistence

The IDE image has a 128 MiB base followed by an optional read-only application
volume. The table uses inclusive ranges of 512-byte sectors.

| LBA | Contents |
| --- | --- |
| 0 | First-stage boot sector |
| 1–8 | Second-stage loader including its `VBKSPAN1` layout record |
| 9–15 | Reserved loader space |
| 16–2047 | First 2,032 kernel sectors |
| 2048–2056 | Administrator VibeFS2 superblock and eight-sector node table |
| 2057–2568 | Administrator's 64 legacy file slots, eight sectors each |
| 2600–2608 | Second account's VibeFS2 superblock and node table |
| 2609–2617 | Third account's VibeFS2 superblock and node table |
| 3584–3711 | Account records and commit markers |
| 4096–8190 | Up to 4,095 additional kernel sectors |
| 8191 | IWAD metadata (`VIBEWAD1`) |
| 8192 onward | Read-only IWAD data, up to 64 MiB |
| 196608 | DOOM save/config superblock (`VIBESAV1`) |
| 196609–196610 | DOOM save/config directory |
| 196611–204802 | 16 save/config slots of 256 KiB each |
| 212992–229375 | Administrator's two VibeFS file banks |
| 229376–245759 | Second account's two VibeFS file banks |
| 245760–262143 | Third account's two VibeFS file banks |
| 262144 onward | AppFS, including programs, Help and optional browser assets |

### Boot image updates

The loader and linker allow 6,127 sectors of loadable kernel data
(3,137,024 bytes). BSS consumes RAM only. `scripts/build-image.py` compares
the loader's sector count and extent boundaries with the kernel binary.
A legacy loader can install a kernel that fits entirely before VibeFS.
When a larger kernel needs additional sectors, the builder checks that
they are blank. A smaller replacement clears the released extension sectors.

The builder edits a temporary copy and atomically replaces the image. It
preserves accounts, user files, installed game data and saves. It checks
for a live or suspended VM before updating the disk. Shut down the guest
before rebuilding. **`make clean` deletes the build directory, including
its disk and persistent data.**

### Accounts and files

The first local account is the administrator and inherits any existing
VibeFS files. The administrator can add two accounts. Each has its own
files and preferences at the same paths. Locking pauses the desktop and
requires the active user's password. Switching users requires a restart.
[Local accounts](ACCOUNTS.md) describes credential validation and handling
of incomplete writes. The disk is unencrypted. AppFS, game data and DOOM
saves are shared.

VibeFS has 64 nodes per account, with parent links, case-insensitive paths,
27-byte names and up to 64 KiB per file. A write migrates an old 4 KiB slot.
Each account has two banks of 64 slots. Saving writes the inactive slot,
flushes the payload and commits a directory sector selecting it. If either
write fails, the old reference remains. Invalid metadata stops mounting.
First-use formatting requires blank metadata.

AppFS stores up to 65,536 entries with canonical case-sensitive paths of up
to 239 ASCII bytes. Records include length, sector offset and CRCs. The
kernel streams larger assets and verifies executables in full before loading,
with a 16 MiB loader limit. The regular Make targets pass
`$(BUILD_DIR)/appdir` to the image builder to replace the application
volume. A kernel-only rebuild without `--appdir` retains the existing volume.

## Graphics and windows

The loader searches VBE modes for an XRGB8888 linear framebuffer at the
requested size. Fallbacks are 1280×720, 1024×768, 800×600, 640×480 and VGA
320×200. Settings can change the Bochs or VMware SVGA mode at runtime.
A preview reverts after 12 seconds unless the user keeps the new size.
Workstation sends auto-fit requests through its toolbox channel. The guest
constrains, snaps and maximizes windows against the new work area.

QEMU's `virtio-vga-gl` exposes modern VirtIO PCI queues. The driver
negotiates VirGL, establishes a 3D context, creates scanout and texture
resources, and waits for fences on transfers that share staging memory.
The CPU paints window contents into an 8 MiB scratch buffer. Up to eight
window textures plus one for overlays stay on the GPU. VirGL handles
ordering, clipping, premultiplied alpha, selective 5×5 blur, sheen,
perspective and presentation. During a drag the GPU can translate cached
surfaces until another event needs a repaint. The hardware cursor uses
its own queue. Explicit screenshot requests read the resulting pixels back.

The software compositor compares 32×32 tiles against the previous frame.
VMware SVGA II uses the device FIFO for updates and supported 2D rectangle
copies. Workstation runs the glass effects on the CPU. Fullscreen DOOM
bypasses desktop composition, using one texture on VirGL or bulk copies on
VGA. The scheduler targets 60 or 120 Hz and skips idle redraws.
`bench full 60`, `bench full 120` and `perf` report guest timing.
[Graphics tests](GRAPHICS-TEST.md) also inspect GPU work and submissions.
Physical monitor refresh and vertical synchronization require separate
measurement.

The window manager owns focus and taskbar order across two virtual desks.
Alt+Tab follows recent focus, resize edges change the cursor and dragging to
an edge previews snapping. Parked windows return to their previous geometry.
The launcher accepts an application name search. Editor retains the draft
if a save fails and checks for unsaved changes before shutdown. Help reads
a searchable, linked book built from `docs/help/` into `/share/help.vhb`
and works without the network or the browser worker.

## Browser and network

The PCI E1000 driver polls bounded DMA rings. lwIP handles ARP, IPv4, DHCP,
DNS and TCP. Browser multiplexes three tabs and their resources over one
active HTTP transfer. BearSSL checks certificate chains, hostnames and
validity dates for HTTPS. The HTTP client accepts chunked responses, gzip
and deflate, with a 128 KiB limit before and after decompression.

1. Browser gives the worker `/dev/page`, `/dev/base` and `/dev/view`.
   The last contains viewport width, zoom and up to 64 recorded click IDs.
2. Ladybird's LibWeb HTML parser and CSS lexer, LibURL and LibJS parser
   run in the worker. VibeOS code interprets a bounded JavaScript subset,
   applies DOM changes and CSS, computes block, inline and simple flex and
   table layouts, and emits a `VBL1` display list.
3. The kernel validates a frame of up to 1 MiB, including payload lengths,
   coordinates, colors, links and at most 14,000 paint commands. The current
   frame stays visible while the worker prepares another one.
4. The active document can request up to 32 same-origin stylesheets, classic
   scripts and PNG or JPEG images. The kernel checks the scheme, host and
   effective port again on redirects. Wuffs decodes images. Numbered
   `/dev/res/NN` inputs give the worker CSS, JavaScript or image dimensions.
   The painter keeps the image pixels in kernel memory.
5. New resources, resizes, zoom and supported click events trigger fresh
   layout. The kernel tracks edits for up to 64 form controls and handles
   URL-encoded GET and POST submissions. Ctrl+P switches to the classic
   reader. See [browser features and limits](LADYBIRD.md) for unsupported
   APIs and page compatibility.

## Host integration and audio

The normal Workstation launcher uses `vmrun`. With `make run-codex` the
host launcher starts the [Codex bridge](CODEX-BRIDGE.md) and adds a COM2
pipe to the powered-off VM. Terminal can submit prompts, review a selected
text file or save generated C or Vibe source for review. The host CLI handles
authentication. Shared guest users can send requests on the host account
while the bridge runs. Ctrl+C disconnects it and leaves the guest running.
The launcher removes its pipe settings at shutdown or the next powered-off
launch if interrupted.

The HDA controller drives a 48 kHz stereo DMA stream. The mixer applies
master volume and mute to sampled game effects, synthesized MIDI/MUS music,
WAV files and the test tone. It stops the stream at idle. The same mixer
serves the VMware HDA device and QEMU's HDA codec.

## DOOM source and adapter

`third_party/doomgeneric` is pinned to commit
`dcb7a8dbc7a16ce3dda29382ac9aae9d77d21284`, an id Software engine descendant
through Chocolate Doom/fbDOOM/doomgeneric under GPL-2.0-or-later. Attribution
and local patches are in
[`third_party/doomgeneric/VIBEOS.md`](../third_party/doomgeneric/VIBEOS.md).

`kernel/doom/doom.mk` compiles the renderer, game logic, menus, WAD loader
and other engine sources into the kernel. `kernel/doom` provides C headers,
runtime, allocator, file I/O, time, keyboard translation and lifecycle
support. The game uses no host SDL, X11, libc or emulator inside the guest.

The classic 320×200 renderer scales by an integer factor. A 16-sector read
cache reduces ATA commands while walking the IWAD. F11 switches between
fullscreen and a resizable window. Losing focus pauses windowed gameplay
and audio. F12 suspends the engine. Quit releases its heap and a later
launch restores the initialized game globals. Multiplayer and Dehacked
remain future work.

The default data is Freedoom 0.13.0. `scripts/doom-assets.py` checks the
pinned archive digest and validates IWAD lump bounds. It commits metadata
after writing the data. Users can also install their own `doom1.wad`,
`doom.wad` or `doom2.wad`. The source distribution omits commercial assets.

## Validation

| Command | Coverage |
| --- | --- |
| `make test` | Host unit checks and a QEMU desktop smoke test on disposable state |
| `python3 tests/test_disk_images.py --boot` | Preserved data, loader layout, split reads and maximum kernel size under QEMU |
| `python3 tests/test_shell.py` | Shell and VibeFS logic with memory-backed ATA, including malformed inputs under ASan and UBSan |
| `make test-login` | Account creation, sign-in and desktop lock on a temporary disk |
| `make test-vibecc` | Guest editing, compilation, execution, cancellation and reboot |
| `make test-canvas` | Compiling the Palette graphics demo, animation, pausing, pointer input and exit |
| `make test-help` | Offline Help navigation and interaction |
| `make test-libweb` | Browser components built from source and guest HTML parsing |
| `make test-browser-rich` | Styles, scripts, page resources, click replay, zoom and forms in QEMU |
| `make test-graphics` | Guest redraw rates and presentation paths |
| `make test-doom` | Game setup and QEMU gameplay, suspension and resumption |
| `make test-doom-save` | Save and load across a cold boot |
| `python3 tests/test_codex_bridge.py` | Host bridge protocol with an offline fixture |

After building the Ladybird image, this Linux Workstation check creates a
temporary VM, sets up a test account, measures guest redraws, exercises the
offline guide and serves HTML, CSS and JavaScript through vmnet8. It also
compiles and runs C source returned by a local Codex fixture, then checks
two scenes in the Palette sample. The source disk stays read-only.
Use `--offline` to skip the network check. To test the full
packaged disk and verify its VMX and VMDK descriptors, pass
`build/accelerated/vibeos-desktop.zip` in place of the raw image.

```sh
python3 scripts/test-workstation-browser.py build/accelerated/vibeos.img \
  --click --bench --codex-stub --canvas --output build/workstation-check
```

The [verification report](VERIFICATION.md) records results and limits.

## Next milestones

1. Replace fixed execution slots with a process table and dynamic page
   allocation. Add IPC, per-process windows and event delivery beyond the
   Terminal canvas.
2. Replace fixed filesystem slots with allocated blocks, larger transfers,
   timestamps, transactional multi-file operations and a migration tool.
3. Port the remaining Ladybird platform interfaces and runtime dependencies.
   Run WebContent, RequestServer and Compositor as communicating processes.
   Extend script APIs, layout and painting toward full page compatibility.
4. Expand Unicode coverage and editing, support multiple documents, and
   share open and save dialogs across applications.
5. Add compressed audio/video codecs, microphone input, SoundFont synthesis,
   and UEFI/AHCI/NVMe/xHCI bare-metal drivers. See the full
   [unstarted work backlog and operations runbook](RUNBOOK.md).
