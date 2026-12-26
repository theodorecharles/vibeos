# ArtCraft Creative Suite

The ArtCraft Creative Suite provides **19 freestanding native x86-64 ELF64 applications** for VibeOS covering raster painting, photo editing, pixel animation, vector illustration, UI wireframing, graphic design, rich documents, spreadsheets, presentations, PDF generation, audio synthesis, non-linear storyboarding, 3D CAD, voxel sculpting, procedural shaders, 2D lighting, texture generation, and PBR material authoring.

All 19 binaries live under `/bin` on the read-only AppFS volume, execute in isolated Ring-3 long mode inside Terminal's native execution slot, and share [`user/art_gfx.h`](../user/art_gfx.h) for software rendering over [`VIBE_CANVAS_BLIT`](UI.md#vibe_canvas_blit-opcode-18). The entire suite adds **0 bytes of kernel RAM**.

For the concise offline guest guide, open Help in VibeOS and choose **The ArtCraft Creative Suite** (built from [`docs/help/21-artcraft.md`](help/21-artcraft.md)). For the underlying graphics and widget syscalls, see [VibeUI architecture and developer guide](UI.md).

## Architecture and zero-kernel-RAM design

VibeOS's kernel, desktop backbuffer, and DOOM runtime fit inside a fixed physical layout documented in [`docs/PLAN.md`](PLAN.md). Hosting 19 graphical applications in kernel space would exceed both the kernel binary budget and BSS limits. ArtCraft avoids kernel memory growth entirely:

- **Zero kernel binary or BSS overhead**: Each application is compiled as a standalone static x86-64 ELF executable via [`user/user.mk`](../user/user.mk) (`-m64 -Os -ffreestanding -fno-builtin -fno-stack-protector -mno-red-zone`, linked statically with [`user/start.S`](../user/start.S) and [`user/user.ld`](../user/user.ld)) and packaged onto read-only AppFS under `/bin`.
- **Private Ring-3 framebuffer**: At startup, `ag_init()` allocates a 640×360 true-color pixel buffer (`ag_fb`, 921,600 bytes) and a 64 KiB file I/O scratch buffer (`ag_io_scratch`, 65,536 bytes) out of the process's isolated 62 MiB ELF64 user arena via `vibe_alloc()`. The kernel reclaims every page automatically when the application exits.
- **Single-syscall full-frame blitting**: `ag_present()` transfers `ag_fb` directly into the kernel's pre-allocated 640×360 double-buffered Terminal canvas (`0x07C00000`–`0x07DFFFFF`) using `vibe_canvas_blit(0, 0, 640, 360, ag_fb)` (opcode `18` on syscall `VIBE_CANVAS`), then page-flips via `vibe_show()` (opcode `5`).
- **No 512-command vector ceiling**: Standard canvas vector ops (`RECT`, `CIRCLE`, `TEXT`) are capped at 512 commands per frame in [`kernel/x64/canvas.inc`](../kernel/x64/canvas.inc). `VIBE_CANVAS_BLIT` bypasses that counter while validating rectangle bounds and Ring-3 read permissions across all `w * h * 4` bytes in [`kernel/x64/syscall.c`](../kernel/x64/syscall.c), enabling dense dark-studio interfaces, per-pixel shaders, 3D triangle rasterization, and histograms at interactive frame rates.
- **Isolated execution and rolling budgets**: Like all Terminal ELF64 programs ([`kernel/x64/process.inc`](../kernel/x64/process.inc)), ArtCraft apps run with separate 4 KiB page tables and W^X enforcement. Once visible (`canvas.visible`), the kernel renews each running app's CPU tick and syscall budgets every 10 seconds while the event loop yields with `vibe_sleep(16)`.

| Memory region | Owner | Size | Lifetime |
| --- | --- | ---: | --- |
| Terminal canvas pages (`0x07C00000`–`0x07DFFFFF`) | Pre-existing kernel canvas | 2 × 1 MiB | Fixed kernel layout (shared by all canvas/VibeUI apps) |
| `ag_fb` (`640 × 360 × 4` bytes) | Process Ring-3 heap (`vibe_alloc`) | 921,600 B | Reclaimed on process exit |
| `ag_io_scratch` (BMP/WAV/project staging) | Process Ring-3 heap (`vibe_alloc`) | 65,536 B | Reclaimed on process exit |
| Additional kernel code or BSS for all 19 apps | None | **0 B** | N/A |

## Shared framework (`user/art_gfx.h`)

[`user/art_gfx.h`](../user/art_gfx.h) is a single freestanding header (C99 and C++ compatible, requiring only [`user/vibe.h`](../user/vibe.h) and no host libc) shared across the suite.

### Dark Studio palette tokens

| Macro | Hex RGB | Role |
| --- | --- | --- |
| `AG_BG` | `0x10141D` | Application canvas backdrop |
| `AG_PANEL` | `0x181F2D` | Primary sidebar and inspector panels |
| `AG_PANEL2` | `0x212A3D` | Elevated toolbar buttons and cards |
| `AG_WELL` | `0x0B0F17` | Recessed slider tracks, wells, and status pills |
| `AG_BORDER` | `0x2E3A54` | Default 1 px borders and dividers |
| `AG_BORDER2` | `0x47597E` | Highlighted or secondary borders |
| `AG_TEXT` | `0xE8EEF8` | Primary UI text |
| `AG_MUTED` | `0x8899B4` | Captions, hints, and secondary metadata |
| `AG_ACCENT` | `0x38BDF8` | Primary cyan accent (active controls and sliders) |
| `AG_ACCENT2` | `0xA855F7` | Secondary violet accent |
| `AG_OK` | `0x22C55E` | Success / healthy indicators |
| `AG_WARN` | `0xF59E0B` | Warning indicators |
| `AG_DANGER` | `0xEF4444` | Destructive actions and errors |

### Core graphics, math, widget, and codec APIs

| Category | Primitives in [`user/art_gfx.h`](../user/art_gfx.h) |
| --- | --- |
| Surface lifecycle | `ag_init()` (allocates `ag_fb` + `ag_io_scratch` and opens canvas), `ag_present()` (`vibe_canvas_blit` + `vibe_show`) |
| Integer math & color | `ag_abs`, `ag_min`, `ag_max`, `ag_clamp`, `ag_rgb(r,g,b)`, `ag_blend(dst,src,a)`, `ag_hsv(h,s,v)`, `ag_isqrt(n)`, `ag_sin256(deg)`, `ag_cos256(deg)` (91-entry quarter-wave table `ag_sin_q` scaled `0..256`) |
| 2D rasterization | `ag_clear`, `ag_px`, `ag_getpx`, `ag_px_a`, `ag_rect`, `ag_rect_a`, `ag_frame`, `ag_panel`, `ag_grad_h`, `ag_grad_v`, `ag_line` (Bresenham), `ag_thick_line`, `ag_circle` (midpoint), `ag_fill_circle`, `ag_tri` (scanline-filled triangle) |
| 5×7 bitmap font & strings | Embedded `ag_font5x7[95][5]` (printable ASCII `32..126`, 6 px advance), `ag_char`, `ag_text`, `ag_text_s`, `ag_text_clip`, `ag_text_int`, `ag_int_str`, `ag_slen`, `ag_streq`, `ag_scpy` |
| Studio chrome & widgets | `ag_hit`, `ag_topbar(app_name, subtitle, status)` (24 px header), `ag_statusbar(left, right)` (18 px footer), `ag_button`, `ag_slider`, `ag_swatch` |
| File codecs (`<= 64 KiB`) | `ag_save_bmp_region(path, sx, sy, sw, sh)`, `ag_load_bmp_24(path, dst, dst_w, dst_h)`, `ag_save_wav_u8(path, pcm, count, sample_rate)` |

## Launching ArtCraft in VibeOS

Boot a 64-bit VibeOS VM with NX and at least 256 MiB RAM (512 MiB default), open Terminal (`F1`), and run `programs` to confirm the `/bin` entries on AppFS. Launch the visual catalog or any application directly with `run`:

```text
run artsuite
run artsuite --list
run artcraft
run wordcraft /home/user/notes.md
run gridcraft /home/user/budget.csv
```

Only one Terminal ELF64 application runs at a time; exit the current app before starting the next. Press **F5** to maximize Terminal for the sharpest unscaled 640×360 view, and click inside Terminal to focus keyboard and mouse delivery.

## Complete reference: all 19 binaries

### Launcher and catalog

| Binary | Path | Purpose and highlights | Exports / I/O |
| --- | --- | --- | --- |
| `artsuite` | `/bin/artsuite` | Interactive dark-studio launcher and category catalog covering the ArtCraft suite. Supports `--list` to print the full catalog in Terminal without opening a canvas, plus `--help` and `--self-test`. | Catalog display |

### Raster painting, photo editing, and pixel animation

| Binary | Path | Purpose and highlights | Exports / I/O |
| --- | --- | --- | --- |
| `artcraft` | `/bin/artcraft` | Two-layer digital painting studio with variable brush sizes, mirror symmetry, flood fill, layer controls, and dark-studio color swatches. | 24-bit `.bmp` save & load |
| `photocraft` | `/bin/photocraft` | Non-destructive photo editor with exposure, contrast, saturation, warmth, and vignette sliders; blur, sharpen, Sobel edge detection, and sepia filters; and a live RGB histogram. | 24-bit `.bmp` load & save |
| `anicraft` | `/bin/anicraft` | Eight-frame 32×32 pixel-art animator with onion skinning, adjustable playback FPS, timeline scrubbing, and preview loop. | Sprite-sheet `.bmp` |

### Vector illustration, UI wireframing, and graphic design

| Binary | Path | Purpose and highlights | Exports / I/O |
| --- | --- | --- | --- |
| `vectorcraft` | `/bin/vectorcraft` | Vector illustration editor with geometric shapes, Bezier curves, snap grid, and Z-order arrangement controls. | `.vec` project, `.bmp` render |
| `figcraft` | `/bin/figcraft` | UI and UX wireframe designer with layout alignment guides, component palette, and direct VibeUI code generation ready for `vibe run` ([Vibe 0.1](VIBE.md)). | `.fig` project, `.vibe` UI source |
| `designcraft` | `/bin/designcraft` | Graphic layout studio for posters, badges, and cards with an integrated color harmony engine. | `.bmp` render, palette `.txt` |

### Documents, spreadsheets, presentations, and PDF

| Binary | Path | Purpose and highlights | Exports / I/O |
| --- | --- | --- | --- |
| `wordcraft` | `/bin/wordcraft` | Rich Markdown document editor with live paginated page preview and formatting controls. | `.md` load & save |
| `gridcraft` | `/bin/gridcraft` | 10×32 formula spreadsheet supporting `=SUM`, `=AVG`, `=MIN`, `=MAX`, and `=COUNT`, live charting, and tabular navigation. | `.csv` load & save |
| `deckcraft` | `/bin/deckcraft` | Multi-slide presentation editor with four built-in themes and full-screen Present Mode with slide transitions. | `.deck` project, `.bmp` slide |
| `pdfcraft` | `/bin/pdfcraft` | Multi-page PDF viewer and genuine `%PDF-1.4` writer generating valid cross-reference (`xref`) tables and object streams. | `.pdf` load & save |

### Audio synthesis and video storyboarding

| Binary | Path | Purpose and highlights | Exports / I/O |
| --- | --- | --- | --- |
| `soundcraft` | `/bin/soundcraft` | Four-track, 16-step synthesizer and drum sequencer with live oscilloscope display and tempo/voice controls. | Unsigned 8-bit mono PCM `.wav` |
| `filmcraft` | `/bin/filmcraft` | Multi-track non-linear storyboard and clip timeline editor supporting Crossfade, Wipe, and Slide transitions with live playback preview. | `.film` project, `.bmp` frame |

### 3D CAD, voxels, shaders, lighting, textures, and PBR materials

| Binary | Path | Purpose and highlights | Exports / I/O |
| --- | --- | --- | --- |
| `cadcraft` | `/bin/cadcraft` | Parametric 3D CAD modeler featuring Cube, Sphere, Torus, Cylinder, Gear, and Pyramid primitives with interactive rotation plus shaded and wireframe modes. | Wavefront `.obj` mesh, `.bmp` render |
| `solidcraft` | `/bin/solidcraft` | 16×16×16 3D voxel and CSG boolean sculptor with isometric/orbit preview and boolean edit operations. | `.vox` volume, `.bmp` render |
| `effectcraft` | `/bin/effectcraft` | Real-time procedural shader gallery with eight live integer-math effects: Plasma, Metaballs, Tunnel, Fire, Ripple, Starfield, Kaleidoscope, and Mandelbrot. | `.bmp` frame capture |
| `lightcraft` | `/bin/lightcraft` | Interactive 2D raycast multi-light shadow simulator with occluders, light color controls, and color grading. | `.bmp` render |
| `texturecraft` | `/bin/texturecraft` | Procedural texture studio synthesizing eight tileable 128×128 textures and matching tangent-space normal maps. | Tileable `.bmp` & normal-map `.bmp` |
| `materialcraft` | `/bin/materialcraft` | Real-time PBR material ball previewer with metallic, roughness, and bump parameters and material presets. | `.mat` definition, `.bmp` render |

## Controls and command-line flags

### Standard CLI flags

Every ArtCraft binary follows a consistent freestanding command-line interface:

| Flag / Argument | Behavior |
| --- | --- |
| `--help` | Prints concise usage, keyboard controls, and export notes to Terminal, then exits `0`. |
| `--self-test` | Runs deterministic non-interactive self-checks (memory allocation, rendering/math routines, parser and exporter logic) without entering the GUI loop; prints a pass summary and exits `0` on success or non-zero on failure. |
| `--list` (`artsuite` only) | Prints the categorized catalog of ArtCraft binaries to Terminal and exits `0`. |
| `[PATH]` (where supported) | Opens an existing VibeFS or AppFS file at startup (for example `run wordcraft /home/user/notes.md`, `run gridcraft /home/user/budget.csv`, or `run photocraft /home/user/pic.bmp`). |

### Shared studio interaction contract

| Input | Action |
| --- | --- |
| Left click | Selects toolbar buttons, color swatches, presets, canvas cells, and list items; clicking along a slider track sets the value immediately (`ag_slider`). |
| `s` | Saves or exports the current project or rendered artwork to a new file under `/home/user`. |
| `o` | Opens an existing compatible file where supported. |
| `Space` | Toggles playback (animation in `anicraft`, sequencer in `soundcraft`, live motion in `effectcraft`, timeline preview in `filmcraft`, or slide playback in `deckcraft`). |
| `q` | Clean normal exit back to Terminal (`ELF64: exit 0`). |
| `Esc` or `Ctrl+C` | Immediate kernel-level canvas cancellation (`ELF64: cancelled`) restoring Terminal. |
| `F5` | Maximizes or restores the Terminal window on the desktop. |

## Export formats and VibeFS constraints

ArtCraft exports are standard, inspectable formats designed to interoperate with VibeOS's built-in desktop apps and CLI utilities:

| Extension | Produced by | Encoding & bounds | VibeOS interoperability |
| --- | --- | --- | --- |
| `.bmp` | `artcraft`, `photocraft`, `anicraft`, `vectorcraft`, `designcraft`, `deckcraft`, `filmcraft`, `cadcraft`, `solidcraft`, `effectcraft`, `lightcraft`, `texturecraft`, `materialcraft` | Uncompressed 24-bit BI_RGB BMP written by `ag_save_bmp_region()`; regions larger than 160×120 auto-scale preserving aspect ratio so the file never exceeds `57,654` bytes (`54 + 160 × 3 × 120`). | Opens directly in [Files](help/04-files.md); re-imports into `photocraft` and `artcraft`; inspectable with `run file` and `run hex`. |
| `.wav` | `soundcraft` | Standard 44-byte RIFF/WAVE header + unsigned 8-bit mono PCM written by `ag_save_wav_u8()`, capped at `65,492` samples (`65,536` bytes total). | Plays directly from Terminal via `sound play /home/user/FILE.wav` or in Settings → Music player ([media and audio](help/12-media.md)). |
| `.csv` | `gridcraft` | Plain-text comma-separated table. | Inspectable in [Editor](help/05-editor.md), `run csv`, `run sort`, and `run diff` ([CLI tools](help/20-studio-apps.md#native-x86-64-cli-suite)). |
| `.md` | `wordcraft` | Standard UTF-8/ASCII Markdown text. | Editable in [Editor](help/05-editor.md) and wrappable with `run fmt`. |
| `.vibe` | `figcraft` | Valid Vibe 0.1 source calling `ui_begin`..`ui_end`. | Check, run, or compile directly with `vibe check`, `vibe run`, and `vibe build` ([Vibe 0.1](VIBE.md)). |
| `.pdf` | `pdfcraft` | Genuine `%PDF-1.4` document with object table and `xref` offsets. | Reopens in `pdfcraft`; header verifiable with `run file` and `run hex`. |
| `.obj` | `cadcraft` | Wavefront ASCII 3D geometry (`v` vertices, `f` faces). | Human-readable in Editor and compatible with external 3D tools. |
| `.vox`, `.mat`, `.vec`, `.deck`, `.fig`, `.film`, `.txt` | `solidcraft`, `materialcraft`, `vectorcraft`, `deckcraft`, `figcraft`, `filmcraft`, `designcraft` | Compact native project, voxel, material, and palette files bounded to `<= 64 KiB`. | Reloadable in their respective apps; checksummed via `crc32` and `fsmanifest`. |

### Kernel storage safety rules

Every ArtCraft save executes through `VIBE_SAVE_FILE` in [`kernel/x64/services.inc`](../kernel/x64/services.inc):

- **Home-only writes**: Paths must resolve under `/home/user` (any `..` traversal outside `/home/user` returns `-VIBE_EACCES`).
- **No silent overwrites**: `vibe_save_file` only creates new files and returns `-VIBE_EEXIST` if the path already exists. Apps increment export names or report the conflict rather than clobbering existing work.
- **Per-file and directory limits**: Each VibeFS file is limited to `65,536` bytes (`VIBE_IO_MAX` / `FS_FILE_MAX`), component names to `27` printable ASCII bytes (`FS_NAME_MAX`), and each account volume to `64` total nodes (`FS_MAX_NODES`). Run `df` in Terminal to inspect free slots and `rm` to reclaim space before exporting.

## Build and verification workflow

### 1. Host build and ELF64 structural checks

Compile the native userland binaries and validate both ELF64 packaging and the Ring-3 `VIBE_CANVAS_BLIT` syscall layer on the host:

```sh
make userland
make test-native
make test-unit
```

- `make userland` builds every binary listed in [`user/user.mk`](../user/user.mk) with freestanding GCC/G++ (`-Wall -Wextra`) and strips unused sections with `--gc-sections`.
- `make test-native` executes [`tests/test-elf64.c`](../tests/test-elf64.c) over every userland ELF64 binary (checking `ET_EXEC`, `EM_X86_64`, non-overlapping `PT_LOAD` segments, W^X permissions, and entry points) and runs the freestanding i386 syscall test [`tests/test-syscall.c`](../tests/test-syscall.c) (including `VIBE_CANVAS_BLIT` bounds checks and unmapped-page `-VIBE_EFAULT` enforcement).
- `make image` packages the compiled binaries into `/bin` on the AppFS tail of the disk image.

### 2. Guest functional and export checks

Boot the image in QEMU (`make run` for standard VGA or `make run-gl` for VirGL) and run non-interactive and interactive verification inside Terminal:

```text
programs
appfsck
run artsuite --list
run artsuite --self-test
run artcraft --self-test
run photocraft --self-test
run soundcraft --self-test
run cadcraft --self-test
run pdfcraft --self-test
```

Verify exports end to end across the suite:

1. Launch an exporter (for example `run artcraft`, `run soundcraft`, `run figcraft`, `run gridcraft`, or `run pdfcraft`), press `s` to write an artifact under `/home/user`, and exit with `q`.
2. Inspect the generated file in Terminal:
   ```text
   ls /home/user
   run file /home/user/<EXPORT>
   run hex -n 32 /home/user/<EXPORT>
   crc32 /home/user/<EXPORT>
   fsck
   ```
3. Confirm cross-app interoperability: open `.bmp` files in Files or `photocraft`, play `.wav` files with `sound play /home/user/<FILE>.wav`, run `vibe check` / `vibe run` on `.vibe` files exported by `figcraft`, and inspect `.csv` files with `run csv`.
4. Run the automated QEMU native-userland and canvas suites on disposable disk snapshots:
   ```sh
   make test-user
   make test-canvas
   ```
   (`scripts/test-user.py` and `scripts/test-canvas.py` verify isolated ELF64 launches, 640×360 canvas rendering, pointer/keyboard input, clean exit, and `Esc` cancellation without modifying the source disk image.)
