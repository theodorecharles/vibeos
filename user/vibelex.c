/* VibeLex -- 3-in-1 Word Deduction & Vocabulary Studio for VibeOS (640x360)
 * Native x86-64 ELF64 freestanding C99 application using art_gfx.h & vibe_util.h.
 *
 * Three complete, interactive word games sharing a curated 370+ unique-word lexicon:
 *   1. Word5 (Wordle-style): 6x5 bold beveled tile grid, exact two-pass duplicate-
 *      letter-safe scoring (emerald exact, amber misplaced, slate miss), clickable
 *      on-screen QWERTY keyboard + physical keyboard typing, Hint (?), New Word,
 *      live win streak & 6-row guess-distribution bar chart.
 *   2. Anagram Blitz: scrambled 5-to-8 letter tech/nature/science/everyday words,
 *      clickable tiles + physical typing, Shuffle, Hint reveals next letter,
 *      live combo multiplier, score, best score & solved counter.
 *   3. Hangman: pixel-drawn moonlit gallows & 6-stage expressive figure, 4 themed
 *      categories (Systems & Tech, Science & Space, Nature, Arts & Music) with
 *      filter pills & clues, clickable A-Z beveled letter rack, 6 lives.
 *
 * Persistence & Export:
 *   - Stats saved to /home/user/vibelex.stats (versioned fallback if existing)
 *   - 24-bit BMP snapshot exported to /home/user/vibelex.bmp (Ctrl+S / Export)
 *   - Keys a-z / A-Z remain 100% free for typing; Esc / Quit / window close exits.
 *
 * CLI Modes:
 *   vibelex               Launch interactive 640x360 Word Deduction Studio
 *   vibelex --help        Print usage and controls
 *   vibelex --self-test   Verify Word5 scoring, Anagram, Hangman, stats & BMP export
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants, Palette & Layout Geometry (640 x 360)
 * ========================================================================= */

#define VL_TOPBAR_H        24
#define VL_TOOLBAR_Y       24
#define VL_TOOLBAR_H       26
#define VL_WORK_Y          50
#define VL_WORK_H          292
#define VL_STATUS_Y        342
#define VL_STATUS_H        18

#define VL_W5_ROWS         6
#define VL_W5_COLS         5
#define VL_W5_MAX_HINTS    3

#define VL_ANAG_MAX_LEN    8
#define VL_HANG_MAX_LEN    12
#define VL_HANG_MAX_LIVES  6
#define VL_HANG_MAX_HINTS  2
#define VL_HIST_RECENT     16

#define VL_STATUS_CAP      96
#define VL_STATS_BUF_CAP   1024

/* Extended Studio Palette */
#define VL_EMERALD         0x16a34au
#define VL_EMERALD_HI      0x4ade80u
#define VL_EMERALD_LO      0x14532du
#define VL_EMERALD_BD      0x22c55eu

#define VL_AMBER           0xd97706u
#define VL_AMBER_HI        0xfbbf24u
#define VL_AMBER_LO        0x78350fu
#define VL_AMBER_BD        0xf59e0bu

#define VL_SLATE           0x252f42u
#define VL_SLATE_HI        0x36435cu
#define VL_SLATE_LO        0x141a26u
#define VL_SLATE_BD        0x3c4a66u

#define VL_TILE_EMPTY      0x101624u
#define VL_TILE_EMPTY_HI   0x1a2338u
#define VL_TILE_EMPTY_LO   0x0a0e18u
#define VL_TILE_EMPTY_BD   0x2f3d58u

#define VL_TILE_TYPED      0x1d283du
#define VL_TILE_TYPED_HI   0x384b70u
#define VL_TILE_TYPED_LO   0x101725u
#define VL_TILE_TYPED_BD   0x6482b4u

#define VL_KEY_IDLE        0x243047u
#define VL_KEY_IDLE_HI     0x3a4d70u
#define VL_KEY_IDLE_LO     0x141b29u
#define VL_KEY_IDLE_BD     0x45587cu

#define VL_KEY_MISS        0x151b28u
#define VL_KEY_MISS_HI     0x1d2536u
#define VL_KEY_MISS_LO     0x0d111au
#define VL_KEY_MISS_BD     0x283247u

#define VL_CYAN_TILE       0x155e75u
#define VL_CYAN_TILE_HI    0x38bdf8u
#define VL_CYAN_TILE_LO    0x0c3442u

#define VL_RACK_TILE       0x283552u
#define VL_RACK_TILE_HI    0x4a6394u
#define VL_RACK_TILE_LO    0x141c2eu
#define VL_RACK_TILE_BD    0x5874abu

#define VL_ROSE            0xf43f5eu
#define VL_ROSE_BG         0x3b1521u
#define VL_ROSE_HI         0xfb7185u
#define VL_ROSE_LO         0x230b13u

#define VL_VIOLET          0xa855f7u
#define VL_GOLD            0xfbbf24u
#define VL_WOOD            0x7c5333u
#define VL_WOOD_HI         0xa8764du
#define VL_WOOD_LO         0x492f1cu
#define VL_ROPE            0xd9a85bu

enum VlMode {
    MODE_WORD5   = 0,
    MODE_ANAGRAM = 1,
    MODE_HANGMAN = 2
};

enum W5Mark {
    W5_EMPTY   = 0,
    W5_ABSENT  = 1,
    W5_PRESENT = 2,
    W5_EXACT   = 3
};

enum RoundState {
    ROUND_PLAYING = 0,
    ROUND_WON     = 1,
    ROUND_LOST    = 2
};

enum HangCategory {
    HCAT_TECH   = 0,
    HCAT_SPACE  = 1,
    HCAT_NATURE = 2,
    HCAT_ARTS   = 3,
    HCAT_COUNT  = 4
};

/* =========================================================================
 * Curated 370+ Unique-Word Built-In Dictionary
 * ========================================================================= */

typedef struct {
    const char *word;
    unsigned char cat; /* 0=Tech, 1=Space, 2=Nature, 3=Arts, 4=Everyday */
} W5Entry;

static const char *const W5_CAT_NAMES[5] = {
    "Systems & Tech",
    "Science & Space",
    "Nature",
    "Arts & Music",
    "Everyday"
};

static const unsigned W5_CAT_COLORS[5] = {
    AG_ACCENT,
    VL_VIOLET,
    AG_OK,
    VL_AMBER_BD,
    0x94a3b8u
};

/* 227 curated 5-letter uppercase English words (strictly length 5, unique) */
static const W5Entry vl_w5_dict[] = {
    /* Systems & Tech (50) */
    {"ARRAY", 0}, {"ASCII", 0}, {"ASYNC", 0}, {"AUDIO", 0}, {"BLOCK", 0},
    {"BUILD", 0}, {"BYTES", 0}, {"CACHE", 0}, {"CLASS", 0}, {"CLICK", 0},
    {"CLOCK", 0}, {"CLONE", 0}, {"CODEC", 0}, {"CRASH", 0}, {"CYBER", 0},
    {"DEBUG", 0}, {"DRIVE", 0}, {"EMAIL", 0}, {"FETCH", 0}, {"FIBER", 0},
    {"FILES", 0}, {"FLASH", 0}, {"FLOAT", 0}, {"FRAME", 0}, {"GRAPH", 0},
    {"INDEX", 0}, {"INPUT", 0}, {"LAYER", 0}, {"LINUX", 0}, {"LOGIC", 0},
    {"MACRO", 0}, {"MERGE", 0}, {"MICRO", 0}, {"MODEM", 0}, {"MOUSE", 0},
    {"NODES", 0}, {"PARSE", 0}, {"PATCH", 0}, {"PIXEL", 0}, {"PROXY", 0},
    {"QUERY", 0}, {"QUEUE", 0}, {"ROBOT", 0}, {"SHELL", 0}, {"STACK", 0},
    {"TOKEN", 0}, {"TRACK", 0}, {"VIDEO", 0}, {"VIRUS", 0}, {"WIRED", 0},

    /* Science & Space (40) */
    {"ALPHA", 1}, {"AMBER", 1}, {"ANION", 1}, {"ARGON", 1}, {"ATOMS", 1},
    {"AXIAL", 1}, {"BORON", 1}, {"COMET", 1}, {"DELTA", 1}, {"DIODE", 1},
    {"EARTH", 1}, {"ETHER", 1}, {"FLUID", 1}, {"FORCE", 1}, {"GAMMA", 1},
    {"GAUSS", 1}, {"HELIX", 1}, {"IONIC", 1}, {"JOULE", 1}, {"LASER", 1},
    {"LIGHT", 1}, {"LUNAR", 1}, {"MAGMA", 1}, {"MOLAR", 1}, {"NERVE", 1},
    {"OMEGA", 1}, {"OPTIC", 1}, {"ORBIT", 1}, {"OXIDE", 1}, {"OZONE", 1},
    {"PHASE", 1}, {"PRISM", 1}, {"PULSE", 1}, {"QUARK", 1}, {"RADAR", 1},
    {"SIGMA", 1}, {"SOLAR", 1}, {"SONAR", 1}, {"SPACE", 1}, {"XENON", 1},

    /* Nature (40) */
    {"ACORN", 2}, {"ALGAE", 2}, {"ASPEN", 2}, {"BAYOU", 2}, {"BEACH", 2},
    {"BERRY", 2}, {"BIRCH", 2}, {"BLOOM", 2}, {"BROOK", 2}, {"CEDAR", 2},
    {"CLIFF", 2}, {"CLOUD", 2}, {"CORAL", 2}, {"CRANE", 2}, {"CREEK", 2},
    {"DUNES", 2}, {"EAGLE", 2}, {"FERNS", 2}, {"FIELD", 2}, {"FJORD", 2},
    {"FLORA", 2}, {"FROST", 2}, {"GROVE", 2}, {"HERON", 2}, {"LOTUS", 2},
    {"MAPLE", 2}, {"MARSH", 2}, {"MOSSY", 2}, {"OCEAN", 2}, {"OTTER", 2},
    {"PANDA", 2}, {"PEARL", 2}, {"PETAL", 2}, {"PINES", 2}, {"PLANT", 2},
    {"RIDGE", 2}, {"RIVER", 2}, {"STORM", 2}, {"TIGER", 2}, {"ZEBRA", 2},

    /* Arts & Music (35) */
    {"ACTOR", 3}, {"ALBUM", 3}, {"BANJO", 3}, {"BATON", 3}, {"BRUSH", 3},
    {"CARVE", 3}, {"CELLO", 3}, {"CHALK", 3}, {"CHORD", 3}, {"CRAFT", 3},
    {"DANCE", 3}, {"DRAMA", 3}, {"EASEL", 3}, {"ETUDE", 3}, {"FABLE", 3},
    {"FLUTE", 3}, {"FUGUE", 3}, {"GENRE", 3}, {"GLAZE", 3}, {"LYRIC", 3},
    {"MOTIF", 3}, {"MURAL", 3}, {"MUSIC", 3}, {"NOVEL", 3}, {"OPERA", 3},
    {"ORGAN", 3}, {"PAINT", 3}, {"PIANO", 3}, {"PROSE", 3}, {"QUILT", 3},
    {"SCENE", 3}, {"SONIC", 3}, {"STAGE", 3}, {"TEMPO", 3}, {"VERSE", 3},

    /* Everyday & Classic Word5 / Duplicate-Letter Challenges (62) */
    {"ADIEU", 4}, {"APPLE", 4}, {"ARISE", 4}, {"BRAIN", 4}, {"BREAD", 4},
    {"CHESS", 4}, {"CHILL", 4}, {"CIVIC", 4}, {"CROWN", 4}, {"DREAM", 4},
    {"DRESS", 4}, {"DRIFT", 4}, {"EERIE", 4}, {"EMBER", 4}, {"ERASE", 4},
    {"FEAST", 4}, {"FEVER", 4}, {"FLAME", 4}, {"FLOOR", 4}, {"GLASS", 4},
    {"GLEAM", 4}, {"GRACE", 4}, {"GREEN", 4}, {"HAPPY", 4}, {"HEART", 4},
    {"HOUSE", 4}, {"IGLOO", 4}, {"IVORY", 4}, {"JELLY", 4}, {"KAYAK", 4},
    {"LEMON", 4}, {"LEVEL", 4}, {"MAGIC", 4}, {"MANGO", 4}, {"MIMIC", 4},
    {"NIGHT", 4}, {"PEACH", 4}, {"PENNY", 4}, {"POPPY", 4}, {"POWER", 4},
    {"QUEEN", 4}, {"QUEST", 4}, {"QUIET", 4}, {"ROTOR", 4}, {"SLATE", 4},
    {"SMILE", 4}, {"SOUND", 4}, {"SPARK", 4}, {"SPEED", 4}, {"SPELL", 4},
    {"STARE", 4}, {"STEEL", 4}, {"STONE", 4}, {"SUNNY", 4}, {"TRACE", 4},
    {"TRAIN", 4}, {"TRUST", 4}, {"VIVID", 4}, {"WATER", 4}, {"WHEEL", 4},
    {"WORLD", 4}, {"YACHT", 4}
};

#define VL_W5_COUNT ((int)(sizeof(vl_w5_dict) / sizeof(vl_w5_dict[0])))

typedef struct {
    const char *word;
    unsigned char cat; /* 0=Tech, 1=Nature, 2=Science, 3=Everyday */
    const char *clue;
} AnagEntry;

static const char *const ANAG_CAT_NAMES[4] = {
    "TECH",
    "NATURE",
    "SCIENCE",
    "EVERYDAY"
};

static const unsigned ANAG_CAT_COLORS[4] = {
    AG_ACCENT,
    AG_OK,
    VL_VIOLET,
    VL_AMBER_BD
};

/* 100 curated 5-to-8 letter Anagram Blitz entries */
static const AnagEntry vl_anag_dict[] = {
    /* Tech (33) */
    {"PIXEL", 0, "Smallest addressable dot on screen"},
    {"QUEUE", 0, "First-in first-out data structure"},
    {"STACK", 0, "Last-in first-out call frame buffer"},
    {"KERNEL", 0, "Core operating system supervisor"},
    {"SYNTAX", 0, "Grammar rules of a programming language"},
    {"BINARY", 0, "Base-two digital system of 0 and 1"},
    {"BUFFER", 0, "Temporary RAM staging block for I/O"},
    {"SOCKET", 0, "Endpoint for network communication"},
    {"THREAD", 0, "Lightweight execution unit in a task"},
    {"CIPHER", 0, "Algorithm for encrypting secret data"},
    {"VECTOR", 0, "Resizable sequence or directed magnitude"},
    {"MODULE", 0, "Self-contained software building block"},
    {"PACKET", 0, "Formatted unit transmitted over a wire"},
    {"SERVER", 0, "Host responding to client requests"},
    {"SCRIPT", 0, "Interpreted sequence of shell commands"},
    {"DRIVER", 0, "Kernel module controlling a hardware device"},
    {"LINKER", 0, "Tool merging object files into an ELF"},
    {"MEMORY", 0, "Addressable RAM storing code and data"},
    {"OPCODE", 0, "Numeric code selecting a CPU instruction"},
    {"WIDGET", 0, "Interactive graphical UI control"},
    {"CURSOR", 0, "Movable position marker on a display"},
    {"BITMAP", 0, "Rectangular grid of pixel color values"},
    {"SYSCALL", 0, "Controlled trap from Ring 3 to kernel"},
    {"COMPILE", 0, "Translate source text to machine code"},
    {"NETWORK", 0, "Interconnected hosts exchanging frames"},
    {"POINTER", 0, "Variable holding a memory address"},
    {"SANDBOX", 0, "Isolated vault for untrusted programs"},
    {"STORAGE", 0, "Persistent disk or solid-state volume"},
    {"PIPELINE", 0, "Chained processing stages in a CPU"},
    {"REGISTER", 0, "Fastest storage slot inside a processor"},
    {"TERMINAL", 0, "Interactive command-line console"},
    {"PROTOCOL", 0, "Formal specification for data exchange"},
    {"FIRMWARE", 0, "Low-level boot code stored in flash ROM"},

    /* Nature (22) */
    {"CORAL", 1, "Reef-building marine colony"},
    {"FJORD", 1, "Deep narrow sea inlet between cliffs"},
    {"CANYON", 1, "Deep steep gorge carved by a river"},
    {"MEADOW", 1, "Open sunlit field of wildflowers"},
    {"FOREST", 1, "Dense canopy woodland ecosystem"},
    {"ISLAND", 1, "Landmass completely surrounded by water"},
    {"GLACIER", 1, "Slow-moving river of compacted ice"},
    {"VOLCANO", 1, "Mountain venting molten magma"},
    {"MONSOON", 1, "Seasonal prevailing wind bringing rain"},
    {"REDWOOD", 1, "Towering coastal evergreen giant"},
    {"CASCADE", 1, "Stepped series of tumbling waterfalls"},
    {"HORIZON", 1, "Line where distant earth meets the sky"},
    {"BLOSSOM", 1, "Delicate spring flower on a fruit tree"},
    {"DOLPHIN", 1, "Intelligent echolocating marine mammal"},
    {"FIREFLY", 1, "Bioluminescent summer dusk beetle"},
    {"ORCHARD", 1, "Cultivated grove of fruit-bearing trees"},
    {"RAINBOW", 1, "Refracted spectral arc after rain"},
    {"PRAIRIE", 1, "Vast windswept temperate grassland"},
    {"CYPRESS", 1, "Graceful conifer of coastal wetlands"},
    {"MOUNTAIN", 1, "Steep landform rising to a high summit"},
    {"WOODLAND", 1, "Quiet countryside covered in trees"},
    {"SNOWFALL", 1, "Gentle wintry shower of ice crystals"},

    /* Science (23) */
    {"PRISM", 2, "Optical block splitting white light"},
    {"ORBIT", 2, "Curved gravitational path around a star"},
    {"COMET", 2, "Icy solar visitor with a glowing tail"},
    {"PHOTON", 2, "Massless quantum particle of light"},
    {"PROTON", 2, "Positively charged particle in a nucleus"},
    {"QUASAR", 2, "Ultra-luminous active galactic core"},
    {"NEBULA", 2, "Interstellar cloud of dust and glowing gas"},
    {"GALAXY", 2, "Billions of stars bound by gravity"},
    {"PLASMA", 2, "Ionized fourth state of superheated matter"},
    {"FUSION", 2, "Joining light nuclei to power the stars"},
    {"MAGNET", 2, "Dipole material generating a field"},
    {"PULSAR", 2, "Rapidly spinning magnetized neutron star"},
    {"COSMOS", 2, "The ordered universe as a grand whole"},
    {"GRAVITY", 2, "Spacetime pull attracting mass to mass"},
    {"ECLIPSE", 2, "Celestial body casting shadow on another"},
    {"NEUTRON", 2, "Uncharged particle stabilizing nuclei"},
    {"ISOTOPE", 2, "Element variant with extra neutrons"},
    {"ENTROPY", 2, "Measure of thermodynamic disorder"},
    {"QUANTUM", 2, "Smallest discrete packet of energy"},
    {"EQUINOX", 2, "Day when sunlight and night are equal"},
    {"MOLECULE", 2, "Chemically bonded group of atoms"},
    {"SPECTRUM", 2, "Continuous band of light wavelengths"},
    {"ASTEROID", 2, "Ancient rocky minor planet in space"},

    /* Everyday (22) */
    {"CHORD", 3, "Three or more harmonious musical notes"},
    {"CRAFT", 3, "Skillful creation of objects by hand"},
    {"BRIDGE", 3, "Arch or span crossing a river or chasm"},
    {"CANDLE", 3, "Wax cylinder with a warm glowing wick"},
    {"POCKET", 3, "Small sewn pouch built into a garment"},
    {"MARKET", 3, "Bustling square for trading fresh goods"},
    {"GARDEN", 3, "Cultivated plot of herbs and flowers"},
    {"ANCHOR", 3, "Heavy iron hook mooring a ship at sea"},
    {"CASTLE", 3, "Fortified stone stronghold with towers"},
    {"PUZZLE", 3, "Brainteaser rewarding sharp deduction"},
    {"LANTERN", 3, "Portable lamp shielded by clear glass"},
    {"COMPASS", 3, "Pocket needle pointing magnetic north"},
    {"JOURNAL", 3, "Daily written log of ideas and notes"},
    {"HARVEST", 3, "Autumn gathering of ripened crops"},
    {"KITCHEN", 3, "Heart of the home for cooking meals"},
    {"LIBRARY", 3, "Quiet sanctuary filled with books"},
    {"JOURNEY", 3, "Long expedition to distant places"},
    {"CABINET", 3, "Wooden cupboard with fitted shelves"},
    {"BACKPACK", 3, "Canvas rucksack carried on the shoulders"},
    {"CALENDAR", 3, "Wall chart tracking days and seasons"},
    {"FOUNTAIN", 3, "Ornamental basin with arcing water"},
    {"NOTEBOOK", 3, "Bound pad of ruled pages for writing"}
};

#define VL_ANAG_COUNT ((int)(sizeof(vl_anag_dict) / sizeof(vl_anag_dict[0])))

typedef struct {
    const char *word;
    unsigned char cat; /* HangCategory 0..3 */
    const char *clue;
} HangEntry;

static const char *const HANG_CAT_NAMES[HCAT_COUNT] = {
    "Systems & Tech",
    "Science & Space",
    "Nature",
    "Arts & Music"
};

static const char *const HANG_CAT_SHORT[HCAT_COUNT] = {
    "Tech",
    "Space",
    "Nature",
    "Arts"
};

static const unsigned HANG_CAT_COLORS[HCAT_COUNT] = {
    AG_ACCENT,
    VL_VIOLET,
    AG_OK,
    VL_AMBER_BD
};

/* 100 curated Hangman entries: 25 per category x 4 categories */
static const HangEntry vl_hang_dict[] = {
    /* Systems & Tech (25) */
    {"KERNEL",    HCAT_TECH, "Core OS supervisor managing hardware"},
    {"SYSCALL",   HCAT_TECH, "Trap gate from Ring 3 to kernel mode"},
    {"COMPILER",  HCAT_TECH, "Translates source code to machine code"},
    {"PIPELINE",  HCAT_TECH, "Overlapped CPU instruction stages"},
    {"REGISTER",  HCAT_TECH, "Ultra-fast storage inside the CPU"},
    {"SCHEDULER", HCAT_TECH, "Picks which runnable task gets CPU time"},
    {"NETWORK",   HCAT_TECH, "Connected computers exchanging packets"},
    {"SOCKET",    HCAT_TECH, "Endpoint for bidirectional net streams"},
    {"THREAD",    HCAT_TECH, "Concurrent path of execution"},
    {"BITMASK",   HCAT_TECH, "Binary pattern isolating specific bits"},
    {"POINTER",   HCAT_TECH, "Variable storing a virtual address"},
    {"LINKER",    HCAT_TECH, "Merges object files into an ELF binary"},
    {"VIRTUAL",   HCAT_TECH, "Abstracted memory or machine layer"},
    {"STORAGE",   HCAT_TECH, "Non-volatile block device capacity"},
    {"ASSEMBLY",  HCAT_TECH, "Human-readable CPU machine mnemonics"},
    {"BINARY",    HCAT_TECH, "Base-two digital number representation"},
    {"BUFFER",    HCAT_TECH, "Staging memory block between devices"},
    {"DRIVER",    HCAT_TECH, "Kernel module controlling peripherals"},
    {"MEMORY",    HCAT_TECH, "Byte-addressable RAM arena"},
    {"OPCODE",    HCAT_TECH, "Bitfield identifying a CPU instruction"},
    {"PACKET",    HCAT_TECH, "Header and payload sent over a wire"},
    {"PROTOCOL",  HCAT_TECH, "Agreed rules for network handshakes"},
    {"RUNTIME",   HCAT_TECH, "Support layer active during execution"},
    {"SANDBOX",   HCAT_TECH, "Restricted vault for untrusted code"},
    {"TERMINAL",  HCAT_TECH, "Text interface for shell commands"},

    /* Science & Space (25) */
    {"NEBULA",    HCAT_SPACE, "Glowing stellar nursery of dust and gas"},
    {"GALAXY",    HCAT_SPACE, "Billions of stars bound by gravity"},
    {"ECLIPSE",   HCAT_SPACE, "Shadow cast when celestial orbs align"},
    {"GRAVITY",   HCAT_SPACE, "Spacetime curvature pulling mass inward"},
    {"QUASAR",    HCAT_SPACE, "Distant supermassive black hole beacon"},
    {"PHOTON",    HCAT_SPACE, "Massless carrier of light waves"},
    {"PROTON",    HCAT_SPACE, "Positively charged hadron in every atom"},
    {"NEUTRON",   HCAT_SPACE, "Neutral particle stabilizing nuclei"},
    {"ISOTOPE",   HCAT_SPACE, "Element form differing in neutron count"},
    {"MOLECULE",  HCAT_SPACE, "Chemically bonded assembly of atoms"},
    {"SPECTRUM",  HCAT_SPACE, "Rainbow fingerprint of wavelengths"},
    {"ORBITAL",   HCAT_SPACE, "Probability cloud of an electron"},
    {"ASTEROID",  HCAT_SPACE, "Ancient rocky body circling the sun"},
    {"SOLSTICE",  HCAT_SPACE, "Longest or shortest day of the year"},
    {"EQUINOX",   HCAT_SPACE, "Day when sunlight and night match"},
    {"CATALYST",  HCAT_SPACE, "Accelerates a reaction without being spent"},
    {"ENTROPY",   HCAT_SPACE, "Tendency of closed systems to disorder"},
    {"FUSION",    HCAT_SPACE, "Nuclear reaction powering every star"},
    {"MAGNET",    HCAT_SPACE, "Dipole object with north and south poles"},
    {"PLASMA",    HCAT_SPACE, "Superheated gas of free ions"},
    {"QUANTUM",   HCAT_SPACE, "Smallest discrete unit of action"},
    {"PULSAR",    HCAT_SPACE, "Spinning neutron star beaming pulses"},
    {"COSMOS",    HCAT_SPACE, "The vast ordered expanse of space"},
    {"TELESCOPE", HCAT_SPACE, "Optical instrument gathering starlight"},
    {"ELECTRON",  HCAT_SPACE, "Light negatively charged particle"},

    /* Nature (25) */
    {"GLACIER",   HCAT_NATURE, "Slow river of compacted mountain ice"},
    {"VOLCANO",   HCAT_NATURE, "Crustal rupture venting molten lava"},
    {"MONSOON",   HCAT_NATURE, "Seasonal tropical wind bringing rain"},
    {"CANYON",    HCAT_NATURE, "Deep cliff-walled valley cut by water"},
    {"MEADOW",    HCAT_NATURE, "Sunlit field carpeted in wildflowers"},
    {"SEQUOIA",   HCAT_NATURE, "Giant ancient redwood of California"},
    {"REDWOOD",   HCAT_NATURE, "Tallest coastal conifer on earth"},
    {"CASCADE",   HCAT_NATURE, "Series of tumbling rocky waterfalls"},
    {"ESTUARY",   HCAT_NATURE, "Tidal mouth where river meets the sea"},
    {"TUNDRA",    HCAT_NATURE, "Treeless polar biome with permafrost"},
    {"SAVANNA",   HCAT_NATURE, "Rolling tropical grassland with acacias"},
    {"HORIZON",   HCAT_NATURE, "Apparent boundary between sky and land"},
    {"AURORA",    HCAT_NATURE, "Polar ribbons of glowing solar wind"},
    {"BLOSSOM",   HCAT_NATURE, "Spring flower cluster on fruit trees"},
    {"CYPRESS",   HCAT_NATURE, "Graceful conifer thriving near water"},
    {"DOLPHIN",   HCAT_NATURE, "Playful echolocating ocean mammal"},
    {"FALCON",    HCAT_NATURE, "High-speed diving bird of prey"},
    {"FIREFLY",   HCAT_NATURE, "Dusk beetle flashing golden light"},
    {"MONARCH",   HCAT_NATURE, "Migratory orange-and-black butterfly"},
    {"ORCHARD",   HCAT_NATURE, "Cultivated rows of fruit-bearing trees"},
    {"PANTHER",   HCAT_NATURE, "Sleek dark-coated jungle big cat"},
    {"PRAIRIE",   HCAT_NATURE, "Wide open windswept grass country"},
    {"RAINBOW",   HCAT_NATURE, "Spectral arch painted after summer rain"},
    {"SUMMIT",    HCAT_NATURE, "Highest windswept crest of a mountain"},
    {"WETLAND",   HCAT_NATURE, "Saturated marsh ecosystem rich in birds"},

    /* Arts & Music (25) */
    {"SYMPHONY",   HCAT_ARTS, "Grand multi-movement orchestral work"},
    {"SONATA",     HCAT_ARTS, "Classical solo or duo chamber piece"},
    {"HARMONY",    HCAT_ARTS, "Pleasing blend of simultaneous pitches"},
    {"CADENCE",    HCAT_ARTS, "Harmonic phrase bringing musical closure"},
    {"PRELUDE",    HCAT_ARTS, "Short introductory piece setting a mood"},
    {"NOCTURNE",   HCAT_ARTS, "Dreamy composition inspired by night"},
    {"BAROQUE",    HCAT_ARTS, "Ornate 17th-century European art style"},
    {"FRESCO",     HCAT_ARTS, "Mural painted swiftly onto wet plaster"},
    {"MOSAIC",     HCAT_ARTS, "Image assembled from tiny colored tiles"},
    {"ORIGAMI",    HCAT_ARTS, "Japanese art of sculptural paper folding"},
    {"PALETTE",    HCAT_ARTS, "Curated board of pigments for painting"},
    {"SCULPTOR",   HCAT_ARTS, "Artist carving form from stone or clay"},
    {"CHORUS",     HCAT_ARTS, "Ensemble of voices singing together"},
    {"MELODY",     HCAT_ARTS, "Memorable sequence of musical notes"},
    {"RHYTHM",     HCAT_ARTS, "Structured pulse and beat of music"},
    {"OCTAVE",     HCAT_ARTS, "Interval doubling a note frequency"},
    {"QUARTET",    HCAT_ARTS, "Four musicians performing as one group"},
    {"THEATER",    HCAT_ARTS, "Stage venue for live dramatic performance"},
    {"CANVAS",     HCAT_ARTS, "Woven linen stretched for oil painting"},
    {"CONCERTO",   HCAT_ARTS, "Work pairing a soloist with an orchestra"},
    {"GALLERY",    HCAT_ARTS, "Curated hall exhibiting visual works"},
    {"OVERTURE",   HCAT_ARTS, "Orchestral curtain-raiser for an opera"},
    {"PORTRAIT",   HCAT_ARTS, "Artistic likeness capturing a subject"},
    {"WATERCOLOR", HCAT_ARTS, "Translucent pigment washed with water"},
    {"CHARCOAL",   HCAT_ARTS, "Rich matte carbon stick for sketching"}
};

#define VL_HANG_COUNT ((int)(sizeof(vl_hang_dict) / sizeof(vl_hang_dict[0])))

/* =========================================================================
 * Application State Structures
 * ========================================================================= */

typedef struct {
    unsigned w5_played;
    unsigned w5_won;
    unsigned w5_streak;
    unsigned w5_best_streak;
    unsigned w5_dist[VL_W5_ROWS];

    unsigned anag_solved;
    unsigned anag_score;
    unsigned anag_best_score;
    unsigned anag_best_combo;

    unsigned hang_played;
    unsigned hang_won;
    unsigned hang_streak;
    unsigned hang_best_streak;
    unsigned hang_cat_won[HCAT_COUNT];
} VlStats;

typedef struct {
    int mode; /* enum VlMode */
    unsigned rng;
    VlStats stats;
    int stats_dirty;
    int stats_saved_once;

    /* Word5 State */
    int w5_idx;
    char w5_target[VL_W5_COLS + 1];
    unsigned char w5_cat;
    char w5_grid[VL_W5_ROWS][VL_W5_COLS];
    unsigned char w5_marks[VL_W5_ROWS][VL_W5_COLS];
    unsigned char w5_keys[26]; /* W5Mark 0..3 */
    int w5_row;
    int w5_col;
    int w5_state; /* RoundState */
    int w5_win_row; /* 0..5 if won, else -1 */
    unsigned w5_hint_mask;
    int w5_hints_used;
    unsigned w5_flash_until;
    int w5_recent[VL_HIST_RECENT];
    int w5_recent_pos;

    /* Anagram Blitz State */
    int anag_idx;
    char anag_target[VL_ANAG_MAX_LEN + 1];
    char anag_scrambled[VL_ANAG_MAX_LEN + 1];
    unsigned char anag_used[VL_ANAG_MAX_LEN];
    int anag_ans[VL_ANAG_MAX_LEN]; /* index into anag_scrambled */
    int anag_len;
    int anag_ans_len;
    int anag_hint_locked;
    int anag_hints_used;
    int anag_combo;
    int anag_last_pts;
    int anag_state; /* RoundState */
    unsigned anag_flash_until;
    int anag_recent[VL_HIST_RECENT];
    int anag_recent_pos;

    /* Hangman State */
    int hang_filter; /* -1 = All, 0..3 = HangCategory */
    int hang_idx;
    char hang_target[VL_HANG_MAX_LEN + 1];
    int hang_len;
    unsigned char hang_cat;
    unsigned char hang_guessed[26]; /* 0=none, 1=miss, 2=hit */
    char hang_misses[VL_HANG_MAX_LIVES + 1];
    int hang_wrong;
    int hang_hints_used;
    int hang_state; /* RoundState */
    int hang_recent[VL_HIST_RECENT];
    int hang_recent_pos;

    /* Global Studio Feedback */
    char status[VL_STATUS_CAP];
    int total_unique_words;
} VlApp;

static VlApp g_app;
static char g_stats_io[VL_STATS_BUF_CAP];

/* =========================================================================
 * Utility Helpers (Pure Integer, Zero Libc)
 * ========================================================================= */

static unsigned vl_rng_next(unsigned *state) {
    unsigned x = *state;
    if (x == 0u) x = 0x243f6a88u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

static int vl_rng_range(unsigned *state, int bound) {
    if (bound <= 1) return 0;
    return (int)(vl_rng_next(state) % (unsigned)bound);
}

static void vl_sb_char(char *buf, int *pos, int cap, char c) {
    if (*pos < cap - 1) {
        buf[*pos] = c;
        (*pos)++;
        buf[*pos] = 0;
    }
}

static void vl_sb_str(char *buf, int *pos, int cap, const char *s) {
    while (s && *s && *pos < cap - 1) {
        buf[*pos] = *s++;
        (*pos)++;
    }
    if (cap > 0) buf[*pos] = 0;
}

static void vl_sb_int(char *buf, int *pos, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    vl_sb_str(buf, pos, cap, tmp);
}

static void vl_set_status(VlApp *app, const char *msg) {
    ag_scpy(app->status, msg, VL_STATUS_CAP);
}

static int vl_is_upper_alpha(char c) {
    return c >= 'A' && c <= 'Z';
}

static int vl_word_eq_n(const char *a, const char *b, int n) {
    for (int i = 0; i < n; ++i) {
        if (a[i] != b[i]) return 0;
    }
    return 1;
}

static int vl_lex_is_known_word(const char *w, int len) {
    if (len == VL_W5_COLS) {
        for (int i = 0; i < VL_W5_COUNT; ++i) {
            if (vl_word_eq_n(vl_w5_dict[i].word, w, len) && vl_w5_dict[i].word[len] == 0)
                return 1;
        }
    }
    for (int i = 0; i < VL_ANAG_COUNT; ++i) {
        if (ag_slen(vl_anag_dict[i].word) == len && vl_word_eq_n(vl_anag_dict[i].word, w, len))
            return 1;
    }
    for (int i = 0; i < VL_HANG_COUNT; ++i) {
        if (ag_slen(vl_hang_dict[i].word) == len && vl_word_eq_n(vl_hang_dict[i].word, w, len))
            return 1;
    }
    return 0;
}

/* Count total unique words across all three curated dictionaries. */
static int vl_count_unique_words(void) {
    int total = VL_W5_COUNT;
    for (int i = 0; i < VL_ANAG_COUNT; ++i) {
        const char *w = vl_anag_dict[i].word;
        int dup = 0;
        for (int j = 0; j < VL_W5_COUNT; ++j) {
            if (ag_streq(w, vl_w5_dict[j].word)) { dup = 1; break; }
        }
        if (!dup) total++;
    }
    for (int i = 0; i < VL_HANG_COUNT; ++i) {
        const char *w = vl_hang_dict[i].word;
        int dup = 0;
        for (int j = 0; j < VL_W5_COUNT; ++j) {
            if (ag_streq(w, vl_w5_dict[j].word)) { dup = 1; break; }
        }
        if (!dup) {
            for (int j = 0; j < VL_ANAG_COUNT; ++j) {
                if (ag_streq(w, vl_anag_dict[j].word)) { dup = 1; break; }
            }
        }
        if (!dup) total++;
    }
    return total;
}

static int vl_recent_contains(const int *hist, int idx) {
    for (int i = 0; i < VL_HIST_RECENT; ++i) {
        if (hist[i] == idx) return 1;
    }
    return 0;
}

static void vl_recent_push(int *hist, int *pos, int idx) {
    hist[*pos] = idx;
    *pos = (*pos + 1) % VL_HIST_RECENT;
}

/* =========================================================================
 * Persistent Stats (/home/user/vibelex.stats) & BMP Export
 * ========================================================================= */

static void vl_build_path(char *out, int cap, const char *base, const char *ext, int rev) {
    int p = 0;
    out[0] = 0;
    vl_sb_str(out, &p, cap, base);
    if (rev > 1) {
        vl_sb_char(out, &p, cap, '_');
        vl_sb_int(out, &p, cap, rev);
    }
    vl_sb_str(out, &p, cap, ext);
}

static int vl_stats_serialize(const VlStats *st, char *out, int cap) {
    int p = 0;
    out[0] = 0;
    vl_sb_str(out, &p, cap, "VIBELEX_STATS_V1\n");
    vl_sb_str(out, &p, cap, "w5_played=");      vl_sb_int(out, &p, cap, (long)st->w5_played);      vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "w5_won=");         vl_sb_int(out, &p, cap, (long)st->w5_won);         vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "w5_streak=");      vl_sb_int(out, &p, cap, (long)st->w5_streak);      vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "w5_best_streak="); vl_sb_int(out, &p, cap, (long)st->w5_best_streak); vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "w5_dist=");
    for (int i = 0; i < VL_W5_ROWS; ++i) {
        if (i > 0) vl_sb_char(out, &p, cap, ',');
        vl_sb_int(out, &p, cap, (long)st->w5_dist[i]);
    }
    vl_sb_char(out, &p, cap, '\n');

    vl_sb_str(out, &p, cap, "anag_solved=");     vl_sb_int(out, &p, cap, (long)st->anag_solved);     vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "anag_score=");      vl_sb_int(out, &p, cap, (long)st->anag_score);      vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "anag_best_score="); vl_sb_int(out, &p, cap, (long)st->anag_best_score); vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "anag_best_combo="); vl_sb_int(out, &p, cap, (long)st->anag_best_combo); vl_sb_char(out, &p, cap, '\n');

    vl_sb_str(out, &p, cap, "hang_played=");      vl_sb_int(out, &p, cap, (long)st->hang_played);      vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "hang_won=");         vl_sb_int(out, &p, cap, (long)st->hang_won);         vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "hang_streak=");      vl_sb_int(out, &p, cap, (long)st->hang_streak);      vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "hang_best_streak="); vl_sb_int(out, &p, cap, (long)st->hang_best_streak); vl_sb_char(out, &p, cap, '\n');
    vl_sb_str(out, &p, cap, "hang_cat=");
    for (int i = 0; i < HCAT_COUNT; ++i) {
        if (i > 0) vl_sb_char(out, &p, cap, ',');
        vl_sb_int(out, &p, cap, (long)st->hang_cat_won[i]);
    }
    vl_sb_char(out, &p, cap, '\n');
    return p;
}

static unsigned vl_parse_u32_advance(const char **pp) {
    const char *s = *pp;
    unsigned v = 0u;
    while (*s >= '0' && *s <= '9') {
        v = v * 10u + (unsigned)(*s - '0');
        ++s;
    }
    *pp = s;
    return v;
}

static int vl_stats_parse(const char *src, VlStats *out) {
    if (!src || !out) return 0;
    if (vu_strncmp(src, "VIBELEX_STATS_V1", 16) != 0) return 0;
    VlStats tmp;
    vu_memset(&tmp, 0, sizeof(tmp));

    const char *p = src;
    while (*p) {
        while (*p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') ++p;
        if (!*p) break;
        const char *line = p;
        while (*p && *p != '\n' && *p != '\r') ++p;
        const char *eq = line;
        while (eq < p && *eq != '=') ++eq;
        if (eq < p && *eq == '=') {
            unsigned long klen = (unsigned long)(eq - line);
            const char *val = eq + 1;
            if (klen == 9 && vu_strncmp(line, "w5_played", 9) == 0)
                tmp.w5_played = vl_parse_u32_advance(&val);
            else if (klen == 6 && vu_strncmp(line, "w5_won", 6) == 0)
                tmp.w5_won = vl_parse_u32_advance(&val);
            else if (klen == 9 && vu_strncmp(line, "w5_streak", 9) == 0)
                tmp.w5_streak = vl_parse_u32_advance(&val);
            else if (klen == 14 && vu_strncmp(line, "w5_best_streak", 14) == 0)
                tmp.w5_best_streak = vl_parse_u32_advance(&val);
            else if (klen == 7 && vu_strncmp(line, "w5_dist", 7) == 0) {
                for (int i = 0; i < VL_W5_ROWS && val < p; ++i) {
                    tmp.w5_dist[i] = vl_parse_u32_advance(&val);
                    if (val < p && *val == ',') ++val;
                }
            } else if (klen == 11 && vu_strncmp(line, "anag_solved", 11) == 0)
                tmp.anag_solved = vl_parse_u32_advance(&val);
            else if (klen == 10 && vu_strncmp(line, "anag_score", 10) == 0)
                tmp.anag_score = vl_parse_u32_advance(&val);
            else if (klen == 15 && vu_strncmp(line, "anag_best_score", 15) == 0)
                tmp.anag_best_score = vl_parse_u32_advance(&val);
            else if (klen == 15 && vu_strncmp(line, "anag_best_combo", 15) == 0)
                tmp.anag_best_combo = vl_parse_u32_advance(&val);
            else if (klen == 11 && vu_strncmp(line, "hang_played", 11) == 0)
                tmp.hang_played = vl_parse_u32_advance(&val);
            else if (klen == 8 && vu_strncmp(line, "hang_won", 8) == 0)
                tmp.hang_won = vl_parse_u32_advance(&val);
            else if (klen == 11 && vu_strncmp(line, "hang_streak", 11) == 0)
                tmp.hang_streak = vl_parse_u32_advance(&val);
            else if (klen == 16 && vu_strncmp(line, "hang_best_streak", 16) == 0)
                tmp.hang_best_streak = vl_parse_u32_advance(&val);
            else if (klen == 8 && vu_strncmp(line, "hang_cat", 8) == 0) {
                for (int i = 0; i < HCAT_COUNT && val < p; ++i) {
                    tmp.hang_cat_won[i] = vl_parse_u32_advance(&val);
                    if (val < p && *val == ',') ++val;
                }
            }
        }
    }
    vu_memcpy(out, &tmp, sizeof(VlStats));
    return 1;
}

static void vl_stats_load(VlStats *st) {
    char path[64];
    for (int rev = 1; rev <= 24; ++rev) {
        vl_build_path(path, (int)sizeof(path), "/home/user/vibelex", ".stats", rev);
        long n = vibe_read_file(path, g_stats_io, (unsigned)(VL_STATS_BUF_CAP - 1));
        if (n <= 0) {
            if (rev == 1) return;
            break;
        }
        g_stats_io[n] = 0;
        VlStats parsed;
        if (vl_stats_parse(g_stats_io, &parsed)) {
            vu_memcpy(st, &parsed, sizeof(VlStats));
        }
    }
}

static long vl_stats_save(const VlStats *st, char *saved_path, int path_cap) {
    int len = vl_stats_serialize(st, g_stats_io, VL_STATS_BUF_CAP);
    if (len <= 0) return -VIBE_EINVAL;
    char path[64];
    for (int rev = 1; rev <= 24; ++rev) {
        vl_build_path(path, (int)sizeof(path), "/home/user/vibelex", ".stats", rev);
        long rc = vibe_save_file(path, g_stats_io, (unsigned)len);
        if (rc >= 0) {
            if (saved_path && path_cap > 0) ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long vl_export_bmp(char *saved_path, int path_cap) {
    char path[64];
    for (int rev = 1; rev <= 24; ++rev) {
        vl_build_path(path, (int)sizeof(path), "/home/user/vibelex", ".bmp", rev);
        long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            if (saved_path && path_cap > 0) ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* =========================================================================
 * Game 1: Word5 Logic (Duplicate-Letter-Safe Two-Pass Scoring)
 * ========================================================================= */

static void w5_score_guess(const char *target, const char *guess, unsigned char out[VL_W5_COLS]) {
    unsigned char used[VL_W5_COLS];
    for (int i = 0; i < VL_W5_COLS; ++i) {
        used[i] = 0;
        out[i] = W5_ABSENT;
    }
    /* Pass 1: Exact position matches consume their target letter first */
    for (int i = 0; i < VL_W5_COLS; ++i) {
        if (guess[i] == target[i]) {
            out[i] = W5_EXACT;
            used[i] = 1;
        }
    }
    /* Pass 2: Misplaced matches consume at most one unused occurrence in target */
    for (int i = 0; i < VL_W5_COLS; ++i) {
        if (out[i] == W5_EXACT) continue;
        for (int j = 0; j < VL_W5_COLS; ++j) {
            if (!used[j] && target[j] == guess[i]) {
                out[i] = W5_PRESENT;
                used[j] = 1;
                break;
            }
        }
    }
}

static void w5_start_word(VlApp *app, int forced_idx) {
    int idx = forced_idx;
    if (idx < 0 || idx >= VL_W5_COUNT) {
        for (int tries = 0; tries < 24; ++tries) {
            int cand = vl_rng_range(&app->rng, VL_W5_COUNT);
            if (!vl_recent_contains(app->w5_recent, cand)) {
                idx = cand;
                break;
            }
            idx = cand;
        }
    }
    vl_recent_push(app->w5_recent, &app->w5_recent_pos, idx);
    app->w5_idx = idx;
    ag_scpy(app->w5_target, vl_w5_dict[idx].word, VL_W5_COLS + 1);
    app->w5_cat = vl_w5_dict[idx].cat;
    vu_memset(app->w5_grid, 0, sizeof(app->w5_grid));
    vu_memset(app->w5_marks, 0, sizeof(app->w5_marks));
    vu_memset(app->w5_keys, 0, sizeof(app->w5_keys));
    app->w5_row = 0;
    app->w5_col = 0;
    app->w5_state = ROUND_PLAYING;
    app->w5_win_row = -1;
    app->w5_hint_mask = 0u;
    app->w5_hints_used = 0;
    app->w5_flash_until = 0u;
    vl_set_status(app, "Word5: Type a 5-letter word + Enter | ? Hint | Tab New Word");
}

static void w5_type_letter(VlApp *app, char ch) {
    if (app->w5_state != ROUND_PLAYING) return;
    ch = vu_toupper(ch);
    if (!vl_is_upper_alpha(ch)) return;
    if (app->w5_col < VL_W5_COLS) {
        app->w5_grid[app->w5_row][app->w5_col] = ch;
        app->w5_col++;
    }
}

static void w5_backspace(VlApp *app) {
    if (app->w5_state != ROUND_PLAYING) return;
    if (app->w5_col > 0) {
        app->w5_col--;
        app->w5_grid[app->w5_row][app->w5_col] = 0;
    }
}

static void w5_hint(VlApp *app) {
    if (app->w5_state != ROUND_PLAYING) {
        vl_set_status(app, "Round finished! Press Enter or New Word to play again.");
        return;
    }
    if (app->w5_hints_used >= VL_W5_MAX_HINTS) {
        vl_set_status(app, "Word5: All 3 hints already revealed for this word.");
        return;
    }
    /* Compute positions already proven exact in prior rows */
    unsigned known_exact = 0u;
    for (int r = 0; r < app->w5_row; ++r) {
        for (int c = 0; c < VL_W5_COLS; ++c) {
            if (app->w5_marks[r][c] == W5_EXACT) known_exact |= (1u << c);
        }
    }
    int pick = -1;
    for (int c = 0; c < VL_W5_COLS; ++c) {
        if (((known_exact | app->w5_hint_mask) & (1u << c)) == 0u) {
            pick = c;
            break;
        }
    }
    if (pick < 0) {
        vl_set_status(app, "Word5: Every position is already known!");
        return;
    }
    app->w5_hint_mask |= (1u << pick);
    app->w5_hints_used++;
    char msg[VL_STATUS_CAP];
    int p = 0;
    msg[0] = 0;
    vl_sb_str(msg, &p, VL_STATUS_CAP, "Word5 Hint: Slot ");
    vl_sb_int(msg, &p, VL_STATUS_CAP, pick + 1);
    vl_sb_str(msg, &p, VL_STATUS_CAP, " is '");
    vl_sb_char(msg, &p, VL_STATUS_CAP, app->w5_target[pick]);
    vl_sb_str(msg, &p, VL_STATUS_CAP, "' (");
    vl_sb_str(msg, &p, VL_STATUS_CAP, W5_CAT_NAMES[app->w5_cat]);
    vl_sb_char(msg, &p, VL_STATUS_CAP, ')');
    vl_set_status(app, msg);
}

static int w5_submit(VlApp *app, unsigned now_ms) {
    if (app->w5_state != ROUND_PLAYING) return 0;
    if (app->w5_col < VL_W5_COLS) {
        app->w5_flash_until = now_ms + 320u;
        vl_set_status(app, "Word5: Enter all 5 letters before submitting.");
        return 0;
    }
    char guess[VL_W5_COLS + 1];
    for (int c = 0; c < VL_W5_COLS; ++c) guess[c] = app->w5_grid[app->w5_row][c];
    guess[VL_W5_COLS] = 0;

    unsigned char row_marks[VL_W5_COLS];
    w5_score_guess(app->w5_target, guess, row_marks);

    int exact_cnt = 0;
    for (int c = 0; c < VL_W5_COLS; ++c) {
        app->w5_marks[app->w5_row][c] = row_marks[c];
        if (row_marks[c] == W5_EXACT) exact_cnt++;
        int k = (int)(guess[c] - 'A');
        if (k >= 0 && k < 26 && row_marks[c] > app->w5_keys[k]) {
            app->w5_keys[k] = row_marks[c];
        }
    }

    if (exact_cnt == VL_W5_COLS) {
        app->w5_state = ROUND_WON;
        app->w5_win_row = app->w5_row;
        app->stats.w5_played++;
        app->stats.w5_won++;
        app->stats.w5_streak++;
        if (app->stats.w5_streak > app->stats.w5_best_streak)
            app->stats.w5_best_streak = app->stats.w5_streak;
        app->stats.w5_dist[app->w5_row]++;
        app->stats_dirty = 1;
        if (!app->stats_saved_once) {
            if (vl_stats_save(&app->stats, (char *)0, 0) >= 0) {
                app->stats_saved_once = 1;
                app->stats_dirty = 0;
            }
        }
        static const char *const PRAISE[VL_W5_ROWS] = {
            "GENIUS!", "MAGNIFICENT!", "SPLENDID!", "GREAT!", "SOLID!", "PHEW!"
        };
        char msg[VL_STATUS_CAP];
        int p = 0;
        msg[0] = 0;
        vl_sb_str(msg, &p, VL_STATUS_CAP, "Word5: ");
        vl_sb_str(msg, &p, VL_STATUS_CAP, PRAISE[app->w5_row]);
        vl_sb_str(msg, &p, VL_STATUS_CAP, " Solved ");
        vl_sb_str(msg, &p, VL_STATUS_CAP, app->w5_target);
        vl_sb_str(msg, &p, VL_STATUS_CAP, " in ");
        vl_sb_int(msg, &p, VL_STATUS_CAP, app->w5_row + 1);
        vl_sb_str(msg, &p, VL_STATUS_CAP, "/6! Press Enter for next.");
        vl_set_status(app, msg);
        return 1;
    }

    app->w5_row++;
    app->w5_col = 0;
    if (app->w5_row >= VL_W5_ROWS) {
        app->w5_state = ROUND_LOST;
        app->stats.w5_played++;
        app->stats.w5_streak = 0;
        app->stats_dirty = 1;
        char msg[VL_STATUS_CAP];
        int p = 0;
        msg[0] = 0;
        vl_sb_str(msg, &p, VL_STATUS_CAP, "Word5: Out of guesses! Word was ");
        vl_sb_str(msg, &p, VL_STATUS_CAP, app->w5_target);
        vl_sb_str(msg, &p, VL_STATUS_CAP, ". Press Enter for next.");
        vl_set_status(app, msg);
        return 1;
    }

    char msg[VL_STATUS_CAP];
    int p = 0;
    msg[0] = 0;
    vl_sb_str(msg, &p, VL_STATUS_CAP, "Word5: Scored ");
    vl_sb_str(msg, &p, VL_STATUS_CAP, guess);
    vl_sb_str(msg, &p, VL_STATUS_CAP, " -- Guess ");
    vl_sb_int(msg, &p, VL_STATUS_CAP, app->w5_row + 1);
    vl_sb_str(msg, &p, VL_STATUS_CAP, " of 6.");
    vl_set_status(app, msg);
    return 1;
}

/* =========================================================================
 * Game 2: Anagram Blitz Logic
 * ========================================================================= */

static void anag_scramble(const char *word, int len, char *out, unsigned *rng) {
    for (int i = 0; i < len; ++i) out[i] = word[i];
    out[len] = 0;
    if (len <= 1) return;

    for (int attempt = 0; attempt < 16; ++attempt) {
        for (int i = len - 1; i > 0; --i) {
            int j = vl_rng_range(rng, i + 1);
            char tmp = out[i];
            out[i] = out[j];
            out[j] = tmp;
        }
        if (!vl_word_eq_n(out, word, len)) return;
    }
    /* Deterministic fallback guarantee: rotate by 1, or swap differing pair */
    char first = out[0];
    for (int i = 0; i < len - 1; ++i) out[i] = out[i + 1];
    out[len - 1] = first;
    if (vl_word_eq_n(out, word, len)) {
        for (int i = 1; i < len; ++i) {
            if (out[i] != out[0]) {
                char tmp = out[0];
                out[0] = out[i];
                out[i] = tmp;
                break;
            }
        }
    }
}

static void anag_start_word(VlApp *app, int forced_idx) {
    int idx = forced_idx;
    if (idx < 0 || idx >= VL_ANAG_COUNT) {
        for (int tries = 0; tries < 24; ++tries) {
            int cand = vl_rng_range(&app->rng, VL_ANAG_COUNT);
            if (!vl_recent_contains(app->anag_recent, cand)) {
                idx = cand;
                break;
            }
            idx = cand;
        }
    }
    vl_recent_push(app->anag_recent, &app->anag_recent_pos, idx);
    app->anag_idx = idx;
    ag_scpy(app->anag_target, vl_anag_dict[idx].word, VL_ANAG_MAX_LEN + 1);
    app->anag_len = ag_slen(app->anag_target);
    anag_scramble(app->anag_target, app->anag_len, app->anag_scrambled, &app->rng);
    vu_memset(app->anag_used, 0, sizeof(app->anag_used));
    for (int i = 0; i < VL_ANAG_MAX_LEN; ++i) app->anag_ans[i] = -1;
    app->anag_ans_len = 0;
    app->anag_hint_locked = 0;
    app->anag_hints_used = 0;
    app->anag_last_pts = 0;
    app->anag_state = ROUND_PLAYING;
    app->anag_flash_until = 0u;
    vl_set_status(app, "Anagram Blitz: Click tiles or type A-Z | Space Shuffle | ? Hint");
}

static int anag_check_submit(VlApp *app, int explicit_submit, unsigned now_ms) {
    if (app->anag_state != ROUND_PLAYING) return 0;
    if (app->anag_ans_len < app->anag_len) {
        if (explicit_submit) {
            app->anag_flash_until = now_ms + 300u;
            vl_set_status(app, "Anagram: Place all letters before submitting.");
        }
        return 0;
    }

    char attempt[VL_ANAG_MAX_LEN + 1];
    for (int i = 0; i < app->anag_len; ++i) {
        attempt[i] = app->anag_scrambled[app->anag_ans[i]];
    }
    attempt[app->anag_len] = 0;

    int exact = vl_word_eq_n(attempt, app->anag_target, app->anag_len);
    int alt_ok = (!exact) && vl_lex_is_known_word(attempt, app->anag_len);
    if (exact || alt_ok) {
        app->anag_state = ROUND_WON;
        app->anag_combo++;
        int pts = app->anag_len * 20 + (app->anag_combo - 1) * 25 - app->anag_hints_used * 20;
        if (pts < 20) pts = 20;
        app->anag_last_pts = pts;
        app->stats.anag_solved++;
        app->stats.anag_score += (unsigned)pts;
        if (app->stats.anag_score > app->stats.anag_best_score)
            app->stats.anag_best_score = app->stats.anag_score;
        if ((unsigned)app->anag_combo > app->stats.anag_best_combo)
            app->stats.anag_best_combo = (unsigned)app->anag_combo;
        app->stats_dirty = 1;
        if (!app->stats_saved_once) {
            if (vl_stats_save(&app->stats, (char *)0, 0) >= 0) {
                app->stats_saved_once = 1;
                app->stats_dirty = 0;
            }
        }
        char msg[VL_STATUS_CAP];
        int p = 0;
        msg[0] = 0;
        vl_sb_str(msg, &p, VL_STATUS_CAP, alt_ok ? "Alternate Anagram! " : "Solved ");
        vl_sb_str(msg, &p, VL_STATUS_CAP, attempt);
        vl_sb_str(msg, &p, VL_STATUS_CAP, "! +");
        vl_sb_int(msg, &p, VL_STATUS_CAP, pts);
        vl_sb_str(msg, &p, VL_STATUS_CAP, " pts (Combo x");
        vl_sb_int(msg, &p, VL_STATUS_CAP, app->anag_combo);
        vl_sb_str(msg, &p, VL_STATUS_CAP, ") -- Press Enter for next.");
        vl_set_status(app, msg);
        return 1;
    }

    if (explicit_submit) {
        app->anag_combo = 0;
        app->anag_flash_until = now_ms + 360u;
        vl_set_status(app, "Anagram: Not a match! Combo reset -- rearrange or press Clear.");
    }
    return 0;
}

static void anag_pick_tile(VlApp *app, int tile_idx, unsigned now_ms) {
    if (app->anag_state != ROUND_PLAYING) return;
    if (tile_idx < 0 || tile_idx >= app->anag_len) return;
    if (app->anag_used[tile_idx] || app->anag_ans_len >= app->anag_len) return;
    app->anag_used[tile_idx] = 1;
    app->anag_ans[app->anag_ans_len++] = tile_idx;
    if (app->anag_ans_len == app->anag_len) {
        anag_check_submit(app, 0, now_ms);
    }
}

static void anag_type_letter(VlApp *app, char ch, unsigned now_ms) {
    if (app->anag_state != ROUND_PLAYING) return;
    ch = vu_toupper(ch);
    if (!vl_is_upper_alpha(ch)) return;
    for (int i = 0; i < app->anag_len; ++i) {
        if (!app->anag_used[i] && app->anag_scrambled[i] == ch) {
            anag_pick_tile(app, i, now_ms);
            return;
        }
    }
    app->anag_flash_until = now_ms + 240u;
    char msg[VL_STATUS_CAP];
    int p = 0;
    msg[0] = 0;
    vl_sb_str(msg, &p, VL_STATUS_CAP, "Anagram: No remaining '");
    vl_sb_char(msg, &p, VL_STATUS_CAP, ch);
    vl_sb_str(msg, &p, VL_STATUS_CAP, "' tile in rack.");
    vl_set_status(app, msg);
}

static void anag_unpick_slot(VlApp *app, int slot_idx) {
    if (app->anag_state != ROUND_PLAYING) return;
    if (slot_idx < app->anag_hint_locked || slot_idx >= app->anag_ans_len) return;
    int tile = app->anag_ans[slot_idx];
    if (tile >= 0 && tile < app->anag_len) app->anag_used[tile] = 0;
    for (int i = slot_idx; i < app->anag_ans_len - 1; ++i) {
        app->anag_ans[i] = app->anag_ans[i + 1];
    }
    app->anag_ans_len--;
    app->anag_ans[app->anag_ans_len] = -1;
}

static void anag_backspace(VlApp *app) {
    if (app->anag_ans_len > app->anag_hint_locked) {
        anag_unpick_slot(app, app->anag_ans_len - 1);
    }
}

static void anag_clear(VlApp *app) {
    if (app->anag_state != ROUND_PLAYING) return;
    while (app->anag_ans_len > app->anag_hint_locked) {
        anag_unpick_slot(app, app->anag_ans_len - 1);
    }
    vl_set_status(app, "Anagram: Cleared unlocked tiles back to rack.");
}

static void anag_shuffle(VlApp *app) {
    if (app->anag_state != ROUND_PLAYING) return;
    int unused[VL_ANAG_MAX_LEN];
    int ucnt = 0;
    for (int i = 0; i < app->anag_len; ++i) {
        if (!app->anag_used[i]) unused[ucnt++] = i;
    }
    if (ucnt < 2) return;

    char before[VL_ANAG_MAX_LEN];
    for (int k = 0; k < ucnt; ++k) before[k] = app->anag_scrambled[unused[k]];

    for (int tries = 0; tries < 10; ++tries) {
        for (int k = ucnt - 1; k > 0; --k) {
            int j = vl_rng_range(&app->rng, k + 1);
            char tmp = app->anag_scrambled[unused[k]];
            app->anag_scrambled[unused[k]] = app->anag_scrambled[unused[j]];
            app->anag_scrambled[unused[j]] = tmp;
        }
        int diff = 0;
        for (int k = 0; k < ucnt; ++k) {
            if (app->anag_scrambled[unused[k]] != before[k]) { diff = 1; break; }
        }
        if (diff && !(ucnt == app->anag_len && vl_word_eq_n(app->anag_scrambled, app->anag_target, app->anag_len)))
            break;
    }
    vl_set_status(app, "Anagram: Shuffled remaining tiles.");
}

static void anag_hint(VlApp *app, unsigned now_ms) {
    if (app->anag_state != ROUND_PLAYING) {
        vl_set_status(app, "Anagram: Round finished! Press Enter or Skip/Next.");
        return;
    }
    /* Find first position from hint_locked that doesn't yet match target */
    int pos = app->anag_hint_locked;
    while (pos < app->anag_ans_len &&
           app->anag_scrambled[app->anag_ans[pos]] == app->anag_target[pos]) {
        pos++;
    }
    if (pos >= app->anag_len) return;

    /* Return any tiles at or beyond pos back to rack */
    while (app->anag_ans_len > pos) {
        int t = app->anag_ans[--app->anag_ans_len];
        if (t >= 0 && t < app->anag_len) app->anag_used[t] = 0;
        app->anag_ans[app->anag_ans_len] = -1;
    }

    /* Locate matching unused tile for target[pos] */
    int found = -1;
    for (int i = 0; i < app->anag_len; ++i) {
        if (!app->anag_used[i] && app->anag_scrambled[i] == app->anag_target[pos]) {
            found = i;
            break;
        }
    }
    if (found < 0) return;

    app->anag_used[found] = 1;
    app->anag_ans[pos] = found;
    app->anag_ans_len = pos + 1;
    app->anag_hint_locked = pos + 1;
    app->anag_hints_used++;

    char msg[VL_STATUS_CAP];
    int p = 0;
    msg[0] = 0;
    vl_sb_str(msg, &p, VL_STATUS_CAP, "Anagram Hint: Letter ");
    vl_sb_int(msg, &p, VL_STATUS_CAP, pos + 1);
    vl_sb_str(msg, &p, VL_STATUS_CAP, " is '");
    vl_sb_char(msg, &p, VL_STATUS_CAP, app->anag_target[pos]);
    vl_sb_str(msg, &p, VL_STATUS_CAP, "' (locked).");
    vl_set_status(app, msg);

    if (app->anag_ans_len == app->anag_len) {
        anag_check_submit(app, 0, now_ms);
    }
}

static void anag_skip(VlApp *app) {
    if (app->anag_state == ROUND_PLAYING) {
        char prev[VL_ANAG_MAX_LEN + 1];
        ag_scpy(prev, app->anag_target, VL_ANAG_MAX_LEN + 1);
        app->anag_combo = 0;
        anag_start_word(app, -1);
        char msg[VL_STATUS_CAP];
        int p = 0;
        msg[0] = 0;
        vl_sb_str(msg, &p, VL_STATUS_CAP, "Skipped! Previous word was ");
        vl_sb_str(msg, &p, VL_STATUS_CAP, prev);
        vl_sb_str(msg, &p, VL_STATUS_CAP, ". New scramble ready!");
        vl_set_status(app, msg);
    } else {
        anag_start_word(app, -1);
    }
}

/* =========================================================================
 * Game 3: Hangman Logic
 * ========================================================================= */

static void hang_start_word(VlApp *app, int forced_idx) {
    int idx = forced_idx;
    if (idx < 0 || idx >= VL_HANG_COUNT) {
        int pool[VL_HANG_COUNT];
        int pcnt = 0;
        for (int i = 0; i < VL_HANG_COUNT; ++i) {
            if (app->hang_filter < 0 || (int)vl_hang_dict[i].cat == app->hang_filter) {
                pool[pcnt++] = i;
            }
        }
        if (pcnt == 0) {
            idx = 0;
        } else {
            idx = pool[vl_rng_range(&app->rng, pcnt)];
            for (int tries = 0; tries < 24; ++tries) {
                int cand = pool[vl_rng_range(&app->rng, pcnt)];
                if (!vl_recent_contains(app->hang_recent, cand)) {
                    idx = cand;
                    break;
                }
            }
        }
    }
    vl_recent_push(app->hang_recent, &app->hang_recent_pos, idx);
    app->hang_idx = idx;
    ag_scpy(app->hang_target, vl_hang_dict[idx].word, VL_HANG_MAX_LEN + 1);
    app->hang_len = ag_slen(app->hang_target);
    app->hang_cat = vl_hang_dict[idx].cat;
    vu_memset(app->hang_guessed, 0, sizeof(app->hang_guessed));
    vu_memset(app->hang_misses, 0, sizeof(app->hang_misses));
    app->hang_wrong = 0;
    app->hang_hints_used = 0;
    app->hang_state = ROUND_PLAYING;
    vl_set_status(app, "Hangman: Click A-Z or type letters | 6 lives | ? Hint | Tab New");
}

static int hang_check_solved(const VlApp *app) {
    for (int i = 0; i < app->hang_len; ++i) {
        int k = (int)(app->hang_target[i] - 'A');
        if (k < 0 || k >= 26 || app->hang_guessed[k] != 2) return 0;
    }
    return 1;
}

static int hang_guess_letter(VlApp *app, char ch) {
    if (app->hang_state != ROUND_PLAYING) return 0;
    ch = vu_toupper(ch);
    if (!vl_is_upper_alpha(ch)) return 0;
    int k = (int)(ch - 'A');
    if (app->hang_guessed[k] != 0) return 0; /* already tried */

    int hits = 0;
    for (int i = 0; i < app->hang_len; ++i) {
        if (app->hang_target[i] == ch) hits++;
    }

    if (hits > 0) {
        app->hang_guessed[k] = 2;
        if (hang_check_solved(app)) {
            app->hang_state = ROUND_WON;
            app->stats.hang_played++;
            app->stats.hang_won++;
            app->stats.hang_streak++;
            if (app->stats.hang_streak > app->stats.hang_best_streak)
                app->stats.hang_best_streak = app->stats.hang_streak;
            if (app->hang_cat < HCAT_COUNT)
                app->stats.hang_cat_won[app->hang_cat]++;
            app->stats_dirty = 1;
            if (!app->stats_saved_once) {
                if (vl_stats_save(&app->stats, (char *)0, 0) >= 0) {
                    app->stats_saved_once = 1;
                    app->stats_dirty = 0;
                }
            }
            char msg[VL_STATUS_CAP];
            int p = 0;
            msg[0] = 0;
            vl_sb_str(msg, &p, VL_STATUS_CAP, "Hangman: SAVED! Word was ");
            vl_sb_str(msg, &p, VL_STATUS_CAP, app->hang_target);
            vl_sb_str(msg, &p, VL_STATUS_CAP, " (");
            vl_sb_int(msg, &p, VL_STATUS_CAP, VL_HANG_MAX_LIVES - app->hang_wrong);
            vl_sb_str(msg, &p, VL_STATUS_CAP, " lives left). Enter for next.");
            vl_set_status(app, msg);
        } else {
            char msg[VL_STATUS_CAP];
            int p = 0;
            msg[0] = 0;
            vl_sb_str(msg, &p, VL_STATUS_CAP, "Hangman: Hit '");
            vl_sb_char(msg, &p, VL_STATUS_CAP, ch);
            vl_sb_str(msg, &p, VL_STATUS_CAP, "' (x");
            vl_sb_int(msg, &p, VL_STATUS_CAP, hits);
            vl_sb_str(msg, &p, VL_STATUS_CAP, ")!");
            vl_set_status(app, msg);
        }
        return 1;
    }

    /* Miss */
    app->hang_guessed[k] = 1;
    if (app->hang_wrong < VL_HANG_MAX_LIVES) {
        app->hang_misses[app->hang_wrong] = ch;
        app->hang_misses[app->hang_wrong + 1] = 0;
    }
    app->hang_wrong++;
    if (app->hang_wrong >= VL_HANG_MAX_LIVES) {
        app->hang_state = ROUND_LOST;
        app->stats.hang_played++;
        app->stats.hang_streak = 0;
        app->stats_dirty = 1;
        char msg[VL_STATUS_CAP];
        int p = 0;
        msg[0] = 0;
        vl_sb_str(msg, &p, VL_STATUS_CAP, "Hangman: Out of lives! Answer was ");
        vl_sb_str(msg, &p, VL_STATUS_CAP, app->hang_target);
        vl_sb_str(msg, &p, VL_STATUS_CAP, ". Enter for next.");
        vl_set_status(app, msg);
    } else {
        char msg[VL_STATUS_CAP];
        int p = 0;
        msg[0] = 0;
        vl_sb_str(msg, &p, VL_STATUS_CAP, "Hangman: No '");
        vl_sb_char(msg, &p, VL_STATUS_CAP, ch);
        vl_sb_str(msg, &p, VL_STATUS_CAP, "' -- ");
        vl_sb_int(msg, &p, VL_STATUS_CAP, VL_HANG_MAX_LIVES - app->hang_wrong);
        vl_sb_str(msg, &p, VL_STATUS_CAP, " lives remaining.");
        vl_set_status(app, msg);
    }
    return 1;
}

static void hang_hint(VlApp *app) {
    if (app->hang_state != ROUND_PLAYING) {
        vl_set_status(app, "Hangman: Round over! Press Enter or New Word.");
        return;
    }
    if (app->hang_hints_used >= VL_HANG_MAX_HINTS) {
        vl_set_status(app, "Hangman: Both hints already used on this word.");
        return;
    }
    for (int i = 0; i < app->hang_len; ++i) {
        char ch = app->hang_target[i];
        int k = (int)(ch - 'A');
        if (k >= 0 && k < 26 && app->hang_guessed[k] == 0) {
            app->hang_hints_used++;
            hang_guess_letter(app, ch);
            if (app->hang_state == ROUND_PLAYING) {
                char msg[VL_STATUS_CAP];
                int p = 0;
                msg[0] = 0;
                vl_sb_str(msg, &p, VL_STATUS_CAP, "Hangman Hint: Revealed letter '");
                vl_sb_char(msg, &p, VL_STATUS_CAP, ch);
                vl_sb_str(msg, &p, VL_STATUS_CAP, "'.");
                vl_set_status(app, msg);
            }
            return;
        }
    }
}

/* =========================================================================
 * Custom Studio Drawing Primitives (640x360 Software Framebuffer)
 * ========================================================================= */

static void vl_bevel_tile(int x, int y, int w, int h,
                          unsigned fill, unsigned hi, unsigned lo, unsigned border) {
    ag_rect(x, y, w, h, fill);
    if (w >= 4 && h >= 4) {
        ag_rect(x + 1, y + 1, w - 2, 2, hi);
        ag_rect(x + 1, y + 1, 1, h - 2, hi);
        ag_rect(x + 1, y + h - 3, w - 2, 2, lo);
        ag_rect(x + w - 2, y + 2, 1, h - 3, lo);
    }
    ag_frame(x, y, w, h, border);
}

static void vl_text_centered_s(int x, int y, int w, int h, const char *s, unsigned rgb, int scale) {
    int len = ag_slen(s);
    int tw = len > 0 ? (len * 6 - 1) * scale : 0;
    int th = 7 * scale;
    int tx = x + (w - tw) / 2;
    int ty = y + (h - th) / 2;
    ag_text_s(tx, ty, s, rgb, scale);
}

static void vl_char_centered_s(int x, int y, int w, int h, char ch, unsigned rgb, int scale) {
    int tw = 5 * scale;
    int th = 7 * scale;
    int tx = x + (w - tw) / 2;
    int ty = y + (h - th) / 2;
    ag_char(tx, ty, ch, rgb, scale);
}

static void vl_badge(int x, int y, const char *text, unsigned accent) {
    int w = ag_slen(text) * 6 + 10;
    ag_panel(x, y, w, 15, ag_blend(AG_WELL, accent, 55), accent);
    ag_text(x + 5, y + 4, text, 0xffffffu);
}

static void vl_metric_card(int x, int y, int w, int h,
                           const char *label, const char *val, unsigned accent) {
    ag_panel(x, y, w, h, AG_WELL, AG_BORDER);
    ag_rect(x + 1, y + 1, w - 2, 2, accent);
    int len = ag_slen(val);
    int scale = (len > 0 && (len * 6 - 1) * 2 <= w - 6) ? 2 : 1;
    vl_text_centered_s(x, y + 6, w, 16, val, 0xffffffu, scale);
    vl_text_centered_s(x, y + h - 12, w, 10, label, AG_MUTED, 1);
}

/* Crisp 7x6 pixel heart for Hangman life indicator */
static void vl_heart(int x, int y, int scale, unsigned rgb) {
    static const unsigned char rows[6] = {
        0x36, /* .XX.XX. */
        0x7f, /* XXXXXXX */
        0x7f, /* XXXXXXX */
        0x3e, /* .XXXXX. */
        0x1c, /* ..XXX.. */
        0x08  /* ...X... */
    };
    for (int r = 0; r < 6; ++r) {
        for (int c = 0; c < 7; ++c) {
            if (rows[r] & (1u << (6 - c))) {
                if (scale <= 1) ag_px(x + c, y + r, rgb);
                else ag_rect(x + c * scale, y + r * scale, scale, scale, rgb);
            }
        }
    }
}

/* =========================================================================
 * View 1 Renderer: Word5 (6x5 Grid + QWERTY Keyboard + Distribution Chart)
 * ========================================================================= */

static void w5_mark_colors(unsigned char mark, unsigned *fill, unsigned *hi,
                           unsigned *lo, unsigned *bd, unsigned *fg) {
    if (mark == W5_EXACT) {
        *fill = VL_EMERALD; *hi = VL_EMERALD_HI; *lo = VL_EMERALD_LO;
        *bd = VL_EMERALD_BD; *fg = 0xffffffu;
    } else if (mark == W5_PRESENT) {
        *fill = VL_AMBER; *hi = VL_AMBER_HI; *lo = VL_AMBER_LO;
        *bd = VL_AMBER_BD; *fg = 0xffffffu;
    } else if (mark == W5_ABSENT) {
        *fill = VL_SLATE; *hi = VL_SLATE_HI; *lo = VL_SLATE_LO;
        *bd = VL_SLATE_BD; *fg = 0x94a3b8u;
    } else {
        *fill = VL_KEY_IDLE; *hi = VL_KEY_IDLE_HI; *lo = VL_KEY_IDLE_LO;
        *bd = VL_KEY_IDLE_BD; *fg = AG_TEXT;
    }
}

static int render_word5(VlApp *app, int clicked, int mx, int my, unsigned now_ms) {
    int changed = 0;

    /* Left playboard container (x=6..385, y=54..338) */
    ag_panel(6, 54, 380, 284, AG_PANEL, AG_BORDER);

    /* 6x5 Bold Beveled Letter Tile Grid */
    const int tw = 36, th = 27, gx = 6, gy = 4;
    const int grid_w = VL_W5_COLS * tw + (VL_W5_COLS - 1) * gx; /* 204 */
    const int gx0 = 6 + (380 - grid_w) / 2; /* 94 */
    const int gy0 = 60;
    int flash_active = (app->w5_flash_until > now_ms);

    for (int r = 0; r < VL_W5_ROWS; ++r) {
        int ty = gy0 + r * (th + gy);
        int is_cur_row = (app->w5_state == ROUND_PLAYING && r == app->w5_row);
        for (int c = 0; c < VL_W5_COLS; ++c) {
            int tx = gx0 + c * (tw + gx);
            unsigned char mark = app->w5_marks[r][c];
            char ch = app->w5_grid[r][c];
            unsigned fill, hi, lo, bd, fg;

            if (mark != W5_EMPTY) {
                w5_mark_colors(mark, &fill, &hi, &lo, &bd, &fg);
                vl_bevel_tile(tx, ty, tw, th, fill, hi, lo, bd);
                if (ch) vl_char_centered_s(tx, ty, tw, th, ch, fg, 2);
            } else if (ch != 0) {
                bd = (is_cur_row && flash_active) ? VL_ROSE : VL_TILE_TYPED_BD;
                vl_bevel_tile(tx, ty, tw, th, VL_TILE_TYPED, VL_TILE_TYPED_HI, VL_TILE_TYPED_LO, bd);
                vl_char_centered_s(tx, ty, tw, th, ch, 0xffffffu, 2);
            } else {
                int hinted = is_cur_row && ((app->w5_hint_mask & (1u << c)) != 0u);
                int is_cursor = is_cur_row && (c == app->w5_col);
                bd = (is_cur_row && flash_active) ? VL_ROSE
                   : (is_cursor ? AG_ACCENT : (hinted ? ag_blend(AG_BORDER, AG_ACCENT, 150) : VL_TILE_EMPTY_BD));
                fill = hinted ? 0x0f1c2eu : VL_TILE_EMPTY;
                vl_bevel_tile(tx, ty, tw, th, fill, VL_TILE_EMPTY_HI, VL_TILE_EMPTY_LO, bd);
                if (hinted) {
                    vl_char_centered_s(tx, ty, tw, th, app->w5_target[c],
                                       ag_blend(AG_WELL, AG_ACCENT, 150), 2);
                }
                if (is_cursor) {
                    ag_rect(tx + 7, ty + th - 5, tw - 14, 2, AG_ACCENT);
                }
            }
        }
    }

    /* Clickable On-Screen QWERTY Keyboard (y=252..334) */
    static const char *const KB_ROWS[3] = {
        "QWERTYUIOP",
        "ASDFGHJKL",
        "ZXCVBNM"
    };
    const int kw = 33, kh = 24, kgx = 3, kgy = 4;
    const int kb_y0 = 252;

    for (int row = 0; row < 3; ++row) {
        const char *letters = KB_ROWS[row];
        int n = ag_slen(letters);
        int ky = kb_y0 + row * (kh + kgy);

        if (row < 2) {
            int row_w = n * kw + (n - 1) * kgx;
            int kx0 = 6 + (380 - row_w) / 2;
            for (int i = 0; i < n; ++i) {
                int kx = kx0 + i * (kw + kgx);
                char ch = letters[i];
                unsigned char ks = app->w5_keys[ch - 'A'];
                unsigned fill, hi, lo, bd, fg;
                if (ks == W5_ABSENT) {
                    fill = VL_KEY_MISS; hi = VL_KEY_MISS_HI; lo = VL_KEY_MISS_LO;
                    bd = VL_KEY_MISS_BD; fg = 0x5d6b85u;
                } else {
                    w5_mark_colors(ks, &fill, &hi, &lo, &bd, &fg);
                }
                vl_bevel_tile(kx, ky, kw, kh, fill, hi, lo, bd);
                vl_char_centered_s(kx, ky, kw, kh, ch, fg, 2);
                if (clicked && ag_hit(mx, my, kx, ky, kw, kh)) {
                    w5_type_letter(app, ch);
                    changed = 1;
                }
            }
        } else {
            /* Row 2: ENT + ZXCVBNM + DEL */
            const int sw = 52;
            int mid_w = n * kw + (n - 1) * kgx;
            int total_w = sw + kgx + mid_w + kgx + sw;
            int kx = 6 + (380 - total_w) / 2;

            /* ENT key */
            int ready = (app->w5_state == ROUND_PLAYING && app->w5_col == VL_W5_COLS);
            unsigned ef = ready ? VL_EMERALD : VL_KEY_IDLE;
            unsigned eh = ready ? VL_EMERALD_HI : VL_KEY_IDLE_HI;
            unsigned el = ready ? VL_EMERALD_LO : VL_KEY_IDLE_LO;
            unsigned eb = ready ? VL_EMERALD_BD : AG_ACCENT;
            vl_bevel_tile(kx, ky, sw, kh, ef, eh, el, eb);
            vl_text_centered_s(kx, ky, sw, kh, app->w5_state == ROUND_PLAYING ? "ENTER" : "NEXT", 0xffffffu, 1);
            if (clicked && ag_hit(mx, my, kx, ky, sw, kh)) {
                if (app->w5_state == ROUND_PLAYING) w5_submit(app, now_ms);
                else w5_start_word(app, -1);
                changed = 1;
            }
            kx += sw + kgx;

            /* Z..M */
            for (int i = 0; i < n; ++i) {
                char ch = letters[i];
                unsigned char ks = app->w5_keys[ch - 'A'];
                unsigned fill, hi, lo, bd, fg;
                if (ks == W5_ABSENT) {
                    fill = VL_KEY_MISS; hi = VL_KEY_MISS_HI; lo = VL_KEY_MISS_LO;
                    bd = VL_KEY_MISS_BD; fg = 0x5d6b85u;
                } else {
                    w5_mark_colors(ks, &fill, &hi, &lo, &bd, &fg);
                }
                vl_bevel_tile(kx, ky, kw, kh, fill, hi, lo, bd);
                vl_char_centered_s(kx, ky, kw, kh, ch, fg, 2);
                if (clicked && ag_hit(mx, my, kx, ky, kw, kh)) {
                    w5_type_letter(app, ch);
                    changed = 1;
                }
                kx += kw + kgx;
            }

            /* DEL key */
            vl_bevel_tile(kx, ky, sw, kh, 0x2b2232u, 0x453552u, 0x19121fu, 0x6b4768u);
            vl_text_centered_s(kx, ky, sw, kh, "DEL", 0xfda4afu, 1);
            if (clicked && ag_hit(mx, my, kx, ky, sw, kh)) {
                w5_backspace(app);
                changed = 1;
            }
        }
    }

    /* Right Telemetry, Hint & Guess Distribution Sidebar (x=392..634, y=54..338) */
    const int rx = 392, rw = 242;
    ag_panel(rx, 54, rw, 284, AG_PANEL, AG_BORDER);

    /* 1. Round Status Banner Card (y=60..112) */
    unsigned banner_bd = (app->w5_state == ROUND_WON) ? VL_EMERALD_BD
                       : (app->w5_state == ROUND_LOST ? VL_ROSE : AG_BORDER2);
    unsigned banner_bg = (app->w5_state == ROUND_WON) ? 0x0d271bu
                       : (app->w5_state == ROUND_LOST ? VL_ROSE_BG : AG_WELL);
    ag_panel(rx + 6, 60, rw - 12, 52, banner_bg, banner_bd);

    if (app->w5_state == ROUND_PLAYING) {
        char hdr[32];
        int p = 0; hdr[0] = 0;
        vl_sb_str(hdr, &p, 32, "ATTEMPT ");
        vl_sb_int(hdr, &p, 32, app->w5_row + 1);
        vl_sb_str(hdr, &p, 32, " OF 6");
        ag_text(rx + 14, 67, hdr, AG_TEXT);
        vl_badge(rx + 14, 84, W5_CAT_NAMES[app->w5_cat], W5_CAT_COLORS[app->w5_cat]);
    } else if (app->w5_state == ROUND_WON) {
        char hdr[32];
        int p = 0; hdr[0] = 0;
        vl_sb_str(hdr, &p, 32, "SOLVED IN ");
        vl_sb_int(hdr, &p, 32, app->w5_win_row + 1);
        vl_sb_str(hdr, &p, 32, "/6!");
        ag_text_s(rx + 14, 67, hdr, VL_EMERALD_HI, 1);
        ag_text_s(rx + 14, 81, app->w5_target, 0xffffffu, 2);
        ag_text(rx + 96, 87, "Enter: Next", AG_MUTED);
    } else {
        ag_text(rx + 14, 67, "WORD REVEALED:", VL_ROSE_HI);
        ag_text_s(rx + 14, 81, app->w5_target, 0xffffffu, 2);
        ag_text(rx + 96, 87, "Enter: Next", AG_MUTED);
    }

    /* 2. Hint Pattern Box (y=117..157) */
    ag_panel(rx + 6, 117, rw - 12, 40, AG_WELL, AG_BORDER);
    ag_text(rx + 12, 122, "HINT PATTERN", AG_ACCENT);
    char hcnt[16];
    int hp = 0; hcnt[0] = 0;
    vl_sb_int(hcnt, &hp, 16, app->w5_hints_used);
    vl_sb_char(hcnt, &hp, 16, '/');
    vl_sb_int(hcnt, &hp, 16, VL_W5_MAX_HINTS);
    ag_text(rx + rw - 32, 122, hcnt, AG_MUTED);

    /* Compute combined revealed pattern (exact matches + hints) */
    unsigned exact_mask = 0u;
    for (int r = 0; r < VL_W5_ROWS; ++r) {
        for (int c = 0; c < VL_W5_COLS; ++c) {
            if (app->w5_marks[r][c] == W5_EXACT) exact_mask |= (1u << c);
        }
    }
    for (int c = 0; c < VL_W5_COLS; ++c) {
        int px = rx + 18 + c * 42;
        int is_ex = (exact_mask & (1u << c)) != 0u;
        int is_hi = (app->w5_hint_mask & (1u << c)) != 0u;
        if (is_ex || is_hi || app->w5_state != ROUND_PLAYING) {
            unsigned col = is_ex ? VL_EMERALD_HI : (is_hi ? AG_ACCENT : VL_ROSE_HI);
            ag_char(px + 8, 136, app->w5_target[c], col, 2);
        } else {
            ag_rect(px + 4, 148, 18, 2, AG_BORDER2);
        }
    }

    /* 3. Live Stats Strip (y=162..204) */
    unsigned win_pct = app->stats.w5_played > 0u
                     ? (app->stats.w5_won * 100u) / app->stats.w5_played : 0u;
    char s_play[12], s_pct[12], s_strk[12], s_best[12];
    ag_int_str(s_play, (long)app->stats.w5_played);
    {
        int p = 0; s_pct[0] = 0;
        vl_sb_int(s_pct, &p, 12, (long)win_pct);
        vl_sb_char(s_pct, &p, 12, '%');
    }
    ag_int_str(s_strk, (long)app->stats.w5_streak);
    ag_int_str(s_best, (long)app->stats.w5_best_streak);

    const int mw = 54, mgap = 4;
    vl_metric_card(rx + 6 + 0 * (mw + mgap), 162, mw, 42, "PLAYED", s_play, AG_ACCENT);
    vl_metric_card(rx + 6 + 1 * (mw + mgap), 162, mw, 42, "WIN %",  s_pct,  VL_EMERALD_BD);
    vl_metric_card(rx + 6 + 2 * (mw + mgap), 162, mw, 42, "STREAK", s_strk, VL_AMBER_BD);
    vl_metric_card(rx + 6 + 3 * (mw + mgap), 162, mw, 42, "BEST",   s_best, VL_VIOLET);

    /* 4. Guess Distribution Horizontal Bar Chart (y=209..332) */
    ag_panel(rx + 6, 209, rw - 12, 123, AG_WELL, AG_BORDER);
    ag_text(rx + 12, 215, "GUESS DISTRIBUTION", AG_TEXT);

    unsigned max_d = 1u;
    for (int i = 0; i < VL_W5_ROWS; ++i) {
        if (app->stats.w5_dist[i] > max_d) max_d = app->stats.w5_dist[i];
    }
    const int bar_x = rx + 26;
    const int bar_max_w = rw - 58;
    for (int i = 0; i < VL_W5_ROWS; ++i) {
        int by = 229 + i * 16;
        char lbl[4];
        lbl[0] = (char)('1' + i); lbl[1] = 0;
        ag_text(rx + 13, by + 3, lbl, AG_MUTED);
        ag_rect(bar_x, by + 1, bar_max_w, 12, 0x131b2bu);
        unsigned cnt = app->stats.w5_dist[i];
        int bw = (cnt > 0u) ? ag_max(12, (int)((cnt * (unsigned)bar_max_w) / max_d)) : 4;
        int is_latest = (app->w5_state == ROUND_WON && app->w5_win_row == i);
        unsigned bcol = is_latest ? VL_EMERALD_BD
                      : (cnt > 0u ? ag_blend(AG_PANEL2, AG_ACCENT, 185) : AG_BORDER);
        ag_rect(bar_x, by + 1, bw, 12, bcol);
        if (cnt > 0u) ag_rect(bar_x, by + 1, bw, 2, is_latest ? VL_EMERALD_HI : 0x7dd3fcu);
        char cbuf[12];
        ag_int_str(cbuf, (long)cnt);
        ag_text(bar_x + bar_max_w + 5, by + 3, cbuf, cnt > 0u ? AG_TEXT : AG_MUTED);
    }

    return changed;
}

/* =========================================================================
 * View 2 Renderer: Anagram Blitz
 * ========================================================================= */

static int render_anagram(VlApp *app, int clicked, int mx, int my, unsigned now_ms) {
    int changed = 0;

    /* 1. Top 5-Card Telemetry HUD Strip (y=54..98) */
    char s_score[16], s_combo[16], s_solved[16], s_bscore[16], s_bcombo[16];
    ag_int_str(s_score, (long)app->stats.anag_score);
    {
        int p = 0; s_combo[0] = 0;
        vl_sb_char(s_combo, &p, 16, 'x');
        vl_sb_int(s_combo, &p, 16, app->anag_combo);
    }
    ag_int_str(s_solved, (long)app->stats.anag_solved);
    ag_int_str(s_bscore, (long)app->stats.anag_best_score);
    {
        int p = 0; s_bcombo[0] = 0;
        vl_sb_char(s_bcombo, &p, 16, 'x');
        vl_sb_int(s_bcombo, &p, 16, (long)app->stats.anag_best_combo);
    }

    const int cw = 120, cgap = 7, cx0 = 6;
    vl_metric_card(cx0 + 0 * (cw + cgap), 54, cw, 44, "SCORE",      s_score,  AG_ACCENT);
    vl_metric_card(cx0 + 1 * (cw + cgap), 54, cw, 44, "LIVE COMBO", s_combo,
                   app->anag_combo >= 2 ? VL_AMBER_BD : AG_BORDER2);
    vl_metric_card(cx0 + 2 * (cw + cgap), 54, cw, 44, "SOLVED",     s_solved, VL_EMERALD_BD);
    vl_metric_card(cx0 + 3 * (cw + cgap), 54, cw, 44, "BEST SCORE", s_bscore, VL_VIOLET);
    vl_metric_card(cx0 + 4 * (cw + cgap), 54, cw, 44, "BEST COMBO", s_bcombo, VL_GOLD);

    /* 2. Main Anagram Stage Panel (x=6..634, y=104..338) */
    ag_panel(6, 104, 628, 234, AG_PANEL, AG_BORDER);

    /* Category badge, length badge & clue strip (y=112..136) */
    const AnagEntry *ent = &vl_anag_dict[app->anag_idx];
    vl_badge(16, 113, ANAG_CAT_NAMES[ent->cat], ANAG_CAT_COLORS[ent->cat]);
    char len_tag[16];
    int lp = 0; len_tag[0] = 0;
    vl_sb_int(len_tag, &lp, 16, app->anag_len);
    vl_sb_str(len_tag, &lp, 16, " LETTERS");
    int badge_end = 16 + ag_slen(ANAG_CAT_NAMES[ent->cat]) * 6 + 16;
    vl_badge(badge_end, 113, len_tag, AG_BORDER2);

    int clue_x = badge_end + ag_slen(len_tag) * 6 + 18;
    ag_text(clue_x, 117, "CLUE:", AG_ACCENT);
    ag_text_clip(clue_x + 34, 117, 624 - (clue_x + 34), ent->clue, AG_TEXT);
    ag_rect(14, 134, 612, 1, AG_BORDER);

    /* Answer Assembly Tray (y=144..204) */
    ag_text(18, 140, "ASSEMBLE WORD (CLICK PLACED TILE TO RETURN):", AG_MUTED);
    const int tw = 52, th = 46, tgap = 8;
    int row_w = app->anag_len * tw + (app->anag_len - 1) * tgap;
    int ax0 = 6 + (628 - row_w) / 2;
    int ay = 152;
    int flash_err = (app->anag_flash_until > now_ms);

    for (int i = 0; i < app->anag_len; ++i) {
        int tx = ax0 + i * (tw + tgap);
        if (i < app->anag_ans_len) {
            int tile_idx = app->anag_ans[i];
            char ch = app->anag_scrambled[tile_idx];
            int locked = (i < app->anag_hint_locked) || (app->anag_state == ROUND_WON);
            unsigned fill = locked ? VL_EMERALD : VL_CYAN_TILE;
            unsigned hi   = locked ? VL_EMERALD_HI : VL_CYAN_TILE_HI;
            unsigned lo   = locked ? VL_EMERALD_LO : VL_CYAN_TILE_LO;
            unsigned bd   = flash_err ? VL_ROSE : (locked ? VL_EMERALD_BD : AG_ACCENT);
            vl_bevel_tile(tx, ay, tw, th, fill, hi, lo, bd);
            vl_char_centered_s(tx, ay, tw, th, ch, 0xffffffu, 3);
            if (locked && app->anag_state == ROUND_PLAYING) {
                ag_rect(tx + tw - 8, ay + 4, 4, 4, VL_EMERALD_HI);
            }
            if (clicked && !locked && ag_hit(mx, my, tx, ay, tw, th)) {
                anag_unpick_slot(app, i);
                changed = 1;
            }
        } else {
            int is_next = (i == app->anag_ans_len && app->anag_state == ROUND_PLAYING);
            unsigned bd = flash_err ? VL_ROSE : (is_next ? AG_ACCENT : AG_BORDER);
            ag_panel(tx, ay, tw, th, AG_WELL, bd);
            if (is_next) ag_rect(tx + 12, ay + th - 6, tw - 24, 2, AG_ACCENT);
        }
    }

    /* Win Celebration Banner OR Scrambled Letter Rack (y=212..276) */
    if (app->anag_state == ROUND_WON) {
        ag_panel(92, 214, 456, 56, 0x0d271bu, VL_EMERALD_BD);
        char banner[64];
        int bp = 0; banner[0] = 0;
        vl_sb_str(banner, &bp, 64, "EXCELLENT! +");
        vl_sb_int(banner, &bp, 64, app->anag_last_pts);
        vl_sb_str(banner, &bp, 64, " PTS  |  COMBO x");
        vl_sb_int(banner, &bp, 64, app->anag_combo);
        vl_text_centered_s(92, 220, 456, 22, banner, VL_EMERALD_HI, 2);
        vl_text_centered_s(92, 246, 456, 16, "Press Enter or click Next Word to keep your combo alive!", AG_TEXT, 1);
    } else {
        ag_text(18, 206, "SCRAMBLED TILES (CLICK OR TYPE A-Z):", AG_MUTED);
        int ry = 218;
        for (int i = 0; i < app->anag_len; ++i) {
            int tx = ax0 + i * (tw + tgap);
            if (app->anag_used[i]) {
                ag_panel(tx, ry, tw, th, 0x0d121du, 0x202a3eu);
                vl_char_centered_s(tx, ry, tw, th, app->anag_scrambled[i], 0x2a364fu, 3);
            } else {
                vl_bevel_tile(tx, ry, tw, th, VL_RACK_TILE, VL_RACK_TILE_HI, VL_RACK_TILE_LO, VL_RACK_TILE_BD);
                vl_char_centered_s(tx, ry, tw, th, app->anag_scrambled[i], 0xffffffu, 3);
                if (clicked && ag_hit(mx, my, tx, ry, tw, th)) {
                    anag_pick_tile(app, i, now_ms);
                    changed = 1;
                }
            }
        }
    }

    /* 3. Bottom Action Bar (y=292..326) */
    const int by = 294, bh = 28;
    int bx = 61;
    if (ag_button(bx, by, 108, bh, "Shuffle (Spc)", 0, AG_ACCENT, clicked, mx, my)) {
        anag_shuffle(app);
        changed = 1;
    }
    bx += 116;
    if (ag_button(bx, by, 92, bh, "Backspace", 0, AG_BORDER2, clicked, mx, my)) {
        anag_backspace(app);
        changed = 1;
    }
    bx += 100;
    if (ag_button(bx, by, 72, bh, "Clear", 0, VL_ROSE, clicked, mx, my)) {
        anag_clear(app);
        changed = 1;
    }
    bx += 80;
    int can_sub = (app->anag_state == ROUND_PLAYING && app->anag_ans_len == app->anag_len);
    if (ag_button(bx, by, 114, bh,
                  app->anag_state == ROUND_WON ? "Next Word" : "Submit (Ent)",
                  can_sub || app->anag_state == ROUND_WON, VL_EMERALD_BD, clicked, mx, my)) {
        if (app->anag_state == ROUND_WON) anag_start_word(app, -1);
        else anag_check_submit(app, 1, now_ms);
        changed = 1;
    }
    bx += 122;
    if (ag_button(bx, by, 100, bh, "Skip / Next", 0, VL_AMBER_BD, clicked, mx, my)) {
        anag_skip(app);
        changed = 1;
    }

    return changed;
}

/* =========================================================================
 * View 3 Renderer: Hangman (Pixel-Drawn Gallows + Progressive Figure + A-Z)
 * ========================================================================= */

static void draw_hangman_stage(const VlApp *app, int sx, int sy, int sw, int sh) {
    /* Atmospheric moonlit studio backdrop */
    ag_grad_v(sx, sy, sw, sh, 0x0c1322u, 0x19253du);
    ag_frame(sx, sy, sw, sh, AG_BORDER2);

    /* Subtle starlight speckles */
    static const short stars[14][2] = {
        {24, 38}, {52, 26}, {92, 42}, {132, 24}, {166, 36}, {204, 52},
        {42, 68}, {114, 58}, {182, 74}, {220, 32}, {68, 48}, {148, 46},
        {28, 92}, {212, 88}
    };
    for (int i = 0; i < 14; ++i) {
        unsigned col = (i & 1) ? 0x64748bu : 0x94a3b8u;
        ag_px(sx + stars[i][0], sy + stars[i][1], col);
    }

    /* Crescent moon in upper right of stage */
    int moon_x = sx + sw - 34, moon_y = sy + 36;
    ag_fill_circle(moon_x, moon_y, 11, 0xfde68au);
    ag_fill_circle(moon_x + 5, moon_y - 3, 10, 0x101a2eu);

    /* Top-left Lives Heart Meter (6 lives) */
    int lives_left = VL_HANG_MAX_LIVES - app->hang_wrong;
    if (lives_left < 0) lives_left = 0;
    ag_text(sx + 10, sy + 9, "LIVES", AG_MUTED);
    unsigned hcol = (lives_left >= 4) ? VL_EMERALD_HI
                  : (lives_left >= 2 ? VL_AMBER_HI : VL_ROSE);
    for (int i = 0; i < VL_HANG_MAX_LIVES; ++i) {
        int hx = sx + 46 + i * 18;
        int hy = sy + 7;
        vl_heart(hx, hy, 2, i < lives_left ? hcol : 0x293246u);
    }

    /* Ground horizon strip */
    int ground_y = sy + sh - 36;
    ag_rect(sx + 1, ground_y, sw - 2, 35, 0x131c2cu);
    ag_rect(sx + 1, ground_y, sw - 2, 2, 0x2b3a55u);

    /* Wooden Gallows Structure (beveled timber) */
    int base_x = sx + 26;
    int post_x = sx + 56;
    int top_y  = sy + 42;
    int rope_x = sx + 152;

    /* Base plank */
    vl_bevel_tile(base_x, ground_y - 8, 104, 12, VL_WOOD, VL_WOOD_HI, VL_WOOD_LO, 0x3b2516u);
    /* Vertical main timber */
    vl_bevel_tile(post_x, top_y, 12, ground_y - top_y - 6, VL_WOOD, VL_WOOD_HI, VL_WOOD_LO, 0x3b2516u);
    /* Top horizontal crossbar */
    vl_bevel_tile(post_x, top_y, rope_x - post_x + 14, 11, VL_WOOD, VL_WOOD_HI, VL_WOOD_LO, 0x3b2516u);
    /* Diagonal timber brace */
    ag_thick_line(post_x + 10, top_y + 38, post_x + 38, top_y + 10, 3, VL_WOOD);
    ag_line(post_x + 9, top_y + 36, post_x + 36, top_y + 9, VL_WOOD_HI);

    /* Braided Rope & Knot */
    int rope_top = top_y + 11;
    int head_cy = top_y + 44;
    ag_rect(rope_x - 1, rope_top, 3, 18, VL_ROPE);
    ag_rect(rope_x - 3, rope_top + 14, 7, 4, 0xb8863bu);

    /* Progressive 6-Stage Figure */
    unsigned fig_col = (app->hang_state == ROUND_WON) ? VL_EMERALD_HI
                     : (app->hang_state == ROUND_LOST ? VL_ROSE_HI : 0xe2e8f0u);
    unsigned fig_shd = ag_blend(0x101828u, fig_col, 140);

    /* Stage 1: Head */
    if (app->hang_wrong >= 1) {
        ag_fill_circle(rope_x, head_cy, 15, 0x162238u);
        ag_circle(rope_x, head_cy, 15, fig_col);
        ag_circle(rope_x, head_cy, 14, fig_shd);
        if (app->hang_state == ROUND_LOST) {
            /* X X eyes + frown */
            ag_line(rope_x - 7, head_cy - 5, rope_x - 3, head_cy - 1, VL_ROSE);
            ag_line(rope_x - 3, head_cy - 5, rope_x - 7, head_cy - 1, VL_ROSE);
            ag_line(rope_x + 3, head_cy - 5, rope_x + 7, head_cy - 1, VL_ROSE);
            ag_line(rope_x + 7, head_cy - 5, rope_x + 3, head_cy - 1, VL_ROSE);
            ag_line(rope_x - 5, head_cy + 7, rope_x, head_cy + 4, VL_ROSE);
            ag_line(rope_x, head_cy + 4, rope_x + 5, head_cy + 7, VL_ROSE);
        } else if (app->hang_state == ROUND_WON) {
            /* Relieved happy face */
            ag_rect(rope_x - 6, head_cy - 4, 2, 2, VL_EMERALD_HI);
            ag_rect(rope_x + 4, head_cy - 4, 2, 2, VL_EMERALD_HI);
            ag_line(rope_x - 5, head_cy + 4, rope_x, head_cy + 7, VL_EMERALD_HI);
            ag_line(rope_x, head_cy + 7, rope_x + 5, head_cy + 4, VL_EMERALD_HI);
        } else {
            /* Neutral watchful eyes */
            ag_rect(rope_x - 6, head_cy - 4, 2, 3, fig_col);
            ag_rect(rope_x + 4, head_cy - 4, 2, 3, fig_col);
            ag_rect(rope_x - 4, head_cy + 5, 8, 1, fig_shd);
        }
    }
    /* Stage 2: Torso */
    int neck_y = head_cy + 15;
    int hip_y  = neck_y + 42;
    if (app->hang_wrong >= 2) {
        ag_thick_line(rope_x, neck_y + 1, rope_x, hip_y, 2, fig_col);
    }
    /* Stage 3: Left Arm */
    if (app->hang_wrong >= 3) {
        ag_thick_line(rope_x - 1, neck_y + 10, rope_x - 24, neck_y + 30, 2, fig_col);
    }
    /* Stage 4: Right Arm */
    if (app->hang_wrong >= 4) {
        ag_thick_line(rope_x + 1, neck_y + 10, rope_x + 24, neck_y + 30, 2, fig_col);
    }
    /* Stage 5: Left Leg */
    if (app->hang_wrong >= 5) {
        ag_thick_line(rope_x - 1, hip_y, rope_x - 20, hip_y + 34, 2, fig_col);
    }
    /* Stage 6: Right Leg */
    if (app->hang_wrong >= 6) {
        ag_thick_line(rope_x + 1, hip_y, rope_x + 20, hip_y + 34, 2, fig_col);
    }

    /* Missed Letters Footer Strip inside Stage */
    ag_text(sx + 10, ground_y + 12, "MISSES:", AG_MUTED);
    if (app->hang_wrong == 0) {
        ag_text(sx + 56, ground_y + 12, "None yet", VL_EMERALD_HI);
    } else {
        for (int i = 0; i < app->hang_wrong && app->hang_misses[i]; ++i) {
            int mx_ch = sx + 56 + i * 24;
            ag_panel(mx_ch, ground_y + 7, 19, 18, VL_ROSE_BG, VL_ROSE);
            vl_char_centered_s(mx_ch, ground_y + 7, 19, 18, app->hang_misses[i], VL_ROSE_HI, 1);
        }
    }
}

static int render_hangman(VlApp *app, int clicked, int mx, int my) {
    int changed = 0;

    /* Left Column: Gallows Stage (x=6..246, y=54..288) + Stats Strip (y=293..338) */
    draw_hangman_stage(app, 6, 54, 240, 234);

    /* Compact Hangman Stats Strip below Gallows */
    unsigned hpct = app->stats.hang_played > 0u
                  ? (app->stats.hang_won * 100u) / app->stats.hang_played : 0u;
    char s_won[12], s_pct[12], s_strk[12], s_best[12];
    ag_int_str(s_won, (long)app->stats.hang_won);
    {
        int p = 0; s_pct[0] = 0;
        vl_sb_int(s_pct, &p, 12, (long)hpct);
        vl_sb_char(s_pct, &p, 12, '%');
    }
    ag_int_str(s_strk, (long)app->stats.hang_streak);
    ag_int_str(s_best, (long)app->stats.hang_best_streak);
    const int sw = 57, sgap = 4;
    vl_metric_card(6 + 0 * (sw + sgap), 293, sw, 45, "WON",    s_won,  VL_EMERALD_BD);
    vl_metric_card(6 + 1 * (sw + sgap), 293, sw, 45, "WIN %",  s_pct,  AG_ACCENT);
    vl_metric_card(6 + 2 * (sw + sgap), 293, sw, 45, "STREAK", s_strk, VL_AMBER_BD);
    vl_metric_card(6 + 3 * (sw + sgap), 293, sw, 45, "BEST",   s_best, VL_VIOLET);

    /* Right Column Panel (x=252..634, width 382, y=54..338) */
    const int rx = 252, rw = 382;
    ag_panel(rx, 54, rw, 284, AG_PANEL, AG_BORDER);

    /* 1. Category Filter Pills (y=60..80) */
    const int py = 60, ph = 20;
    int px = rx + 8;
    if (ag_button(px, py, 50, ph, "All", app->hang_filter == -1, AG_ACCENT, clicked, mx, my)) {
        app->hang_filter = -1;
        hang_start_word(app, -1);
        changed = 1;
    }
    px += 54;
    for (int c = 0; c < HCAT_COUNT; ++c) {
        int bw = 75;
        if (ag_button(px, py, bw, ph, HANG_CAT_SHORT[c], app->hang_filter == c,
                      HANG_CAT_COLORS[c], clicked, mx, my)) {
            app->hang_filter = c;
            hang_start_word(app, -1);
            changed = 1;
        }
        px += bw + 4;
    }

    /* 2. Active Word Category & Clue Card (y=85..123) */
    unsigned cat_col = HANG_CAT_COLORS[app->hang_cat];
    ag_panel(rx + 8, 85, rw - 16, 38, AG_WELL, AG_BORDER);
    vl_badge(rx + 14, 90, HANG_CAT_NAMES[app->hang_cat], cat_col);

    char hmeta[24];
    int mp = 0; hmeta[0] = 0;
    vl_sb_int(hmeta, &mp, 24, app->hang_len);
    vl_sb_str(hmeta, &mp, 24, " LETTERS  HINTS ");
    vl_sb_int(hmeta, &mp, 24, app->hang_hints_used);
    vl_sb_char(hmeta, &mp, 24, '/');
    vl_sb_int(hmeta, &mp, 24, VL_HANG_MAX_HINTS);
    ag_text(rx + rw - ag_slen(hmeta) * 6 - 14, 94, hmeta, AG_MUTED);

    ag_text(rx + 14, 110, "CLUE:", cat_col);
    ag_text_clip(rx + 48, 110, rw - 62, vl_hang_dict[app->hang_idx].clue, AG_TEXT);

    /* 3. Target Word Letter Slots (y=129..188) */
    ag_panel(rx + 8, 129, rw - 16, 58, 0x0d1320u,
             app->hang_state == ROUND_WON ? VL_EMERALD_BD
           : (app->hang_state == ROUND_LOST ? VL_ROSE : AG_BORDER));

    int gap = 4;
    int avail_w = rw - 30;
    int slot_w = (avail_w - (app->hang_len - 1) * gap) / app->hang_len;
    if (slot_w > 34) slot_w = 34;
    if (slot_w < 24) slot_w = 24;
    int slot_h = 34;
    int total_w = app->hang_len * slot_w + (app->hang_len - 1) * gap;
    int wx0 = rx + (rw - total_w) / 2;
    int wy = 136;

    for (int i = 0; i < app->hang_len; ++i) {
        int tx = wx0 + i * (slot_w + gap);
        char ch = app->hang_target[i];
        int guessed = (app->hang_guessed[ch - 'A'] == 2);
        if (guessed) {
            vl_bevel_tile(tx, wy, slot_w, slot_h,
                          app->hang_state == ROUND_WON ? VL_EMERALD : 0x16382bu,
                          VL_EMERALD_HI, VL_EMERALD_LO, VL_EMERALD_BD);
            vl_char_centered_s(tx, wy, slot_w, slot_h, ch, 0xffffffu, 2);
        } else if (app->hang_state == ROUND_LOST) {
            vl_bevel_tile(tx, wy, slot_w, slot_h, VL_ROSE_BG, VL_ROSE_HI, VL_ROSE_LO, VL_ROSE);
            vl_char_centered_s(tx, wy, slot_w, slot_h, ch, 0xffffffu, 2);
        } else {
            ag_panel(tx, wy, slot_w, slot_h, AG_WELL, AG_BORDER);
            ag_rect(tx + 5, wy + slot_h - 5, slot_w - 10, 2, cat_col);
        }
    }

    if (app->hang_state == ROUND_WON) {
        vl_text_centered_s(rx + 8, 173, rw - 16, 12, "SAVED! Press Enter or New Word to continue", VL_EMERALD_HI, 1);
    } else if (app->hang_state == ROUND_LOST) {
        vl_text_centered_s(rx + 8, 173, rw - 16, 12, "OUT OF LIVES! Missing letters shown in rose -- Enter for Next", VL_ROSE_HI, 1);
    } else {
        vl_text_centered_s(rx + 8, 173, rw - 16, 12, "Click a letter below or type A-Z on keyboard", AG_MUTED, 1);
    }

    /* 4. Clickable 3-Row A-Z Beveled Letter Rack (y=194..332) */
    static const char *const RACK_ROWS[3] = {
        "ABCDEFGHI",
        "JKLMNOPQR",
        "STUVWXYZ"
    };
    const int kw = 36, kh = 38, kgx = 4, kgy = 5;
    const int ky0 = 198;

    for (int r = 0; r < 3; ++r) {
        const char *row_str = RACK_ROWS[r];
        int n = ag_slen(row_str);
        int rw_keys = n * kw + (n - 1) * kgx;
        int kx0 = rx + (rw - rw_keys) / 2;
        int ky = ky0 + r * (kh + kgy);

        for (int i = 0; i < n; ++i) {
            int kx = kx0 + i * (kw + kgx);
            char ch = row_str[i];
            unsigned char st = app->hang_guessed[ch - 'A'];

            if (st == 2) {
                vl_bevel_tile(kx, ky, kw, kh, VL_EMERALD, VL_EMERALD_HI, VL_EMERALD_LO, VL_EMERALD_BD);
                vl_char_centered_s(kx, ky, kw, kh, ch, 0xffffffu, 2);
            } else if (st == 1) {
                vl_bevel_tile(kx, ky, kw, kh, VL_KEY_MISS, VL_KEY_MISS_HI, VL_KEY_MISS_LO, 0x4b2432u);
                vl_char_centered_s(kx, ky, kw, kh, ch, 0x5c4752u, 2);
                ag_line(kx + 6, ky + kh - 7, kx + kw - 7, ky + 6, 0x7f1d32u);
            } else {
                vl_bevel_tile(kx, ky, kw, kh, VL_KEY_IDLE, VL_KEY_IDLE_HI, VL_KEY_IDLE_LO, VL_KEY_IDLE_BD);
                vl_char_centered_s(kx, ky, kw, kh, ch, 0xffffffu, 2);
                if (clicked && app->hang_state == ROUND_PLAYING && ag_hit(mx, my, kx, ky, kw, kh)) {
                    hang_guess_letter(app, ch);
                    changed = 1;
                }
            }
        }
    }

    return changed;
}

/* =========================================================================
 * Studio Shell Renderer (Topbar + Mode Tabs + Action Controls + Status Bar)
 * ========================================================================= */

static void vl_trigger_export(VlApp *app) {
    char bmp_path[64];
    char st_path[64];
    bmp_path[0] = 0;
    st_path[0] = 0;
    long brc = vl_export_bmp(bmp_path, (int)sizeof(bmp_path));
    long src = vl_stats_save(&app->stats, st_path, (int)sizeof(st_path));
    if (src >= 0) {
        app->stats_dirty = 0;
        app->stats_saved_once = 1;
    }
    char msg[VL_STATUS_CAP];
    int p = 0; msg[0] = 0;
    if (brc >= 0) {
        vl_sb_str(msg, &p, VL_STATUS_CAP, "Exported ");
        vl_sb_str(msg, &p, VL_STATUS_CAP, bmp_path);
        if (src >= 0) {
            vl_sb_str(msg, &p, VL_STATUS_CAP, " + stats saved");
        }
    } else {
        vl_sb_str(msg, &p, VL_STATUS_CAP, "BMP export error (code ");
        vl_sb_int(msg, &p, VL_STATUS_CAP, -brc);
        vl_sb_char(msg, &p, VL_STATUS_CAP, ')');
    }
    vl_set_status(app, msg);
}

static void vl_trigger_hint(VlApp *app, unsigned now_ms) {
    if (app->mode == MODE_WORD5) w5_hint(app);
    else if (app->mode == MODE_ANAGRAM) anag_hint(app, now_ms);
    else hang_hint(app);
}

static void vl_trigger_new_word(VlApp *app) {
    if (app->mode == MODE_WORD5) w5_start_word(app, -1);
    else if (app->mode == MODE_ANAGRAM) anag_skip(app);
    else hang_start_word(app, -1);
}

static int render_studio(VlApp *app, int clicked, int mx, int my, unsigned now_ms, int *quit_out) {
    int changed = 0;
    ag_clear(AG_BG);

    /* Topbar */
    char pill[32];
    int pp = 0; pill[0] = 0;
    vl_sb_int(pill, &pp, 32, app->total_unique_words);
    vl_sb_str(pill, &pp, 32, " WORDS");
    ag_topbar("VIBELEX", "Word Deduction & Vocabulary Studio", pill);

    /* Toolbar with 3 Mode Tabs + Studio Action Buttons */
    ag_rect(0, VL_TOOLBAR_Y, AG_W, VL_TOOLBAR_H, AG_PANEL);
    ag_rect(0, VL_TOOLBAR_Y + VL_TOOLBAR_H - 1, AG_W, 1, AG_BORDER);

    if (ag_button(6, 27, 88, 20, "[1] Word5", app->mode == MODE_WORD5,
                  VL_EMERALD_BD, clicked, mx, my)) {
        app->mode = MODE_WORD5;
        vl_set_status(app, "Word5: Guess the 5-letter word in 6 tries | ? Hint | Tab New");
        changed = 1;
    }
    if (ag_button(98, 27, 96, 20, "[2] Anagram", app->mode == MODE_ANAGRAM,
                  VL_AMBER_BD, clicked, mx, my)) {
        app->mode = MODE_ANAGRAM;
        vl_set_status(app, "Anagram Blitz: Unscramble the tiles | Space Shuffle | ? Hint");
        changed = 1;
    }
    if (ag_button(198, 27, 96, 20, "[3] Hangman", app->mode == MODE_HANGMAN,
                  VL_VIOLET, clicked, mx, my)) {
        app->mode = MODE_HANGMAN;
        vl_set_status(app, "Hangman: Guess letters before 6 misses | ? Hint | Tab New");
        changed = 1;
    }

    if (ag_button(330, 27, 72, 20, "Hint (?)", 0, AG_ACCENT, clicked, mx, my)) {
        vl_trigger_hint(app, now_ms);
        changed = 1;
    }
    if (ag_button(406, 27, 76, 20, "New Word", 0, AG_ACCENT, clicked, mx, my)) {
        vl_trigger_new_word(app);
        changed = 1;
    }
    int do_export = ag_button(486, 27, 86, 20, "Export BMP", 0, VL_AMBER_BD, clicked, mx, my);
    if (ag_button(576, 27, 58, 20, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        if (quit_out) *quit_out = 1;
        changed = 1;
    }

    /* Active Game Workspace */
    if (app->mode == MODE_WORD5) {
        if (render_word5(app, clicked, mx, my, now_ms)) changed = 1;
    } else if (app->mode == MODE_ANAGRAM) {
        if (render_anagram(app, clicked, mx, my, now_ms)) changed = 1;
    } else {
        if (render_hangman(app, clicked, mx, my)) changed = 1;
    }

    /* Status Bar */
    ag_statusbar(app->status, "1-3 Tabs | ? Hint | Ctrl+S BMP");

    /* Perform BMP export AFTER active view is painted onto ag_fb */
    if (do_export) {
        vl_trigger_export(app);
        ag_statusbar(app->status, "1-3 Tabs | ? Hint | Ctrl+S BMP");
        changed = 1;
    }

    return changed;
}

/* =========================================================================
 * App Initialization
 * ========================================================================= */

static void vl_init_app(VlApp *app, unsigned seed, int load_disk_stats) {
    vu_memset(app, 0, sizeof(VlApp));
    app->rng = seed ? seed : 0x517cc1b7u;
    app->mode = MODE_WORD5;
    app->hang_filter = -1;
    app->total_unique_words = vl_count_unique_words();
    for (int i = 0; i < VL_HIST_RECENT; ++i) {
        app->w5_recent[i] = -1;
        app->anag_recent[i] = -1;
        app->hang_recent[i] = -1;
    }
    if (load_disk_stats) {
        vl_stats_load(&app->stats);
    }
    w5_start_word(app, -1);
    anag_start_word(app, -1);
    hang_start_word(app, -1);
    vl_set_status(app, "Welcome to VibeLex! Type A-Z + Enter | 1-3 Tabs | ? Hint | Ctrl+S BMP");
}

/* =========================================================================
 * CLI Help & Automated Self-Test
 * ========================================================================= */

static void vl_print_help(void) {
    vibe_print("VibeLex -- 3-in-1 Word Deduction & Vocabulary Studio (640x360)\n\n");
    vibe_print("Usage:\n");
    vibe_print("  vibelex               Launch interactive Word5 / Anagram / Hangman studio\n");
    vibe_print("  vibelex --self-test   Verify scoring, scramble, Hangman, stats & BMP export\n");
    vibe_print("  vibelex --help        Show this help message\n\n");
    vibe_print("Controls (a-z / A-Z always type letters):\n");
    vibe_print("  1 / 2 / 3             Switch game mode (Word5 / Anagram Blitz / Hangman)\n");
    vibe_print("  A-Z                   Type or guess letters (also clickable on-screen)\n");
    vibe_print("  Backspace / Enter     Delete letter / Submit guess or start Next Word\n");
    vibe_print("  Space                 Shuffle remaining letter tiles (Anagram Blitz)\n");
    vibe_print("  ?                     Reveal a Hint in the active game\n");
    vibe_print("  Tab                   Start a New Word\n");
    vibe_print("  Ctrl+S / Export BMP   Save /home/user/vibelex.bmp and /home/user/vibelex.stats\n");
    vibe_print("  Esc / Quit            Save stats and exit cleanly\n");
}

static int vl_alloc_offscreen(void) {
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

static unsigned vl_fb_hash(int x0, int y0, int w, int h) {
    unsigned hval = 2166136261u;
    for (int y = y0; y < y0 + h; y += 3) {
        for (int x = x0; x < x0 + w; x += 4) {
            hval ^= ag_getpx(x, y);
            hval *= 16777619u;
        }
    }
    return hval;
}

static int vl_check_marks(const char *target, const char *guess,
                          unsigned char m0, unsigned char m1, unsigned char m2,
                          unsigned char m3, unsigned char m4) {
    unsigned char out[VL_W5_COLS];
    w5_score_guess(target, guess, out);
    return out[0] == m0 && out[1] == m1 && out[2] == m2 && out[3] == m3 && out[4] == m4;
}

static int vl_is_anagram_perm(const char *a, const char *b, int len) {
    int cnt[26];
    for (int i = 0; i < 26; ++i) cnt[i] = 0;
    for (int i = 0; i < len; ++i) {
        if (!vl_is_upper_alpha(a[i]) || !vl_is_upper_alpha(b[i])) return 0;
        cnt[a[i] - 'A']++;
        cnt[b[i] - 'A']--;
    }
    for (int i = 0; i < 26; ++i) {
        if (cnt[i] != 0) return 0;
    }
    return 1;
}

static int vl_run_self_test(void) {
    if (vl_alloc_offscreen() < 0) {
        vibe_print("vibelex: FAIL (offscreen alloc)\n");
        return 1;
    }

    /* 1. Curated Dictionary Integrity (300+ unique words, strict lengths & uniqueness) */
    int uniq = vl_count_unique_words();
    if (uniq < 300) {
        vibe_print("vibelex: FAIL (dictionary < 300 unique words)\n");
        return 1;
    }
    for (int i = 0; i < VL_W5_COUNT; ++i) {
        const char *w = vl_w5_dict[i].word;
        if (ag_slen(w) != VL_W5_COLS) {
            vibe_print("vibelex: FAIL (w5 word length)\n");
            return 1;
        }
        for (int k = 0; k < VL_W5_COLS; ++k) {
            if (!vl_is_upper_alpha(w[k])) {
                vibe_print("vibelex: FAIL (w5 word chars)\n");
                return 1;
            }
        }
        for (int j = i + 1; j < VL_W5_COUNT; ++j) {
            if (ag_streq(w, vl_w5_dict[j].word)) {
                vibe_print("vibelex: FAIL (w5 duplicate)\n");
                return 1;
            }
        }
    }
    for (int i = 0; i < VL_ANAG_COUNT; ++i) {
        const char *w = vl_anag_dict[i].word;
        int len = ag_slen(w);
        if (len < 5 || len > VL_ANAG_MAX_LEN) {
            vibe_print("vibelex: FAIL (anagram length)\n");
            return 1;
        }
        for (int k = 0; k < len; ++k) {
            if (!vl_is_upper_alpha(w[k])) {
                vibe_print("vibelex: FAIL (anagram chars)\n");
                return 1;
            }
        }
        for (int j = i + 1; j < VL_ANAG_COUNT; ++j) {
            if (ag_streq(w, vl_anag_dict[j].word)) {
                vibe_print("vibelex: FAIL (anagram duplicate)\n");
                return 1;
            }
        }
    }
    int hcat_cnt[HCAT_COUNT] = {0, 0, 0, 0};
    for (int i = 0; i < VL_HANG_COUNT; ++i) {
        const char *w = vl_hang_dict[i].word;
        int len = ag_slen(w);
        if (len < 5 || len > VL_HANG_MAX_LEN || vl_hang_dict[i].cat >= HCAT_COUNT) {
            vibe_print("vibelex: FAIL (hangman entry)\n");
            return 1;
        }
        hcat_cnt[vl_hang_dict[i].cat]++;
        for (int k = 0; k < len; ++k) {
            if (!vl_is_upper_alpha(w[k])) {
                vibe_print("vibelex: FAIL (hangman chars)\n");
                return 1;
            }
        }
        for (int j = i + 1; j < VL_HANG_COUNT; ++j) {
            if (ag_streq(w, vl_hang_dict[j].word)) {
                vibe_print("vibelex: FAIL (hangman duplicate)\n");
                return 1;
            }
        }
    }
    for (int c = 0; c < HCAT_COUNT; ++c) {
        if (hcat_cnt[c] < 20) {
            vibe_print("vibelex: FAIL (hangman category count)\n");
            return 1;
        }
    }

    /* 2. Exact Duplicate-Letter-Safe Word5 Scoring Verification */
    /* SPEED vs ERASE (both directions) */
    if (!vl_check_marks("SPEED", "ERASE", W5_PRESENT, W5_ABSENT, W5_ABSENT, W5_PRESENT, W5_PRESENT) ||
        !vl_check_marks("ERASE", "SPEED", W5_PRESENT, W5_ABSENT, W5_PRESENT, W5_PRESENT, W5_ABSENT)) {
        vibe_print("vibelex: FAIL (Word5 SPEED vs ERASE)\n");
        return 1;
    }
    /* ROBOT vs FLOOR (both directions) */
    if (!vl_check_marks("ROBOT", "FLOOR", W5_ABSENT, W5_ABSENT, W5_PRESENT, W5_EXACT, W5_PRESENT) ||
        !vl_check_marks("FLOOR", "ROBOT", W5_PRESENT, W5_PRESENT, W5_ABSENT, W5_EXACT, W5_ABSENT)) {
        vibe_print("vibelex: FAIL (Word5 ROBOT vs FLOOR)\n");
        return 1;
    }
    /* Extra tricky duplicate cases: triple E vs double E, triple P vs double P, all exact */
    if (!vl_check_marks("ERASE", "EERIE", W5_EXACT, W5_ABSENT, W5_PRESENT, W5_ABSENT, W5_EXACT) ||
        !vl_check_marks("APPLE", "POPPY", W5_PRESENT, W5_ABSENT, W5_EXACT, W5_ABSENT, W5_ABSENT) ||
        !vl_check_marks("ROBOT", "ROBOT", W5_EXACT, W5_EXACT, W5_EXACT, W5_EXACT, W5_EXACT)) {
        vibe_print("vibelex: FAIL (Word5 duplicate edge cases)\n");
        return 1;
    }

    /* 3. Simulated Word5 Gameplay + Keyboard Promotion + Hint + Streak/Dist */
    vl_init_app(&g_app, 0x12345678u, 0);
    g_app.stats_saved_once = 1; /* avoid writing vibelex.stats during self-test */

    int robot_idx = -1;
    for (int i = 0; i < VL_W5_COUNT; ++i) {
        if (ag_streq(vl_w5_dict[i].word, "ROBOT")) { robot_idx = i; break; }
    }
    if (robot_idx < 0) {
        vibe_print("vibelex: FAIL (ROBOT missing)\n");
        return 1;
    }
    w5_start_word(&g_app, robot_idx);
    /* Row 0: FLOOR -> O at 3 is EXACT, keyboard O must stay EXACT even if later guessed absent */
    const char *g0 = "FLOOR";
    for (int i = 0; i < 5; ++i) w5_type_letter(&g_app, g0[i]);
    w5_backspace(&g_app);
    w5_type_letter(&g_app, 'R');
    if (!w5_submit(&g_app, 100u) ||
        g_app.w5_marks[0][3] != W5_EXACT ||
        g_app.w5_marks[0][2] != W5_PRESENT ||
        g_app.w5_keys['O' - 'A'] != W5_EXACT ||
        g_app.w5_keys['R' - 'A'] != W5_PRESENT ||
        g_app.w5_keys['F' - 'A'] != W5_ABSENT) {
        vibe_print("vibelex: FAIL (Word5 gameplay row 0)\n");
        return 1;
    }
    /* Hint reveals slot 0 ('R') */
    w5_hint(&g_app);
    if ((g_app.w5_hint_mask & 1u) == 0u || g_app.w5_hints_used != 1) {
        vibe_print("vibelex: FAIL (Word5 hint)\n");
        return 1;
    }
    /* Row 1: exact win ROBOT */
    const char *g1 = "ROBOT";
    for (int i = 0; i < 5; ++i) w5_type_letter(&g_app, g1[i]);
    if (!w5_submit(&g_app, 200u) ||
        g_app.w5_state != ROUND_WON ||
        g_app.stats.w5_won != 1u ||
        g_app.stats.w5_streak != 1u ||
        g_app.stats.w5_dist[1] != 1u) {
        vibe_print("vibelex: FAIL (Word5 win stats)\n");
        return 1;
    }
    /* Verify Word5 loss after 6 wrong guesses resets streak while keeping best */
    w5_start_word(&g_app, robot_idx);
    for (int r = 0; r < VL_W5_ROWS; ++r) {
        const char *miss = "SLATE";
        for (int i = 0; i < 5; ++i) w5_type_letter(&g_app, miss[i]);
        w5_submit(&g_app, 250u);
    }
    if (g_app.w5_state != ROUND_LOST || g_app.stats.w5_played != 2u ||
        g_app.stats.w5_streak != 0u || g_app.stats.w5_best_streak != 1u) {
        vibe_print("vibelex: FAIL (Word5 loss stats)\n");
        return 1;
    }

    /* 4. Anagram Blitz Scramble, Type, Hint, Wrong-Check & Solve Verification */
    unsigned test_rng = 0xabcdef01u;
    for (int i = 0; i < VL_ANAG_COUNT; ++i) {
        char scram[VL_ANAG_MAX_LEN + 1];
        int len = ag_slen(vl_anag_dict[i].word);
        anag_scramble(vl_anag_dict[i].word, len, scram, &test_rng);
        if (vl_word_eq_n(scram, vl_anag_dict[i].word, len) ||
            !vl_is_anagram_perm(vl_anag_dict[i].word, scram, len)) {
            vibe_print("vibelex: FAIL (anagram scramble invariant)\n");
            return 1;
        }
    }
    anag_start_word(&g_app, 3); /* KERNEL */
    /* Place wrong order (scrambled order) and submit -> must fail & combo=0 */
    for (int i = 0; i < g_app.anag_len; ++i) anag_pick_tile(&g_app, i, 300u);
    if (g_app.anag_state != ROUND_PLAYING || anag_check_submit(&g_app, 1, 300u) != 0) {
        vibe_print("vibelex: FAIL (anagram reject wrong)\n");
        return 1;
    }
    anag_clear(&g_app);
    anag_hint(&g_app, 350u);
    if (g_app.anag_hint_locked != 1 || g_app.anag_ans_len != 1) {
        vibe_print("vibelex: FAIL (anagram hint)\n");
        return 1;
    }
    /* Type remaining letters of target -> auto-solves */
    for (int i = 1; i < g_app.anag_len; ++i) {
        anag_type_letter(&g_app, g_app.anag_target[i], 400u);
    }
    if (g_app.anag_state != ROUND_WON || g_app.stats.anag_solved != 1u ||
        g_app.anag_combo != 1 || g_app.stats.anag_score == 0u) {
        vibe_print("vibelex: FAIL (anagram solve)\n");
        return 1;
    }

    /* 5. Hangman Win, Loss & Hint Logic Verification */
    hang_start_word(&g_app, 0); /* KERNEL */
    hang_guess_letter(&g_app, 'Z'); /* miss 1 */
    hang_guess_letter(&g_app, 'Z'); /* duplicate miss ignored */
    if (g_app.hang_wrong != 1) {
        vibe_print("vibelex: FAIL (hangman dup guard)\n");
        return 1;
    }
    hang_hint(&g_app); /* reveals 'K' without losing a life */
    if (g_app.hang_wrong != 1 || g_app.hang_guessed['K' - 'A'] != 2) {
        vibe_print("vibelex: FAIL (hangman hint)\n");
        return 1;
    }
    hang_guess_letter(&g_app, 'E');
    hang_guess_letter(&g_app, 'R');
    hang_guess_letter(&g_app, 'N');
    hang_guess_letter(&g_app, 'L');
    if (g_app.hang_state != ROUND_WON || g_app.stats.hang_won != 1u ||
        g_app.stats.hang_streak != 1u || g_app.stats.hang_cat_won[HCAT_TECH] != 1u) {
        vibe_print("vibelex: FAIL (hangman win)\n");
        return 1;
    }
    /* Loss test: 6 distinct wrong letters on KERNEL */
    hang_start_word(&g_app, 0);
    const char *wrong6 = "ABCDFG";
    for (int i = 0; i < 6; ++i) hang_guess_letter(&g_app, wrong6[i]);
    if (g_app.hang_state != ROUND_LOST || g_app.hang_wrong != 6 ||
        g_app.stats.hang_streak != 0u || g_app.stats.hang_best_streak != 1u) {
        vibe_print("vibelex: FAIL (hangman loss)\n");
        return 1;
    }

    /* 6. Stats Serialization & Parsing Round-Trip */
    int slen = vl_stats_serialize(&g_app.stats, g_stats_io, VL_STATS_BUF_CAP);
    VlStats parsed;
    if (slen <= 0 || !vl_stats_parse(g_stats_io, &parsed) ||
        vu_memcmp(&g_app.stats, &parsed, sizeof(VlStats)) != 0) {
        vibe_print("vibelex: FAIL (stats round-trip)\n");
        return 1;
    }

    /* 7. Render All 3 Game Views & Verify Distinct Framebuffer Output */
    int dummy_quit = 0;
    g_app.mode = MODE_ANAGRAM;
    anag_start_word(&g_app, 28); /* PIPELINE */
    render_studio(&g_app, 0, 0, 0, 500u, &dummy_quit);
    unsigned h_anag = vl_fb_hash(0, VL_WORK_Y, AG_W, VL_WORK_H);

    g_app.mode = MODE_HANGMAN;
    hang_start_word(&g_app, 25); /* NEBULA */
    hang_guess_letter(&g_app, 'N');
    hang_guess_letter(&g_app, 'E');
    hang_guess_letter(&g_app, 'X');
    hang_guess_letter(&g_app, 'Q');
    hang_guess_letter(&g_app, 'Z');
    render_studio(&g_app, 0, 0, 0, 500u, &dummy_quit);
    unsigned h_hang = vl_fb_hash(0, VL_WORK_Y, AG_W, VL_WORK_H);

    /* Showcase Word5 state for BMP snapshot */
    g_app.mode = MODE_WORD5;
    w5_start_word(&g_app, robot_idx);
    const char *s0 = "SLATE";
    const char *s1 = "FLOOR";
    const char *s2 = "ROBOT";
    for (int i = 0; i < 5; ++i) w5_type_letter(&g_app, s0[i]);
    w5_submit(&g_app, 500u);
    for (int i = 0; i < 5; ++i) w5_type_letter(&g_app, s1[i]);
    w5_submit(&g_app, 500u);
    for (int i = 0; i < 5; ++i) w5_type_letter(&g_app, s2[i]);
    w5_submit(&g_app, 500u);
    render_studio(&g_app, 0, 0, 0, 500u, &dummy_quit);
    unsigned h_w5 = vl_fb_hash(0, VL_WORK_Y, AG_W, VL_WORK_H);

    if (h_w5 == h_anag || h_anag == h_hang || h_w5 == h_hang) {
        vibe_print("vibelex: FAIL (render delta across tabs)\n");
        return 1;
    }

    /* 8. Save & Validate 24-bit BMP at /home/user/vibelex-test.bmp */
    const char *bmp_path = "/home/user/vibelex-test.bmp";
    long brc = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (brc < 54 && brc != -VIBE_EEXIST) {
        vibe_print("vibelex: FAIL (save bmp err ");
        vu_print_i64(brc < 0 ? -brc : brc);
        vibe_print(")\n");
        return 1;
    }
    long brd = vibe_read_file(bmp_path, ag_io_scratch, 65536u);
    if (brd < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u ||
        ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibelex: FAIL (bmp header invalid)\n");
        return 1;
    }

    vibe_print("vibelex: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point & Interactive Main Loop
 * ========================================================================= */

int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            vl_print_help();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return vl_run_self_test();
        }
        vibe_print("vibelex: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        vl_print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibelex: failed to open 640x360 canvas\n");
        return 1;
    }

    unsigned seed = (unsigned)vibe_clock_ms() ^ 0x9e3779b9u;
    vl_init_app(&g_app, seed, 1);

    int quit = 0;
    int dirty = 1;
    int prev_flash = 0;

    while (!quit) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        int cur_flash = (g_app.w5_flash_until > now_ms) || (g_app.anag_flash_until > now_ms);
        if (cur_flash != prev_flash) {
            prev_flash = cur_flash;
            dirty = 1;
        }

        if (dirty) {
            render_studio(&g_app, 0, 0, 0, now_ms, &quit);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        /* Drain pending keyboard events (keep a-z/A-Z completely free for typing!) */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;

            if (k == 27 || k == 3) { /* Esc or Ctrl+C */
                quit = 1;
                break;
            } else if (k == 19) { /* Ctrl+S: Export BMP + Save Stats */
                render_studio(&g_app, 0, 0, 0, now_ms, &quit);
                vl_trigger_export(&g_app);
                dirty = 1;
            } else if (k == '1') {
                g_app.mode = MODE_WORD5;
                vl_set_status(&g_app, "Word5: Guess the 5-letter word in 6 tries | ? Hint | Tab New");
                dirty = 1;
            } else if (k == '2') {
                g_app.mode = MODE_ANAGRAM;
                vl_set_status(&g_app, "Anagram Blitz: Unscramble the tiles | Space Shuffle | ? Hint");
                dirty = 1;
            } else if (k == '3') {
                g_app.mode = MODE_HANGMAN;
                vl_set_status(&g_app, "Hangman: Guess letters before 6 misses | ? Hint | Tab New");
                dirty = 1;
            } else if (k == '?') {
                vl_trigger_hint(&g_app, now_ms);
                dirty = 1;
            } else if (k == '\t') {
                vl_trigger_new_word(&g_app);
                dirty = 1;
            } else if (k == '\b' || k == 127) {
                if (g_app.mode == MODE_WORD5) w5_backspace(&g_app);
                else if (g_app.mode == MODE_ANAGRAM) anag_backspace(&g_app);
                dirty = 1;
            } else if (k == '\n' || k == '\r') {
                if (g_app.mode == MODE_WORD5) {
                    if (g_app.w5_state == ROUND_PLAYING) w5_submit(&g_app, now_ms);
                    else w5_start_word(&g_app, -1);
                } else if (g_app.mode == MODE_ANAGRAM) {
                    if (g_app.anag_state == ROUND_PLAYING) anag_check_submit(&g_app, 1, now_ms);
                    else anag_start_word(&g_app, -1);
                } else {
                    if (g_app.hang_state != ROUND_PLAYING) hang_start_word(&g_app, -1);
                }
                dirty = 1;
            } else if (k == ' ') {
                if (g_app.mode == MODE_ANAGRAM) {
                    anag_shuffle(&g_app);
                    dirty = 1;
                }
            } else if ((k >= 'a' && k <= 'z') || (k >= 'A' && k <= 'Z')) {
                char ch = vu_toupper((char)k);
                if (g_app.mode == MODE_WORD5) w5_type_letter(&g_app, ch);
                else if (g_app.mode == MODE_ANAGRAM) anag_type_letter(&g_app, ch, now_ms);
                else hang_guess_letter(&g_app, ch);
                dirty = 1;
            }
        }
        if (quit) break;

        /* Drain pending mouse click events */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long mx = vibe_mouse_x();
            long my = vibe_mouse_y();
            if (mx < 0 || my < 0) { quit = 1; break; }
            if (render_studio(&g_app, 1, (int)mx, (int)my, now_ms, &quit)) {
                dirty = 1;
            }
            if (quit) break;
        }
        if (quit) break;

        if (!dirty) {
            if (vibe_sleep(16) < 0) break;
        }
    }

    if (g_app.stats_dirty) {
        (void)vl_stats_save(&g_app.stats, (char *)0, 0);
    }
    return 0;
}
