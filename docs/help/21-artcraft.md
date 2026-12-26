# The ArtCraft Creative Suite

The ArtCraft Creative Suite brings 19 native x86-64 creative applications and the `artsuite` visual launcher to VibeOS. All 20 binaries live under `/bin` on read-only AppFS, run in isolated Ring-3 memory, and paint a full 640x360 dark-studio framebuffer inside Terminal using [VIBE_CANVAS_BLIT](22-vibeui.md#native-ring-3-opcodes-10-through-18).

## Launch from Terminal

Open Terminal from F1 and start the visual catalog or any individual tool with `run`. Check `programs` to list all installed `/bin` binaries.

```
run artsuite
run artsuite --list
run artcraft
run wordcraft /home/user/notes.md
run gridcraft /home/user/budget.csv
```

- `artsuite` opens the interactive visual launcher and catalog for all 19 applications, organized by category. Use `--list` to print the catalog in Terminal or `--self-test` to verify the launcher.
- Every ArtCraft binary accepts `--help` for usage options and `--self-test` for non-interactive verification.
- Wait for one native Terminal application to exit before starting another. Use **F5** to maximize Terminal for a wider view, and click Terminal to focus input.

## Paint and Photo

- `artcraft`: Two-layer digital painting studio with variable brushes, mirror symmetry, flood fill and 24-bit `.bmp` save/load.
- `photocraft`: Photo editor with exposure, contrast, saturation, warmth and vignette sliders, blur, sharpen, Sobel edge and sepia filters, live RGB histogram and `.bmp` export.
- `anicraft`: Eight-frame 32x32 pixel-art animator with onion skinning, adjustable FPS playback and sprite-sheet `.bmp` export.
- `craftanything`: Procedural asset generator for sprites, planets, dungeons, sound effects, emblems and color palettes, exporting `.bmp`, `.wav` and `.txt`.

## Vector and Design

- `vectorcraft`: Vector illustration editor with geometric shapes, Bezier curves, snap grid, Z-order controls and `.vec` plus `.bmp` export.
- `figcraft`: UI and UX wireframe designer with alignment guides, `.fig` project saving and direct VibeUI `.vibe` code export ready for [the Vibe compiler](19-vibe.md).
- `designcraft`: Layout studio for posters, badges and cards with a color harmony engine, `.bmp` rendering and palette `.txt` export.

## Office and Publishing

- `wordcraft`: Rich Markdown editor with live paginated page preview saving standard `.md` documents.
- `gridcraft`: 10x32 formula spreadsheet supporting `=SUM`, `=AVG`, `=MIN`, `=MAX` and `=COUNT`, live charting and `.csv` import/export.
- `deckcraft`: Multi-slide presentation editor with four built-in themes, full-screen Present Mode with transitions, and `.deck` plus `.bmp` export.
- `pdfcraft`: Multi-page PDF viewer and genuine `%PDF-1.4` document writer with a valid cross-reference (`xref`) table for `.pdf` files.

## Audio and Video

- `soundcraft`: Four-track, 16-step synthesizer and drum sequencer with a live oscilloscope and real PCM `.wav` export.
- `filmcraft`: Multi-track non-linear storyboard and clip timeline editor with Crossfade, Wipe and Slide transitions, saving `.film` projects and `.bmp` frames.

## 3D, CAD and Shaders

- `cadcraft`: Parametric 3D CAD modeler featuring Cube, Sphere, Torus, Cylinder, Gear and Pyramid primitives with shaded and wireframe modes, exporting `.obj` meshes and `.bmp` renders.
- `solidcraft`: 16x16x16 3D voxel and CSG boolean sculptor with `.vox` and `.bmp` export.
- `effectcraft`: Real-time procedural shader gallery with eight live effects (Plasma, Metaballs, Tunnel, Fire, Ripple, Starfield, Kaleidoscope and Mandelbrot) and `.bmp` capture.
- `lightcraft`: 2D raycast multi-light shadow simulator with color grading and `.bmp` output.
- `texturecraft`: Generator for eight tileable 128x128 procedural textures and matching normal maps exported as `.bmp`.
- `materialcraft`: Real-time PBR material ball previewer with metallic, roughness and bump presets, exporting `.mat` definitions and `.bmp` renders.

## Keyboard and mouse controls

All ArtCraft applications share a consistent dark-studio layout and common controls:

- **Mouse click**: Select tools, color swatches, presets and canvas points; click along slider tracks to set values.
- **s**: Save or export the active project or rendered output to a new file under `/home/user`.
- **o**: Open an existing compatible file.
- **Space**: Play or pause animation, sequencer playback, shader motion, timeline preview or slide presentation.
- **q** or **Esc**: Exit cleanly back to Terminal (**Ctrl+C** also stops a running canvas application).

## File formats and VibeFS limits

ArtCraft outputs interoperate with VibeOS's built-in desktop apps and CLI suite:

- `.bmp`: Uncompressed 24-bit BMP images (auto-scaled within VibeFS's 64 KiB file limit) that open directly in [Files](04-files.md) or re-import into `photocraft` and `artcraft`.
- `.wav`: Standard PCM audio exported by `soundcraft` and `craftanything`. Play it from Terminal with `sound play /home/user/FILE.wav` (see [media and audio](12-media.md)).
- `.csv` and `.md`: Portable plain-text formats readable by [Editor](05-editor.md), `run csv` and `run fmt` (see [native CLI tools](20-studio-apps.md#native-x86-64-cli-suite)).
- `.obj`, `.vox` and `.mat`: 3D mesh (`cadcraft`), voxel (`solidcraft`) and PBR material (`materialcraft`) assets.
- `.pdf`: Standard `%PDF-1.4` documents produced and viewed by `pdfcraft`.
- `.vec`, `.deck`, `.fig` and `.film`: Native project files for `vectorcraft`, `deckcraft`, `figcraft` and `filmcraft`. Export `.vibe` UI code from `figcraft` and run it directly with `vibe run`.

> Native ELF64 applications only create **new** files under `/home/user` and refuse to overwrite existing paths. Each VibeFS file has a 64 KiB limit and 64 total directory slots per account. Run `df` in Terminal if a save reports no free space.
