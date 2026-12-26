# Studio apps and OS tools

VibeOS bundles seven built-in productivity apps in the shared Studio window alongside Help, plus system-wide Spotlight search, accessibility tools, notifications, storage verification, live diagnostics, virtual `/proc/` snapshots and 17 new native x86-64 CLI utilities.

## The Studio window

Open any Studio app from the F1 launcher or Terminal. Studio hosts **Calc**, **Cal**, **Draw**, **Clock**, **Tasks**, **Utils** and **Find** behind a top tab bar. Click any tab or press **Alt+1** through **Alt+8** to switch. **Alt+8** (or `helpapp`) switches back to full-bleed Help.

- `calc` opens Calculator. `calc "2*(3+4)+sqrt(81)"` evaluates an expression inline without leaving Terminal.
- `calendar` opens Calendar. `draw` or `paint` opens Draw Studio.
- `clock` or `timer` opens Clock & Timer. `tasks` or `todo` opens Tasks.
- `utils` or `convert` opens Utilities. `search` or `spotlight` opens Spotlight Search.

### Calculator

Calculator supports Standard (`STD`), Scientific (`SCI`) and Programmer (`PROG`) modes. Press **Tab** to switch modes. Type expressions directly with PEMDAS precedence, `ans` recall, trig/log/sqrt/pow/factorial, `0x`/`0b` literals and bitwise operators, or click buttons including memory registers (`M+`, `M-`, `MR`, `MC`).

- **Enter** or `=` evaluates. **Esc** clears. **Alt+F4** closes Studio when Calculator consumes Esc.
- **Up** and **Down** recall the 14-entry history tape.
- **Ctrl+C** copies the result to the desktop clipboard; **Ctrl+V** pastes an expression.

### Calendar

Calendar displays a full Gregorian calendar (years 1600 to 2999, leap-year aware) driven by the CMOS real-time clock, with persistent events stored in `/etc/calendar.txt` (up to 48 entries) and boot reminders.

- **Arrows** move by day or week. **Page Up** and **Page Down** change months. `[` and `]` step years.
- **T** jumps to today. **N** or **Enter** adds an event (optional `HH:MM` prefix).
- **J** and **K** (or **End** and **Home**) move through the selected day's events. **Delete** removes the highlighted event.

### Draw Studio

Draw Studio provides a 240x160 indexed-color canvas with a 24-color palette and real RLE8 BMP saving and reloading compatible with [Files](04-files.md).

- **1** through **8** choose Pen, Brush, Line, Rect, Circle, Scanline Flood Fill, Eyedropper (`Pick`) and Eraser (`Erase`).
- `[` and `]` step brush size (1, 3 or 5 pixels). **F** toggles filled versus outline shapes. `,` and `.` cycle colors.
- **C** clears the canvas. **Ctrl+Z** toggles undo.
- **Ctrl+S** saves `/home/user/draw-N.bmp`. **Ctrl+O** opens the saved BMP in Files. **Ctrl+L** reloads it onto the canvas.

### Clock, Stopwatch and Timer

Press **Tab** or **Shift+Tab** to switch between World Clocks (analog and digital RTC plus UTC, New York, London, Berlin, Tokyo and Sydney), Stopwatch and Countdown Timer.

- Stopwatch: **Space** or **Enter** starts and pauses, **L** records a lap (up to 8 laps), **R** resets.
- Timer: **1** through **4** pick 10s, 1m, 5m or 10m presets; `-` and `+` adjust by 10 seconds; `]` adds 1 minute; **Space** or **Enter** starts or pauses; **R** resets.
- An active timer continues counting in the background while you use other apps, then plays an audio chime and posts a desktop notification.

### Tasks

Tasks stores a persistent checklist (up to 48 items with High, Med and Low priorities) in `/home/user/tasks.txt` and displays a live completion progress bar.

- **N** adds a new task (**Ctrl+V** pastes into the input box). **Space** or **Enter** toggles completion.
- **P** cycles priority. **Delete** removes the selected item.
- **1**, **2** and **3** filter All, Active and Done. **C** clears completed items. **Ctrl+C** copies the list.

### Utilities

Press **Tab** or **Shift+Tab** to move between three converters:

- **Units**: converts across Length, Mass, Temp, Data, Time and Speed. Type a number, use **Left** and **Right** to change category, and click any result row to copy it.
- **Bases**: converts decimal, `0x` hex, `0b` binary and `'A'` ASCII values. Click bit cells or rows to toggle bits or copy.
- **Color**: interactive RGB and `#Hex` picker with 12 presets. Click the RGB bars or press `R`/`r`, `G`/`g`, `B`/`b` to adjust, and **Ctrl+C** to copy `#RRGGBB`.

## Spotlight Search

Press **Ctrl+Alt+F** anywhere on the desktop, or run `spotlight` in Terminal, to search Desktop Apps (`APP`), VibeFS folders (`DIR`), VibeFS files (`FILE`), VibeFS full-text contents with line snippets (`TEXT`) and AppFS `/bin` executables (`BIN`).

- **Tab**, **Shift+Tab** or **Ctrl+1** through **Ctrl+5** switch scopes (All, Apps, Files, Text, Bins).
- **Up**, **Down**, **Page Up** and **Page Down** select a result. **Enter** opens or launches it.
- **Ctrl+C** copies the selected path. **Ctrl+U** or **Ctrl+L** clears the query. **Ctrl+R** refreshes the index. **Esc** clears the query first, then leaves Search.
- From Terminal, `search QUERY` prints matches directly without opening the window.

## Accessibility and 2x Loupe

VibeOS persists seven accessibility options in `/etc/a11y.cfg`. Configure them from **Settings** (press **Tab** to switch to the **Access** tab), press **Ctrl+Alt+M** anywhere to toggle the 2x screen magnifier loupe, or use the `a11y` command in Terminal.

```
a11y status
a11y contrast on
a11y loupe on
a11y reset
```

- `contrast`: High Contrast mode (`[HC]` top-bar badge) across desktop windows, Studio apps and VibeUI panels.
- `cursor`: Large high-visibility yellow-and-black pointer. `bold`: Bold text rendering.
- `sticky`: Sticky Keys latch Shift, Ctrl and Alt one keypress at a time (`[SH]`, `[CT]`, `[AL]` badges).
- `motion`: Reduced Motion disables window animation effects. `bell`: Visual Bell flashes the top bar on alerts.
- `loupe`: 2x Screen Magnifier (`[2X]` badge) magnifies a 96x64 area around the pointer with a crosshair and moves aside when the pointer approaches.

## Notifications

Notifications record up to 16 session events, show a 5-second top-bar toast pill (on both software and VirGL compositors) and open a Notification Center drawer when clicked. Do Not Disturb (`dnd`) is saved in `/etc/notify.cfg` and can also be toggled in Settings under Access.

```
notify "Build Done" "All checks passed"
notify list
notify dnd on
notify clear
```

## Storage reliability and Files/Editor extras

VibeOS includes built-in storage integrity commands for VibeFS2 and read-only AppFS (also accessible from **Settings** -> **Storage** tab). See [how storage works](16-system.md#how-storage-works) for disk layout details.

```
fsck
fsck verify on
crc32 /home/user/notes.txt
diskinfo
fsmanifest save
fsmanifest verify
appfsck
```

- `fsck` checks the VibeFS2 superblock, directory sectors, node links, cycles, LBAs and duplicate names. `fsck repair` recovers orphan or invalid nodes into `/lost+found`. `fsck verify on|off` toggles read-after-write sector verification.
- `crc32 PATH` computes the IEEE 802.3 CRC-32 checksum and byte count of a file. `diskinfo` reports VibeFS2 geometry, bank counters and AppFS status.
- `fsmanifest save` writes `/etc/fs-manifest.txt` with checksums and sizes for all VibeFS files. `fsmanifest verify` detects modified or missing files.
- `appfsck` verifies every file on the read-only AppFS volume against its stored CRC-32.
- [Files](04-files.md) adds File Properties with CRC-32 (**Alt+I**), Quick Text/Hex Preview (**Alt+V**), Duplicate (**Ctrl+D**), Empty Trash (**Alt+E**) and a storage capacity footer.
- [Editor](05-editor.md) adds a line-number gutter (**Alt+L**), Go to Line (**Ctrl+L**), Find & Replace (**Ctrl+H**), inline Save As (**Alt+S**), Duplicate Line (**Ctrl+D**) and a live line/column/word/byte status bar.

## Diagnostics, dmesg and System tabs

Run `diag` in Terminal or open **System** (`system`) and switch tabs with **Left** and **Right** to inspect the new **Monitor** (live FPS, frame time, RAM, VibeFS/AppFS and ELF64 status) and **Diagnostics** pages alongside Overview, Windows, Events and Jobs.

```
diag
diag save /home/user/diag.txt
dmesg
```

- `diag` runs 10 live checks: E820 Memory, PIT 1000 Hz Clock, CMOS RTC, VibeFS2 Storage, AppFS Volume, ELF64 Userland, Ring-3 Jobs, Display & GPU, Input Devices, and Audio & Network.
- `diag save PATH` writes the full report, network state and kernel log to VibeFS.
- `dmesg` prints the 32-entry millisecond-timestamped kernel boot and event ring buffer.

## Virtual /proc/ files and shell tools

Native ELF64 programs launched from Terminal can read five live read-only kernel snapshots through standard `vibe_read_file` and `vibe_pread_file` calls (the Browser HTML worker cannot access `/proc/`):

- `/proc/sysinfo`: OS version, uptime, VibeFS/AppFS counts, memory, screen size, refresh target, frame timing, GPU mode, audio state and RTC date/time.
- `/proc/files`: Every used VibeFS directory and file with byte sizes.
- `/proc/apps`: Mounted AppFS paths and sizes.
- `/proc/windows`: Open windows, desks, states and titles.
- `/proc/events`: Recent desktop notification log entries.

Terminal also adds built-in shell commands: `date`, `cal`, `calc`, `sort`, `uniq`, `diff`, `nl`, `tr`, `rev`, `cut`, `time`, `sleep`, `which`, `env`, `set`, `unset` (with `$VAR` and `${VAR}` expansion outside single quotes), `alias` and `unalias`.

## Native x86-64 CLI suite

Seventeen freestanding ELF64 tools live in `/bin` on AppFS. Start any tool with `run NAME [ARGS]` (see [native programs](08-programs.md) and `programs`). Where a shell built-in shares a name (`calc`, `cal`, `grep`, `sort`, `diff`), `run NAME` invokes the 64-bit native binary.

```
run calc "2**10 + 24"
run hash --all /home/user/notes.txt
run csv -s /home/user/data.csv
run json -q user.name /home/user/data.json
run sysdiag
```

- `calc`: IEEE-754 scientific and programmer evaluator (`-x`/`-b`/`-o` radix, `-t` self-test).
- `cal`: Gregorian month or year calendar (`-y` full year, `-j` Julian day numbers).
- `grep`: Pattern search (`-i` ignore case, `-n` line numbers, `-c` counts, `-v` invert, `-F` fixed literal).
- `sort`: Line sorter (`-r` reverse, `-n` numeric, `-u` unique, `-i` ignore case, `-o OUT`).
- `diff`: Unified and brief diff (`-u`, `-i`, `-q`, `-U N`; returns exit 1 when files differ).
- `hash`: Streaming FIPS 180-4 SHA-256, IEEE CRC-32 and FNV-1a 64-bit (`--sha256`, `--crc32`, `--fnv64`, `--all`, `-s TEXT`, `--self-test`).
- `hex`: Hex/ASCII dump (`-s OFFSET`, `-n LENGTH`, `-v`) and string extractor (`-S [MINLEN]`).
- `csv`: Table formatter, numeric column statistics (`-s`) and row filtering (`-f COL=VAL`).
- `json`: Strict validator (`-v`), pretty-printer (`-p`), minifier (`-m`) and dot/index query (`-q user.name`).
- `base64`: RFC 4648 encoder and decoder (`-e`/`-d`, `-s TEXT` or file, `-o OUT`).
- `compress`: LZSS `.vlz` compressor/decompressor with CRC-32 (`-c`, `-d`, `-t` verify).
- `vpak`: Multi-file `.vpk` archive tool with per-file CRC-32 (`-c` create, `-l` list, `-v` verify, `-x` extract).
- `units`: Scientific unit and radix converter (for example `run units 100 c f` or `run units 255 dec hex`).
- `bench64`: 64-bit integer, memory, hash and floating-point benchmark (`--quick`).
- `sysdiag`: Userland system diagnostic tool inspecting all five `/proc/*` sources and ELF64 runtime health.
- `search64`: Fast 64-bit search across VibeFS and AppFS (`-n` case-sensitive, `-f` filenames, `-c` contents, `-a` AppFS).
- `fmt`: Paragraph word wrapper (`-w WIDTH`) and word-frequency analyzer (`-f`, `-k TOP`, `-o OUT`).
