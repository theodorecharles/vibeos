# VibeOS System Features Architecture Reference

This document is the concise technical reference for VibeOS's major system subsystems—the **SSH-2 remote shell daemon (`sshd`)**, **Dynamic Themes, Wallpapers & Antialiased System Fonts**, the **Multi-Track Multi-Channel Audio & Per-App Mixer**, **Structured Kernel Logging & Telemetry**, and the expanded **50+ Native Graphical Application Ecosystem**.

All kernel-resident subsystems adhere to VibeOS's freestanding 32-bit i386 constraints (`-m32 -std=gnu99 -ffreestanding -nostdlib`, bounded static BSS inside `0x00100000`–`0x007FFFFF`, zero host libc/libgcc), while interactive graphical studios and consoles execute as isolated 64-bit Ring-3 ELF64 binaries under `/bin` on read-only AppFS with **0 bytes of additional kernel RAM**.

- For the offline guest user guide compiled into Help, see [`docs/help/23-ssh-themes-audio.md`](help/23-ssh-themes-audio.md).
- For kernel memory layout and boot flow, see [`docs/PLAN.md`](PLAN.md).
- For VibeUI widgets and `VIBE_CANVAS_BLIT`, see [`docs/UI.md`](UI.md).
- For local account cryptography and disk sectors, see [`docs/ACCOUNTS.md`](ACCOUNTS.md).
- For the ArtCraft Creative Suite framework (`user/art_gfx.h`), see [`docs/ARTCRAFT.md`](ARTCRAFT.md).

---

## 1. SSH-2 Remote Shell (`sshd`)

VibeOS embeds a freestanding SSH-2 server directly atop its lwIP IPv4/TCP network stack ([`kernel/net/sshd.h`](../kernel/net/sshd.h)), providing encrypted remote shell login and non-interactive command execution without external dependencies.

### Cryptographic suite and transport

| Layer | Algorithm | Implementation notes |
| --- | --- | --- |
| Key exchange | `curve25519-sha256` | Ephemeral X25519 Diffie-Hellman with SHA-256 exchange hash (`H`) and session ID derivation (RFC 8731 / RFC 4253). |
| Host identity | `ecdsa-sha2-nistp256` | 32-byte NIST P-256 scalar loaded via `sshd_set_host_key()` or generated via `sshd_generate_host_key()`; formatted as OpenSSH `SHA256:<base64>` via `sshd_host_key_fingerprint()`. |
| Cipher | `aes128-ctr` | Bidirectional AES-128 counter-mode encryption with independent IVs and keys derived per direction. |
| Integrity MAC | `hmac-sha2-256` | Per-packet HMAC-SHA2-256 over sequence number and plaintext binary packet payload. |
| Entropy / PRNG | HMAC-SHA256 DRBG | Seeded via `sshd_seed_entropy()` from RDRAND (when present), PIT monotonic timestamps, and guest state. |

### Architecture, callbacks, and authentication

- **Cooperative event loop**: `sshd_start(port)` binds TCP `port` (default `SSHD_DEFAULT_PORT = 22`) for up to `SSHD_MAX_CONNS = 2` concurrent sessions. The kernel main loop pumps `sshd_service()` immediately after `net_poll()`. `sshd_stop()` closes the listener and cleanly tears down active sessions.
- **Pluggable kernel callbacks (`struct sshd_callbacks`)**:
  - `auth(username, password, cb_ctx)`: Verifies credentials directly against VibeOS's local account table (PBKDF2-HMAC-SHA256, 600,000 iterations, exponential per-account retry backoff; see [`docs/ACCOUNTS.md`](ACCOUNTS.md)).
  - `exec(username, command, emit, emit_ctx, cb_ctx)`: Runs commands through the VibeOS shell, streaming output back over the SSH channel via `sshd_emit_fn` and returning the exit status.
  - `log(message, cb_ctx)`: Emits lifecycle and security events into the structured kernel log under the `SSH` tag.
- **Session channels**: Supports both interactive `shell` (PTY request + line editing/command loop) and non-interactive `exec` channels over the same connection engine.
- **Host-mode verification (`SSHD_HOST_TEST`)**: Compiles the identical protocol and crypto engine against loopback POSIX sockets (`sshd_host_start_loopback`, `sshd_host_poll_once`, `sshd_test_ecdsa_sign`, `sshd_test_aes128_ctr`) for deterministic host CI testing.
- **Runtime counters (`struct sshd_stats`)**: Tracks `running`, `port`, `active_conns`, `total_conns`, `auth_ok`, `auth_fail`, and `has_host_key` for `sshd status` and `/proc/telemetry`.

### Commands and VM connectivity

| Command / Endpoint | Purpose |
| --- | --- |
| `sshd start \| stop \| status` | Start/stop the daemon or inspect port, host fingerprint, and connection/auth counters. |
| `sshd port <PORT>` | Reconfigure the listening TCP port (default `22`). |
| `sshd keygen` | Generate a fresh NIST P-256 host key and print its `SHA256:...` fingerprint. |
| QEMU NAT (`:2222 -> :22`) | Connect via `ssh -p 2222 user@127.0.0.1` (interactive) or `ssh -p 2222 user@127.0.0.1 "cmd"` (`exec`). |
| VMware Workstation LAN / VMnet | Check guest IPv4 with `net`, then connect directly via `ssh user@<guest-ip>`. |

---

## 2. Dynamic Themes, Wallpapers & System Fonts

VibeOS's appearance engine separates color tokens, desktop background composition, and bitmap typography so users can switch any axis live without restarting windows or reallocating kernel memory.

### Ten cohesive themes

Each theme defines coordinated tokens for window titlebars, glass surface tinting, VibeUI semantic roles (`VUI_BG`, `VUI_SURFACE`, `VUI_TEXT`, `VUI_ACCENT`, borders, and focus rings), terminal backdrop contrast, and its paired wallpaper file on AppFS:

| Theme | Aesthetic direction | Default bundled wallpaper |
| --- | --- | --- |
| `glacier` | Cool alpine ice blues and crisp translucent glass (default) | `/share/wallpapers/glacier.vwp` |
| `midnight` | Deep nocturnal navy and high-contrast twilight blue accents | `/share/wallpapers/midnight.vwp` |
| `synthwave` | Retro-futuristic magenta, violet, and neon cyan horizon | `/share/wallpapers/synthwave.vwp` |
| `sakura` | Soft blossom rose with calm charcoal-ink contrast | `/share/wallpapers/sakura.vwp` |
| `forest` | Emerald pine greens and mossy dark slate surfaces | `/share/wallpapers/forest.vwp` |
| `amber` | Warm golden amber and classic phosphor-inspired highlights | `/share/wallpapers/amber.vwp` |
| `cyberpunk` | High-voltage yellow/cyan neon over dark industrial slate | `/share/wallpapers/cyberpunk.vwp` |
| `nordic` | Muted polar frost blues and low-glare arctic greys | `/share/wallpapers/nordic.vwp` |
| `espresso` | Roasted coffee browns, cream highlights, and warm copper accents | `/share/wallpapers/espresso.vwp` |
| `paper` | Clean daylight ivory surface with crisp dark typography | `/share/wallpapers/paper.vwp` |

Accessibility integration: When system-wide High Contrast (`a11y contrast on`) is enabled, [`kernel/ui/core.inc`](../kernel/ui/core.inc) forces `VUI_CONTRAST` (pure black/white with `#FFFF00` focus highlights) without overwriting the user's selected theme, which resumes automatically when High Contrast is disabled.

### Nano Banana wallpapers and 5 background styles

- **Asset pipeline**: Source artwork generated with **Nano Banana** lives in [`assets/wallpapers/`](../assets/wallpapers/) (`amber.jpg`, `cyberpunk.jpg`, `espresso.jpg`, `forest.jpg`, `glacier.jpg`, `midnight.jpg`, `nordic.jpg`, `paper.jpg`, `sakura.jpg`, `synthwave.jpg`) and is compiled into compact `.vwp` wallpaper resources packaged on read-only AppFS at `/share/wallpapers/*.vwp`.
- **Dedicated cache**: Decoded or procedurally rendered desktop backgrounds write directly into the pre-reserved physical wallpaper buffer (`0x06800000`–`0x06FFFFFF`) shared with both software and VirGL/SVGA compositors.
- **Five background styles**:
  1. `image`: Loads and blits the theme's or user-selected `/share/wallpapers/*.vwp` artwork.
  2. `gradient`: Smooth vertical/diagonal multi-stop themed color ramp.
  3. `solid`: Uniform distraction-free themed backdrop for lowest compositor bandwidth.
  4. `grid`: Precision architectural coordinate grid drawn in themed accent tones.
  5. `folds`: Procedural Catmull-Rom cubic-curve glass folds with subtle film grain ([`kernel/wallpaper.inc`](../kernel/wallpaper.inc)).

### Six antialiased system fonts

All six system fonts share the compact 8×12 cell geometry (`FONT_W = 8`, `FONT_H = 12`) with **4-bit coverage antialiasing** (16 alpha levels per pixel, packed as one `u32` per scanline row for printable ASCII `32..126`), enabling instant zero-allocation switching across window chrome, VibeUI widgets, and Terminal:

| Font | Style profile |
| --- | --- |
| `sans` | Clean geometric humanist sans-serif (default VibeOS UI face) |
| `mono` | Crisp fixed-width technical monospace with distinct `0`/`O` and `1`/`l` |
| `serif` | High-legibility micro-serif face with bracketed terminals |
| `retro` | Sharp pixel-inspired classic workstation bitmap geometry |
| `tech` | Squared sci-fi/HUD display glyphs with chamfered corners |
| `rounded` | Soft-terminal friendly rounded geometric UI face |

### Controls and gallery app

- **Shell commands**: `theme` (`list`, `<name>`, `next`), `font` (`list`, `<name>`), and `wallpaper` (`style image|gradient|solid|grid|folds`, `<path>`).
- **Global shortcut**: **Ctrl+Alt+T** cycles immediately to the next theme from anywhere on the desktop.
- **Visual gallery (`vibethemes`)**: Native Ring-3 640×360 showcase (`/bin/vibethemes`) displaying live theme swatches, Nano Banana wallpaper previews, background style selectors, and font specimens.

---

## 3. Multi-Track Multi-Channel Audio & Per-App Mixer

[`kernel/audio.h`](../kernel/audio.h) and [`kernel/audio.c`](../kernel/audio.c) implement an IRQ-driven 48 kHz (`AUDIO_RATE = 48000`) 16-bit signed stereo mixing engine targeting Intel HD Audio (`PCI 0x0403`, 8-period BDL × 256 stereo frames). Mixing runs on the 1,000 Hz PIT timer interrupt with `audio_lock()`/`audio_unlock()` critical sections and static scratch buffers (`mix_bus_l/r[256]`, `mix_sum_l/r[256]`), ensuring disk writes and VirGL/VGA redraws never starve active playback.

### Signal flow and concurrent sources

```text
  4x Stereo WAV Tracks (16 KiB copy pool/track, loopable, 1–96 kHz resample) ─┐
  16x DOOM SFX Voices (AUDIO_CHANNELS = 16, stereo separation & pitch)        │
  DOOM Music Renderer Callback (audio_music_renderer, mono S16 on IRQ)        ├─▶ 6 Named Buses
  System Alert & Per-Bus Musical Two-Tone Test Chimes                         │   (Vol / Mute /
  4-Voice Polyphonic Integer Synth (Sine, Square, Saw, Chime; 65-pt sine LUT) │    Solo / Pan /
  Ring-3 Native PCM Ring Buffer (4096 stereo S16 frames = 16 KiB, resampled) ─┘    Peak VU L/R)
                                                                                       │
                                                                                       ▼
                                                                           Master Vol / Mute /
                                                                           Master Peak VU L/R
                                                                                       │
                                                                                       ▼
                                                                        Intel HDA 48 kHz Stereo DMA
```

### Six named application buses (`AUDIO_BUS_COUNT = 6`)

| Bus ID | Constant | Display name | Default sources routed | Per-bus test chime |
| ---: | --- | --- | --- | --- |
| `0` | `AUDIO_BUS_MUSIC` | `Music Player` | Up to 4 concurrent stereo WAV tracks (`audio_track_play*`, `audio_wav_play`) | C5 → G5 |
| `1` | `AUDIO_BUS_DOOM_SFX` | `DOOM SFX` | 16 positional sound-effect voices (`audio_start_sample`) | G3 → C4 |
| `2` | `AUDIO_BUS_DOOM_MUS` | `DOOM Music` | Synthesized MIDI/OPL music callback (`audio_music_renderer`) | D4 → A4 |
| `3` | `AUDIO_BUS_SYSTEM` | `System Alerts` | Desktop chimes, timer alerts, `audio_test()` | 500 Hz → 750 Hz |
| `4` | `AUDIO_BUS_SYNTH` | `Studio Synth` | 4-voice polyphonic integer synthesizer (`audio_synth_play`) | F4 → C5 |
| `5` | `AUDIO_BUS_NATIVE` | `Native Apps` | Ring-3 streaming PCM ring (`audio_native_push`) and native synth | G4 → D5 |

Each `struct AudioBus` tracks independent `vol` (`0..100`), `muted` (`0|1`), `solo` (`0|1`, solo-in-place isolation when any bus has `solo = 1`), stereo `pan` (`-100..+100`), and live `peak_l`/`peak_r` (`0..100` VU levels). Setting `AUDIO_HOST_TEST` compiles the complete mixing DSP offline with `audio_test_mix_frame()` and `audio_test_reset()` for deterministic host verification.

### Ring-3 `VIBE_AUDIO` syscall ABI (Syscall `10`)

Isolated x86-64 ELF64 programs call `int $0x80` with `RAX = VIBE_AUDIO` (`10`), `RDI = op`, and `RSI`/`RDX`/`RCX` parameters ([`kernel/x64/abi.h`](../kernel/x64/abi.h), inline wrappers in [`user/vibe.h`](../user/vibe.h)):

| Opcode | Constant | Wrapper in `user/vibe.h` | Arguments & return encoding |
| ---: | --- | --- | --- |
| `0` | `VIBE_AUDIO_INFO` | `vibe_audio_info()` | Returns `avail \| (muted << 1) \| (vol << 8) \| (tracks << 16)`. |
| `1` | `VIBE_AUDIO_MASTER` | `vibe_audio_set_master(vol, muted)` | Sets master volume (`0..100`) and mute (`0\|1`). |
| `2` | `VIBE_AUDIO_BUS_GET` | `vibe_audio_bus_get(bus)` | Returns `vol \| (muted << 8) \| (solo << 9) \| ((pan + 100) << 16)`. |
| `3` | `VIBE_AUDIO_BUS_SET` | `vibe_audio_bus_set(bus, vol, muted, solo, pan)` | Packs `vol \| (muted << 8) \| (solo << 9)` in `RDX` and `pan + 100` in `RCX`. |
| `4` | `VIBE_AUDIO_BUS_PEAK` | `vibe_audio_bus_peak(bus)` | Returns `peak_l \| (peak_r << 8)` for bus `0..5` or master (`255`). |
| `5` | `VIBE_AUDIO_SYNTH` | `vibe_audio_synth(voice, bus, wave, freq_hz, vol, ms)` | `wave`: `0` Sine, `1` Square, `2` Saw, `3` Chime; routed to `bus` `0..5`. |
| `6` | `VIBE_AUDIO_PCM_PUSH` | `vibe_audio_pcm_push(samples, frames, rate, stereo)` | Validates Ring-3 pointer and pushes S16 PCM frames into the 4,096-frame native ring. |
| `7` | `VIBE_AUDIO_STOP` | `vibe_audio_stop(scope)` | `scope`: `0` all, `1` WAV tracks, `2` synth voices, `3` native PCM ring. |

### Mixer tools

- **Shell command (`mixer`)**: Inspect and configure master and per-bus volume, mute, solo, pan, and bus test tones directly from Terminal.
- **Mixing console studio (`vibemixer`)**: Native Ring-3 640×360 studio (`/bin/vibemixer`) built over `VIBE_CANVAS_BLIT` + `VIBE_AUDIO`, providing interactive per-bus faders, Mute/Solo switches, stereo pan controls, live stereo Peak VU meters, and synth voice triggers.

---

## 4. Structured Logging, Telemetry & Debugging

Complementing the classic 32-entry `dmesg` ring and 10-point `diag` hardware check ([`kernel/diag.inc`](../kernel/diag.inc)), VibeOS adds a structured subsystem-tagged kernel log and live telemetry snapshot pipeline accessible from both kernel space and Terminal Ring-3 userland.

### Structured tagged kernel ring log

Every record captures a millisecond PIT timestamp (`platform_ticks_ms()`), severity level, subsystem tag, and bounded ASCII payload in a fixed-size circular BSS ring (mirrored to COM1 serial logging for automated test harnesses). Eleven subsystem tags classify every event:

| Tag | Subsystem coverage |
| --- | --- |
| `BOOT` | Stage-2 handoff, E820 memory detection, PIT/RTC/PCI startup, mount sequence |
| `WM` | Window lifecycle, workspace switches, tiling, snap/focus changes, input routing |
| `FS` | VibeFS2 bank commits, AppFS mounts, `fsck` checks, manifest verification, I/O errors |
| `NET` | E1000 NIC link, lwIP DHCP/static IPv4 config, DNS lookups, HTTP/TLS connections |
| `SSH` | `sshd` listener start/stop, keygen, session connect/disconnect, auth accept/reject |
| `AUDIO` | Intel HDA codec routing, multi-track WAV loads, mixer updates, native PCM stream state |
| `GPU` | SVGA II / VirGL transport init, scanout resize, tile readbacks, frame pacing shifts |
| `X64` | ELF64 validation, page-table setup, Ring-3 exec/exit, budget renewals, fault traps |
| `UI` | VibeUI panel lifecycle, accessibility mode changes, notification dispatch |
| `THEME` | Theme switches (`Ctrl+Alt+T`/`theme`), `.vwp` wallpaper loads, background style & font changes |
| `SEC` | Account creation, sign-in/lockout backoff, credential verification, boundary denials |

### Virtual `/proc/` snapshots

Terminal's ELF64 service table ([`kernel/x64/services.inc`](../kernel/x64/services.inc)) exposes read-only virtual files via `vibe_read_file` and `vibe_pread_file` (never exposed to Browser's sandboxed `/bin/lady` HTML worker). Alongside `/proc/sysinfo`, `/proc/files`, `/proc/apps`, `/proc/windows`, and `/proc/events`, two new endpoints provide real-time observability:

- **`/proc/klog`**: Formatted structured kernel ring log with timestamps, severity levels, and `[TAG]` prefixes.
- **`/proc/telemetry`**: Machine-readable key-value telemetry counters covering uptime, FPS and frame time, GPU/compositor mode, RAM and VibeFS/AppFS usage, disk operations, network packet counters, SSH active/total connections and auth counts, audio active tracks/buses/peaks, active theme/font/style, and Ring-3 syscall counters.

### Shell commands and graphical inspector

- **Shell commands**:
  - `log [TAG | clear]`: Print all structured kernel log entries, filter by one of the 11 tags (e.g., `log SSH`, `log AUDIO`), or clear the buffer.
  - `telemetry`: Print live formatted counters matching `/proc/telemetry`.
  - `debug`: Display kernel subsystem diagnostics, memory/slot status, and debug summary.
- **Interactive inspector (`vibedebug`)**: Native Ring-3 640×360 visual debugger (`/bin/vibedebug`) consuming `/proc/klog`, `/proc/telemetry`, and `/proc/sysinfo` for live tag-filtered log viewing, real-time telemetry charts/gauges, and snapshot export to `/home/user`.

---

## 5. Expanded 50+ Native Graphical Application Ecosystem

VibeOS packages **54 native x86-64 graphical applications** under `/bin` on read-only AppFS—**50 applications** cataloged in **`vibehub`**, **`vibehub`** itself, and the **3 new system console studios** (`vibethemes`, `vibemixer`, `vibedebug`)—alongside **17+ native CLI utilities**, in-guest compilers (`cc`, `vibe`), and the sandboxed Browser worker (`lady`).

### Zero-kernel-RAM execution model

Every graphical native application shares the same lightweight Ring-3 blueprint:

1. Compiled statically via [`user/user.mk`](../user/user.mk) (`-m64 -Os -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone`, C11 or C++23 with `-fno-exceptions -fno-rtti`) against `user/start.S` and `user/user.ld`.
2. Allocates a private 640×360 true-color pixel buffer (`921,600` bytes) and scratch buffers inside the process's isolated 62 MiB Ring-3 arena via `vibe_alloc()`, rendering with [`user/art_gfx.h`](../user/art_gfx.h) integer primitives and presenting via a single `vibe_canvas_blit(0, 0, 640, 360, fb)` + `vibe_show()` call (`VIBE_CANVAS` opcodes `18` and `5`).
3. Runs with W^X 4 KiB page tables, validated syscall pointers, rolling 10-second interactive budgets while visible, and full physical page reclamation on exit—adding **0 bytes of kernel binary or BSS overhead**.
4. Supports consistent command-line conventions (`--help`, `--self-test`, and `--list` on launchers) and saves new outputs under `/home/user` (`vibe_save_file`, up to 64 KiB per VibeFS file).

### Unified launcher and system studios (4 binaries)

| Binary | Category | Capabilities |
| --- | --- | --- |
| `vibehub` | Unified Launcher | Flagship 6-tab visual showcase cataloging all 50 graphical apps with procedural icons, live `/bin/<name>` size detection, detail drawer, `--list`, and `--self-test`. |
| `vibethemes` | System Console | Interactive preview gallery for all 10 themes, Nano Banana `/share/wallpapers/*.vwp` artwork, 5 background styles, and 6 antialiased system fonts. |
| `vibemixer` | System Console | Multi-track & 6-bus per-app audio mixing studio with faders, Mute/Solo, stereo pan, live Peak VU meters, and polyphonic synth test pad (`VIBE_AUDIO`). |
| `vibedebug` | System Console | Live kernel ring log (`/proc/klog`) tag filter (`BOOT`..`SEC`), real-time `/proc/telemetry` dashboard, and diagnostic report exporter. |

### Complete 50-app graphical catalog (`vibehub`)

#### ArtCraft Creative Suite (20 apps — see [`docs/ARTCRAFT.md`](ARTCRAFT.md))

| Binary | Focus | Highlights / Formats |
| --- | --- | --- |
| `artsuite` | Creative Hub | Dedicated category launcher for the ArtCraft creative suite (`--list`, `--self-test`). |
| `artcraft` | Digital Painting | Two-layer raster paint studio, variable brushes, HSV palette, symmetry, `.bmp`. |
| `photocraft` | Photo Grading | Exposure/contrast/saturation/warmth/vignette, blur/sharpen/Sobel/sepia, RGB histogram, `.bmp`. |
| `vectorcraft` | Vector Studio | Geometric primitives, Bezier curves, snap grid, Z-order, `.vec` & `.bmp`. |
| `gridcraft` | Spreadsheet | 10×32 formula grid (`=SUM`, `=AVG`, `=MIN`, `=MAX`, `=COUNT`), live charts, `.csv`. |
| `wordcraft` | Document Editor | Rich Markdown editor with live paginated page preview, `.md`. |
| `deckcraft` | Presentations | Multi-slide deck studio with 4 themes, transitions, Present Mode, `.deck` & `.bmp`. |
| `soundcraft` | Synth & DAW | 4-track 16-step sequencer, waveform synth, live oscilloscope, PCM `.wav`. |
| `cadcraft` | 3D CAD | Parametric primitives (Cube, Sphere, Torus, Cylinder, Gear, Pyramid), shaded/wire, `.obj` & `.bmp`. |
| `solidcraft` | Voxel & CSG | 16×16×16 3D voxel & CSG boolean sculptor with shaded viewport, `.vox` & `.bmp`. |
| `anicraft` | Pixel Animation | 8-frame 32×32 animator with onion skinning, variable FPS, sprite-sheet `.bmp`. |
| `figcraft` | UI Wireframing | Component artboards, alignment guides, `.fig` save and `.vibe` VibeUI code export. |
| `designcraft` | Graphic Layout | Poster, card & brand layout workbench with color harmony engine, `.bmp` & `.txt`. |
| `effectcraft` | Shader Gallery | 8 real-time integer-math procedural VFX shaders (Plasma, Metaballs, Tunnel, Fire, etc.), `.bmp`. |
| `lightcraft` | 2D Lighting | Multi-light raycast shadow simulator with occluders and color grading, `.bmp`. |
| `texturecraft` | Texture Synth | 8 tileable 128×128 procedural textures and matching normal maps, `.bmp`. |
| `materialcraft` | PBR Materials | Real-time metallic/roughness/bump shader-ball previewer, `.mat` & `.bmp`. |
| `filmcraft` | Storyboard / NLE | Multi-track clip timeline with Crossfade, Wipe, and Slide transitions, `.film` & `.bmp`. |
| `pdfcraft` | PDF Studio | Multi-page PDF viewer and genuine `%PDF-1.4` writer with valid `xref` tables, `.pdf`. |
| `craftanything` | Generative Lab | Procedural sprites, planets, dungeons, SFX, emblems, and palettes (`.bmp`, `.wav`, `.txt`). |

#### Games & Arcade (8 apps)

| Binary | Focus | Highlights |
| --- | --- | --- |
| `vibebox` | Retro Arcade Multi | Multi-game arcade cabinet featuring Snake, Breakout, and Space Invaders. |
| `vibechess` | Chess & AI | Full-rules chess engine with minimax AI, move log, and tactical hints. |
| `vibecards` | Card Tabletop | Klondike Solitaire and crisp vector card table mechanics. |
| `vibemines` | Minesweeper | Beginner, Medium, and Expert minefields with flagging and chord clear. |
| `vibesudoku` | Logic Puzzle | Puzzle generator, pencil-mark notes, conflict checks, and backtracking auto-solver. |
| `viberacer` | Arcade Racer | Pseudo-3D Outrun highway racer with hills, curves, parallax sky, and traffic. |
| `vibecity` | City Simulation | Isometric real-time city builder with RCI zoning, roads, power grid, and treasury. |
| `chip8` | Retro VM Emulator | Cycle-accurate CHIP-8 interpreter with bundled ROMs and live register/memory debugger. |

#### Science, Math & Simulation (10 apps)

| Binary | Focus | Highlights |
| --- | --- | --- |
| `planetarium` | 3D Star Atlas | Interactive 3D solar system explorer with orbital paths and starfield navigation. |
| `vibechem` | Chemistry Lab | 118-element periodic table with Bohr electron shells and molecule visualizations. |
| `circuitlab` | Digital Logic | Interactive logic-gate circuit builder with clocks, LEDs, switches, and signal probes. |
| `vibeplot` | Function Grapher | Multi-curve 2D mathematical function plotter with zoom, pan, and numeric derivatives. |
| `vibephysics` | Physics Sandbox | 2D rigid-body simulation with gravity, springs, impulses, and collision resolution. |
| `vibefractal` | Fractal Explorer | Fixed-point Mandelbrot, Julia, and Burning Ship deep-zoom explorer with palettes. |
| `vibemaze` | Graph Algorithms | Procedural maze generator with animated live BFS, DFS, and A* pathfinding visualization. |
| `vibeforge` | Cellular Automata | Interactive sandbox for Conway's Game of Life, Wireworld logic, and falling sand. |
| `vibemind` | Neural Networks | Visual multi-layer perceptron (MLP) trainer with live decision-boundary heatmaps. |
| `vibemath` | Math Workbench | Interactive visual lab for Ulam prime spirals, Fourier synthesis, and matrix transforms. |

#### 3D Rendering, Audio & Demoscene (6 apps)

| Binary | Focus | Highlights |
| --- | --- | --- |
| `vibetracer` | Software Ray Tracer | Integer-math ray tracer with mirror reflections, Phong lighting, and soft shadows. |
| `vibe3d` | 3D Mesh Rasterizer | Software 3D pipeline with Z-buffer, Gouraud shading, and interactive mesh orbit. |
| `vibepiano` | Poly Synth Keyboard | Two-octave playable virtual piano with chord modes and `.wav` export. |
| `vibesfx` | Retro SFX Synth | Chiptune sound-effect designer (laser, coin, jump, explosion) exporting `.wav`. |
| `vibetracker` | 4-Ch Music Tracker | Four-channel pattern tracker with instrument envelopes and full `.wav` song rendering. |
| `vibedemo` | Demoscene Suite | Classic real-time demoscene effects (plasma, tunnel, fire, starfield, rotozoom). |

#### Developer Tools, Security & Utilities (6 apps)

| Binary | Focus | Highlights |
| --- | --- | --- |
| `hexstudio` | Binary Inspector | Visual hex/ASCII viewer with ELF64 header decoding and byte-entropy map. |
| `vibecrypto` | Crypto & Hash Lab | Visual SHA-256, CRC-32, XOR, and classical cipher playground. |
| `vibefont` | Pixel Font Editor | 8×8 bitmap glyph editor with live string preview and C header export. |
| `vibetype` | Typing Tutor | Interactive speed typing trainer with live WPM gauge, accuracy, and key heatmap. |
| `vibeworld` | World Clock Atlas | Graphical world map with solar day/night terminator curve and world city clocks. |
| `vibebench` | System Benchmark | Native x86-64 CPU, memory bandwidth, and 640×360 framebuffer blit benchmark suite. |

#### Companion Native CLI Utilities & Compilers

In addition to the 54 graphical apps, `/bin` includes 17 native x86-64 CLI utilities (`calc`, `cal`, `grep`, `sort`, `diff`, `hash`, `hex`, `csv`, `json`, `base64`, `compress`, `vpak`, `units`, `bench64`, `sysdiag`, `search64`, `fmt`), the in-guest compilers (`cc` and `vibe`), diagnostic binaries (`wc`, `file`, `probe`, `fault`, `spin`), and the sandboxed Browser HTML worker (`lady`).
