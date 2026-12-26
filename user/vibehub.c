/* VibeHub (vibehub) - Unified Flagship App Launcher & Showcase Catalog
 * Interactive 640x360 native ELF64 showcase cataloging ALL 50 VibeOS native
 * graphical applications (20 ArtCraft apps + 8 Games + 10 Science & Math +
 * 6 3D & Audio + 6 Dev & Utils) with 6 filterable tabs, bespoke procedural
 * icons, live /bin/<name> detection & byte sizes, pagination, detail drawer,
 * and CLI modes (--help, --list, --self-test).
 *
 * Freestanding x86-64 C99 - zero host libc dependencies, pure integer math. */

#include "vibe_util.h"
#include "art_gfx.h"

#define APP_COUNT       50
#define CAT_COUNT       6
#define CARDS_PER_PAGE  9
#define MAX_PAGES       6

enum CategoryId {
    CAT_ALL      = 0,
    CAT_ARTCRAFT = 1,
    CAT_GAMES    = 2,
    CAT_SCIENCE  = 3,
    CAT_3DAUDIO  = 4,
    CAT_DEVUTILS = 5
};

enum IconKind {
    ICON_SUITE = 0,
    ICON_BRUSH,
    ICON_CAMERA,
    ICON_BEZIER,
    ICON_GRID,
    ICON_DOC,
    ICON_SLIDE,
    ICON_WAVE,
    ICON_CAD,
    ICON_SOLID,
    ICON_ANIM,
    ICON_UI,
    ICON_POSTER,
    ICON_SPARK,
    ICON_LIGHT,
    ICON_TILE,
    ICON_ORB,
    ICON_FILM,
    ICON_PDF,
    ICON_GENART,
    ICON_ARCADE,
    ICON_CHESS,
    ICON_CARDS,
    ICON_MINE,
    ICON_SUDOKU,
    ICON_RACER,
    ICON_CITY,
    ICON_CHIP8,
    ICON_PLANET,
    ICON_CHEM,
    ICON_CIRCUIT,
    ICON_PLOT,
    ICON_PHYSICS,
    ICON_FRACTAL,
    ICON_MAZE,
    ICON_FORGE,
    ICON_MIND,
    ICON_MATH,
    ICON_TRACER,
    ICON_CUBE3D,
    ICON_PIANO,
    ICON_SFX,
    ICON_TRACKER,
    ICON_DEMO,
    ICON_HEX,
    ICON_CRYPTO,
    ICON_FONT,
    ICON_TYPE,
    ICON_WORLD,
    ICON_BENCH
};

struct AppEntry {
    const char *cmd;
    const char *title;
    int category;
    int icon;
    const char *tagline;
    const char *badge;
    unsigned accent;
    unsigned accent2;
    const char *summary;
    const char *features[4];
    const char *controls[2];
};

struct CategoryInfo {
    const char *tab_label;
    const char *name;
    const char *short_name;
    unsigned accent;
    int tab_x;
    int tab_w;
    int expected_count;
};

static const struct CategoryInfo CATEGORIES[CAT_COUNT] = {
    { "1 All (50)",        "All Applications", "All",      0x38bdf8u,   6,  74, 50 },
    { "2 ArtCraft (20)",   "ArtCraft Suite",   "ArtCraft", 0xf472b6u,  84, 108, 20 },
    { "3 Games (8)",       "Games & Arcade",   "Games",    0xfb923cu, 196,  84,  8 },
    { "4 Science (10)",    "Science & Math",   "Science",  0x34d399u, 284, 104, 10 },
    { "5 3D & Audio (6)",  "3D & Audio Labs",  "3D/Audio", 0xa855f7u, 392, 116,  6 },
    { "6 Dev & Utils (6)", "Dev & Utilities",  "Dev/Util", 0x60a5fau, 512, 122,  6 }
};

static const struct AppEntry APPS[APP_COUNT] = {
    /* ======================== ArtCraft (20) ======================== */
    {
        "artsuite", "ArtSuite", CAT_ARTCRAFT, ICON_SUITE,
        "ArtCraft Suite Hub", "HUB", 0x38bdf8u, 0xa855f7u,
        "Dedicated launcher for the 20-app ArtCraft creative suite.",
        {
            "Visual catalog of ArtCraft apps",
            "Live /bin presence & size probe",
            "Filter Paint, Vector, 3D & Docs",
            "Detail drawer & BMP export test"
        },
        {
            "1-5/Tab: Filter  WASD: Select",
            "Enter: Launch    Q/Esc: Quit"
        }
    },
    {
        "artcraft", "ArtCraft", CAT_ARTCRAFT, ICON_BRUSH,
        "Digital Paint & Art", "BMP", 0x38bdf8u, 0xf43f5eu,
        "Multi-brush raster paint studio with HSV color wheel & layers.",
        {
            "Soft/hard brush, spray & fill",
            "HSV color wheel & eyedropper",
            "Multi-layer blend & undo stack",
            "24-bit BMP artwork export"
        },
        {
            "Click: Paint   1-5: Tools",
            "[/]: Size  u:Undo  s:Save BMP"
        }
    },
    {
        "photocraft", "PhotoCraft", CAT_ARTCRAFT, ICON_CAMERA,
        "Photo Lab & Grading", "BMP", 0xfb923cu, 0x38bdf8u,
        "Non-destructive photo lab with tone curves & live RGB histogram.",
        {
            "Exposure, contrast & saturation",
            "Live RGB histogram & vignette",
            "Sharpen, blur & film presets",
            "BMP import & graded BMP export"
        },
        {
            "Click: Sliders  1-6: Presets",
            "c:Compare  r:Reset  s:Export"
        }
    },
    {
        "vectorcraft", "VectorCraft", CAT_ARTCRAFT, ICON_BEZIER,
        "Bezier Vector Studio", "SVG", 0x22d3eeu, 0x818cf8u,
        "Crisp Bezier curve editor with geometric shapes & SVG export.",
        {
            "Cubic Bezier pen & anchor nodes",
            "Shapes, stroke width & fills",
            "Grid snap & transform handles",
            "Clean SVG & BMP raster export"
        },
        {
            "Click: Nodes   1-5: Shapes",
            "g:Grid  d:Delete  s:Save SVG"
        }
    },
    {
        "gridcraft", "GridCraft", CAT_ARTCRAFT, ICON_GRID,
        "Formula Spreadsheet", "CSV", 0x22c55eu, 0x38bdf8u,
        "Interactive spreadsheet with live formulas & bar charts.",
        {
            "SUM, AVG, MIN & MAX expressions",
            "Cell dependency recalculation",
            "Column charts & color styles",
            "RFC-4180 CSV sheet export"
        },
        {
            "WASD: Move     Enter: Edit",
            "=:Formula  c:Chart  s:CSV"
        }
    },
    {
        "wordcraft", "WordCraft", CAT_ARTCRAFT, ICON_DOC,
        "Rich Text Processor", "TXT", 0x60a5fau, 0x38bdf8u,
        "Distraction-free document editor with styles & outline.",
        {
            "Headings, bold & align styles",
            "Live word & character counter",
            "Page preview with ruler margins",
            "Clean TXT/MD document export"
        },
        {
            "Type: Edit     1-3: Headings",
            "p:Preview  s:Save  q/Esc:Quit"
        }
    },
    {
        "deckcraft", "DeckCraft", CAT_ARTCRAFT, ICON_SLIDE,
        "Slide Deck Studio", "BMP", 0xf59e0bu, 0xef4444u,
        "Widescreen slide builder with themes, charts & presenter.",
        {
            "Multi-slide deck & presenter",
            "Title, split, quote & charts",
            "Color themes & slide timing",
            "Slide screenshot BMP export"
        },
        {
            "[/]: Slides    1-4: Layouts",
            "p:Present  t:Theme  s:BMP"
        }
    },
    {
        "soundcraft", "SoundCraft", CAT_ARTCRAFT, ICON_WAVE,
        "Audio Synth & DAW", "WAV", 0xa855f7u, 0x22d3eeu,
        "Polyphonic waveform synthesizer with step sequencer & WAV export.",
        {
            "Sine, square, saw & noise osc",
            "16-step pattern sequencer & BPM",
            "ADSR envelope & oscilloscope",
            "8-bit mono PCM WAV export"
        },
        {
            "Click: Steps   1-4: Waveforms",
            "Space:Play  +/-:BPM  s:WAV"
        }
    },
    {
        "cadcraft", "CADCraft", CAT_ARTCRAFT, ICON_CAD,
        "2D/3D Precision CAD", "OBJ", 0x38bdf8u, 0x94a3b8u,
        "Ortho & isometric CAD drafter with Wavefront OBJ export.",
        {
            "Ortho & isometric wireframes",
            "Dimension callouts & grid snap",
            "Extrude, revolve & primitives",
            "Wavefront OBJ 3D mesh export"
        },
        {
            "WASD: Orbit    +/-: Zoom",
            "1-5:Solids  g:Snap  s:OBJ"
        }
    },
    {
        "solidcraft", "SolidCraft", CAT_ARTCRAFT, ICON_SOLID,
        "CSG 3D Solid Modeler", "OBJ", 0x14b8a6u, 0xf59e0bu,
        "Parametric CSG solid modeler with Z-buffered shaded 3D viewport.",
        {
            "Box, cylinder, sphere & torus",
            "Union, subtract & intersect ops",
            "Z-buffered shaded 3D preview",
            "Watertight Wavefront OBJ save"
        },
        {
            "WASD: Rotate   1-4: Solids",
            "b:Boolean  w:Wire  s:Save OBJ"
        }
    },
    {
        "anicraft", "AniCraft", CAT_ARTCRAFT, ICON_ANIM,
        "Frame & Sprite Anim", "BMP", 0xf472b6u, 0xfacc15u,
        "2D frame animator with onion skin, timeline & sprite sheets.",
        {
            "Multi-frame timeline & playback",
            "Onion-skin prev/next ghosts",
            "Adjustable FPS & loop scrub",
            "Sprite-strip BMP sheet export"
        },
        {
            "Click: Draw    Space: Play",
            "a/d:Frame  o:Onion  s:Sheet"
        }
    },
    {
        "figcraft", "FigCraft", CAT_ARTCRAFT, ICON_UI,
        "UI Wireframe & Kits", "VIBE", 0x60a5fau, 0x34d399u,
        "Component UI design board with artboards, grids & color tokens.",
        {
            "Artboards, buttons & card kits",
            "Auto-layout alignment guides",
            "Design tokens & inspector pane",
            "VIBE UI spec & BMP mockup save"
        },
        {
            "Click: Place   1-5: Widgets",
            "g:Grid  c:Dup  s:Save VIBE"
        }
    },
    {
        "designcraft", "DesignCraft", CAT_ARTCRAFT, ICON_POSTER,
        "Brand & Poster Lab", "BMP", 0xfb7185u, 0xfbbf24u,
        "Print, poster & identity layout workbench with golden ratio grid.",
        {
            "Poster templates & golden grid",
            "Color harmony & swatch cards",
            "Layered badges, banners & type",
            "Print-ready BMP sheet export"
        },
        {
            "Click: Edit    1-4: Templates",
            "p:Palette  t:Theme  s:BMP"
        }
    },
    {
        "effectcraft", "EffectCraft", CAT_ARTCRAFT, ICON_SPARK,
        "Real-Time Shader FX", "BMP", 0xc084fcu, 0x38bdf8u,
        "Real-time procedural VFX & post-processing shader studio.",
        {
            "Plasma, bloom, CRT & glitch FX",
            "Particle emitter & force field",
            "Live parameter tuning sliders",
            "Frame capture to 24-bit BMP"
        },
        {
            "1-6: FX Mode   Space: Pause",
            "Click:Field  Sliders  s:BMP"
        }
    },
    {
        "lightcraft", "LightCraft", CAT_ARTCRAFT, ICON_LIGHT,
        "3D Lighting & Rays", "BMP", 0xfde047u, 0xfb923cu,
        "Interactive 3D light-rig studio with soft shadows & rays.",
        {
            "3-point key, fill & rim lights",
            "Real-time raytraced spheres",
            "Specular, fresnel & floor grid",
            "Rendered lighting BMP export"
        },
        {
            "Click: Key     1-4: Light rig",
            "WASD:Orbit  Sliders  s:BMP"
        }
    },
    {
        "texturecraft", "TextureCraft", CAT_ARTCRAFT, ICON_TILE,
        "Seamless Texture Gen", "BMP", 0x4ade80u, 0x38bdf8u,
        "Tileable procedural texture synth with normal & height maps.",
        {
            "Brick, wood, marble & Voronoi",
            "Seamless 2x2 tile preview",
            "Normal, roughness & AO maps",
            "Tileable 24-bit BMP export"
        },
        {
            "1-6: Patterns  v: Map view",
            "r:New seed  Sliders  s:BMP"
        }
    },
    {
        "materialcraft", "MaterialCraft", CAT_ARTCRAFT, ICON_ORB,
        "PBR Material Studio", "VIBE", 0xf97316u, 0xa855f7u,
        "Physically based metallic & roughness shader-ball studio.",
        {
            "Metallic, roughness & clearcoat",
            "Live shaded PBR preview orb",
            "Copper, gold, glass & ceramic",
            "VIBE material preset & BMP"
        },
        {
            "1-6: Presets   Click: Sliders",
            "l:Light  e:Env dome  s:Save"
        }
    },
    {
        "filmcraft", "FilmCraft", CAT_ARTCRAFT, ICON_FILM,
        "Non-Linear Video Ed", "BMP", 0xec4899u, 0x38bdf8u,
        "Multi-track timeline video editor with FX & color grades.",
        {
            "Video, title & audio tracks",
            "Cut, fade, wipe & dissolve FX",
            "Scrub playhead & live monitor",
            "Key-frame BMP still capture"
        },
        {
            "Space: Play    a/d: Scrub",
            "c:Cut  t:Transition  s:BMP"
        }
    },
    {
        "pdfcraft", "PDFCraft", CAT_ARTCRAFT, ICON_PDF,
        "Document & PDF Prep", "PDF", 0xef4444u, 0xf59e0bu,
        "Multi-page document composer with real PDF 1.4 export.",
        {
            "Multi-page headers & columns",
            "Callout boxes, rules & tables",
            "Live print-margin page preview",
            "Valid standalone PDF 1.4 file"
        },
        {
            "[/]: Pages     1-4: Blocks",
            "g:Margins  s:Save PDF"
        }
    },
    {
        "craftanything", "CraftAnything", CAT_ARTCRAFT, ICON_GENART,
        "Procedural Art Lab", "BMP", 0xa855f7u, 0x2dd4bfu,
        "Generative studio with symmetry, automata & fractal art.",
        {
            "Kaleidoscope & mirror brushes",
            "Mandelbrot, plasma & automata",
            "Seeded noise & palette cycling",
            "High-contrast BMP image export"
        },
        {
            "Click: Seed    1-6: Engines",
            "m:Mirror  r:Random  s:BMP"
        }
    },

    /* ======================== Games (8) ======================== */
    {
        "vibebox", "VibeBox", CAT_GAMES, ICON_ARCADE,
        "Retro Arcade Multi", "GAME", 0xfb923cu, 0xf43f5eu,
        "Multi-game arcade cabinet with Snake, Breakout & Invaders.",
        {
            "Multiple built-in arcade games",
            "Crisp 60Hz integer physics loop",
            "Live score, lives & high scores",
            "Instant pause, restart & switch"
        },
        {
            "WASD: Move     Space: Action",
            "1-4:Select game  r:Restart"
        }
    },
    {
        "vibechess", "VibeChess", CAT_GAMES, ICON_CHESS,
        "Chess & AI Engine", "GAME", 0xf59e0bu, 0xe2e8f0u,
        "Full-rules chess studio with AI engine, log & move hints.",
        {
            "Castling, en passant & promote",
            "Alpha-beta AI opponent engine",
            "Move highlight & algebraic log",
            "2-player hotseat or vs CPU"
        },
        {
            "Click/WASD: Select & move",
            "u:Undo  m:Mode  r:New game"
        }
    },
    {
        "vibecards", "VibeCards", CAT_GAMES, ICON_CARDS,
        "Solitaire & Cards", "GAME", 0xef4444u, 0x22c55eu,
        "Klondike Solitaire & tabletop cards with crisp vector art.",
        {
            "Draw-1 / Draw-3 Klondike rules",
            "Smart hint & auto-foundation",
            "Move counter, timer & scoring",
            "Seeded deck shuffle & undo"
        },
        {
            "Click: Select/move cards",
            "d:Draw  h:Hint  n:New deal"
        }
    },
    {
        "vibemines", "VibeMines", CAT_GAMES, ICON_MINE,
        "Classic Minesweeper", "GAME", 0x94a3b8u, 0xef4444u,
        "Tactile Minesweeper with Beginner, Medium & Expert grids.",
        {
            "First-click safe flood reveal",
            "Flag mode, chord open & LEDs",
            "3 board sizes + elapsed timer",
            "Keyboard cursor & mouse support"
        },
        {
            "Click/Space: Reveal  f:Flag",
            "1-3:Difficulty  r:Reset"
        }
    },
    {
        "vibesudoku", "VibeSudoku", CAT_GAMES, ICON_SUDOKU,
        "Logic Sudoku Solver", "GAME", 0x38bdf8u, 0x22c55eu,
        "Sudoku generator, pencil notes & backtracking auto-solver.",
        {
            "Easy, Medium & Hard puzzle gen",
            "Conflict check & pencil notes",
            "Step hint & instant auto-solver",
            "Clean 9x9 grid & mistake tally"
        },
        {
            "Click/WASD: Cell  1-9: Digit",
            "p:Pencil  h:Hint  v:Solve"
        }
    },
    {
        "viberacer", "VibeRacer", CAT_GAMES, ICON_RACER,
        "Outrun Arcade Racer", "GAME", 0xf43f5eu, 0xfacc15u,
        "Pseudo-3D Outrun highway racer with hills, curves & cars.",
        {
            "Scanline road projection engine",
            "Boost turbo, drift & lap timer",
            "Rival cars & roadside scenery",
            "Speedometer HUD & best laps"
        },
        {
            "A/D: Steer     W/S: Gas/Brake",
            "Space:Turbo  r:Restart race"
        }
    },
    {
        "vibecity", "VibeCity", CAT_GAMES, ICON_CITY,
        "Isometric City Sim", "SIM", 0x22c55eu, 0x38bdf8u,
        "Real-time city builder with RCI zoning, roads, power & treasury.",
        {
            "Residential, commercial & power",
            "Budget, tax rate & growth sim",
            "Live population & happiness HUD",
            "Disaster alerts & city snapshot"
        },
        {
            "Click: Zone    1-6: Tools",
            "Space:Pause  +/-:Sim speed"
        }
    },
    {
        "chip8", "CHIP-8 Emu", CAT_GAMES, ICON_CHIP8,
        "CHIP-8 Retro VM", "EMU", 0x4ade80u, 0x14b8a6u,
        "Cycle-accurate CHIP-8 VM with built-in ROMs & debugger.",
        {
            "Full 35-opcode CHIP-8 CPU core",
            "Built-in Pong, Maze & Invaders",
            "Live register, PC & stack view",
            "Single-step & speed controls"
        },
        {
            "1-4/QWER/ASDF: Hex keypad",
            "n:Next ROM  Space:Pause"
        }
    },

    /* ======================== Science & Math (10) ======================== */
    {
        "planetarium", "Planetarium", CAT_SCIENCE, ICON_PLANET,
        "3D Solar Star Atlas", "SIM", 0xf59e0bu, 0x38bdf8u,
        "Real-time 3D solar system explorer with orbits & star map.",
        {
            "Sun, 8 planets, Moon & belt",
            "3D orbit camera & zoom controls",
            "Kepler time warp & planet focus",
            "Live astronomy inspector & BMP"
        },
        {
            "WASD: Orbit    +/-: Zoom",
            "0-8:Bodies  Space:Pause"
        }
    },
    {
        "vibechem", "VibeChem", CAT_SCIENCE, ICON_CHEM,
        "Periodic & Mol Lab", "LAB", 0x34d399u, 0x38bdf8u,
        "118-element periodic table with Bohr shells & molecules.",
        {
            "118-element color-coded table",
            "Atomic shell & electron diagram",
            "Molar mass & molecule presets",
            "Filter metals, gases & halogens"
        },
        {
            "Click/WASD: Select element",
            "m:Molecules  1-4:Filter view"
        }
    },
    {
        "circuitlab", "CircuitLab", CAT_SCIENCE, ICON_CIRCUIT,
        "Digital Logic & PCB", "LAB", 0x22c55eu, 0xfacc15u,
        "Digital logic gate simulator with LEDs, clocks & probes.",
        {
            "AND, OR, XOR, NOT & flip-flops",
            "Live signal propagation & clock",
            "Adder, counter & latch presets",
            "Truth table & waveform probe"
        },
        {
            "Click: Toggle/place gates",
            "1-6:Gates  Space:Step clock"
        }
    },
    {
        "vibeplot", "VibePlot", CAT_SCIENCE, ICON_PLOT,
        "2D Function Grapher", "MATH", 0x38bdf8u, 0xf472b6u,
        "Multi-curve 2D function plotter with zoom & derivatives.",
        {
            "Trig, poly, parametric & polar",
            "Crosshair trace & tangent slope",
            "Grid scale, pan & zoom controls",
            "High-res graph BMP screenshot"
        },
        {
            "WASD: Pan      +/-: Zoom",
            "1-6:Presets  d:Deriv  s:BMP"
        }
    },
    {
        "vibephysics", "VibePhysics", CAT_SCIENCE, ICON_PHYSICS,
        "Rigid-Body Sandbox", "SIM", 0xfb923cu, 0x34d399u,
        "2D rigid-body physics sandbox with springs & collisions.",
        {
            "Elastic spheres & pendulums",
            "Adjustable gravity & bounce",
            "Velocity vectors & energy HUD",
            "Click-to-spawn & lab presets"
        },
        {
            "Click: Spawn   1-5: Scenes",
            "g:Gravity  Space:Pause  r:Clear"
        }
    },
    {
        "vibefractal", "VibeFractal", CAT_SCIENCE, ICON_FRACTAL,
        "Mandelbrot & Julia", "MATH", 0xa855f7u, 0x22d3eeu,
        "Fixed-point Mandelbrot, Julia & Burning Ship explorer.",
        {
            "Mandelbrot, Julia & Ship sets",
            "Smooth multi-stop palettes",
            "Click-to-zoom & bookmark coords",
            "Export crisp 24-bit fractal BMP"
        },
        {
            "Click/+/-: Zoom  WASD: Pan",
            "1-4:Fractal  p:Palette  s:BMP"
        }
    },
    {
        "vibemaze", "VibeMaze", CAT_SCIENCE, ICON_MAZE,
        "Maze Gen & Pathfind", "ALGO", 0x2dd4bfu, 0xfacc15u,
        "Animated maze generator & live BFS, DFS & A* solver.",
        {
            "Backtracker, Prim & Kruskal gen",
            "Live BFS, DFS & A* pathfinder",
            "Step count & distance heatmap",
            "Playable walker & fast reseed"
        },
        {
            "1-4: Algorithm  g:Generate",
            "Space:Solve/Pause  r:Reseed"
        }
    },
    {
        "vibeforge", "VibeForge", CAT_SCIENCE, ICON_FORGE,
        "Cellular Life Lab", "SIM", 0x4ade80u, 0x22d3eeu,
        "Cellular automata lab: Game of Life, Wireworld & sand.",
        {
            "Conway Life, Wireworld & Sand",
            "Glider gun & oscillator stamps",
            "Brush paint & generation stats",
            "Rule toggles & BMP snapshot"
        },
        {
            "Click: Paint   1-4: Rules",
            "Space:Run/Step  c:Clear  s:BMP"
        }
    },
    {
        "vibemind", "VibeMind", CAT_SCIENCE, ICON_MIND,
        "Neural Net Explorer", "AI", 0xc084fcu, 0xf472b6u,
        "Visual MLP neural network trainer with decision maps.",
        {
            "Live 2D decision heatmap view",
            "XOR, circle & spiral datasets",
            "Backprop epoch & loss graph",
            "Live weight inspection & reset"
        },
        {
            "Space: Train   1-4: Datasets",
            "Click:Add pt  r:Reset weights"
        }
    },
    {
        "vibemath", "VibeMath", CAT_SCIENCE, ICON_MATH,
        "Geometry & Calc Lab", "MATH", 0x60a5fau, 0x34d399u,
        "Math workbench for Ulam primes, Fourier waves & matrices.",
        {
            "Ulam prime spiral & sieve view",
            "Fourier epicycle visualizer",
            "2D matrix transform sandbox",
            "Live numeric series diagnostics"
        },
        {
            "1-4: Math labs  +/-: Terms",
            "Space:Animate  r:Reset view"
        }
    },

    /* ======================== 3D & Audio (6) ======================== */
    {
        "vibetracer", "VibeTracer", CAT_3DAUDIO, ICON_TRACER,
        "Software Ray Tracer", "3D", 0xa855f7u, 0x38bdf8u,
        "Integer ray tracer with mirror reflections & soft shadows.",
        {
            "Recursive mirror reflections",
            "Soft shadows & Phong speculars",
            "Orbit camera & multiple scenes",
            "High-quality raytraced BMP save"
        },
        {
            "WASD: Camera   1-4: Scenes",
            "l:Light  b:Bounces  s:BMP"
        }
    },
    {
        "vibe3d", "Vibe3D", CAT_3DAUDIO, ICON_CUBE3D,
        "3D Mesh & Rasterizer", "3D", 0x38bdf8u, 0x818cf8u,
        "Software 3D rasterizer with Z-buffer & Gouraud shading.",
        {
            "Cube, torus, pyramid & sphere",
            "Wireframe, flat & lit scanlines",
            "Z-buffer & backface culling",
            "Live FPS & triangle throughput"
        },
        {
            "WASD: Rotate   1-5: Meshes",
            "m:Shading  Space:Auto-spin"
        }
    },
    {
        "vibepiano", "VibePiano", CAT_3DAUDIO, ICON_PIANO,
        "Poly Synth Keyboard", "WAV", 0xf472b6u, 0xa855f7u,
        "2-octave playable synth piano with chords & WAV export.",
        {
            "24-key clickable & typed piano",
            "Piano, organ, pluck & synth",
            "Live harmonic spectrum scope",
            "Record & export melody to WAV"
        },
        {
            "ZSXDCVGBHNJM / Click: Play",
            "1-4:Voices  r:Record  s:WAV"
        }
    },
    {
        "vibesfx", "VibeSFX", CAT_3DAUDIO, ICON_SFX,
        "Retro Chiptune SFX", "WAV", 0xfacc15u, 0xf97316u,
        "Retro chiptune SFX synth (laser, coin, jump) to WAV.",
        {
            "One-click Pickup, Laser & Hit",
            "Pitch slide, duty & vibrato",
            "Live ADSR waveform visualizer",
            "Export game-ready PCM WAV"
        },
        {
            "1-6: Presets   Click: Sliders",
            "r:Mutate  Space:Preview s:WAV"
        }
    },
    {
        "vibetracker", "VibeTracker", CAT_3DAUDIO, ICON_TRACKER,
        "4-Ch Music Tracker", "WAV", 0x22d3eeu, 0xa855f7u,
        "4-channel chiptune pattern tracker with WAV song render.",
        {
            "Pulse, triangle, saw & noise ch",
            "64-row pattern grid & VU bars",
            "Built-in demo chiptune songs",
            "Mixdown & export full PCM WAV"
        },
        {
            "WASD: Pattern  Space: Play",
            "1-4:Mute ch  +/-:BPM  s:WAV"
        }
    },
    {
        "vibedemo", "VibeDemo", CAT_3DAUDIO, ICON_DEMO,
        "Demoscene FX Suite", "FX", 0xec4899u, 0x38bdf8u,
        "Old-school demoscene FX: plasma, tunnel, fire & starfield.",
        {
            "Doom fire, metaballs & stars",
            "Polar tunnel & copper bars",
            "Auto-tour demo mode & FPS HUD",
            "Zero-float pure integer math"
        },
        {
            "1-6: Effects   Space: Auto",
            "p:Palette  s:Snap BMP"
        }
    },

    /* ======================== Dev & Utils (6) ======================== */
    {
        "hexstudio", "HexStudio", CAT_DEVUTILS, ICON_HEX,
        "Visual Hex Inspector", "DEV", 0x60a5fau, 0x22d3eeu,
        "Binary hex/ASCII viewer with ELF64 headers & byte map.",
        {
            "Side-by-side hex & ASCII panes",
            "ELF64 magic, section & entropy",
            "Byte frequency histogram view",
            "Page jump, search & inspector"
        },
        {
            "W/S or [/]: Scroll bytes",
            "1-3:Sample file  g:Offset"
        }
    },
    {
        "vibecrypto", "VibeCrypto", CAT_DEVUTILS, ICON_CRYPTO,
        "Cipher & Hash Lab", "SEC", 0x34d399u, 0x60a5fau,
        "Visual crypto lab: SHA-256, CRC32, XOR & Caesar ciphers.",
        {
            "Live SHA-256 & CRC32 avalanche",
            "XOR stream & Vigenere cipher",
            "Entropy gauge & bit-diff grid",
            "Interactive test vectors & copy"
        },
        {
            "1-5: Ciphers   Click: Toggle",
            "r:Random key  t:Test vectors"
        }
    },
    {
        "vibefont", "VibeFont", CAT_DEVUTILS, ICON_FONT,
        "Pixel Font Designer", "DEV", 0xf59e0bu, 0x38bdf8u,
        "Bitmap pixel font editor with 8x8 grid & C header export.",
        {
            "Click pixel grid to edit glyphs",
            "Flip, invert, shift & clear ops",
            "Live sample text preview strip",
            "Export C byte array & BMP sheet"
        },
        {
            "Click: Toggle px  [/]: Glyph",
            "i:Invert  c:Clear  s:Export"
        }
    },
    {
        "vibetype", "VibeType", CAT_DEVUTILS, ICON_TYPE,
        "Speed Typing Tutor", "UTIL", 0x22c55eu, 0xf59e0bu,
        "Visual typing tutor with WPM gauge, accuracy & heatmap.",
        {
            "Live WPM, accuracy & streak HUD",
            "On-screen highlighted keyboard",
            "Code, prose & systems passages",
            "Session summary & best score"
        },
        {
            "Type: Match prompt text",
            "Tab:New quote  1-3:Track"
        }
    },
    {
        "vibeworld", "VibeWorld", CAT_DEVUTILS, ICON_WORLD,
        "World Clock & Atlas", "UTIL", 0x38bdf8u, 0x34d399u,
        "Graphical world map with day/night curve & city clocks.",
        {
            "Vector world map & solar curve",
            "UTC + 8 major world time zones",
            "City pins, lat/lon & distance",
            "Live uptime & timezone offset"
        },
        {
            "Click/1-8: Select city",
            "+/-:Shift UTC  g:Grid toggle"
        }
    },
    {
        "vibebench", "VibeBench", CAT_DEVUTILS, ICON_BENCH,
        "GFX & CPU Benchmark", "BENCH", 0xef4444u, 0xfacc15u,
        "x86-64 CPU, memory & 640x360 framebuffer benchmark suite.",
        {
            "Integer ALU, CRC32 & primes",
            "Rect fill, blend & blit MPix/s",
            "Live bar charts & score index",
            "Export benchmark report BMP"
        },
        {
            "Space/Click: Run all tests",
            "1-4:Single bench  s:Save BMP"
        }
    }
};

/* =========================================================================
 * Geometry Constants (640 x 360)
 * ========================================================================= */

#define HEADER_H        26
#define TABS_Y          26
#define TABS_H          24
#define WORK_Y          50
#define STATUS_Y        342

#define DRAWER_X        428
#define DRAWER_W        (AG_W - DRAWER_X) /* 212 */

#define CARD_X0         6
#define CARD_Y0         55
#define CARD_W          135
#define CARD_H          82
#define CARD_GX         5
#define CARD_GY         5

#define SCAN_BTN_X      574
#define SCAN_BTN_Y      4
#define SCAN_BTN_W      60
#define SCAN_BTN_H      18

#define PREV_BTN_X      6
#define PREV_BTN_Y      318
#define PREV_BTN_W      54
#define PREV_BTN_H      20

#define PAGE_PILL_X0    65
#define PAGE_PILL_Y     318
#define PAGE_PILL_W     18
#define PAGE_PILL_H     20
#define PAGE_PILL_G     3

#define NEXT_BTN_X      368
#define NEXT_BTN_Y      318
#define NEXT_BTN_W      54
#define NEXT_BTN_H      20

#define LAUNCH_BTN_X    434
#define LAUNCH_BTN_Y    284
#define LAUNCH_BTN_W    200
#define LAUNCH_BTN_H    30

/* =========================================================================
 * Runtime State
 * ========================================================================= */

static unsigned char g_installed[APP_COUNT];
static unsigned long g_bin_size[APP_COUNT];
static int g_installed_total = 0;

static int g_cat = CAT_ALL;
static int g_filtered[APP_COUNT];
static int g_filtered_count = 0;
static int g_sel_pos = 0;

static char g_toast[96];
static long g_toast_until = 0;
static unsigned g_anim_tick = 0;

/* =========================================================================
 * Pure-Integer String & Formatting Helpers
 * ========================================================================= */

static void str_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int i = 0;
    while (i < cap - 1 && dst[i]) ++i;
    int j = 0;
    while (i < cap - 1 && src[j]) dst[i++] = src[j++];
    dst[i] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_cat(dst, cap, num);
}

static void format_size_short(char *out, int cap, unsigned long bytes) {
    out[0] = 0;
    if (bytes < 1024ul) {
        str_cat_int(out, cap, (long)bytes);
        str_cat(out, cap, "B");
    } else if (bytes < 1024ul * 1024ul) {
        unsigned long kb = bytes / 1024ul;
        unsigned long tenth = ((bytes % 1024ul) * 10ul) / 1024ul;
        str_cat_int(out, cap, (long)kb);
        if (kb < 100ul) {
            str_cat(out, cap, ".");
            str_cat_int(out, cap, (long)tenth);
        }
        str_cat(out, cap, "K");
    } else {
        unsigned long mb = bytes / (1024ul * 1024ul);
        unsigned long tenth = ((bytes % (1024ul * 1024ul)) * 10ul) / (1024ul * 1024ul);
        str_cat_int(out, cap, (long)mb);
        str_cat(out, cap, ".");
        str_cat_int(out, cap, (long)tenth);
        str_cat(out, cap, "M");
    }
}

static void format_bytes_commas(char *out, int cap, unsigned long bytes) {
    char raw[24];
    ag_int_str(raw, (long)bytes);
    int len = ag_slen(raw);
    int pos = 0;
    for (int i = 0; i < len && pos < cap - 1; ++i) {
        if (i > 0 && ((len - i) % 3) == 0 && pos < cap - 1) {
            out[pos++] = ',';
        }
        if (pos < cap - 1) out[pos++] = raw[i];
    }
    out[pos] = 0;
}

static void build_bin_path(char *out, int cap, const char *cmd) {
    ag_scpy(out, "/bin/", cap);
    str_cat(out, cap, cmd);
}

static void scan_installed(void) {
    char path[64];
    int total = 0;
    for (int i = 0; i < APP_COUNT; ++i) {
        build_bin_path(path, (int)sizeof(path), APPS[i].cmd);
        long sz = vibe_file_size(path);
        if (sz > 0) {
            g_installed[i] = 1;
            g_bin_size[i] = (unsigned long)sz;
            ++total;
        } else {
            g_installed[i] = 0;
            g_bin_size[i] = 0;
        }
    }
    g_installed_total = total;
}

static int find_app_by_name(const char *name) {
    if (!name || !name[0]) return -1;
    for (int i = 0; i < APP_COUNT; ++i) {
        if (vu_stricmp(APPS[i].cmd, name) == 0 ||
            vu_stricmp(APPS[i].title, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void rebuild_filter(int keep_app_idx) {
    g_filtered_count = 0;
    for (int i = 0; i < APP_COUNT; ++i) {
        if (g_cat == CAT_ALL || APPS[i].category == g_cat) {
            g_filtered[g_filtered_count++] = i;
        }
    }
    int new_pos = 0;
    if (keep_app_idx >= 0) {
        for (int i = 0; i < g_filtered_count; ++i) {
            if (g_filtered[i] == keep_app_idx) {
                new_pos = i;
                break;
            }
        }
    }
    if (g_filtered_count == 0) g_sel_pos = 0;
    else g_sel_pos = ag_clamp(new_pos, 0, g_filtered_count - 1);
}

static int current_app_index(void) {
    if (g_filtered_count <= 0) return 0;
    return g_filtered[ag_clamp(g_sel_pos, 0, g_filtered_count - 1)];
}

static int total_pages(void) {
    if (g_filtered_count <= 0) return 1;
    return (g_filtered_count + CARDS_PER_PAGE - 1) / CARDS_PER_PAGE;
}

static int current_page(void) {
    return g_sel_pos / CARDS_PER_PAGE;
}

static void print_padded(const char *s, int width) {
    int len = ag_slen(s);
    vibe_print(s);
    for (int i = len; i < width; ++i) vu_putc(' ');
}

static void print_launch_cmd(int app_idx) {
    const struct AppEntry *app = &APPS[app_idx];
    char bin_path[64];
    build_bin_path(bin_path, (int)sizeof(bin_path), app->cmd);

    vibe_print("\n====================================================================\n");
    vibe_print("  VibeHub -> ");
    vibe_print(app->title);
    vibe_print("  [");
    vibe_print(CATEGORIES[app->category].name);
    vibe_print("]\n");
    vibe_print("====================================================================\n");
    vibe_print("  Summary : ");
    vibe_print(app->summary);
    vibe_print("\n  Binary  : ");
    vibe_print(bin_path);
    if (g_installed[app_idx]) {
        vibe_print(" [INSTALLED, ");
        vibe_print_uint(g_bin_size[app_idx]);
        vibe_print(" bytes]\n");
    } else {
        vibe_print(" [not installed in /bin]\n");
    }
    vibe_print("  Launch  : $ ");
    vibe_print(app->cmd);
    vibe_print("\n");
    vibe_print("            (Type '");
    vibe_print(app->cmd);
    vibe_print("' in Terminal to run now.)\n");
    vibe_print("====================================================================\n");
}

/* =========================================================================
 * UI Drawing Primitives
 * ========================================================================= */

static void draw_chamfer_box(int x, int y, int w, int h, unsigned bg,
                             unsigned border, unsigned outer) {
    ag_panel(x, y, w, h, bg, border);
    if (w >= 4 && h >= 4) {
        ag_px(x, y, outer);
        ag_px(x + w - 1, y, outer);
        ag_px(x, y + h - 1, outer);
        ag_px(x + w - 1, y + h - 1, outer);
        ag_px(x + 1, y + 1, border);
        ag_px(x + w - 2, y + 1, border);
        ag_px(x + 1, y + h - 2, border);
        ag_px(x + w - 2, y + h - 2, border);
    }
}

static void draw_bold_text(int x, int y, const char *s, unsigned rgb) {
    ag_text(x, y + 1, s, 0x060a12u);
    ag_text(x, y, s, rgb);
}

static void draw_bold_text_clip(int x, int y, int max_w, const char *s, unsigned rgb) {
    ag_text_clip(x, y + 1, max_w, s, 0x060a12u);
    ag_text_clip(x, y, max_w, s, rgb);
}

static void draw_wrapped_text(int x, int y, int max_w, int max_lines, int line_h,
                              const char *s, unsigned rgb) {
    if (!s || max_w < 6 || max_lines <= 0) return;
    int max_chars = max_w / 6;
    if (max_chars < 1) return;
    const char *p = s;
    for (int line = 0; line < max_lines && *p; ++line) {
        while (*p == ' ') ++p;
        if (!*p) break;
        int len = 0;
        int last_space = -1;
        while (p[len] && len < max_chars) {
            if (p[len] == ' ') last_space = len;
            ++len;
        }
        int take = len;
        if (p[len] && last_space > 0 && p[len] != ' ') {
            take = last_space;
        }
        for (int i = 0; i < take; ++i) {
            ag_char(x + i * 6, y + line * line_h, p[i], rgb, 1);
        }
        p += take;
    }
}

static int draw_badge_pill(int x, int y, const char *text, unsigned accent, unsigned outer) {
    int tw = ag_slen(text) * 6;
    int w = tw + 8;
    int h = 11;
    unsigned bg = ag_blend(0x0d1320u, accent, 52);
    unsigned bd = ag_blend(AG_BORDER, accent, 145);
    draw_chamfer_box(x, y, w, h, bg, bd, outer);
    ag_text(x + 4, y + 2, text, ag_blend(accent, 0xffffffu, 115));
    return w;
}

static void draw_section_header(int x, int y, int w, const char *title, unsigned accent) {
    ag_text(x, y, title, accent);
    int lw = ag_slen(title) * 6 + 5;
    if (lw < w) {
        ag_rect(x + lw, y + 3, w - lw, 1, ag_blend(AG_BORDER, accent, 70));
    }
}

/* =========================================================================
 * Bespoke Procedural Icons (scalable 30x30 cards & 42x42 hero banner)
 * Normalized 0..32 integer coordinate mapping for razor-sharp pixel art.
 * ========================================================================= */

static inline int isx(int x, int sz, int u) { return x + (u * sz) / 32; }
static inline int isy(int y, int sz, int v) { return y + (v * sz) / 32; }
static inline int isr(int sz, int d) {
    int r = (d * sz) / 32;
    return r < 1 ? 1 : r;
}

static void draw_app_icon(int kind, int ix, int iy, int sz,
                          unsigned c1, unsigned c2, unsigned outer) {
    unsigned top_c = ag_blend(0x131b2cu, c1, 48);
    unsigned bot_c = ag_blend(0x0c111du, c2, 34);
    unsigned bd = ag_blend(AG_BORDER2, c1, 130);

    ag_grad_v(ix + 1, iy + 1, sz - 2, sz - 2, top_c, bot_c);
    ag_frame(ix, iy, sz, sz, bd);
    ag_rect_a(ix + 2, iy + 1, sz - 4, 1, 0xffffffu, 65);
    ag_px(ix, iy, outer);
    ag_px(ix + sz - 1, iy, outer);
    ag_px(ix, iy + sz - 1, outer);
    ag_px(ix + sz - 1, iy + sz - 1, outer);

    switch (kind) {
    case ICON_SUITE: {
        int s = isr(sz, 9);
        ag_rect(isx(ix, sz, 6),  isy(iy, sz, 6),  s, s, 0x38bdf8u);
        ag_rect(isx(ix, sz, 17), isy(iy, sz, 6),  s, s, 0xf472b6u);
        ag_rect(isx(ix, sz, 6),  isy(iy, sz, 17), s, s, 0x34d399u);
        ag_rect(isx(ix, sz, 17), isy(iy, sz, 17), s, s, 0xa855f7u);
        ag_frame(isx(ix, sz, 5), isy(iy, sz, 5), isr(sz, 22), isr(sz, 22), 0xe2e8f0u);
        break;
    }
    case ICON_BRUSH: {
        ag_fill_circle(isx(ix, sz, 15), isy(iy, sz, 18), isr(sz, 9), 0xdeb887u);
        ag_fill_circle(isx(ix, sz, 19), isy(iy, sz, 21), isr(sz, 3), bot_c);
        ag_fill_circle(isx(ix, sz, 11), isy(iy, sz, 15), isr(sz, 2), 0xf43f5eu);
        ag_fill_circle(isx(ix, sz, 15), isy(iy, sz, 12), isr(sz, 2), 0xfacc15u);
        ag_fill_circle(isx(ix, sz, 20), isy(iy, sz, 14), isr(sz, 2), 0x38bdf8u);
        ag_thick_line(isx(ix, sz, 13), isy(iy, sz, 23),
                      isx(ix, sz, 26), isy(iy, sz, 6), isr(sz, 1), 0xf8fafcu);
        ag_fill_circle(isx(ix, sz, 26), isy(iy, sz, 6), isr(sz, 2), 0x38bdf8u);
        break;
    }
    case ICON_CAMERA: {
        ag_panel(isx(ix, sz, 4), isy(iy, sz, 9), isr(sz, 24), isr(sz, 16), 0x1e293bu, c1);
        ag_rect(isx(ix, sz, 9), isy(iy, sz, 6), isr(sz, 8), isr(sz, 3), c1);
        ag_fill_circle(isx(ix, sz, 16), isy(iy, sz, 17), isr(sz, 6), 0x0f172au);
        ag_circle(isx(ix, sz, 16), isy(iy, sz, 17), isr(sz, 6), c2);
        ag_fill_circle(isx(ix, sz, 16), isy(iy, sz, 17), isr(sz, 3), c2);
        ag_px(isx(ix, sz, 14), isy(iy, sz, 15), 0xffffffu);
        break;
    }
    case ICON_BEZIER: {
        int x0 = isx(ix, sz, 6), y0 = isy(iy, sz, 24);
        int x1 = isx(ix, sz, 26), y1 = isy(iy, sz, 8);
        int cx0 = isx(ix, sz, 7), cy0 = isy(iy, sz, 8);
        int cx1 = isx(ix, sz, 25), cy1 = isy(iy, sz, 24);
        ag_line(x0, y0, cx0, cy0, 0x64748bu);
        ag_line(x1, y1, cx1, cy1, 0x64748bu);
        int px = x0, py = y0;
        for (int t = 1; t <= 12; ++t) {
            int u = 12 - t;
            int nx = (u*u*u*x0 + 3*u*u*t*cx0 + 3*u*t*t*cx1 + t*t*t*x1) / 1728;
            int ny = (u*u*u*y0 + 3*u*u*t*cy0 + 3*u*t*t*cy1 + t*t*t*y1) / 1728;
            ag_line(px, py, nx, ny, c1);
            px = nx; py = ny;
        }
        ag_rect(x0 - 2, y0 - 2, 4, 4, 0xffffffu);
        ag_rect(x1 - 2, y1 - 2, 4, 4, 0xffffffu);
        ag_fill_circle(cx0, cy0, isr(sz, 2), c2);
        ag_fill_circle(cx1, cy1, isr(sz, 2), c2);
        break;
    }
    case ICON_GRID: {
        int x0 = isx(ix, sz, 4), y0 = isy(iy, sz, 5);
        int gw = isr(sz, 24), gh = isr(sz, 22);
        ag_panel(x0, y0, gw, gh, 0x0f1c18u, c1);
        ag_rect(x0 + 1, y0 + 1, gw - 2, isr(sz, 4), c1);
        for (int k = 1; k <= 2; ++k)
            ag_line(x0 + (gw * k) / 3, y0 + 1, x0 + (gw * k) / 3, y0 + gh - 2, 0x1e3a2fu);
        for (int k = 1; k <= 3; ++k)
            ag_line(x0 + 1, y0 + (gh * k) / 4, x0 + gw - 2, y0 + (gh * k) / 4, 0x1e3a2fu);
        int by = y0 + gh - 2;
        ag_rect(isx(ix, sz, 15), by - isr(sz, 5), isr(sz, 3), isr(sz, 5), 0x4ade80u);
        ag_rect(isx(ix, sz, 19), by - isr(sz, 8), isr(sz, 3), isr(sz, 8), c2);
        ag_rect(isx(ix, sz, 23), by - isr(sz, 11), isr(sz, 3), isr(sz, 11), 0x86efacu);
        break;
    }
    case ICON_DOC: {
        int x0 = isx(ix, sz, 7), y0 = isy(iy, sz, 4);
        int pw = isr(sz, 18), ph = isr(sz, 24);
        ag_panel(x0, y0, pw, ph, 0xf1f5f9u, 0x94a3b8u);
        ag_rect(x0 + 2, y0 + 2, pw - 4, isr(sz, 4), c1);
        for (int r = 0; r < 4; ++r) {
            int rw = (r == 3) ? isr(sz, 8) : isr(sz, 13);
            ag_rect(x0 + 2, y0 + isr(sz, 9 + r * 4), rw, isr(sz, 2), 0x475569u);
        }
        break;
    }
    case ICON_SLIDE: {
        int x0 = isx(ix, sz, 4), y0 = isy(iy, sz, 6);
        int sw = isr(sz, 24), sh = isr(sz, 16);
        ag_line(isx(ix, sz, 16), y0 + sh, isx(ix, sz, 10), isy(iy, sz, 27), 0x94a3b8u);
        ag_line(isx(ix, sz, 16), y0 + sh, isx(ix, sz, 22), isy(iy, sz, 27), 0x94a3b8u);
        ag_panel(x0, y0, sw, sh, 0x1c2333u, c1);
        ag_rect(x0 + 2, y0 + 2, sw - 4, isr(sz, 3), c1);
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 13), isr(sz, 7), isr(sz, 2), 0xe2e8f0u);
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 17), isr(sz, 5), isr(sz, 2), 0x94a3b8u);
        ag_fill_circle(isx(ix, sz, 22), isy(iy, sz, 16), isr(sz, 4), c2);
        ag_tri(isx(ix, sz, 22), isy(iy, sz, 16),
               isx(ix, sz, 22), isy(iy, sz, 12),
               isx(ix, sz, 26), isy(iy, sz, 16), 0xfde047u);
        break;
    }
    case ICON_WAVE: {
        int x0 = isx(ix, sz, 4), y0 = isy(iy, sz, 5);
        int ow = isr(sz, 24), oh = isr(sz, 22);
        ag_panel(x0, y0, ow, oh, 0x090d18u, c1);
        static const int eq[5] = { 6, 12, 9, 14, 7 };
        for (int b = 0; b < 5; ++b) {
            int bx = x0 + 2 + (b * (ow - 4)) / 5;
            int bh = isr(sz, eq[b]);
            ag_rect(bx, y0 + oh - 2 - bh, ag_max(2, (ow - 8) / 5), bh, ag_blend(c1, 0x1e1b4bu, 120));
        }
        int my = y0 + oh / 2, amp = ag_max(2, oh / 3);
        int px0 = x0 + 2, py0 = my;
        for (int s = 1; s <= ow - 4; ++s) {
            int ang = (s * 360) / ag_max(ow - 4, 1);
            int ny = my - (ag_sin256(ang) * amp) / 256;
            ag_line(px0, py0, x0 + 2 + s, ny, c2);
            px0 = x0 + 2 + s; py0 = ny;
        }
        break;
    }
    case ICON_CAD: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        int rx = isr(sz, 10), ry = isr(sz, 5), hz = isr(sz, 8);
        ag_line(cx, cy - hz - ry, cx + rx, cy - hz, c1);
        ag_line(cx + rx, cy - hz, cx, cy - hz + ry, c1);
        ag_line(cx, cy - hz + ry, cx - rx, cy - hz, c1);
        ag_line(cx - rx, cy - hz, cx, cy - hz - ry, c1);
        ag_line(cx - rx, cy - hz, cx - rx, cy + hz - ry, c1);
        ag_line(cx + rx, cy - hz, cx + rx, cy + hz - ry, c1);
        ag_line(cx, cy - hz + ry, cx, cy + hz, 0xffffffu);
        ag_line(cx - rx, cy + hz - ry, cx, cy + hz, c2);
        ag_line(cx + rx, cy + hz - ry, cx, cy + hz, c2);
        break;
    }
    case ICON_SOLID: {
        ag_panel(isx(ix, sz, 6), isy(iy, sz, 11), isr(sz, 14), isr(sz, 14),
                 ag_blend(0x0f172au, c1, 140), c1);
        ag_fill_circle(isx(ix, sz, 20), isy(iy, sz, 13), isr(sz, 7), c2);
        ag_fill_circle(isx(ix, sz, 18), isy(iy, sz, 10), isr(sz, 2), 0xfef3c7u);
        ag_circle(isx(ix, sz, 20), isy(iy, sz, 13), isr(sz, 7), 0xffffffu);
        break;
    }
    case ICON_ANIM: {
        ag_panel(isx(ix, sz, 4), isy(iy, sz, 6), isr(sz, 24), isr(sz, 20), 0x121827u, c1);
        for (int s = 6; s <= 24; s += 5) {
            ag_rect(isx(ix, sz, s), isy(iy, sz, 7), isr(sz, 2), isr(sz, 2), 0x64748bu);
            ag_rect(isx(ix, sz, s), isy(iy, sz, 23), isr(sz, 2), isr(sz, 2), 0x64748bu);
        }
        ag_fill_circle(isx(ix, sz, 10), isy(iy, sz, 18), isr(sz, 3), ag_blend(bot_c, c1, 90));
        ag_fill_circle(isx(ix, sz, 16), isy(iy, sz, 15), isr(sz, 3), c1);
        ag_fill_circle(isx(ix, sz, 22), isy(iy, sz, 13), isr(sz, 3), c2);
        break;
    }
    case ICON_UI: {
        ag_panel(isx(ix, sz, 4), isy(iy, sz, 5), isr(sz, 24), isr(sz, 22), 0x0f172au, c1);
        ag_rect(isx(ix, sz, 6), isy(iy, sz, 7), isr(sz, 20), isr(sz, 4), c1);
        ag_panel(isx(ix, sz, 6), isy(iy, sz, 13), isr(sz, 8), isr(sz, 11), 0x1e293bu, c2);
        ag_rect(isx(ix, sz, 16), isy(iy, sz, 13), isr(sz, 10), isr(sz, 4), c2);
        ag_rect(isx(ix, sz, 16), isy(iy, sz, 19), isr(sz, 10), isr(sz, 5), 0x334155u);
        break;
    }
    case ICON_POSTER: {
        ag_panel(isx(ix, sz, 6), isy(iy, sz, 4), isr(sz, 20), isr(sz, 24), 0x1a1f32u, c1);
        ag_tri(isx(ix, sz, 8), isy(iy, sz, 21),
               isx(ix, sz, 16), isy(iy, sz, 8),
               isx(ix, sz, 24), isy(iy, sz, 21), c1);
        ag_fill_circle(isx(ix, sz, 20), isy(iy, sz, 11), isr(sz, 3), c2);
        ag_rect(isx(ix, sz, 8), isy(iy, sz, 23), isr(sz, 16), isr(sz, 3), 0xf8fafcu);
        break;
    }
    case ICON_SPARK: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        int r1 = isr(sz, 11), r2 = isr(sz, 7);
        ag_line(cx - r1, cy, cx + r1, cy, c1);
        ag_line(cx, cy - r1, cx, cy + r1, c1);
        ag_line(cx - r2, cy - r2, cx + r2, cy + r2, c2);
        ag_line(cx - r2, cy + r2, cx + r2, cy - r2, c2);
        ag_fill_circle(cx, cy, isr(sz, 4), 0xffffffu);
        ag_circle(cx, cy, isr(sz, 8), c1);
        break;
    }
    case ICON_LIGHT: {
        ag_tri(isx(ix, sz, 8), isy(iy, sz, 6),
               isx(ix, sz, 25), isy(iy, sz, 17),
               isx(ix, sz, 11), isy(iy, sz, 26), ag_blend(bot_c, c1, 95));
        ag_fill_circle(isx(ix, sz, 9), isy(iy, sz, 7), isr(sz, 3), 0xffffffu);
        ag_fill_circle(isx(ix, sz, 19), isy(iy, sz, 19), isr(sz, 6), c2);
        ag_fill_circle(isx(ix, sz, 17), isy(iy, sz, 17), isr(sz, 2), c1);
        break;
    }
    case ICON_TILE: {
        int x0 = isx(ix, sz, 5), y0 = isy(iy, sz, 5);
        int s = isr(sz, 22);
        int half = s / 2;
        ag_rect(x0, y0, half, half, c1);
        ag_rect(x0 + half, y0, s - half, half, ag_blend(0x0f172au, c2, 120));
        ag_rect(x0, y0 + half, half, s - half, ag_blend(0x0f172au, c2, 120));
        ag_rect(x0 + half, y0 + half, s - half, s - half, c1);
        ag_frame(x0, y0, s, s, 0xe2e8f0u);
        break;
    }
    case ICON_ORB: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16), r = isr(sz, 10);
        ag_fill_circle(cx, cy, r, ag_blend(0x111827u, c2, 140));
        ag_fill_circle(cx - isr(sz, 1), cy - isr(sz, 1), isr(sz, 8), c1);
        ag_fill_circle(cx - isr(sz, 3), cy - isr(sz, 4), isr(sz, 3), 0xffffffu);
        ag_circle(cx, cy, r, 0xf8fafcu);
        break;
    }
    case ICON_FILM: {
        int x0 = isx(ix, sz, 5), y0 = isy(iy, sz, 5);
        int fw = isr(sz, 22), ch = isr(sz, 5);
        ag_panel(x0, y0, fw, ch, 0x1e1b2eu, c1);
        for (int s = 2; s < fw - 2; s += 5)
            ag_line(x0 + s, y0 + ch - 2, x0 + s + 2, y0 + 1, 0xffffffu);
        ag_panel(x0, y0 + ch + 1, fw, isr(sz, 16), 0x0c192eu, c2);
        ag_tri(isx(ix, sz, 13), y0 + ch + isr(sz, 4),
               isx(ix, sz, 13), y0 + ch + isr(sz, 12),
               isx(ix, sz, 21), y0 + ch + isr(sz, 8), 0xffffffu);
        break;
    }
    case ICON_PDF: {
        int x0 = isx(ix, sz, 7), y0 = isy(iy, sz, 4);
        int pw = isr(sz, 18), ph = isr(sz, 24);
        ag_panel(x0, y0, pw, ph, 0xf1f5f9u, 0x94a3b8u);
        int bx = isx(ix, sz, 4), by = isy(iy, sz, 11);
        int bw = isr(sz, 24), bh = isr(sz, 9);
        ag_panel(bx, by, bw, bh, 0xdc2626u, 0xfca5a5u);
        if (bw >= 20 && bh >= 9) ag_text(bx + (bw - 17) / 2, by + (bh - 7) / 2, "PDF", 0xffffffu);
        else ag_rect(bx + 3, by + bh / 2, bw - 6, 2, 0xffffffu);
        break;
    }
    case ICON_GENART: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        for (int a = 0; a < 360; a += 45) {
            int dx = (ag_cos256(a) * isr(sz, 11)) / 256;
            int dy = (ag_sin256(a) * isr(sz, 11)) / 256;
            ag_line(cx, cy, cx + dx, cy + dy, (a % 90 == 0) ? c1 : c2);
            ag_fill_circle(cx + dx, cy + dy, isr(sz, 2), (a % 90 == 0) ? c2 : c1);
        }
        ag_fill_circle(cx, cy, isr(sz, 3), 0xffffffu);
        break;
    }
    case ICON_ARCADE: {
        ag_panel(isx(ix, sz, 4), isy(iy, sz, 9), isr(sz, 24), isr(sz, 15), 0x1e2538u, c1);
        /* D-pad */
        ag_rect(isx(ix, sz, 9), isy(iy, sz, 13), isr(sz, 3), isr(sz, 8), 0xe2e8f0u);
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 15), isr(sz, 7), isr(sz, 3), 0xe2e8f0u);
        /* Action buttons */
        ag_fill_circle(isx(ix, sz, 20), isy(iy, sz, 18), isr(sz, 2), c2);
        ag_fill_circle(isx(ix, sz, 24), isy(iy, sz, 14), isr(sz, 2), 0xfacc15u);
        break;
    }
    case ICON_CHESS: {
        int x0 = isx(ix, sz, 5), y0 = isy(iy, sz, 5), s = isr(sz, 22);
        int cell = ag_max(2, s / 4);
        for (int r = 0; r < 4; ++r) {
            for (int c = 0; c < 4; ++c) {
                unsigned col = ((r + c) & 1) ? 0x334155u : 0x94a3b8u;
                ag_rect(x0 + c * cell, y0 + r * cell, cell, cell, col);
            }
        }
        /* Golden crown silhouette */
        ag_rect(isx(ix, sz, 10), isy(iy, sz, 20), isr(sz, 12), isr(sz, 4), c1);
        ag_tri(isx(ix, sz, 10), isy(iy, sz, 20), isx(ix, sz, 11), isy(iy, sz, 11), isx(ix, sz, 15), isy(iy, sz, 20), c1);
        ag_tri(isx(ix, sz, 13), isy(iy, sz, 20), isx(ix, sz, 16), isy(iy, sz, 9),  isx(ix, sz, 19), isy(iy, sz, 20), 0xfef08au);
        ag_tri(isx(ix, sz, 17), isy(iy, sz, 20), isx(ix, sz, 21), isy(iy, sz, 11), isx(ix, sz, 22), isy(iy, sz, 20), c1);
        break;
    }
    case ICON_CARDS: {
        ag_panel(isx(ix, sz, 6), isy(iy, sz, 5), isr(sz, 14), isr(sz, 19), 0xe2e8f0u, 0x94a3b8u);
        ag_panel(isx(ix, sz, 12), isy(iy, sz, 8), isr(sz, 14), isr(sz, 19), 0xffffffu, c1);
        /* Diamond suit */
        int cx = isx(ix, sz, 19), cy = isy(iy, sz, 17);
        int d = isr(sz, 4);
        ag_tri(cx, cy - d, cx - d, cy, cx + d, cy, c1);
        ag_tri(cx, cy + d, cx - d, cy, cx + d, cy, c1);
        break;
    }
    case ICON_MINE: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 17), r = isr(sz, 7);
        ag_line(cx - isr(sz, 10), cy, cx + isr(sz, 10), cy, 0xcbd5e1u);
        ag_line(cx, cy - isr(sz, 10), cx, cy + isr(sz, 10), 0xcbd5e1u);
        ag_line(cx - r, cy - r, cx + r, cy + r, 0xcbd5e1u);
        ag_line(cx - r, cy + r, cx + r, cy - r, 0xcbd5e1u);
        ag_fill_circle(cx, cy, r, 0x1e293bu);
        ag_circle(cx, cy, r, 0xe2e8f0u);
        ag_fill_circle(cx - isr(sz, 2), cy - isr(sz, 2), isr(sz, 2), c2);
        break;
    }
    case ICON_SUDOKU: {
        int x0 = isx(ix, sz, 5), y0 = isy(iy, sz, 5), s = isr(sz, 22);
        ag_panel(x0, y0, s, s, 0x0f172au, c1);
        ag_rect(x0 + s / 3, y0 + 1, 1, s - 2, c1);
        ag_rect(x0 + (2 * s) / 3, y0 + 1, 1, s - 2, c1);
        ag_rect(x0 + 1, y0 + s / 3, s - 2, 1, c1);
        ag_rect(x0 + 1, y0 + (2 * s) / 3, s - 2, 1, c1);
        ag_rect(x0 + 3, y0 + 3, s / 3 - 4, s / 3 - 4, c2);
        ag_rect(x0 + s / 3 + 2, y0 + s / 3 + 2, s / 3 - 3, s / 3 - 3, c1);
        ag_rect(x0 + (2 * s) / 3 + 2, y0 + (2 * s) / 3 + 2, s / 3 - 4, s / 3 - 4, 0xfacc15u);
        break;
    }
    case ICON_RACER: {
        /* Highway trapezoid + sleek car */
        ag_tri(isx(ix, sz, 4), isy(iy, sz, 27), isx(ix, sz, 14), isy(iy, sz, 7), isx(ix, sz, 28), isy(iy, sz, 27), 0x1e293bu);
        ag_tri(isx(ix, sz, 14), isy(iy, sz, 7), isx(ix, sz, 18), isy(iy, sz, 7), isx(ix, sz, 28), isy(iy, sz, 27), 0x1e293bu);
        ag_line(isx(ix, sz, 4), isy(iy, sz, 27), isx(ix, sz, 14), isy(iy, sz, 7), c1);
        ag_line(isx(ix, sz, 28), isy(iy, sz, 27), isx(ix, sz, 18), isy(iy, sz, 7), c1);
        ag_rect(isx(ix, sz, 15), isy(iy, sz, 10), isr(sz, 2), isr(sz, 4), c2);
        ag_panel(isx(ix, sz, 10), isy(iy, sz, 19), isr(sz, 12), isr(sz, 6), c1, 0xffffffu);
        ag_rect(isx(ix, sz, 12), isy(iy, sz, 17), isr(sz, 8), isr(sz, 3), 0x38bdf8u);
        break;
    }
    case ICON_CITY: {
        ag_rect(isx(ix, sz, 5), isy(iy, sz, 14), isr(sz, 6), isr(sz, 13), 0x334155u);
        ag_rect(isx(ix, sz, 12), isy(iy, sz, 7), isr(sz, 8), isr(sz, 20), c2);
        ag_rect(isx(ix, sz, 21), isy(iy, sz, 11), isr(sz, 6), isr(sz, 16), c1);
        for (int wy = 10; wy <= 22; wy += 4) {
            ag_rect(isx(ix, sz, 14), isy(iy, sz, wy), isr(sz, 2), isr(sz, 2), 0xfef08au);
            ag_rect(isx(ix, sz, 17), isy(iy, sz, wy), isr(sz, 2), isr(sz, 2), 0xfef08au);
        }
        ag_rect(isx(ix, sz, 4), isy(iy, sz, 26), isr(sz, 24), isr(sz, 2), 0x22c55eu);
        break;
    }
    case ICON_CHIP8: {
        ag_panel(isx(ix, sz, 4), isy(iy, sz, 6), isr(sz, 24), isr(sz, 19), 0x05140bu, c1);
        ag_rect(isx(ix, sz, 7), isy(iy, sz, 11), isr(sz, 2), isr(sz, 8), c1);
        ag_rect(isx(ix, sz, 23), isy(iy, sz, 14), isr(sz, 2), isr(sz, 8), c1);
        ag_rect(isx(ix, sz, 15), isy(iy, sz, 13), isr(sz, 3), isr(sz, 3), 0xffffffu);
        for (int d = 8; d < 23; d += 4)
            ag_rect(isx(ix, sz, 15), isy(iy, sz, d), 1, 2, 0x166534u);
        break;
    }
    case ICON_PLANET: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        ag_line(isx(ix, sz, 4), isy(iy, sz, 21), isx(ix, sz, 28), isy(iy, sz, 11), c2);
        ag_fill_circle(cx, cy, isr(sz, 7), c1);
        ag_fill_circle(cx - isr(sz, 2), cy - isr(sz, 2), isr(sz, 2), 0xfef08au);
        ag_line(isx(ix, sz, 5), isy(iy, sz, 22), isx(ix, sz, 27), isy(iy, sz, 12), 0xffffffu);
        ag_px(isx(ix, sz, 7), isy(iy, sz, 8), 0xffffffu);
        ag_px(isx(ix, sz, 24), isy(iy, sz, 24), 0xffffffu);
        break;
    }
    case ICON_CHEM: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        ag_line(cx, cy, isx(ix, sz, 9), isy(iy, sz, 10), 0x94a3b8u);
        ag_line(cx, cy, isx(ix, sz, 24), isy(iy, sz, 11), 0x94a3b8u);
        ag_line(cx, cy, isx(ix, sz, 16), isy(iy, sz, 25), 0x94a3b8u);
        ag_fill_circle(cx, cy, isr(sz, 4), c1);
        ag_fill_circle(isx(ix, sz, 9), isy(iy, sz, 10), isr(sz, 3), c2);
        ag_fill_circle(isx(ix, sz, 24), isy(iy, sz, 11), isr(sz, 3), 0xf472b6u);
        ag_fill_circle(isx(ix, sz, 16), isy(iy, sz, 25), isr(sz, 3), 0xfacc15u);
        break;
    }
    case ICON_CIRCUIT: {
        ag_panel(isx(ix, sz, 10), isy(iy, sz, 10), isr(sz, 12), isr(sz, 12), 0x0f172au, c1);
        for (int p = 12; p <= 20; p += 4) {
            ag_line(isx(ix, sz, 5), isy(iy, sz, p), isx(ix, sz, 10), isy(iy, sz, p), c2);
            ag_line(isx(ix, sz, 22), isy(iy, sz, p), isx(ix, sz, 27), isy(iy, sz, p), c2);
            ag_line(isx(ix, sz, p), isy(iy, sz, 5), isx(ix, sz, p), isy(iy, sz, 10), c1);
            ag_line(isx(ix, sz, p), isy(iy, sz, 22), isx(ix, sz, p), isy(iy, sz, 27), c1);
        }
        ag_fill_circle(isx(ix, sz, 16), isy(iy, sz, 16), isr(sz, 2), c2);
        break;
    }
    case ICON_PLOT: {
        int ox = isx(ix, sz, 6), oy = isy(iy, sz, 25);
        ag_line(ox, isy(iy, sz, 6), ox, oy, 0x64748bu);
        ag_line(ox, oy, isx(ix, sz, 27), oy, 0x64748bu);
        int px0 = ox + 1, py0 = isy(iy, sz, 16);
        for (int s = 1; s <= isr(sz, 20); ++s) {
            int ang = (s * 360) / ag_max(isr(sz, 20), 1);
            int ny = isy(iy, sz, 16) - (ag_sin256(ang) * isr(sz, 8)) / 256;
            ag_line(px0, py0, ox + 1 + s, ny, c1);
            px0 = ox + 1 + s; py0 = ny;
        }
        ag_fill_circle(isx(ix, sz, 11), isy(iy, sz, 8), isr(sz, 2), c2);
        break;
    }
    case ICON_PHYSICS: {
        ag_line(isx(ix, sz, 8), isy(iy, sz, 6), isx(ix, sz, 24), isy(iy, sz, 6), 0x94a3b8u);
        ag_line(isx(ix, sz, 12), isy(iy, sz, 6), isx(ix, sz, 10), isy(iy, sz, 21), 0xcbd5e1u);
        ag_line(isx(ix, sz, 20), isy(iy, sz, 6), isx(ix, sz, 24), isy(iy, sz, 18), 0xcbd5e1u);
        ag_fill_circle(isx(ix, sz, 10), isy(iy, sz, 22), isr(sz, 4), c1);
        ag_fill_circle(isx(ix, sz, 24), isy(iy, sz, 19), isr(sz, 4), c2);
        break;
    }
    case ICON_FRACTAL: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        ag_fill_circle(cx - isr(sz, 2), cy, isr(sz, 7), c1);
        ag_fill_circle(cx + isr(sz, 6), cy, isr(sz, 4), c2);
        ag_fill_circle(cx - isr(sz, 2), cy, isr(sz, 4), 0x090d18u);
        ag_fill_circle(cx + isr(sz, 6), cy, isr(sz, 2), 0x090d18u);
        ag_circle(cx - isr(sz, 2), cy, isr(sz, 9), ag_blend(c1, c2, 128));
        break;
    }
    case ICON_MAZE: {
        int x0 = isx(ix, sz, 5), y0 = isy(iy, sz, 5), s = isr(sz, 22);
        ag_panel(x0, y0, s, s, 0x0b1220u, c1);
        ag_line(x0 + s / 3, y0, x0 + s / 3, y0 + (2 * s) / 3, c1);
        ag_line(x0 + (2 * s) / 3, y0 + s / 3, x0 + (2 * s) / 3, y0 + s, c1);
        ag_line(x0 + s / 3, y0 + (2 * s) / 3, x0 + (2 * s) / 3, y0 + (2 * s) / 3, c1);
        /* Glowing solution path */
        ag_line(x0 + 3, y0 + 3, x0 + 3, y0 + s - 4, c2);
        ag_line(x0 + 3, y0 + s - 4, x0 + s - 4, y0 + s - 4, c2);
        break;
    }
    case ICON_FORGE: {
        /* Conway glider pattern */
        int cs = isr(sz, 5);
        int gx = isx(ix, sz, 7), gy = isy(iy, sz, 7);
        static const int pts[5][2] = { {1,0}, {2,1}, {0,2}, {1,2}, {2,2} };
        for (int p = 0; p < 5; ++p) {
            ag_rect(gx + pts[p][0] * (cs + 1), gy + pts[p][1] * (cs + 1),
                    cs, cs, (p < 2) ? c2 : c1);
        }
        break;
    }
    case ICON_MIND: {
        int lx = isx(ix, sz, 7), mx = isx(ix, sz, 16), rx = isx(ix, sz, 25);
        int y1 = isy(iy, sz, 9), y2 = isy(iy, sz, 16), y3 = isy(iy, sz, 23);
        ag_line(lx, y1, mx, y1, 0x64748bu); ag_line(lx, y1, mx, y3, 0x64748bu);
        ag_line(lx, y3, mx, y1, 0x64748bu); ag_line(lx, y3, mx, y3, 0x64748bu);
        ag_line(mx, y1, rx, y2, c2);        ag_line(mx, y3, rx, y2, c2);
        ag_fill_circle(lx, y1, isr(sz, 2), c1);
        ag_fill_circle(lx, y3, isr(sz, 2), c1);
        ag_fill_circle(mx, y1, isr(sz, 2), c2);
        ag_fill_circle(mx, y3, isr(sz, 2), c2);
        ag_fill_circle(rx, y2, isr(sz, 3), 0xffffffu);
        break;
    }
    case ICON_MATH: {
        /* Sigma / geometric proof */
        ag_line(isx(ix, sz, 22), isy(iy, sz, 7),  isx(ix, sz, 9),  isy(iy, sz, 7),  c1);
        ag_line(isx(ix, sz, 9),  isy(iy, sz, 7),  isx(ix, sz, 18), isy(iy, sz, 16), c1);
        ag_line(isx(ix, sz, 18), isy(iy, sz, 16), isx(ix, sz, 9),  isy(iy, sz, 25), c2);
        ag_line(isx(ix, sz, 9),  isy(iy, sz, 25), isx(ix, sz, 22), isy(iy, sz, 25), c2);
        ag_fill_circle(isx(ix, sz, 22), isy(iy, sz, 7), isr(sz, 2), 0xffffffu);
        ag_fill_circle(isx(ix, sz, 22), isy(iy, sz, 25), isr(sz, 2), 0xffffffu);
        break;
    }
    case ICON_TRACER: {
        /* Raytraced glossy sphere over checkered floor + light ray */
        ag_rect(isx(ix, sz, 4), isy(iy, sz, 20), isr(sz, 24), isr(sz, 7), 0x1e293bu);
        for (int k = 4; k < 26; k += 6)
            ag_rect(isx(ix, sz, k), isy(iy, sz, 21), isr(sz, 3), isr(sz, 5), 0x475569u);
        ag_line(isx(ix, sz, 5), isy(iy, sz, 6), isx(ix, sz, 15), isy(iy, sz, 14), 0xfde047u);
        ag_fill_circle(isx(ix, sz, 17), isy(iy, sz, 15), isr(sz, 7), c1);
        ag_fill_circle(isx(ix, sz, 15), isy(iy, sz, 12), isr(sz, 2), 0xffffffu);
        break;
    }
    case ICON_CUBE3D: {
        ag_tri(isx(ix, sz, 16), isy(iy, sz, 5),
               isx(ix, sz, 6),  isy(iy, sz, 23),
               isx(ix, sz, 16), isy(iy, sz, 27), c1);
        ag_tri(isx(ix, sz, 16), isy(iy, sz, 5),
               isx(ix, sz, 16), isy(iy, sz, 27),
               isx(ix, sz, 26), isy(iy, sz, 23), c2);
        ag_line(isx(ix, sz, 16), isy(iy, sz, 5), isx(ix, sz, 16), isy(iy, sz, 27), 0xffffffu);
        break;
    }
    case ICON_PIANO: {
        int x0 = isx(ix, sz, 4), y0 = isy(iy, sz, 7);
        int pw = isr(sz, 24), ph = isr(sz, 18);
        ag_panel(x0, y0, pw, ph, 0xf8fafcu, c1);
        for (int k = 1; k < 5; ++k)
            ag_line(x0 + (pw * k) / 5, y0, x0 + (pw * k) / 5, y0 + ph - 1, 0x94a3b8u);
        ag_rect(x0 + (pw * 1) / 5 - isr(sz, 1), y0 + 1, isr(sz, 3), ph / 2, 0x0f172au);
        ag_rect(x0 + (pw * 2) / 5 - isr(sz, 1), y0 + 1, isr(sz, 3), ph / 2, 0x0f172au);
        ag_rect(x0 + (pw * 4) / 5 - isr(sz, 1), y0 + 1, isr(sz, 3), ph / 2, 0x0f172au);
        ag_rect(x0 + (pw * 2) / 5 + 1, y0 + ph / 2 + 2, (pw / 5) - 2, ph / 2 - 3, c1);
        break;
    }
    case ICON_SFX: {
        /* ADSR envelope + spark bolt */
        ag_panel(isx(ix, sz, 4), isy(iy, sz, 6), isr(sz, 24), isr(sz, 20), 0x0d1320u, c1);
        ag_line(isx(ix, sz, 6),  isy(iy, sz, 23), isx(ix, sz, 11), isy(iy, sz, 9),  c1);
        ag_line(isx(ix, sz, 11), isy(iy, sz, 9),  isx(ix, sz, 16), isy(iy, sz, 15), c1);
        ag_line(isx(ix, sz, 16), isy(iy, sz, 15), isx(ix, sz, 22), isy(iy, sz, 15), c2);
        ag_line(isx(ix, sz, 22), isy(iy, sz, 15), isx(ix, sz, 26), isy(iy, sz, 23), c2);
        ag_fill_circle(isx(ix, sz, 11), isy(iy, sz, 9), isr(sz, 2), 0xffffffu);
        break;
    }
    case ICON_TRACKER: {
        int x0 = isx(ix, sz, 4), y0 = isy(iy, sz, 5), w = isr(sz, 24), h = isr(sz, 22);
        ag_panel(x0, y0, w, h, 0x090e1au, c1);
        ag_rect(x0 + 1, y0 + h / 2 - 2, w - 2, isr(sz, 4), ag_blend(0x090e1au, c2, 130));
        for (int col = 0; col < 4; ++col) {
            int cx = x0 + 3 + (col * (w - 6)) / 4;
            ag_rect(cx, y0 + 3, isr(sz, 3), isr(sz, 3), (col & 1) ? c1 : c2);
            ag_rect(cx, y0 + h / 2 - 1, isr(sz, 3), isr(sz, 2), 0xffffffu);
            ag_rect(cx, y0 + h - 6, isr(sz, 3), isr(sz, 3), c1);
        }
        break;
    }
    case ICON_DEMO: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16);
        ag_circle(cx, cy, isr(sz, 11), c1);
        ag_circle(cx, cy, isr(sz, 8),  c2);
        ag_circle(cx, cy, isr(sz, 5),  0xfacc15u);
        ag_fill_circle(cx, cy, isr(sz, 2), 0xffffffu);
        break;
    }
    case ICON_HEX: {
        ag_panel(isx(ix, sz, 4), isy(iy, sz, 5), isr(sz, 24), isr(sz, 22), 0x090f1cu, c1);
        if (sz >= 30) {
            ag_text(isx(ix, sz, 6), isy(iy, sz, 8),  "7F45", c1);
            ag_text(isx(ix, sz, 6), isy(iy, sz, 17), "4C46", c2);
        } else {
            ag_rect(isx(ix, sz, 7), isy(iy, sz, 10), isr(sz, 18), isr(sz, 3), c1);
            ag_rect(isx(ix, sz, 7), isy(iy, sz, 18), isr(sz, 14), isr(sz, 3), c2);
        }
        break;
    }
    case ICON_CRYPTO: {
        ag_circle(isx(ix, sz, 16), isy(iy, sz, 11), isr(sz, 5), c2);
        ag_panel(isx(ix, sz, 8), isy(iy, sz, 13), isr(sz, 16), isr(sz, 13), c1, 0xffffffu);
        ag_fill_circle(isx(ix, sz, 16), isy(iy, sz, 18), isr(sz, 2), 0x0b1120u);
        ag_rect(isx(ix, sz, 15), isy(iy, sz, 19), isr(sz, 2), isr(sz, 4), 0x0b1120u);
        break;
    }
    case ICON_FONT: {
        ag_panel(isx(ix, sz, 4), isy(iy, sz, 5), isr(sz, 24), isr(sz, 22), 0x0f172au, c1);
        ag_line(isx(ix, sz, 5), isy(iy, sz, 22), isx(ix, sz, 27), isy(iy, sz, 22), c2);
        ag_text_s(isx(ix, sz, 11), isy(iy, sz, 9), "A", 0xffffffu, sz >= 36 ? 2 : 1);
        break;
    }
    case ICON_TYPE: {
        ag_panel(isx(ix, sz, 5), isy(iy, sz, 6), isr(sz, 22), isr(sz, 20), 0x1e293bu, c1);
        ag_panel(isx(ix, sz, 8), isy(iy, sz, 8), isr(sz, 16), isr(sz, 14), 0x0f172au, c2);
        ag_text(isx(ix, sz, 13), isy(iy, sz, 12), "W", 0xffffffu);
        break;
    }
    case ICON_WORLD: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 16), r = isr(sz, 10);
        ag_fill_circle(cx, cy, r, 0x0c2d48u);
        ag_fill_circle(cx - isr(sz, 3), cy - isr(sz, 2), isr(sz, 4), c2);
        ag_fill_circle(cx + isr(sz, 4), cy + isr(sz, 3), isr(sz, 3), c2);
        ag_line(cx - r, cy, cx + r, cy, ag_blend(c1, 0xffffffu, 60));
        ag_line(cx, cy - r, cx, cy + r, ag_blend(c1, 0xffffffu, 60));
        ag_circle(cx, cy, r, c1);
        break;
    }
    case ICON_BENCH:
    default: {
        int cx = isx(ix, sz, 16), cy = isy(iy, sz, 21), r = isr(sz, 10);
        ag_circle(cx, cy, r, c2);
        ag_rect(cx - r - 1, cy + 2, r * 2 + 3, r, bot_c);
        ag_line(cx, cy, cx + isr(sz, 7), cy - isr(sz, 7), c1);
        ag_fill_circle(cx, cy, isr(sz, 3), 0xffffffu);
        break;
    }
    }
}

/* =========================================================================
 * VibeHub Chrome & Layout Rendering
 * ========================================================================= */

static void draw_vibehub_logo(int x, int y) {
    /* Crisp 16x16 glowing prism emblem */
    ag_tri(x + 8, y + 1,  x + 1, y + 8,  x + 8, y + 8,  0x38bdf8u);
    ag_tri(x + 8, y + 1,  x + 8, y + 8,  x + 15, y + 8, 0xa855f7u);
    ag_tri(x + 1, y + 8,  x + 8, y + 15, x + 8, y + 8,  0x34d399u);
    ag_tri(x + 8, y + 8,  x + 8, y + 15, x + 15, y + 8, 0xf472b6u);
    ag_fill_circle(x + 8, y + 8, 2, 0xffffffu);
}

static void draw_header(void) {
    ag_grad_h(0, 0, AG_W, HEADER_H - 1, 0x0e1526u, 0x1b2744u);
    ag_grad_h(0, 0, AG_W, 1, 0x38bdf8u, 0xa855f7u);
    ag_rect(0, HEADER_H - 1, AG_W, 1, AG_BORDER2);

    draw_vibehub_logo(7, 5);
    draw_bold_text(28, 7, "VibeHub", 0xffffffu);
    draw_badge_pill(75, 7, "ELF64", AG_ACCENT, 0x131d33u);
    ag_text(118, 9, "Unified Native App Showcase", AG_MUTED);

    /* Live Installed Summary Counter Pill: "Installed: X / Y" */
    int pill_x = 444, pill_y = 4, pill_w = 126, pill_h = 18;
    unsigned st_col = (g_installed_total == APP_COUNT) ? AG_OK
                    : (g_installed_total > 0 ? AG_ACCENT : AG_WARN);
    draw_chamfer_box(pill_x, pill_y, pill_w, pill_h, 0x0a101cu,
                     ag_blend(AG_BORDER2, st_col, 100), 0x18233cu);

    char cnt[32];
    ag_scpy(cnt, "Installed: ", (int)sizeof(cnt));
    str_cat_int(cnt, (int)sizeof(cnt), g_installed_total);
    str_cat(cnt, (int)sizeof(cnt), " / ");
    str_cat_int(cnt, (int)sizeof(cnt), APP_COUNT);
    int cw = ag_slen(cnt) * 6;
    ag_text(pill_x + (pill_w - cw) / 2, pill_y + 4, cnt, st_col);

    /* Mini progress gauge along bottom of pill */
    int bar_w = pill_w - 8;
    int fill_w = (g_installed_total * bar_w) / APP_COUNT;
    ag_rect(pill_x + 4, pill_y + pill_h - 4, bar_w, 2, 0x1c273cu);
    if (fill_w > 0) ag_rect(pill_x + 4, pill_y + pill_h - 4, fill_w, 2, st_col);

    /* [R] Scan button */
    draw_chamfer_box(SCAN_BTN_X, SCAN_BTN_Y, SCAN_BTN_W, SCAN_BTN_H,
                     AG_PANEL2, AG_BORDER2, 0x1a2642u);
    ag_text(SCAN_BTN_X + 6, SCAN_BTN_Y + 6, "[R] Scan", AG_TEXT);
}

static void draw_category_tabs(void) {
    ag_rect(0, TABS_Y, AG_W, TABS_H, 0x111725u);
    ag_rect(0, TABS_Y + TABS_H - 1, AG_W, 1, AG_BORDER2);

    for (int c = 0; c < CAT_COUNT; ++c) {
        const struct CategoryInfo *ci = &CATEGORIES[c];
        int active = (c == g_cat);
        unsigned bg = active ? ag_blend(0x1a2438u, ci->accent, 75) : 0x151d2du;
        unsigned bd = active ? ci->accent : AG_BORDER;
        unsigned fg = active ? 0xffffffu : 0xa5b4ccu;

        draw_chamfer_box(ci->tab_x, TABS_Y + 3, ci->tab_w, 18, bg, bd, 0x111725u);
        if (active) {
            ag_rect(ci->tab_x + 2, TABS_Y + 4, ci->tab_w - 4, 2, ci->accent);
        } else {
            ag_rect(ci->tab_x + 1, TABS_Y + 6, 2, 12, ci->accent);
        }

        int lw = ag_slen(ci->tab_label) * 6;
        int tx = ci->tab_x + (ci->tab_w - lw) / 2;
        if (tx < ci->tab_x + 4) tx = ci->tab_x + 4;
        ag_text_clip(tx, TABS_Y + 9, ci->tab_w - 6, ci->tab_label, fg);
    }
}

static void draw_app_card(int slot, int app_idx, int selected) {
    const struct AppEntry *app = &APPS[app_idx];
    int col = slot % 3;
    int row = slot / 3;
    int cx = CARD_X0 + col * (CARD_W + CARD_GX);
    int cy = CARD_Y0 + row * (CARD_H + CARD_GY);

    unsigned cat_col = CATEGORIES[app->category].accent;
    unsigned bg = selected ? ag_blend(0x192338u, app->accent, 42) : 0x151d2cu;
    unsigned bd = selected ? app->accent : AG_BORDER;

    draw_chamfer_box(cx, cy, CARD_W, CARD_H, bg, bd, AG_BG);
    if (selected) {
        ag_grad_h(cx + 2, cy + 1, CARD_W - 4, 2, app->accent, app->accent2);
    } else {
        ag_rect(cx + 2, cy + 1, CARD_W - 4, 1, ag_blend(bg, cat_col, 110));
    }

    /* 30x30 procedural colored icon */
    draw_app_icon(app->icon, cx + 6, cy + 7, 30, app->accent, app->accent2, bg);

    /* Right of icon: Title, category tag, live status + byte size */
    int tx = cx + 41;
    int tw = CARD_W - 46; /* 89 px */
    draw_bold_text_clip(tx, cy + 8, tw, app->title,
                        selected ? 0xffffffu : AG_TEXT);

    ag_rect(tx, cy + 21, 4, 4, cat_col);
    ag_text_clip(tx + 7, cy + 19, tw - 7, CATEGORIES[app->category].short_name, AG_MUTED);

    if (g_installed[app_idx]) {
        ag_fill_circle(tx + 2, cy + 32, 2, AG_OK);
        char st[20];
        ag_scpy(st, "OK ", (int)sizeof(st));
        char szs[12];
        format_size_short(szs, (int)sizeof(szs), g_bin_size[app_idx]);
        str_cat(st, (int)sizeof(st), szs);
        ag_text_clip(tx + 7, cy + 29, tw - 7, st, AG_OK);
    } else {
        ag_circle(tx + 2, cy + 32, 2, 0x566782u);
        ag_text_clip(tx + 7, cy + 29, tw - 7, "not in /bin", 0x566782u);
    }

    /* Divider */
    ag_rect(cx + 6, cy + 41, CARD_W - 12, 1,
            selected ? ag_blend(AG_BORDER, app->accent, 85) : AG_BORDER);

    /* 1-line tagline */
    ag_text_clip(cx + 7, cy + 45, CARD_W - 14, app->tagline,
                 selected ? 0xe8eef8u : 0xb3c2d8u);

    /* Recessed terminal command strip */
    unsigned well_bg = selected ? 0x0a101bu : 0x0d131fu;
    ag_panel(cx + 6, cy + 59, CARD_W - 12, 17, well_bg,
             selected ? ag_blend(AG_BORDER2, app->accent, 80) : 0x222d43u);

    int bw = ag_slen(app->badge) * 6;
    int cmd_max_w = CARD_W - 18 - bw - 4;
    if (cmd_max_w < 30) cmd_max_w = 30;
    char cmd_str[24];
    ag_scpy(cmd_str, "$ ", (int)sizeof(cmd_str));
    str_cat(cmd_str, (int)sizeof(cmd_str), app->cmd);
    ag_text_clip(cx + 9, cy + 64, cmd_max_w, cmd_str,
                 selected ? ag_blend(app->accent, 0xffffffu, 90) : AG_ACCENT);

    ag_text(cx + CARD_W - 9 - bw, cy + 64, app->badge,
            selected ? cat_col : 0x64748bu);
}

static void draw_ecosystem_overview(void) {
    /* Shown cleanly in empty Row 2 when current page has <= 6 cards */
    int x = CARD_X0, y = 229, w = DRAWER_X - 13, h = 82;
    draw_chamfer_box(x, y, w, h, 0x131a28u, AG_BORDER, AG_BG);
    ag_grad_h(x + 2, y + 1, w - 4, 2, 0x38bdf8u, 0xa855f7u);

    draw_section_header(x + 10, y + 9, w - 20, "VIBEOS GRAPHICAL ECOSYSTEM", AG_ACCENT);

    int cat_inst[CAT_COUNT];
    int cat_tot[CAT_COUNT];
    for (int c = 0; c < CAT_COUNT; ++c) { cat_inst[c] = 0; cat_tot[c] = 0; }
    for (int i = 0; i < APP_COUNT; ++i) {
        int c = APPS[i].category;
        cat_tot[c]++;
        if (g_installed[i]) cat_inst[c]++;
    }

    int bx = x + 8;
    int bw = 76;
    int gap = 4;
    for (int c = 1; c < CAT_COUNT; ++c) {
        int cx = bx + (c - 1) * (bw + gap);
        ag_panel(cx, y + 22, bw, 38, AG_WELL, AG_BORDER);
        ag_rect(cx + 1, y + 23, 2, 36, CATEGORIES[c].accent);
        ag_text_clip(cx + 6, y + 26, bw - 8, CATEGORIES[c].short_name, AG_TEXT);

        char cnt[16];
        cnt[0] = 0;
        str_cat_int(cnt, (int)sizeof(cnt), cat_inst[c]);
        str_cat(cnt, (int)sizeof(cnt), "/");
        str_cat_int(cnt, (int)sizeof(cnt), cat_tot[c]);
        str_cat(cnt, (int)sizeof(cnt), " bin");
        ag_text(cx + 6, y + 38, cnt,
                (cat_inst[c] == cat_tot[c]) ? AG_OK : AG_MUTED);

        int pw = bw - 12;
        int fw = (cat_tot[c] > 0) ? (cat_inst[c] * pw) / cat_tot[c] : 0;
        ag_rect(cx + 6, y + 51, pw, 3, 0x1d273au);
        if (fw > 0) ag_rect(cx + 6, y + 51, fw, 3, CATEGORIES[c].accent);
    }

    ag_text_clip(x + 10, y + 67, w - 20,
                 "Tip: Press 1-6 or Tab to filter, Enter or double-click card to launch.",
                 AG_MUTED);
}

static void draw_pagination_bar(void) {
    int page = current_page();
    int pages = total_pages();

    ag_rect(0, 314, DRAWER_X, 1, AG_BORDER);

    /* < Prev button */
    unsigned prev_fg = (page > 0) ? AG_TEXT : 0x4b5a75u;
    draw_chamfer_box(PREV_BTN_X, PREV_BTN_Y, PREV_BTN_W, PREV_BTN_H,
                     (page > 0) ? AG_PANEL2 : 0x131925u,
                     (page > 0) ? AG_BORDER2 : AG_BORDER, AG_BG);
    ag_text(PREV_BTN_X + 9, PREV_BTN_Y + 6, "< Prev", prev_fg);

    /* Page number pills (up to 6 pages for 50 apps) */
    for (int p = 0; p < pages && p < MAX_PAGES; ++p) {
        int px = PAGE_PILL_X0 + p * (PAGE_PILL_W + PAGE_PILL_G);
        int active = (p == page);
        draw_chamfer_box(px, PAGE_PILL_Y, PAGE_PILL_W, PAGE_PILL_H,
                         active ? ag_blend(AG_PANEL2, AG_ACCENT, 85) : 0x141b29u,
                         active ? AG_ACCENT : AG_BORDER, AG_BG);
        char num[4];
        num[0] = (char)('1' + p);
        num[1] = 0;
        ag_text(px + 6, PAGE_PILL_Y + 6, num, active ? 0xffffffu : AG_MUTED);
    }

    /* Item range label */
    int first = page * CARDS_PER_PAGE + 1;
    int last = ag_min((page + 1) * CARDS_PER_PAGE, g_filtered_count);
    char info[40];
    info[0] = 0;
    if (g_filtered_count > 0) {
        str_cat_int(info, (int)sizeof(info), first);
        str_cat(info, (int)sizeof(info), "-");
        str_cat_int(info, (int)sizeof(info), last);
        str_cat(info, (int)sizeof(info), " of ");
        str_cat_int(info, (int)sizeof(info), g_filtered_count);
        str_cat(info, (int)sizeof(info), " (Pg ");
        str_cat_int(info, (int)sizeof(info), page + 1);
        str_cat(info, (int)sizeof(info), "/");
        str_cat_int(info, (int)sizeof(info), pages);
        str_cat(info, (int)sizeof(info), ")");
    }
    int tx = PAGE_PILL_X0 + pages * (PAGE_PILL_W + PAGE_PILL_G) + 6;
    ag_text_clip(tx, PREV_BTN_Y + 6, NEXT_BTN_X - tx - 4, info, AG_MUTED);

    /* Next > button */
    unsigned next_fg = (page + 1 < pages) ? AG_TEXT : 0x4b5a75u;
    draw_chamfer_box(NEXT_BTN_X, NEXT_BTN_Y, NEXT_BTN_W, NEXT_BTN_H,
                     (page + 1 < pages) ? AG_PANEL2 : 0x131925u,
                     (page + 1 < pages) ? AG_BORDER2 : AG_BORDER, AG_BG);
    ag_text(NEXT_BTN_X + 10, NEXT_BTN_Y + 6, "Next >", next_fg);
}

static void draw_detail_drawer(void) {
    int app_idx = current_app_index();
    const struct AppEntry *app = &APPS[app_idx];
    unsigned cat_col = CATEGORIES[app->category].accent;

    ag_rect(DRAWER_X, WORK_Y, DRAWER_W, STATUS_Y - WORK_Y, 0x131a27u);
    ag_rect(DRAWER_X, WORK_Y, 1, STATUS_Y - WORK_Y, AG_BORDER2);

    int dx = DRAWER_X + 7; /* 435 */
    int dw = DRAWER_W - 14; /* 198 */

    /* 1. Hero Header Card (434, 55, 200, 58) */
    unsigned h0 = ag_blend(0x182134u, app->accent, 40);
    unsigned h1 = ag_blend(0x131a29u, app->accent2, 28);
    ag_grad_h(434, 55, 200, 58, h0, h1);
    ag_frame(434, 55, 200, 58, ag_blend(AG_BORDER2, app->accent, 115));
    ag_grad_h(435, 56, 198, 2, app->accent, app->accent2);

    /* Large 42x42 bespoke icon */
    draw_app_icon(app->icon, 440, 63, 42, app->accent, app->accent2, h0);

    /* Title, category, format & status pills, /bin path */
    draw_bold_text_clip(488, 61, 142, app->title, 0xffffffu);
    ag_text_clip(488, 73, 142, CATEGORIES[app->category].name, cat_col);

    int bw = draw_badge_pill(488, 84, app->badge, app->accent, h1);
    int st_x = 488 + bw + 4;
    if (g_installed[app_idx]) {
        char st[20];
        ag_scpy(st, "OK ", (int)sizeof(st));
        char szs[12];
        format_size_short(szs, (int)sizeof(szs), g_bin_size[app_idx]);
        str_cat(st, (int)sizeof(st), szs);
        draw_badge_pill(st_x, 84, st, AG_OK, h1);
    } else {
        draw_badge_pill(st_x, 84, "MISSING", AG_WARN, h1);
    }

    char bin_path[48];
    build_bin_path(bin_path, (int)sizeof(bin_path), app->cmd);
    ag_text_clip(488, 99, 142, bin_path, AG_MUTED);

    /* 2. Description (2 wrapped lines) */
    draw_wrapped_text(dx, 118, dw, 2, 10, app->summary, 0xcbd5e1u);

    /* 3. Key Features */
    draw_section_header(dx, 141, dw, "FEATURES", app->accent);
    for (int f = 0; f < 4; ++f) {
        int fy = 152 + f * 10;
        ag_rect(dx + 1, fy + 2, 3, 3, app->accent);
        ag_text_clip(dx + 8, fy, dw - 8, app->features[f], AG_TEXT);
    }

    /* 4. Controls & Live Binary Status */
    draw_section_header(dx, 195, dw, "CONTROLS & BINARY", app->accent);
    ag_panel(434, 205, 200, 35, AG_WELL, AG_BORDER);
    ag_text_clip(439, 209, 190, app->controls[0], 0xb8c7deu);
    ag_text_clip(439, 219, 190, app->controls[1], 0xb8c7deu);
    if (g_installed[app_idx]) {
        char binfo[48];
        char csz[24];
        format_bytes_commas(csz, (int)sizeof(csz), g_bin_size[app_idx]);
        ag_scpy(binfo, "ELF64: ", (int)sizeof(binfo));
        str_cat(binfo, (int)sizeof(binfo), csz);
        str_cat(binfo, (int)sizeof(binfo), " bytes");
        ag_text_clip(439, 229, 190, binfo, AG_OK);
    } else {
        ag_text_clip(439, 229, 190, "ELF64: not found in /bin", AG_WARN);
    }

    /* 5. Launch Command Preview Box */
    draw_section_header(dx, 244, dw, "LAUNCH COMMAND", app->accent);
    ag_panel(434, 254, 200, 24, 0x080c14u, AG_BORDER2);
    ag_text(440, 262, "$", AG_OK);
    ag_text_clip(450, 262, 136, app->cmd, 0xffffffu);
    if ((g_anim_tick & 2u) == 0u) {
        int cur_x = 450 + ag_min(ag_slen(app->cmd) * 6, 136) + 2;
        if (cur_x + 5 < 594) {
            ag_rect(cur_x, 262, 5, 7, app->accent);
        }
    }
    ag_text(598, 262, "ELF64", AG_MUTED);

    /* 6. Primary CTA Button: "Launch Cmd & Exit" */
    unsigned btn_l = ag_blend(0x16243au, app->accent, 175);
    unsigned btn_r = ag_blend(0x1e1b38u, app->accent2, 165);
    ag_grad_h(LAUNCH_BTN_X, LAUNCH_BTN_Y, LAUNCH_BTN_W, LAUNCH_BTN_H, btn_l, btn_r);
    ag_frame(LAUNCH_BTN_X, LAUNCH_BTN_Y, LAUNCH_BTN_W, LAUNCH_BTN_H,
             ag_blend(app->accent, 0xffffffu, 95));
    ag_rect_a(LAUNCH_BTN_X + 2, LAUNCH_BTN_Y + 1, LAUNCH_BTN_W - 4, 2, 0xffffffu, 85);
    ag_px(LAUNCH_BTN_X, LAUNCH_BTN_Y, 0x131a27u);
    ag_px(LAUNCH_BTN_X + LAUNCH_BTN_W - 1, LAUNCH_BTN_Y, 0x131a27u);
    ag_px(LAUNCH_BTN_X, LAUNCH_BTN_Y + LAUNCH_BTN_H - 1, 0x131a27u);
    ag_px(LAUNCH_BTN_X + LAUNCH_BTN_W - 1, LAUNCH_BTN_Y + LAUNCH_BTN_H - 1, 0x131a27u);

    const char *cta = "Launch Cmd & Exit";
    int cta_w = ag_slen(cta) * 6;
    draw_bold_text(LAUNCH_BTN_X + (LAUNCH_BTN_W - cta_w) / 2,
                   LAUNCH_BTN_Y + 11, cta, 0xffffffu);

    ag_text(450, 320, "[Enter] Launch  [Q/Esc] Quit", AG_MUTED);
    ag_text(456, 331, "Double-click card to launch", 0x5c6e8cu);
}

static void render_frame(long now_ms) {
    ag_clear(AG_BG);

    draw_header();
    draw_category_tabs();

    int page = current_page();
    int start = page * CARDS_PER_PAGE;
    int end = ag_min(start + CARDS_PER_PAGE, g_filtered_count);
    int visible_count = end - start;

    for (int i = start; i < end; ++i) {
        draw_app_card(i - start, g_filtered[i], i == g_sel_pos);
    }

    if (visible_count <= 6) {
        draw_ecosystem_overview();
    }

    draw_pagination_bar();
    draw_detail_drawer();

    const char *left = (g_toast[0] && now_ms < g_toast_until)
        ? g_toast
        : "1-6/Tab:Tabs  WASD/hjkl:Move  [/]:Page  Enter:Launch  R:Scan  Q:Quit";

    int app_idx = current_app_index();
    char right[32];
    right[0] = 0;
    if (app_idx + 1 < 10) str_cat(right, (int)sizeof(right), "0");
    str_cat_int(right, (int)sizeof(right), app_idx + 1);
    str_cat(right, (int)sizeof(right), "/");
    str_cat_int(right, (int)sizeof(right), APP_COUNT);
    str_cat(right, (int)sizeof(right), " ");
    str_cat(right, (int)sizeof(right), APPS[app_idx].cmd);

    ag_statusbar(left, right);
}

/* =========================================================================
 * Navigation & Category Selection
 * ========================================================================= */

static void set_toast(const char *msg, long now_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_until = now_ms + 2600;
}

static void nav_up(void) {
    if (g_filtered_count <= 1) return;
    if (g_sel_pos >= 3) {
        g_sel_pos -= 3;
    } else {
        int col = g_sel_pos % 3;
        int last_base = ((g_filtered_count - 1) / 3) * 3;
        int target = last_base + col;
        if (target >= g_filtered_count) {
            target = (last_base >= 3) ? (last_base - 3 + col) : (g_filtered_count - 1);
        }
        g_sel_pos = ag_clamp(target, 0, g_filtered_count - 1);
    }
}

static void nav_down(void) {
    if (g_filtered_count <= 1) return;
    if (g_sel_pos + 3 < g_filtered_count) {
        g_sel_pos += 3;
    } else {
        g_sel_pos = ag_min(g_sel_pos % 3, g_filtered_count - 1);
    }
}

static void nav_left(void) {
    if (g_filtered_count <= 1) return;
    g_sel_pos = (g_sel_pos > 0) ? (g_sel_pos - 1) : (g_filtered_count - 1);
}

static void nav_right(void) {
    if (g_filtered_count <= 1) return;
    g_sel_pos = (g_sel_pos + 1 < g_filtered_count) ? (g_sel_pos + 1) : 0;
}

static void nav_prev_page(void) {
    int pages = total_pages();
    if (pages <= 1) return;
    int np = (current_page() > 0) ? (current_page() - 1) : (pages - 1);
    g_sel_pos = ag_clamp(np * CARDS_PER_PAGE, 0, g_filtered_count - 1);
}

static void nav_next_page(void) {
    int pages = total_pages();
    if (pages <= 1) return;
    int np = (current_page() + 1 < pages) ? (current_page() + 1) : 0;
    g_sel_pos = ag_clamp(np * CARDS_PER_PAGE, 0, g_filtered_count - 1);
}

static void select_category(int new_cat) {
    if (new_cat < 0 || new_cat >= CAT_COUNT) return;
    int keep = current_app_index();
    g_cat = new_cat;
    rebuild_filter(keep);
}

/* =========================================================================
 * CLI Modes: --help, --list, --self-test
 * ========================================================================= */

static void print_help(void) {
    vibe_print(
        "VibeHub (vibehub) - Unified Flagship App Launcher & Showcase Catalog\n"
        "\n"
        "Usage:\n"
        "  vibehub              Launch interactive 640x360 graphical catalog\n"
        "  vibehub <app>        Open catalog pre-selecting <app>\n"
        "  vibehub --list       List all 50 native apps & live /bin status\n"
        "  vibehub --self-test  Validate catalog & render /home/user/vibehub-test.bmp\n"
        "  vibehub --help       Show this help message\n"
        "\n"
        "Categories (Keys 1-6 or Tab):\n"
        "  1 All (50)           2 ArtCraft (20)      3 Games (8)\n"
        "  4 Science & Math(10) 5 3D & Audio (6)     6 Dev & Utils (6)\n"
        "\n"
        "Interactive Controls:\n"
        "  1-6 / Tab       Switch category filter tab\n"
        "  WASD / hjkl     Move card selection\n"
        "  P/N or [ / ]    Previous / next page\n"
        "  Click           Select card, switch tab, paginate, scan, or launch\n"
        "  Enter / Space   Print launch command ($ <name>) & exit\n"
        "  R               Rescan /bin/<name> installed status & sizes\n"
        "  Q / Esc         Clean exit\n"
    );
}

static int run_list(void) {
    scan_installed();
    vibe_print("VibeHub - Unified Native Graphical App Catalog (50 ELF64 Apps)\n");
    vibe_print("----------------------------------------------------------------------------\n");
    vibe_print("#  Command        Title          Category         Type  Status\n");
    vibe_print("----------------------------------------------------------------------------\n");
    for (int i = 0; i < APP_COUNT; ++i) {
        const struct AppEntry *app = &APPS[i];
        if (i + 1 < 10) vu_putc('0');
        vibe_print_uint((unsigned long)(i + 1));
        vu_putc(' ');
        print_padded(app->cmd, 15);
        print_padded(app->title, 15);
        print_padded(CATEGORIES[app->category].name, 17);
        print_padded(app->badge, 6);
        if (g_installed[i]) {
            vibe_print("[INSTALLED ");
            vibe_print_uint(g_bin_size[i]);
            vibe_print(" B]\n");
        } else {
            vibe_print("[not installed]\n");
        }
    }
    vibe_print("----------------------------------------------------------------------------\n");
    vibe_print("Installed: ");
    vibe_print_uint((unsigned long)g_installed_total);
    vibe_print(" / ");
    vibe_print_uint((unsigned long)APP_COUNT);
    vibe_print("   Run any app directly in Terminal (e.g. 'planetarium').\n");
    return 0;
}

static int init_offscreen(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    return 0;
}

static int run_self_test(void) {
    /* 1. Validate catalog integrity across all 50 apps & 5 real categories */
    int cat_counts[CAT_COUNT];
    for (int c = 0; c < CAT_COUNT; ++c) cat_counts[c] = 0;

    for (int i = 0; i < APP_COUNT; ++i) {
        const struct AppEntry *a = &APPS[i];
        if (!a->cmd || !a->cmd[0] || !a->title || !a->title[0] ||
            !a->tagline || !a->tagline[0] || !a->badge || !a->badge[0] ||
            !a->summary || !a->summary[0]) {
            vibe_print("vibehub: FAIL empty metadata\n");
            return 1;
        }
        if (a->category < CAT_ARTCRAFT || a->category > CAT_DEVUTILS ||
            a->accent == 0u || a->accent2 == 0u) {
            vibe_print("vibehub: FAIL invalid category or color\n");
            return 1;
        }
        for (int f = 0; f < 4; ++f) {
            if (!a->features[f] || !a->features[f][0]) {
                vibe_print("vibehub: FAIL empty feature\n");
                return 1;
            }
        }
        for (int k = 0; k < 2; ++k) {
            if (!a->controls[k] || !a->controls[k][0]) {
                vibe_print("vibehub: FAIL empty control\n");
                return 1;
            }
        }
        for (int j = i + 1; j < APP_COUNT; ++j) {
            if (vu_stricmp(a->cmd, APPS[j].cmd) == 0) {
                vibe_print("vibehub: FAIL duplicate app cmd\n");
                return 1;
            }
        }
        cat_counts[a->category]++;
    }

    int sum = 0;
    for (int c = 1; c < CAT_COUNT; ++c) {
        if (cat_counts[c] != CATEGORIES[c].expected_count) {
            vibe_print("vibehub: FAIL category count mismatch\n");
            return 1;
        }
        sum += cat_counts[c];
    }
    if (sum != APP_COUNT || CATEGORIES[CAT_ALL].expected_count != APP_COUNT) {
        vibe_print("vibehub: FAIL total app count mismatch\n");
        return 1;
    }

    /* 2. Validate filtering & pagination counts across all 6 tabs */
    for (int c = 0; c < CAT_COUNT; ++c) {
        g_cat = c;
        rebuild_filter(-1);
        if (g_filtered_count != CATEGORIES[c].expected_count) {
            vibe_print("vibehub: FAIL tab filter mismatch\n");
            return 1;
        }
    }

    /* 3. Allocate offscreen 640x360 framebuffer & scan live /bin sizes */
    if (init_offscreen() < 0) {
        vibe_print("vibehub: FAIL offscreen alloc\n");
        return 1;
    }
    scan_installed();

    /* 4. Render all 6 pages of All (50) offscreen to exercise ALL 50 icons,
     *    the ecosystem overview card (Page 6 has 5 cards), and detail drawer,
     *    finishing on Page 1 with app 0 selected for the BMP snapshot. */
    g_cat = CAT_ALL;
    rebuild_filter(-1);
    for (int p = total_pages() - 1; p >= 0; --p) {
        g_sel_pos = ag_clamp(p * CARDS_PER_PAGE, 0, g_filtered_count - 1);
        render_frame(0);
    }

    unsigned non_bg = 0;
    for (int i = 0; i < AG_W * AG_H; i += 7) {
        if (ag_fb[i] != AG_BG) ++non_bg;
    }
    if (non_bg < 5000u) {
        vibe_print("vibehub: FAIL rendered framebuffer blank\n");
        return 1;
    }

    /* 5. Write launcher BMP snapshot to /home/user/vibehub-test.bmp */
    const char *out_path = "/home/user/vibehub-test.bmp";
    long rc = ag_save_bmp_region(out_path, 0, 0, AG_W, AG_H);
    if (rc < 0) {
        if (rc == -VIBE_EEXIST) {
            if (vibe_file_size(out_path) < 54) {
                vibe_print("vibehub: FAIL existing BMP invalid\n");
                return 1;
            }
        } else {
            vibe_print("vibehub: FAIL save BMP\n");
            return 1;
        }
    }

    vibe_print("vibehub: OK\n");
    return 0;
}

/* =========================================================================
 * Interactive 640x360 Graphical Main Loop
 * ========================================================================= */

static int run_gui(int initial_app) {
    if (ag_init() < 0) {
        vibe_print("vibehub: cannot open 640x360 canvas.\n");
        return 1;
    }

    scan_installed();
    g_cat = CAT_ALL;
    rebuild_filter(-1);
    if (initial_app >= 0 && initial_app < APP_COUNT) {
        g_sel_pos = initial_app;
    }

    int running = 1;
    int launch_requested = 0;
    int dirty = 1;
    int last_click_slot = -1;
    long last_click_ms = -10000;
    long last_present_ms = 0;

    while (running) {
        long now = vibe_clock_ms();

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            dirty = 1;
            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '6') {
                select_category((int)(k - '1'));
            } else if (k == '\t') {
                select_category((g_cat + 1) % CAT_COUNT);
            } else if (k == 'w' || k == 'W' || k == 'k' || k == 'K') {
                nav_up();
            } else if (k == 's' || k == 'S' || k == 'j' || k == 'J') {
                nav_down();
            } else if (k == 'a' || k == 'A' || k == 'h' || k == 'H') {
                nav_left();
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                nav_right();
            } else if (k == 'p' || k == 'P' || k == '[' || k == ',') {
                nav_prev_page();
            } else if (k == 'n' || k == 'N' || k == ']' || k == '.') {
                nav_next_page();
            } else if (k == 'r' || k == 'R') {
                scan_installed();
                char msg[64];
                ag_scpy(msg, "Rescanned /bin/*: Installed ", (int)sizeof(msg));
                str_cat_int(msg, (int)sizeof(msg), g_installed_total);
                str_cat(msg, (int)sizeof(msg), " / ");
                str_cat_int(msg, (int)sizeof(msg), APP_COUNT);
                set_toast(msg, now);
            } else if (k == '\n' || k == '\r' || k == ' ') {
                launch_requested = 1;
                running = 0;
                break;
            }
        }
        if (!running) break;

        /* Drain mouse click queue */
        for (;;) {
            long ev = vibe_click();
            if (ev < 0) { running = 0; break; }
            if (ev == 0) break;

            int mx = (int)vibe_mouse_x();
            int my = (int)vibe_mouse_y();
            dirty = 1;

            /* 6 Category tabs */
            int handled = 0;
            for (int c = 0; c < CAT_COUNT; ++c) {
                if (ag_hit(mx, my, CATEGORIES[c].tab_x, TABS_Y + 3,
                           CATEGORIES[c].tab_w, 18)) {
                    select_category(c);
                    last_click_slot = -1;
                    handled = 1;
                    break;
                }
            }
            if (handled) continue;

            /* [R] Scan button */
            if (ag_hit(mx, my, SCAN_BTN_X, SCAN_BTN_Y, SCAN_BTN_W, SCAN_BTN_H)) {
                scan_installed();
                char msg[64];
                ag_scpy(msg, "Rescanned /bin/*: Installed ", (int)sizeof(msg));
                str_cat_int(msg, (int)sizeof(msg), g_installed_total);
                str_cat(msg, (int)sizeof(msg), " / ");
                str_cat_int(msg, (int)sizeof(msg), APP_COUNT);
                set_toast(msg, now);
                continue;
            }

            /* Pagination buttons & page pills */
            if (ag_hit(mx, my, PREV_BTN_X, PREV_BTN_Y, PREV_BTN_W, PREV_BTN_H)) {
                nav_prev_page();
                last_click_slot = -1;
                continue;
            }
            if (ag_hit(mx, my, NEXT_BTN_X, NEXT_BTN_Y, NEXT_BTN_W, NEXT_BTN_H)) {
                nav_next_page();
                last_click_slot = -1;
                continue;
            }
            int pages = total_pages();
            for (int p = 0; p < pages && p < MAX_PAGES; ++p) {
                int px = PAGE_PILL_X0 + p * (PAGE_PILL_W + PAGE_PILL_G);
                if (ag_hit(mx, my, px, PAGE_PILL_Y, PAGE_PILL_W, PAGE_PILL_H)) {
                    g_sel_pos = ag_clamp(p * CARDS_PER_PAGE, 0, g_filtered_count - 1);
                    last_click_slot = -1;
                    handled = 1;
                    break;
                }
            }
            if (handled) continue;

            /* Right detail panel "Launch Cmd & Exit" button */
            if (ag_hit(mx, my, LAUNCH_BTN_X, LAUNCH_BTN_Y, LAUNCH_BTN_W, LAUNCH_BTN_H)) {
                launch_requested = 1;
                running = 0;
                break;
            }

            /* App card grid hit test */
            int start = current_page() * CARDS_PER_PAGE;
            int end = ag_min(start + CARDS_PER_PAGE, g_filtered_count);
            for (int i = start; i < end; ++i) {
                int slot = i - start;
                int cx = CARD_X0 + (slot % 3) * (CARD_W + CARD_GX);
                int cy = CARD_Y0 + (slot / 3) * (CARD_H + CARD_GY);
                if (ag_hit(mx, my, cx, cy, CARD_W, CARD_H)) {
                    if (g_sel_pos == i && last_click_slot == i && (now - last_click_ms) < 450) {
                        launch_requested = 1;
                        running = 0;
                    } else {
                        g_sel_pos = i;
                        last_click_slot = i;
                        last_click_ms = now;
                    }
                    break;
                }
            }
        }
        if (!running) break;

        if (dirty || (now - last_present_ms) >= 200) {
            ++g_anim_tick;
            render_frame(now);
            if (ag_present() < 0) {
                running = 0;
                break;
            }
            dirty = 0;
            last_present_ms = now;
        }

        vibe_sleep(20);
    }

    if (launch_requested) {
        print_launch_cmd(current_app_index());
    }
    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    if (argc >= 2) {
        const char *arg = argv[1];
        if (vu_strcmp(arg, "--help") == 0 || vu_strcmp(arg, "-h") == 0) {
            print_help();
            return 0;
        }
        if (vu_strcmp(arg, "--list") == 0 || vu_strcmp(arg, "-l") == 0) {
            return run_list();
        }
        if (vu_strcmp(arg, "--self-test") == 0) {
            return run_self_test();
        }
        if (arg[0] == '-') {
            vibe_print("vibehub: unknown option: ");
            vibe_print(arg);
            vibe_print("\n\n");
            print_help();
            return 1;
        }
        int found = find_app_by_name(arg);
        if (found < 0) {
            vibe_print("vibehub: unknown app '");
            vibe_print(arg);
            vibe_print("' (try 'vibehub --list')\n");
            return 1;
        }
        return run_gui(found);
    }
    return run_gui(-1);
}
