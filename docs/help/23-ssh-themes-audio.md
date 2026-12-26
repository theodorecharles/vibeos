# SSH, themes, audio mixer and logging

VibeOS adds four core desktop and system capabilities: a built-in SSH-2 remote shell daemon (`sshd`), dynamic desktop themes with bundled wallpapers and antialiased system fonts, a multi-track per-app audio mixer with native Ring-3 streaming, and structured tagged kernel logging and telemetry.

## SSH-2 remote shell (sshd)

The `sshd` daemon runs directly inside the VibeOS IPv4 network stack so you can log into Terminal over the network from a host machine or another computer on your LAN.

- **Cryptography**: Negotiates `curve25519-sha256` (Curve25519) ephemeral key exchange, signs host identity with `ecdsa-sha2-nistp256` (ECDSA-P256), encrypts traffic with `aes128-ctr` (AES-128-CTR) and authenticates every packet with `hmac-sha2-256` (HMAC-SHA2-256).
- **Local account login**: Password authentication verifies directly against your VibeOS local accounts (PBKDF2-HMAC-SHA256; see [sign-in and accounts](02-start.md)).
- **Interactive and exec sessions**: Supports up to two simultaneous SSH-2 connections, covering both interactive remote shells and non-interactive remote `exec` command execution.

Manage the server from Terminal:

```
sshd status
sshd start
sshd port 2222
sshd keygen
sshd stop
```

- `sshd start` starts listening on the configured TCP port (default `22`) and auto-generates a NIST P-256 host key if none is loaded.
- `sshd stop` stops listening and cleanly closes active SSH sessions.
- `sshd status` prints daemon state, listening port, host key `SHA256:...` fingerprint and connection/auth counters.
- `sshd port PORT` changes the listening TCP port.
- `sshd keygen` generates a fresh NIST P-256 host key from the kernel HMAC-SHA256 DRBG and displays its new OpenSSH `SHA256:...` fingerprint.

### Connect from QEMU or VMware Workstation

- **QEMU user networking (`:2222 -> :22`)**: QEMU forwards host port `2222` to guest port `22`. From the host terminal, open an interactive shell or run a non-interactive `exec` command:

```
ssh -p 2222 user@127.0.0.1
ssh -p 2222 user@127.0.0.1 "uname; uptime; ls /home/user"
```

- **VMware Workstation direct LAN SSH**: Check the guest IPv4 address with `net` (see [network setup](10-network.md)). With `sshd` running on port `22`, connect directly from the host or LAN using `ssh user@GUEST_IP`.

> If you regenerate the guest host key with `sshd keygen`, remove the previous cached entry on your SSH client (for example `ssh-keygen -R "[127.0.0.1]:2222"`) before reconnecting.

## Dynamic themes, wallpapers and system fonts

Switch the entire desktop look, wallpaper style and system typeface live without restarting applications.

### Ten cohesive themes

VibeOS ships ten coordinated themes that update window chrome, glass tinting, VibeUI surfaces, accent color and the matching bundled wallpaper:

- `glacier`, `midnight`, `synthwave`, `sakura`, `forest`, `amber`, `cyberpunk`, `nordic`, `espresso` and `paper`.

Press **Ctrl+Alt+T** anywhere on the desktop to cycle quickly to the next theme, or use the `theme` command in Terminal (see [keyboard shortcuts](18-shortcuts.md)):

```
theme
theme list
theme midnight
theme next
```

### Wallpapers and background styles

Each theme pairs with a Nano Banana generated wallpaper packaged on read-only AppFS at `/share/wallpapers/*.vwp` (for example `/share/wallpapers/glacier.vwp` and `/share/wallpapers/synthwave.vwp`). Five desktop background styles are available:

- `image`: Renders the bundled Nano Banana `.vwp` wallpaper artwork for the active theme.
- `gradient`: Smooth multi-stop themed color gradient.
- `solid`: Clean distraction-free flat backdrop.
- `grid`: Precision architectural coordinate grid tinted to the theme.
- `folds`: Procedural Catmull-Rom cubic glass folds.

```
wallpaper
wallpaper style image
wallpaper style folds
wallpaper /share/wallpapers/midnight.vwp
```

### Six antialiased system fonts

Switch live among six antialiased 8x12 system fonts (4-bit coverage) used across window titles, menus, VibeUI controls and Terminal:

- `sans`, `mono`, `serif`, `retro`, `tech` and `rounded`.

```
font
font list
font mono
font rounded
```

### Theme gallery app (vibethemes)

Run `run vibethemes` in Terminal (or open it from `run vibehub`) to preview all ten themes, bundled Nano Banana wallpapers, five background styles and six system fonts interactively in one gallery window.

> Enabling High Contrast in [Accessibility](20-studio-apps.md#accessibility-and-2x-loupe) temporarily overrides theme colors for maximum legibility and restores your selected theme when disabled.

## Multi-track audio and per-app mixer

VibeOS routes all audio sources into its 48 kHz 16-bit stereo HD Audio engine (see [pictures and sound](12-media.md)). The mixer combines up to **4 concurrent stereo WAV tracks**, **16 SFX voices**, a **4-voice polyphonic integer synthesizer** (Sine, Square, Saw and Chime waveforms), DOOM music synthesis and a **Ring-3 streaming PCM ring buffer** (4,096 stereo frames).

### Six named application buses

Every audio source routes through one of six named buses with independent **Volume** (`0..100`), **Mute**, **Solo** (isolates soloed buses), stereo **Pan** (`-100` left to `+100` right) and real-time stereo **Peak VU** meters:

- Bus `0` (`Music Player`): Four concurrent stereo WAV tracks and music playback.
- Bus `1` (`DOOM SFX`): Sixteen-channel positional sound-effect voices.
- Bus `2` (`DOOM Music`): Synthesized MIDI and OPL background music renderer.
- Bus `3` (`System Alerts`): Desktop chimes, timer alerts and test tones.
- Bus `4` (`Studio Synth`): Four-voice polyphonic real-time synthesizer.
- Bus `5` (`Native Apps`): Ring-3 ELF64 PCM audio streams and native synth playback.

### Terminal mixer tool and vibemixer studio

Inspect or adjust master output and individual buses from Terminal with `mixer`:

```
mixer
mixer master 80
mixer vol 0 75
mixer pan 4 -30
mixer mute 3 on
mixer solo 0 on
mixer test
```

Run `run vibemixer` to launch the interactive 640x360 mixing console studio with per-bus faders, Mute and Solo toggles, stereo pan controls, live left/right Peak VU meters and built-in synth test triggers.

### Native VIBE_AUDIO syscall (syscall 10)

Isolated 64-bit ELF64 programs invoke audio mixing, synthesis and PCM streaming via syscall `10` (`VIBE_AUDIO`) using wrappers in `user/vibe.h` (see [VibeUI and native apps](22-vibeui.md)):

- `VIBE_AUDIO_INFO` (`0`) and `VIBE_AUDIO_MASTER` (`1`): Query hardware status, master volume, mute state and active track count, or update master level and mute.
- `VIBE_AUDIO_BUS_GET` (`2`), `VIBE_AUDIO_BUS_SET` (`3`) and `VIBE_AUDIO_BUS_PEAK` (`4`): Read or configure Volume, Mute, Solo and Pan on buses `0..5`, and sample live L/R Peak VU meters (pass `255` for the master bus).
- `VIBE_AUDIO_SYNTH` (`5`): Play a real-time synth voice (Sine, Square, Saw or Chime) at a chosen frequency, volume, duration and target bus.
- `VIBE_AUDIO_PCM_PUSH` (`6`): Stream signed 16-bit mono or stereo PCM frames into the `Native Apps` bus.
- `VIBE_AUDIO_STOP` (`7`): Stop audio by scope (`0` all, `1` WAV tracks, `2` synth voices, `3` native PCM stream).

## Logging, telemetry and debugging

Alongside `dmesg` and [built-in diagnostics](20-studio-apps.md#diagnostics-dmesg-and-system-tabs), VibeOS maintains a structured tagged kernel ring log and live subsystem telemetry counters.

### Structured tagged kernel ring log

Each log record stores a millisecond timestamp, severity level and subsystem tag from eleven categories:

- `BOOT`, `WM`, `FS`, `NET`, `SSH`, `AUDIO`, `GPU`, `X64`, `UI`, `THEME` and `SEC`.

### Virtual /proc/klog and /proc/telemetry

In addition to `/proc/sysinfo`, `/proc/files`, `/proc/apps`, `/proc/windows` and `/proc/events` (see [virtual /proc/ files](20-studio-apps.md#virtual-proc-files-and-shell-tools)), Terminal ELF64 tools can read two live diagnostic feeds:

- `/proc/klog`: Structured kernel ring log lines with timestamps, levels and subsystem tags.
- `/proc/telemetry`: Real-time counters covering uptime, frame rate and frame time, GPU/compositor mode, memory, VibeFS/AppFS storage, network packets, SSH connections and auth results, audio mixer activity and ELF64 syscalls.

### Terminal commands and vibedebug inspector

Use `log`, `telemetry` and `debug` from Terminal to filter events and check subsystem health:

```
log
log SSH
log AUDIO
log clear
telemetry
debug
```

Run `run vibedebug` to open the graphical system inspector with tag filtering across all eleven log domains, live `/proc/telemetry` gauges and snapshot export under `/home/user`. See [Inside VibeOS](16-system.md) for overall kernel and memory architecture.
