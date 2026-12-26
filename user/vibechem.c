/* VibeChem - Interactive Periodic Table, Animated Bohr Atom Visualizer,
 * 3D Molecule Studio & Molar Mass Calculator for VibeOS (640x360).
 *
 * Freestanding x86-64 C99/GNU11 using user/art_gfx.h and user/vibe_util.h.
 * Zero libc, pure integer math, 118 elements, 6 classic 3D molecules, BMP export.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants & Layout Geometry (640 x 360)
 * ========================================================================= */

#define ELEM_COUNT 118
#define MOL_COUNT  6

#define TAB_PERIODIC 0
#define TAB_MOLECULE 1

/* Chemical families */
enum {
    FAM_ALKALI = 0,
    FAM_ALKALINE,
    FAM_TRANSITION,
    FAM_POST_TRANS,
    FAM_METALLOID,
    FAM_NONMETAL,
    FAM_HALOGEN,
    FAM_NOBLE_GAS,
    FAM_LANTHANIDE,
    FAM_ACTINIDE,
    FAM_COUNT
};

/* Standard phases at 298 K */
enum {
    PHASE_GAS = 0,
    PHASE_LIQUID,
    PHASE_SOLID
};

/* Tab 1 (Periodic Table + Inspector) geometry */
#define PT_PANEL_X   4
#define PT_PANEL_Y   26
#define PT_PANEL_W   440
#define PT_PANEL_H   314

#define PT_GRID_X    9
#define PT_GRID_Y    39
#define PT_CELL_W    23
#define PT_CELL_H    25
#define PT_PITCH_X   24
#define PT_PITCH_Y   26
#define PT_FBLOCK_Y  232 /* Row 7 (Lanthanides) starts here; Row 8 at +26 */

#define INS_X        448
#define INS_Y        26
#define INS_W        188
#define INS_H        314

#define BOHR_X       448
#define BOHR_Y       106
#define BOHR_W       188
#define BOHR_H       162
#define BOHR_VX      454
#define BOHR_VY      123
#define BOHR_VW      176
#define BOHR_VH      140

#define CALC_X       448
#define CALC_Y       272
#define CALC_W       188
#define CALC_H       68

/* Tab 2 (3D Molecule Studio) geometry */
#define M3D_PANEL_X  4
#define M3D_PANEL_Y  26
#define M3D_PANEL_W  420
#define M3D_PANEL_H  314

#define M3D_VIEW_X   10
#define M3D_VIEW_Y   46
#define M3D_VIEW_W   408
#define M3D_VIEW_H   260

#define M3D_RIGHT_X  428
#define M3D_RIGHT_Y  26
#define M3D_RIGHT_W  208
#define M3D_RIGHT_H  314

/* =========================================================================
 * Data Tables: Families, Phases, and All 118 Elements
 * ========================================================================= */

static const unsigned family_color[FAM_COUNT] = {
    0xef4444u, /* Alkali Metal     - Crimson */
    0xf59e0bu, /* Alkaline Earth   - Amber */
    0x6366f1u, /* Transition Metal - Indigo */
    0x38bdf8u, /* Post-Transition  - Sky Blue */
    0x14b8a6u, /* Metalloid        - Teal */
    0x22c55eu, /* Reactive Nonmetal- Emerald */
    0xfacc15u, /* Halogen          - Gold */
    0xa855f7u, /* Noble Gas        - Violet */
    0xec4899u, /* Lanthanide       - Rose Pink */
    0xfb7185u  /* Actinide         - Coral */
};

static const char *const family_name[FAM_COUNT] = {
    "Alkali Metal",
    "Alkaline Earth",
    "Transition Metal",
    "Post-Transition",
    "Metalloid",
    "Nonmetal",
    "Halogen",
    "Noble Gas",
    "Lanthanide",
    "Actinide"
};

static const char *const family_short[FAM_COUNT] = {
    "Alkali",
    "Alk. Earth",
    "Transition",
    "Post-Trans",
    "Metalloid",
    "Nonmetal",
    "Halogen",
    "Noble Gas",
    "Lanthanide",
    "Actinide"
};

static const char *const phase_name[3] = {
    "Gas",
    "Liquid",
    "Solid"
};

static const unsigned phase_color[3] = {
    0x38bdf8u, /* Gas    */
    0x22c55eu, /* Liquid */
    0xe2e8f0u  /* Solid  */
};

typedef struct {
    unsigned char z;
    const char   *sym;
    const char   *name;
    unsigned int  mass_x1000; /* Standard atomic weight * 1000 (milli-u) */
    unsigned char row;        /* 0..6 main periods, 7 Lanthanides, 8 Actinides */
    unsigned char col;        /* 0..17 */
    unsigned char period;     /* 1..7 */
    unsigned char group;      /* 1..18 */
    unsigned char family;     /* FAM_* */
    unsigned char phase;      /* PHASE_* */
    unsigned char shells[7];  /* Exact ground-state electron shell counts */
} Element;

static const Element elements[ELEM_COUNT] = {
    /* Period 1 */
    {  1, "H",  "Hydrogen",      1008u, 0,  0, 1,  1, FAM_NONMETAL,   PHASE_GAS,    {1,0,0,0,0,0,0}},
    {  2, "He", "Helium",        4003u, 0, 17, 1, 18, FAM_NOBLE_GAS,  PHASE_GAS,    {2,0,0,0,0,0,0}},
    /* Period 2 */
    {  3, "Li", "Lithium",       6941u, 1,  0, 2,  1, FAM_ALKALI,     PHASE_SOLID,  {2,1,0,0,0,0,0}},
    {  4, "Be", "Beryllium",     9012u, 1,  1, 2,  2, FAM_ALKALINE,   PHASE_SOLID,  {2,2,0,0,0,0,0}},
    {  5, "B",  "Boron",        10811u, 1, 12, 2, 13, FAM_METALLOID,  PHASE_SOLID,  {2,3,0,0,0,0,0}},
    {  6, "C",  "Carbon",       12011u, 1, 13, 2, 14, FAM_NONMETAL,   PHASE_SOLID,  {2,4,0,0,0,0,0}},
    {  7, "N",  "Nitrogen",     14007u, 1, 14, 2, 15, FAM_NONMETAL,   PHASE_GAS,    {2,5,0,0,0,0,0}},
    {  8, "O",  "Oxygen",       15999u, 1, 15, 2, 16, FAM_NONMETAL,   PHASE_GAS,    {2,6,0,0,0,0,0}},
    {  9, "F",  "Fluorine",     18998u, 1, 16, 2, 17, FAM_HALOGEN,    PHASE_GAS,    {2,7,0,0,0,0,0}},
    { 10, "Ne", "Neon",         20180u, 1, 17, 2, 18, FAM_NOBLE_GAS,  PHASE_GAS,    {2,8,0,0,0,0,0}},
    /* Period 3 */
    { 11, "Na", "Sodium",       22990u, 2,  0, 3,  1, FAM_ALKALI,     PHASE_SOLID,  {2,8,1,0,0,0,0}},
    { 12, "Mg", "Magnesium",    24305u, 2,  1, 3,  2, FAM_ALKALINE,   PHASE_SOLID,  {2,8,2,0,0,0,0}},
    { 13, "Al", "Aluminum",     26982u, 2, 12, 3, 13, FAM_POST_TRANS, PHASE_SOLID,  {2,8,3,0,0,0,0}},
    { 14, "Si", "Silicon",      28086u, 2, 13, 3, 14, FAM_METALLOID,  PHASE_SOLID,  {2,8,4,0,0,0,0}},
    { 15, "P",  "Phosphorus",   30974u, 2, 14, 3, 15, FAM_NONMETAL,   PHASE_SOLID,  {2,8,5,0,0,0,0}},
    { 16, "S",  "Sulfur",       32065u, 2, 15, 3, 16, FAM_NONMETAL,   PHASE_SOLID,  {2,8,6,0,0,0,0}},
    { 17, "Cl", "Chlorine",     35453u, 2, 16, 3, 17, FAM_HALOGEN,    PHASE_GAS,    {2,8,7,0,0,0,0}},
    { 18, "Ar", "Argon",        39948u, 2, 17, 3, 18, FAM_NOBLE_GAS,  PHASE_GAS,    {2,8,8,0,0,0,0}},
    /* Period 4 */
    { 19, "K",  "Potassium",    39098u, 3,  0, 4,  1, FAM_ALKALI,     PHASE_SOLID,  {2,8,8,1,0,0,0}},
    { 20, "Ca", "Calcium",      40078u, 3,  1, 4,  2, FAM_ALKALINE,   PHASE_SOLID,  {2,8,8,2,0,0,0}},
    { 21, "Sc", "Scandium",     44956u, 3,  2, 4,  3, FAM_TRANSITION, PHASE_SOLID,  {2,8,9,2,0,0,0}},
    { 22, "Ti", "Titanium",     47867u, 3,  3, 4,  4, FAM_TRANSITION, PHASE_SOLID,  {2,8,10,2,0,0,0}},
    { 23, "V",  "Vanadium",     50942u, 3,  4, 4,  5, FAM_TRANSITION, PHASE_SOLID,  {2,8,11,2,0,0,0}},
    { 24, "Cr", "Chromium",     51996u, 3,  5, 4,  6, FAM_TRANSITION, PHASE_SOLID,  {2,8,13,1,0,0,0}},
    { 25, "Mn", "Manganese",    54938u, 3,  6, 4,  7, FAM_TRANSITION, PHASE_SOLID,  {2,8,13,2,0,0,0}},
    { 26, "Fe", "Iron",         55845u, 3,  7, 4,  8, FAM_TRANSITION, PHASE_SOLID,  {2,8,14,2,0,0,0}},
    { 27, "Co", "Cobalt",       58933u, 3,  8, 4,  9, FAM_TRANSITION, PHASE_SOLID,  {2,8,15,2,0,0,0}},
    { 28, "Ni", "Nickel",       58693u, 3,  9, 4, 10, FAM_TRANSITION, PHASE_SOLID,  {2,8,16,2,0,0,0}},
    { 29, "Cu", "Copper",       63546u, 3, 10, 4, 11, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,1,0,0,0}},
    { 30, "Zn", "Zinc",         65380u, 3, 11, 4, 12, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,2,0,0,0}},
    { 31, "Ga", "Gallium",      69723u, 3, 12, 4, 13, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,3,0,0,0}},
    { 32, "Ge", "Germanium",    72630u, 3, 13, 4, 14, FAM_METALLOID,  PHASE_SOLID,  {2,8,18,4,0,0,0}},
    { 33, "As", "Arsenic",      74922u, 3, 14, 4, 15, FAM_METALLOID,  PHASE_SOLID,  {2,8,18,5,0,0,0}},
    { 34, "Se", "Selenium",     78971u, 3, 15, 4, 16, FAM_NONMETAL,   PHASE_SOLID,  {2,8,18,6,0,0,0}},
    { 35, "Br", "Bromine",      79904u, 3, 16, 4, 17, FAM_HALOGEN,    PHASE_LIQUID, {2,8,18,7,0,0,0}},
    { 36, "Kr", "Krypton",      83798u, 3, 17, 4, 18, FAM_NOBLE_GAS,  PHASE_GAS,    {2,8,18,8,0,0,0}},
    /* Period 5 */
    { 37, "Rb", "Rubidium",     85468u, 4,  0, 5,  1, FAM_ALKALI,     PHASE_SOLID,  {2,8,18,8,1,0,0}},
    { 38, "Sr", "Strontium",    87620u, 4,  1, 5,  2, FAM_ALKALINE,   PHASE_SOLID,  {2,8,18,8,2,0,0}},
    { 39, "Y",  "Yttrium",      88906u, 4,  2, 5,  3, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,9,2,0,0}},
    { 40, "Zr", "Zirconium",    91224u, 4,  3, 5,  4, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,10,2,0,0}},
    { 41, "Nb", "Niobium",      92906u, 4,  4, 5,  5, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,12,1,0,0}},
    { 42, "Mo", "Molybdenum",   95950u, 4,  5, 5,  6, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,13,1,0,0}},
    { 43, "Tc", "Technetium",   98000u, 4,  6, 5,  7, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,13,2,0,0}},
    { 44, "Ru", "Ruthenium",   101070u, 4,  7, 5,  8, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,15,1,0,0}},
    { 45, "Rh", "Rhodium",     102906u, 4,  8, 5,  9, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,16,1,0,0}},
    { 46, "Pd", "Palladium",   106420u, 4,  9, 5, 10, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,18,0,0,0}},
    { 47, "Ag", "Silver",      107868u, 4, 10, 5, 11, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,18,1,0,0}},
    { 48, "Cd", "Cadmium",     112414u, 4, 11, 5, 12, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,18,2,0,0}},
    { 49, "In", "Indium",      114818u, 4, 12, 5, 13, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,18,3,0,0}},
    { 50, "Sn", "Tin",         118710u, 4, 13, 5, 14, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,18,4,0,0}},
    { 51, "Sb", "Antimony",    121760u, 4, 14, 5, 15, FAM_METALLOID,  PHASE_SOLID,  {2,8,18,18,5,0,0}},
    { 52, "Te", "Tellurium",   127600u, 4, 15, 5, 16, FAM_METALLOID,  PHASE_SOLID,  {2,8,18,18,6,0,0}},
    { 53, "I",  "Iodine",      126904u, 4, 16, 5, 17, FAM_HALOGEN,    PHASE_SOLID,  {2,8,18,18,7,0,0}},
    { 54, "Xe", "Xenon",       131293u, 4, 17, 5, 18, FAM_NOBLE_GAS,  PHASE_GAS,    {2,8,18,18,8,0,0}},
    /* Period 6 (s-block) */
    { 55, "Cs", "Cesium",      132905u, 5,  0, 6,  1, FAM_ALKALI,     PHASE_SOLID,  {2,8,18,18,8,1,0}},
    { 56, "Ba", "Barium",      137327u, 5,  1, 6,  2, FAM_ALKALINE,   PHASE_SOLID,  {2,8,18,18,8,2,0}},
    /* Lanthanides (Row 7, Cols 3..17) */
    { 57, "La", "Lanthanum",   138905u, 7,  3, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,18,9,2,0}},
    { 58, "Ce", "Cerium",      140116u, 7,  4, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,19,9,2,0}},
    { 59, "Pr", "Praseodymium",140908u, 7,  5, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,21,8,2,0}},
    { 60, "Nd", "Neodymium",   144242u, 7,  6, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,22,8,2,0}},
    { 61, "Pm", "Promethium",  145000u, 7,  7, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,23,8,2,0}},
    { 62, "Sm", "Samarium",    150360u, 7,  8, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,24,8,2,0}},
    { 63, "Eu", "Europium",    151964u, 7,  9, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,25,8,2,0}},
    { 64, "Gd", "Gadolinium",  157250u, 7, 10, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,25,9,2,0}},
    { 65, "Tb", "Terbium",     158925u, 7, 11, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,27,8,2,0}},
    { 66, "Dy", "Dysprosium",  162500u, 7, 12, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,28,8,2,0}},
    { 67, "Ho", "Holmium",     164930u, 7, 13, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,29,8,2,0}},
    { 68, "Er", "Erbium",      167259u, 7, 14, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,30,8,2,0}},
    { 69, "Tm", "Thulium",     168934u, 7, 15, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,31,8,2,0}},
    { 70, "Yb", "Ytterbium",   173045u, 7, 16, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,32,8,2,0}},
    { 71, "Lu", "Lutetium",    174967u, 7, 17, 6,  3, FAM_LANTHANIDE, PHASE_SOLID,  {2,8,18,32,9,2,0}},
    /* Period 6 (d-block & p-block) */
    { 72, "Hf", "Hafnium",     178490u, 5,  3, 6,  4, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,10,2,0}},
    { 73, "Ta", "Tantalum",    180948u, 5,  4, 6,  5, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,11,2,0}},
    { 74, "W",  "Tungsten",    183840u, 5,  5, 6,  6, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,12,2,0}},
    { 75, "Re", "Rhenium",     186207u, 5,  6, 6,  7, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,13,2,0}},
    { 76, "Os", "Osmium",      190230u, 5,  7, 6,  8, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,14,2,0}},
    { 77, "Ir", "Iridium",     192217u, 5,  8, 6,  9, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,15,2,0}},
    { 78, "Pt", "Platinum",    195084u, 5,  9, 6, 10, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,17,1,0}},
    { 79, "Au", "Gold",        196967u, 5, 10, 6, 11, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,18,1,0}},
    { 80, "Hg", "Mercury",     200592u, 5, 11, 6, 12, FAM_TRANSITION, PHASE_LIQUID, {2,8,18,32,18,2,0}},
    { 81, "Tl", "Thallium",    204383u, 5, 12, 6, 13, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,32,18,3,0}},
    { 82, "Pb", "Lead",        207200u, 5, 13, 6, 14, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,32,18,4,0}},
    { 83, "Bi", "Bismuth",     208980u, 5, 14, 6, 15, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,32,18,5,0}},
    { 84, "Po", "Polonium",    209000u, 5, 15, 6, 16, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,32,18,6,0}},
    { 85, "At", "Astatine",    210000u, 5, 16, 6, 17, FAM_HALOGEN,    PHASE_SOLID,  {2,8,18,32,18,7,0}},
    { 86, "Rn", "Radon",       222000u, 5, 17, 6, 18, FAM_NOBLE_GAS,  PHASE_GAS,    {2,8,18,32,18,8,0}},
    /* Period 7 (s-block) */
    { 87, "Fr", "Francium",    223000u, 6,  0, 7,  1, FAM_ALKALI,     PHASE_SOLID,  {2,8,18,32,18,8,1}},
    { 88, "Ra", "Radium",      226000u, 6,  1, 7,  2, FAM_ALKALINE,   PHASE_SOLID,  {2,8,18,32,18,8,2}},
    /* Actinides (Row 8, Cols 3..17) */
    { 89, "Ac", "Actinium",    227000u, 8,  3, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,18,9,2}},
    { 90, "Th", "Thorium",     232038u, 8,  4, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,18,10,2}},
    { 91, "Pa", "Protactinium",231036u, 8,  5, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,20,9,2}},
    { 92, "U",  "Uranium",     238029u, 8,  6, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,21,9,2}},
    { 93, "Np", "Neptunium",   237000u, 8,  7, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,22,9,2}},
    { 94, "Pu", "Plutonium",   244000u, 8,  8, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,24,8,2}},
    { 95, "Am", "Americium",   243000u, 8,  9, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,25,8,2}},
    { 96, "Cm", "Curium",      247000u, 8, 10, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,25,9,2}},
    { 97, "Bk", "Berkelium",   247000u, 8, 11, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,27,8,2}},
    { 98, "Cf", "Californium", 251000u, 8, 12, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,28,8,2}},
    { 99, "Es", "Einsteinium", 252000u, 8, 13, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,29,8,2}},
    {100, "Fm", "Fermium",     257000u, 8, 14, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,30,8,2}},
    {101, "Md", "Mendelevium", 258000u, 8, 15, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,31,8,2}},
    {102, "No", "Nobelium",    259000u, 8, 16, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,32,8,2}},
    {103, "Lr", "Lawrencium",  266000u, 8, 17, 7,  3, FAM_ACTINIDE,   PHASE_SOLID,  {2,8,18,32,32,8,3}},
    /* Period 7 (d-block & p-block) */
    {104, "Rf", "Rutherfordium",267000u,6,  3, 7,  4, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,10,2}},
    {105, "Db", "Dubnium",     268000u, 6,  4, 7,  5, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,11,2}},
    {106, "Sg", "Seaborgium",  269000u, 6,  5, 7,  6, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,12,2}},
    {107, "Bh", "Bohrium",     270000u, 6,  6, 7,  7, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,13,2}},
    {108, "Hs", "Hassium",     277000u, 6,  7, 7,  8, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,14,2}},
    {109, "Mt", "Meitnerium",  278000u, 6,  8, 7,  9, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,15,2}},
    {110, "Ds", "Darmstadtium",281000u, 6,  9, 7, 10, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,17,1}},
    {111, "Rg", "Roentgenium", 282000u, 6, 10, 7, 11, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,18,1}},
    {112, "Cn", "Copernicium", 285000u, 6, 11, 7, 12, FAM_TRANSITION, PHASE_SOLID,  {2,8,18,32,32,18,2}},
    {113, "Nh", "Nihonium",    286000u, 6, 12, 7, 13, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,32,32,18,3}},
    {114, "Fl", "Flerovium",   289000u, 6, 13, 7, 14, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,32,32,18,4}},
    {115, "Mc", "Moscovium",   290000u, 6, 14, 7, 15, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,32,32,18,5}},
    {116, "Lv", "Livermorium", 293000u, 6, 15, 7, 16, FAM_POST_TRANS, PHASE_SOLID,  {2,8,18,32,32,18,6}},
    {117, "Ts", "Tennessine",  294000u, 6, 16, 7, 17, FAM_HALOGEN,    PHASE_SOLID,  {2,8,18,32,32,18,7}},
    {118, "Og", "Oganesson",   294000u, 6, 17, 7, 18, FAM_NOBLE_GAS,  PHASE_SOLID,  {2,8,18,32,32,18,8}}
};

/* =========================================================================
 * 3D Molecule Data (6 Classic Molecules with Authentic Bond Geometry)
 * ========================================================================= */

#define MOL_MAX_ATOMS 12
#define MOL_MAX_BONDS 14

enum {
    MOL_H2O = 0,
    MOL_CO2,
    MOL_CH4,
    MOL_NH3,
    MOL_C6H6,
    MOL_C2H5OH
};

typedef struct {
    unsigned char z; /* Atomic number (1=H, 6=C, 7=N, 8=O) */
    short x, y, z3;  /* 3D coordinates in integer model units (~60/Angstrom) */
} MolAtom;

typedef struct {
    unsigned char a;     /* Atom index 1 */
    unsigned char b;     /* Atom index 2 */
    unsigned char order; /* 1 = single, 2 = double */
} MolBond;

typedef struct {
    const char *formula;
    const char *name;
    const char *short_name;
    const char *geometry;
    const char *bond_angle;
    const char *polarity;
    const char *state_info;
    int         atom_count;
    int         bond_count;
    int         default_zoom;
    int         init_rx;
    int         init_ry;
    MolAtom     atoms[MOL_MAX_ATOMS];
    MolBond     bonds[MOL_MAX_BONDS];
} Molecule;

static const Molecule molecules[MOL_COUNT] = {
    /* 0: H2O - Water (Bent, 104.5 deg) */
    {
        "H2O", "Water", "Water",
        "Bent (Angular)", "104.5 deg",
        "Polar", "Liquid (bp 100 C)",
        3, 2, 390, 14, 24,
        {
            { 8,    0,  -24,    0 },
            { 1,  -76,   35,    0 },
            { 1,   76,   35,    0 }
        },
        {
            { 0, 1, 1 },
            { 0, 2, 1 }
        }
    },
    /* 1: CO2 - Carbon Dioxide (Linear, 180.0 deg, two C=O double bonds) */
    {
        "CO2", "Carbon Dioxide", "CO2",
        "Linear", "180.0 deg",
        "Nonpolar", "Gas (subl -78 C)",
        3, 2, 370, 18, 28,
        {
            { 6,    0,    0,    0 },
            { 8, -104,    0,    0 },
            { 8,  104,    0,    0 }
        },
        {
            { 0, 1, 2 },
            { 0, 2, 2 }
        }
    },
    /* 2: CH4 - Methane (Tetrahedral, 109.5 deg) */
    {
        "CH4", "Methane", "Methane",
        "Tetrahedral", "109.5 deg",
        "Nonpolar", "Gas (bp -161 C)",
        5, 4, 370, 18, 26,
        {
            { 6,    0,    0,    0 },
            { 1,    0, -100,    0 },
            { 1,   94,   33,    0 },
            { 1,  -47,   33,   81 },
            { 1,  -47,   33,  -81 }
        },
        {
            { 0, 1, 1 },
            { 0, 2, 1 },
            { 0, 3, 1 },
            { 0, 4, 1 }
        }
    },
    /* 3: NH3 - Ammonia (Trigonal Pyramidal, 107.0 deg) */
    {
        "NH3", "Ammonia", "Ammonia",
        "Trigonal Pyramidal", "107.0 deg",
        "Polar", "Gas (bp -33 C)",
        4, 3, 385, 22, 24,
        {
            { 7,    0,  -26,    0 },
            { 1,   89,   10,    0 },
            { 1,  -45,   10,   77 },
            { 1,  -45,   10,  -77 }
        },
        {
            { 0, 1, 1 },
            { 0, 2, 1 },
            { 0, 3, 1 }
        }
    },
    /* 4: C6H6 - Benzene (Planar Hexagonal, 120.0 deg, Kekule aromatic ring) */
    {
        "C6H6", "Benzene", "Benzene",
        "Planar Hexagonal", "120.0 deg",
        "Nonpolar", "Liquid (bp 80 C)",
        12, 12, 340, 28, 34,
        {
            { 6,   72,    0,    0 },
            { 6,   36,   62,    0 },
            { 6,  -36,   62,    0 },
            { 6,  -72,    0,    0 },
            { 6,  -36,  -62,    0 },
            { 6,   36,  -62,    0 },
            { 1,  128,    0,    0 },
            { 1,   64,  111,    0 },
            { 1,  -64,  111,    0 },
            { 1, -128,    0,    0 },
            { 1,  -64, -111,    0 },
            { 1,   64, -111,    0 }
        },
        {
            { 0, 1, 2 }, { 1, 2, 1 }, { 2, 3, 2 },
            { 3, 4, 1 }, { 4, 5, 2 }, { 5, 0, 1 },
            { 0, 6, 1 }, { 1, 7, 1 }, { 2, 8, 1 },
            { 3, 9, 1 }, { 4,10, 1 }, { 5,11, 1 }
        }
    },
    /* 5: C2H5OH - Ethanol (Staggered trans conformation, 109.5 / 104.5 deg) */
    {
        "C2H5OH", "Ethanol", "Ethanol",
        "Tetrahedral / Bent", "109.5 / 104.5",
        "Polar", "Liquid (bp 78 C)",
        9, 8, 330, 20, 22,
        {
            { 6,  -68,   13,    0 }, /* 0: C1 (methyl) */
            { 6,   14,  -17,    0 }, /* 1: C2 (CH2) */
            { 8,   66,   46,    0 }, /* 2: O  (hydroxyl) */
            { 1,  116,   26,    0 }, /* 3: H  (on O) */
            { 1, -107,  -35,    0 }, /* 4: H1 (on C1) */
            { 1,  -77,   47,   51 }, /* 5: H2 (on C1) */
            { 1,  -77,   47,  -51 }, /* 6: H3 (on C1) */
            { 1,   23,  -51,   51 }, /* 7: H4 (on C2) */
            { 1,   23,  -51,  -51 }  /* 8: H5 (on C2) */
        },
        {
            { 0, 1, 1 },
            { 1, 2, 1 },
            { 2, 3, 1 },
            { 0, 4, 1 },
            { 0, 5, 1 },
            { 0, 6, 1 },
            { 1, 7, 1 },
            { 1, 8, 1 }
        }
    }
};

/* =========================================================================
 * Application State
 * ========================================================================= */

static int cur_tab = TAB_PERIODIC;
static int sel_elem = 5;            /* Default: Carbon (Z=6, index 5) */
static int filter_fam = -1;         /* -1 = show all, 0..9 = highlight family */
static int bohr_anim = 1;           /* Live Bohr orbital animation */
static int bohr_deg = 0;            /* Animation phase angle (0..3599) */

static int cur_mol = MOL_C6H6;      /* Default 3D molecule: Benzene */
static int mol_rx = 28;
static int mol_ry = 34;
static int mol_zoom = 340;
static int mol_spin = 1;            /* Auto-rotate 3D molecule */
static int mol_labels = 1;          /* Draw element symbols on spheres */

/* Interactive Molar Mass Formula Mixer (Tab 1) */
#define MIX_MAX 8
typedef struct {
    unsigned char z;
    unsigned char count;
} MixEntry;

static MixEntry mix_items[MIX_MAX];
static int mix_len = 0;

/* Fast grid lookup: grid_elem[row][col] -> element index (0..117) or -1 */
static signed char grid_elem[9][18];

static char status_msg[96] = "Click element or W/A/S(Shift)/D/HJKL | Tab: 3D Lab | s: BMP";
static int want_quit = 0;
static int pending_bmp_export = 0;

/* =========================================================================
 * Bounded String & Numeric Formatting Helpers
 * ========================================================================= */

static void str_cat(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = 0;
}

static void str_cat_int(char *dst, int cap, long v) {
    char buf[24];
    ag_int_str(buf, v);
    str_cat(dst, cap, buf);
}

static void str_cat_fixed1(char *dst, int cap, unsigned val_x10) {
    str_cat_int(dst, cap, (long)(val_x10 / 10u));
    char frac[3];
    frac[0] = '.';
    frac[1] = (char)('0' + (val_x10 % 10u));
    frac[2] = 0;
    str_cat(dst, cap, frac);
}

static void str_cat_fixed2(char *dst, int cap, unsigned val_x100) {
    unsigned frac_v = val_x100 % 100u;
    str_cat_int(dst, cap, (long)(val_x100 / 100u));
    char frac[4];
    frac[0] = '.';
    frac[1] = (char)('0' + (frac_v / 10u));
    frac[2] = (char)('0' + (frac_v % 10u));
    frac[3] = 0;
    str_cat(dst, cap, frac);
}

static void str_cat_fixed3(char *dst, int cap, unsigned val_x1000) {
    unsigned frac_v = val_x1000 % 1000u;
    str_cat_int(dst, cap, (long)(val_x1000 / 1000u));
    char frac[5];
    frac[0] = '.';
    frac[1] = (char)('0' + (frac_v / 100u));
    frac[2] = (char)('0' + ((frac_v / 10u) % 10u));
    frac[3] = (char)('0' + (frac_v % 10u));
    frac[4] = 0;
    str_cat(dst, cap, frac);
}

static void set_status(const char *s) {
    ag_scpy(status_msg, s, (int)sizeof(status_msg));
}

/* =========================================================================
 * Chemistry Math Helpers
 * ========================================================================= */

static void init_grid_lookup(void) {
    for (int r = 0; r < 9; ++r)
        for (int c = 0; c < 18; ++c)
            grid_elem[r][c] = -1;
    for (int i = 0; i < ELEM_COUNT; ++i)
        grid_elem[elements[i].row][elements[i].col] = (signed char)i;
}

static unsigned elem_mass_x100(int z) {
    if (z < 1 || z > ELEM_COUNT) return 0u;
    return (elements[z - 1].mass_x1000 + 5u) / 10u;
}

static unsigned mol_molar_mass_x1000(int m_idx) {
    const Molecule *m = &molecules[m_idx];
    unsigned total = 0u;
    for (int i = 0; i < m->atom_count; ++i) {
        unsigned z = m->atoms[i].z;
        if (z >= 1u && z <= (unsigned)ELEM_COUNT)
            total += elements[z - 1u].mass_x1000;
    }
    return total;
}

static unsigned mol_molar_mass_x100(int m_idx) {
    return (mol_molar_mass_x1000(m_idx) + 5u) / 10u;
}

static char elem_block(const Element *e) {
    if (e->family == FAM_LANTHANIDE || e->family == FAM_ACTINIDE) return 'f';
    if (e->z == 2 || e->group == 1 || e->group == 2) return 's';
    if (e->group >= 13) return 'p';
    return 'd';
}

static int elem_shell_count(const Element *e) {
    int n = 0;
    for (int i = 0; i < 7; ++i)
        if (e->shells[i] > 0) n = i + 1;
    return n;
}

static int elem_valence(const Element *e) {
    int n = elem_shell_count(e);
    return n > 0 ? (int)e->shells[n - 1] : 0;
}

/* Interactive Molar Mass Mixer operations */
static void mix_reset_default(void) {
    /* Preload H2O so users immediately see live molar mass calculation */
    mix_len = 2;
    mix_items[0].z = 1;  mix_items[0].count = 2;
    mix_items[1].z = 8;  mix_items[1].count = 1;
}

static void mix_clear(void) {
    mix_len = 0;
    set_status("Molar mass mixer cleared");
}

static void mix_add_elem(unsigned char z) {
    for (int i = 0; i < mix_len; ++i) {
        if (mix_items[i].z == z) {
            if (mix_items[i].count < 99) ++mix_items[i].count;
            return;
        }
    }
    if (mix_len < MIX_MAX) {
        mix_items[mix_len].z = z;
        mix_items[mix_len].count = 1;
        ++mix_len;
    }
}

static void mix_remove_elem(unsigned char z) {
    for (int i = 0; i < mix_len; ++i) {
        if (mix_items[i].z == z) {
            if (mix_items[i].count > 1) {
                --mix_items[i].count;
            } else {
                for (int j = i; j < mix_len - 1; ++j) mix_items[j] = mix_items[j + 1];
                --mix_len;
            }
            return;
        }
    }
}

static unsigned mix_total_mass_x100(void) {
    unsigned total_x1000 = 0u;
    for (int i = 0; i < mix_len; ++i) {
        unsigned z = mix_items[i].z;
        if (z >= 1u && z <= (unsigned)ELEM_COUNT)
            total_x1000 += elements[z - 1u].mass_x1000 * (unsigned)mix_items[i].count;
    }
    return (total_x1000 + 5u) / 10u;
}

static int mix_total_atoms(void) {
    int total = 0;
    for (int i = 0; i < mix_len; ++i) total += (int)mix_items[i].count;
    return total;
}

static void mix_format_formula(char *out, int cap) {
    out[0] = 0;
    if (mix_len == 0) {
        str_cat(out, cap, "(empty)");
        return;
    }
    for (int i = 0; i < mix_len; ++i) {
        if (i > 0) str_cat(out, cap, " ");
        str_cat(out, cap, elements[mix_items[i].z - 1].sym);
        if (mix_items[i].count > 1)
            str_cat_int(out, cap, (long)mix_items[i].count);
    }
}

/* =========================================================================
 * Periodic Table Grid Navigation (WASD / HJKL / [ ])
 * ========================================================================= */

static void update_elem_status(int idx) {
    const Element *e = &elements[idx];
    char msg[80];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Selected #");
    str_cat_int(msg, (int)sizeof(msg), (long)e->z);
    str_cat(msg, (int)sizeof(msg), " ");
    str_cat(msg, (int)sizeof(msg), e->name);
    str_cat(msg, (int)sizeof(msg), " (");
    str_cat(msg, (int)sizeof(msg), e->sym);
    str_cat(msg, (int)sizeof(msg), ") - ");
    str_cat_fixed3(msg, (int)sizeof(msg), e->mass_x1000);
    str_cat(msg, (int)sizeof(msg), " u");
    set_status(msg);
}

static void nav_periodic(int dr, int dc) {
    const Element *cur = &elements[sel_elem];
    int r = (int)cur->row;
    int c = (int)cur->col;

    if (dc != 0) {
        for (int step = 1; step <= 18; ++step) {
            int nc = c + dc * step;
            if (nc < 0 || nc >= 18) break;
            if (grid_elem[r][nc] >= 0) {
                sel_elem = grid_elem[r][nc];
                update_elem_status(sel_elem);
                return;
            }
        }
        /* Wrap by atomic number at row edge */
        sel_elem = (sel_elem + (dc > 0 ? 1 : ELEM_COUNT - 1)) % ELEM_COUNT;
        update_elem_status(sel_elem);
        return;
    }

    if (dr != 0) {
        for (int step = 1; step <= 9; ++step) {
            int nr = r + dr * step;
            if (nr < 0) nr += 9;
            if (nr >= 9) nr -= 9;
            if (grid_elem[nr][c] >= 0) {
                sel_elem = grid_elem[nr][c];
                update_elem_status(sel_elem);
                return;
            }
        }
    }
}

/* =========================================================================
 * 3D Shaded Graphics Primitives (Pure Integer Phong Spheres & Cylinders)
 * ========================================================================= */

static unsigned cpk_color(unsigned char z) {
    switch (z) {
    case 1:  return 0xe6edf6u; /* Hydrogen - Crisp White */
    case 6:  return 0x525d70u; /* Carbon   - Glossy Slate */
    case 7:  return 0x3b82f6u; /* Nitrogen - Cobalt Blue */
    case 8:  return 0xef4444u; /* Oxygen   - Crimson Red */
    default: return (z >= 1 && z <= ELEM_COUNT) ? family_color[elements[z - 1].family] : 0x94a3b8u;
    }
}

static int cpk_radius(unsigned char z) {
    switch (z) {
    case 1:  return 16; /* H */
    case 6:  return 24; /* C */
    case 7:  return 23; /* N */
    case 8:  return 22; /* O */
    default: return 22;
    }
}

static void draw_shaded_sphere(int cx, int cy, int r, unsigned base_rgb,
                               int depth_shade, int x0, int y0, int x1, int y1) {
    if (r < 1) return;
    int br = (int)((base_rgb >> 16) & 255u);
    int bg = (int)((base_rgb >> 8) & 255u);
    int bb = (int)(base_rgb & 255u);

    /* Key light (-115, -135, 184) and Blinn half-vector (-62, -73, 237) */
    const int lx = -115, ly = -135, lz = 184;
    const int hx = -62,  hy = -73,  hz = 237;
    int r2 = r * r;

    int ymin = ag_max(cy - r, ag_max(y0, 0));
    int ymax = ag_min(cy + r, ag_min(y1 - 1, AG_H - 1));
    int xmin = ag_max(cx - r, ag_max(x0, 0));
    int xmax = ag_min(cx + r, ag_min(x1 - 1, AG_W - 1));

    for (int py = ymin; py <= ymax; ++py) {
        int dy = py - cy;
        int dy2 = dy * dy;
        unsigned *row = ag_fb + py * AG_W;
        for (int px = xmin; px <= xmax; ++px) {
            int dx = px - cx;
            int d2 = dx * dx + dy2;
            if (d2 > r2) continue;

            int rem = r2 - d2;
            int dz = (int)ag_isqrt((unsigned)rem);

            int ndotl = (dx * lx + dy * ly + dz * lz) / r;
            int diff = 58 + (ndotl > 0 ? ((ndotl * 194) >> 8) : 0);
            int lit = (diff * depth_shade) >> 8;

            /* Subtle cyan rim light from bottom-right */
            int rdot = (dx * 130 + dy * 145 + dz * 45) / r;
            int rim = (rdot > 36) ? (((rdot - 36) * 38) >> 8) : 0;

            /* Glossy specular highlight */
            int ndoth = (dx * hx + dy * hy + dz * hz) / r;
            int spec = 0;
            if (ndoth > 0) {
                int s2 = (ndoth * ndoth) >> 8;
                int s4 = (s2 * s2) >> 8;
                int s8 = (s4 * s4) >> 8;
                int s16 = (s8 * s8) >> 8;
                spec = ((((s8 * 68) + (s16 * 175)) >> 8) * depth_shade) >> 8;
            }

            int cr = ((br * lit) >> 8) + spec + (rim >> 2);
            int cg = ((bg * lit) >> 8) + spec + (rim >> 1);
            int cb = ((bb * lit) >> 8) + spec + rim;
            unsigned col = ag_rgb(cr, cg, cb);

            /* Soft 1px silhouette antialias */
            if (rem < r) {
                row[px] = ag_blend(row[px], col, 150);
            } else {
                row[px] = col;
            }
        }
    }
}

static void draw_clipped_disc(int cx, int cy, int r, unsigned col,
                              int x0, int y0, int x1, int y1) {
    if (r <= 0) {
        if (cx >= x0 && cx < x1 && cy >= y0 && cy < y1) ag_px(cx, cy, col);
        return;
    }
    int r2 = r * r;
    int ymin = ag_max(cy - r, ag_max(y0, 0));
    int ymax = ag_min(cy + r, ag_min(y1 - 1, AG_H - 1));
    for (int py = ymin; py <= ymax; ++py) {
        int dy = py - cy;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int xa = ag_max(cx - dx, ag_max(x0, 0));
        int xb = ag_min(cx + dx, ag_min(x1 - 1, AG_W - 1));
        unsigned *row = ag_fb + py * AG_W;
        for (int px = xa; px <= xb; ++px) row[px] = col & 0xffffffu;
    }
}

static void draw_clipped_thick_line(int ax, int ay, int bx, int by, int r,
                                    unsigned col, int x0, int y0, int x1, int y1) {
    int dx = ag_abs(bx - ax), sx = ax < bx ? 1 : -1;
    int dy = -ag_abs(by - ay), sy = ay < by ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        draw_clipped_disc(ax, ay, r, col, x0, y0, x1, y1);
        if (ax == bx && ay == by) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; ax += sx; }
        if (e2 <= dx) { err += dx; ay += sy; }
    }
}

/* =========================================================================
 * Tab 1: Animated Bohr Electron Shell Model
 * ========================================================================= */

static int draw_bohr_atom(const Element *e, int clicked, int mx, int my) {
    ag_panel(BOHR_X, BOHR_Y, BOHR_W, BOHR_H, AG_PANEL, AG_BORDER);
    ag_text(BOHR_X + 6, BOHR_Y + 6, "BOHR ATOM MODEL", AG_MUTED);

    /* Live / Paused badge */
    if (bohr_anim) {
        ag_panel(BOHR_X + BOHR_W - 42, BOHR_Y + 4, 36, 11,
                 ag_blend(AG_WELL, AG_OK, 65), AG_OK);
        ag_text(BOHR_X + BOHR_W - 36, BOHR_Y + 6, "LIVE", 0xffffffu);
    } else {
        ag_panel(BOHR_X + BOHR_W - 50, BOHR_Y + 4, 44, 11, AG_WELL, AG_BORDER);
        ag_text(BOHR_X + BOHR_W - 45, BOHR_Y + 6, "PAUSE", AG_WARN);
    }

    ag_panel(BOHR_VX, BOHR_VY, BOHR_VW, BOHR_VH, AG_WELL, AG_BORDER);

    int cx = BOHR_VX + BOHR_VW / 2;
    int cy = BOHR_VY + BOHR_VH / 2;
    unsigned fcol = family_color[e->family];

    /* Soft atomic aura behind nucleus */
    for (int ar = 30; ar >= 12; ar -= 6) {
        int r2 = ar * ar;
        for (int dy = -ar; dy <= ar; ++dy) {
            int py = cy + dy;
            if (py <= BOHR_VY || py >= BOHR_VY + BOHR_VH - 1) continue;
            int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
            int xa = ag_max(cx - dx, BOHR_VX + 1);
            int xb = ag_min(cx + dx, BOHR_VX + BOHR_VW - 2);
            unsigned *row = ag_fb + py * AG_W;
            for (int px = xa; px <= xb; ++px)
                row[px] = ag_blend(row[px], fcol, 14);
        }
    }

    int nshells = elem_shell_count(e);
    int r_min = (nshells == 1) ? 38 : (nshells <= 3 ? 22 : (nshells <= 5 ? 16 : 13));
    int r_max = 62;

    /* Draw concentric shells and orbiting electrons */
    for (int s = 0; s < nshells; ++s) {
        int count = (int)e->shells[s];
        if (count <= 0) continue;

        int r = (nshells == 1) ? 38 : r_min + (s * (r_max - r_min)) / (nshells - 1);
        int is_val = (s == nshells - 1);
        unsigned ring_col = is_val ? ag_blend(AG_BORDER2, fcol, 95) : 0x25324au;
        ag_circle(cx, cy, r, ring_col);

        int dir = (s & 1) ? -1 : 1;
        int speed = 8 - s; /* Inner shells orbit faster */
        int base_ang = (bohr_deg * speed) / 4;

        unsigned e_col = is_val ? 0xfde047u : 0x38bdf8u;
        unsigned t_col = is_val ? 0xa16207u : 0x0369a1u;
        int er = (nshells >= 6 && count >= 18) ? 2 : 3;

        for (int k = 0; k < count; ++k) {
            int ang = dir * (base_ang + (k * 360) / count) + s * 29;
            /* Short motion trail when animating */
            if (bohr_anim && count <= 18) {
                int ta = ang - dir * 7;
                int tx = cx + (r * ag_cos256(ta)) / 256;
                int ty = cy + (r * ag_sin256(ta)) / 256;
                if (tx > BOHR_VX && tx < BOHR_VX + BOHR_VW - 1 &&
                    ty > BOHR_VY && ty < BOHR_VY + BOHR_VH - 1) {
                    ag_px_a(tx, ty, t_col, 150);
                }
            }
            int ex = cx + (r * ag_cos256(ang)) / 256;
            int ey = cy + (r * ag_sin256(ang)) / 256;
            if (ex - er > BOHR_VX && ex + er < BOHR_VX + BOHR_VW - 1 &&
                ey - er > BOHR_VY && ey + er < BOHR_VY + BOHR_VH - 1) {
                ag_fill_circle(ex, ey, er, e_col);
                ag_px(ex - (er > 2 ? 1 : 0), ey - (er > 2 ? 1 : 0), 0xffffffu);
            }
        }
    }

    /* Shaded nucleus with element symbol */
    int nuc_r = (e->z <= 2) ? 9 : ((e->z <= 36) ? 10 : 11);
    draw_shaded_sphere(cx, cy, nuc_r, fcol, 256,
                       BOHR_VX + 1, BOHR_VY + 1,
                       BOHR_VX + BOHR_VW - 1, BOHR_VY + BOHR_VH - 1);
    int slen = ag_slen(e->sym);
    ag_text(cx - (slen * 6 - 1) / 2, cy - 3, e->sym, 0xffffffu);

    /* Corner telemetry inside Bohr viewport */
    char info[24];
    info[0] = 0;
    str_cat_int(info, (int)sizeof(info), (long)nshells);
    str_cat(info, (int)sizeof(info), nshells == 1 ? " shell" : " shells");
    ag_text(BOHR_VX + 5, BOHR_VY + 4, info, AG_MUTED);

    info[0] = 0;
    str_cat(info, (int)sizeof(info), "Val:");
    str_cat_int(info, (int)sizeof(info), (long)elem_valence(e));
    str_cat(info, (int)sizeof(info), "e-");
    ag_text(BOHR_VX + 5, BOHR_VY + BOHR_VH - 11, info, 0xfde047u);

    info[0] = 0;
    str_cat(info, (int)sizeof(info), "e-:");
    str_cat_int(info, (int)sizeof(info), (long)e->z);
    int rw = ag_slen(info) * 6;
    ag_text(BOHR_VX + BOHR_VW - rw - 5, BOHR_VY + BOHR_VH - 11, info, AG_ACCENT);

    if (clicked && ag_hit(mx, my, BOHR_VX, BOHR_VY, BOHR_VW, BOHR_VH)) {
        bohr_anim = !bohr_anim;
        set_status(bohr_anim ? "Bohr orbital animation resumed" : "Bohr orbital animation paused");
        return 1;
    }
    return 0;
}

/* =========================================================================
 * Tab 1: Periodic Table, Spotlight, Inspector & Molar Mass Mixer
 * ========================================================================= */

static int draw_periodic_tab(int clicked, int mx, int my) {
    int changed = 0;
    const Element *sel = &elements[sel_elem];

    /* Left Periodic Table Container */
    ag_panel(PT_PANEL_X, PT_PANEL_Y, PT_PANEL_W, PT_PANEL_H, AG_PANEL, AG_BORDER);

    /* Group numbers 1..18 header */
    for (int g = 0; g < 18; ++g) {
        char gb[4];
        ag_int_str(gb, (long)(g + 1));
        int gw = ag_slen(gb) * 6 - 1;
        int gx = PT_GRID_X + g * PT_PITCH_X + (PT_CELL_W - gw) / 2;
        unsigned gc = ((int)sel->group == g + 1 && sel->row < 7) ? AG_ACCENT : AG_MUTED;
        ag_text(gx, PT_PANEL_Y + 3, gb, gc);
    }

    /* Spotlight Banner inside the empty Period 1-3 valley (cols 2..11, rows 0..2) */
    {
        int sx = PT_GRID_X + 2 * PT_PITCH_X;
        int sy = PT_GRID_Y;
        int sw = 10 * PT_PITCH_X - 1;
        int sh = 3 * PT_PITCH_Y - 1;
        unsigned fc = family_color[sel->family];
        ag_panel(sx, sy, sw, sh, AG_WELL, ag_blend(AG_BORDER2, fc, 120));
        ag_rect(sx + 1, sy + 1, sw - 2, 2, fc);

        /* Selected element title */
        char hdr[40];
        hdr[0] = '#'; hdr[1] = 0;
        str_cat_int(hdr, (int)sizeof(hdr), (long)sel->z);
        str_cat(hdr, (int)sizeof(hdr), "  ");
        str_cat(hdr, (int)sizeof(hdr), sel->name);
        str_cat(hdr, (int)sizeof(hdr), " (");
        str_cat(hdr, (int)sizeof(hdr), sel->sym);
        str_cat(hdr, (int)sizeof(hdr), ")");
        ag_text_clip(sx + 8, sy + 8, sw - 16, hdr, 0xffffffu);

        /* Family & Phase badges */
        ag_rect(sx + 8, sy + 22, 7, 7, fc);
        ag_text_clip(sx + 19, sy + 22, 130, family_name[sel->family], fc);

        const char *ph = phase_name[sel->phase];
        int pw = ag_slen(ph) * 6 + 8;
        ag_panel(sx + sw - pw - 8, sy + 19, pw, 13, AG_PANEL2, phase_color[sel->phase]);
        ag_text(sx + sw - pw - 4, sy + 22, ph, phase_color[sel->phase]);

        /* Exact Atomic Mass line */
        char mbuf[44];
        mbuf[0] = 0;
        str_cat(mbuf, (int)sizeof(mbuf), "Mass: ");
        str_cat_fixed3(mbuf, (int)sizeof(mbuf), sel->mass_x1000);
        str_cat(mbuf, (int)sizeof(mbuf), " u  (");
        str_cat_fixed2(mbuf, (int)sizeof(mbuf), elem_mass_x100(sel->z));
        str_cat(mbuf, (int)sizeof(mbuf), " g/mol)");
        ag_text_clip(sx + 8, sy + 37, sw - 16, mbuf, AG_TEXT);

        /* Period, Group, Block, Valence */
        char pbuf[44];
        pbuf[0] = 0;
        str_cat(pbuf, (int)sizeof(pbuf), "Period ");
        str_cat_int(pbuf, (int)sizeof(pbuf), (long)sel->period);
        str_cat(pbuf, (int)sizeof(pbuf), "  Grp ");
        str_cat_int(pbuf, (int)sizeof(pbuf), (long)sel->group);
        str_cat(pbuf, (int)sizeof(pbuf), "  Block:");
        char blk[2] = { elem_block(sel), 0 };
        str_cat(pbuf, (int)sizeof(pbuf), blk);
        ag_text_clip(sx + 8, sy + 50, sw - 16, pbuf, AG_MUTED);

        /* Filter notice or interactive tip */
        if (filter_fam >= 0) {
            char flt[44];
            flt[0] = 0;
            str_cat(flt, (int)sizeof(flt), "Filter: ");
            str_cat(flt, (int)sizeof(flt), family_name[filter_fam]);
            str_cat(flt, (int)sizeof(flt), " (click to clear)");
            ag_text_clip(sx + 8, sy + 63, sw - 16, flt, family_color[filter_fam]);
        } else {
            ag_text_clip(sx + 8, sy + 63, sw - 16,
                         "Click tile or family | [+] adds to mix", AG_ACCENT);
        }
    }

    /* Lanthanide / Actinide placeholder connectors in Period 6 & 7 Group 3 */
    {
        int cx = PT_GRID_X + 2 * PT_PITCH_X;
        int ly = PT_GRID_Y + 5 * PT_PITCH_Y;
        int ay = PT_GRID_Y + 6 * PT_PITCH_Y;

        unsigned lc = family_color[FAM_LANTHANIDE];
        ag_panel(cx, ly, PT_CELL_W, PT_CELL_H, ag_blend(AG_WELL, lc, 36),
                 ag_blend(AG_BORDER, lc, 130));
        ag_text(cx + 5, ly + 4, "57", lc);
        ag_text(cx + 5, ly + 14, "71", lc);
        if (clicked && ag_hit(mx, my, cx, ly, PT_CELL_W, PT_CELL_H)) {
            sel_elem = 56; /* La */
            changed = 1;
        }

        unsigned ac = family_color[FAM_ACTINIDE];
        ag_panel(cx, ay, PT_CELL_W, PT_CELL_H, ag_blend(AG_WELL, ac, 36),
                 ag_blend(AG_BORDER, ac, 130));
        ag_text(cx + 5, ay + 4, "89", ac);
        ag_text(cx + 2, ay + 14, "103", ac);
        if (clicked && ag_hit(mx, my, cx, ay, PT_CELL_W, PT_CELL_H)) {
            sel_elem = 88; /* Ac */
            changed = 1;
        }

        /* Row labels for f-block rows (cols 0..2 space) */
        ag_text(PT_GRID_X + 2, PT_FBLOCK_Y + 4,  "57-71", lc);
        ag_text(PT_GRID_X + 2, PT_FBLOCK_Y + 14, "Lanthanides", AG_MUTED);
        ag_text(PT_GRID_X + 2, PT_FBLOCK_Y + PT_PITCH_Y + 4,  "89-103", ac);
        ag_text(PT_GRID_X + 2, PT_FBLOCK_Y + PT_PITCH_Y + 14, "Actinides", AG_MUTED);
    }

    /* Render All 118 Element Tiles */
    for (int i = 0; i < ELEM_COUNT; ++i) {
        const Element *e = &elements[i];
        int tx = PT_GRID_X + (int)e->col * PT_PITCH_X;
        int ty = (e->row < 7)
                 ? (PT_GRID_Y + (int)e->row * PT_PITCH_Y)
                 : (PT_FBLOCK_Y + ((int)e->row - 7) * PT_PITCH_Y);

        int is_sel = (i == sel_elem);
        int dimmed = (filter_fam >= 0 && (int)e->family != filter_fam && !is_sel);
        unsigned fc = family_color[e->family];

        unsigned bg, bd, fg_num, fg_sym;
        if (is_sel) {
            bg = ag_blend(AG_PANEL2, fc, 145);
            bd = 0xffffffu;
            fg_num = 0xffffffu;
            fg_sym = 0xffffffu;
        } else if (dimmed) {
            bg = 0x0d121cu;
            bd = 0x1d2638u;
            fg_num = 0x3b4963u;
            fg_sym = 0x4c5d7au;
        } else {
            bg = ag_blend(AG_WELL, fc, 48);
            bd = ag_blend(AG_BORDER, fc, 115);
            fg_num = ag_blend(AG_TEXT, fc, 85);
            fg_sym = 0xffffffu;
        }

        ag_panel(tx, ty, PT_CELL_W, PT_CELL_H, bg, bd);
        if (!dimmed) ag_rect(tx + 1, ty + 1, PT_CELL_W - 2, 2, is_sel ? 0xffffffu : fc);

        /* Atomic number top-left */
        char zstr[5];
        ag_int_str(zstr, (long)e->z);
        int zx = (e->z >= 100) ? (tx + 2) : (tx + 3);
        ag_text(zx, ty + 4, zstr, fg_num);

        /* Element symbol centered */
        int sw = ag_slen(e->sym) * 6 - 1;
        ag_text(tx + (PT_CELL_W - sw) / 2, ty + 14, e->sym, fg_sym);

        if (clicked && ag_hit(mx, my, tx, ty, PT_CELL_W, PT_CELL_H)) {
            sel_elem = i;
            changed = 1;
            update_elem_status(i);
        }
    }

    /* Color-Coded Chemical Family Legend & Interactive Filter (2 rows x 5 cols) */
    {
        int lx0 = PT_GRID_X;
        int ly0 = 289;
        for (int f = 0; f < FAM_COUNT; ++f) {
            int col = f % 5;
            int row = f / 5;
            int px = lx0 + col * 86;
            int py = ly0 + row * 23;
            int act = (filter_fam == f);
            unsigned fc = family_color[f];

            ag_panel(px, py, 83, 20,
                     act ? ag_blend(AG_PANEL2, fc, 95) : AG_WELL,
                     act ? fc : AG_BORDER);
            ag_rect(px + 4, py + 6, 8, 8, fc);
            ag_frame(px + 4, py + 6, 8, 8, 0xffffffu);
            ag_text_clip(px + 15, py + 7, 65, family_short[f], act ? 0xffffffu : AG_TEXT);

            if (clicked && ag_hit(mx, my, px, py, 83, 20)) {
                filter_fam = (filter_fam == f) ? -1 : f;
                changed = 1;
                if (filter_fam >= 0) {
                    char msg[64];
                    msg[0] = 0;
                    str_cat(msg, (int)sizeof(msg), "Highlighting family: ");
                    str_cat(msg, (int)sizeof(msg), family_name[f]);
                    set_status(msg);
                } else {
                    set_status("Family filter cleared (showing all 118 elements)");
                }
            }
        }
    }

    /* Right Top: Element Inspector Card (y = 26..102, h = 76) */
    {
        unsigned fc = family_color[sel->family];
        ag_panel(INS_X, INS_Y, INS_W, 76, AG_PANEL, AG_BORDER);

        /* Element Badge Tile (42 x 44) */
        int bx = INS_X + 6, by = INS_Y + 6;
        ag_panel(bx, by, 42, 44, ag_blend(AG_WELL, fc, 95), fc);
        ag_rect(bx + 1, by + 1, 40, 2, fc);
        char zb[8];
        ag_int_str(zb, (long)sel->z);
        ag_text(bx + 4, by + 5, zb, 0xffffffu);
        int sym_w = ag_slen(sel->sym) * 12 - 2;
        ag_text_s(bx + (42 - sym_w) / 2, by + 16, sel->sym, 0xffffffu, 2);
        char mshort[16];
        mshort[0] = 0;
        str_cat_fixed2(mshort, (int)sizeof(mshort), elem_mass_x100(sel->z));
        int msw = ag_slen(mshort) * 6 - 1;
        ag_text_clip(bx + ag_max(2, (42 - msw) / 2), by + 34, 38, mshort, AG_TEXT);

        /* Right text details */
        int tx = INS_X + 53;
        ag_text_clip(tx, INS_Y + 7, 130, sel->name, 0xffffffu);
        ag_text_clip(tx, INS_Y + 18, 130, family_name[sel->family], fc);

        char line[36];
        line[0] = 0;
        str_cat(line, (int)sizeof(line), "Mass: ");
        str_cat_fixed3(line, (int)sizeof(line), sel->mass_x1000);
        str_cat(line, (int)sizeof(line), " u");
        ag_text_clip(tx, INS_Y + 30, 130, line, AG_TEXT);

        line[0] = 0;
        str_cat(line, (int)sizeof(line), phase_name[sel->phase]);
        str_cat(line, (int)sizeof(line), "  P");
        str_cat_int(line, (int)sizeof(line), (long)sel->period);
        str_cat(line, (int)sizeof(line), " G");
        str_cat_int(line, (int)sizeof(line), (long)sel->group);
        ag_text_clip(tx, INS_Y + 41, 130, line, phase_color[sel->phase]);

        /* Electron Shells row */
        char sbuf[40];
        sbuf[0] = 0;
        str_cat(sbuf, (int)sizeof(sbuf), "Shells: ");
        int ns = elem_shell_count(sel);
        for (int k = 0; k < ns; ++k) {
            if (k > 0) str_cat(sbuf, (int)sizeof(sbuf), ns >= 5 ? "," : ", ");
            str_cat_int(sbuf, (int)sizeof(sbuf), (long)sel->shells[k]);
        }
        ag_text_clip(INS_X + 6, INS_Y + 55, INS_W - 12, sbuf, AG_ACCENT);

        /* Atomic # / Block / Valence line */
        char vbuf[40];
        vbuf[0] = 0;
        str_cat(vbuf, (int)sizeof(vbuf), "Z=");
        str_cat_int(vbuf, (int)sizeof(vbuf), (long)sel->z);
        str_cat(vbuf, (int)sizeof(vbuf), "  Block:");
        char bstr[2] = { elem_block(sel), 0 };
        str_cat(vbuf, (int)sizeof(vbuf), bstr);
        str_cat(vbuf, (int)sizeof(vbuf), "  Val:");
        str_cat_int(vbuf, (int)sizeof(vbuf), (long)elem_valence(sel));
        ag_text_clip(INS_X + 6, INS_Y + 65, INS_W - 12, vbuf, AG_MUTED);
    }

    /* Right Middle: Live Animated Bohr Electron Shell Model */
    changed |= draw_bohr_atom(sel, clicked, mx, my);

    /* Right Bottom: Interactive Molar Mass Calculator (Formula Mixer) */
    {
        ag_panel(CALC_X, CALC_Y, CALC_W, CALC_H, AG_PANEL, AG_BORDER);
        ag_text(CALC_X + 6, CALC_Y + 6, "MOLAR MASS", AG_MUTED);

        if (ag_button(CALC_X + 86, CALC_Y + 3, 28, 14, "+1", 0, AG_OK, clicked, mx, my)) {
            mix_add_elem(sel->z);
            changed = 1;
            char msg[64];
            msg[0] = 0;
            str_cat(msg, (int)sizeof(msg), "Added ");
            str_cat(msg, (int)sizeof(msg), sel->sym);
            str_cat(msg, (int)sizeof(msg), " -> ");
            str_cat_fixed2(msg, (int)sizeof(msg), mix_total_mass_x100());
            str_cat(msg, (int)sizeof(msg), " g/mol");
            set_status(msg);
        }
        if (ag_button(CALC_X + 117, CALC_Y + 3, 28, 14, "-1", 0, AG_WARN, clicked, mx, my)) {
            mix_remove_elem(sel->z);
            changed = 1;
        }
        if (ag_button(CALC_X + 148, CALC_Y + 3, 34, 14, "Clr", 0, AG_DANGER, clicked, mx, my)) {
            mix_clear();
            changed = 1;
        }

        char fbuf[48];
        mix_format_formula(fbuf, (int)sizeof(fbuf));
        ag_panel(CALC_X + 6, CALC_Y + 20, CALC_W - 12, 16, AG_WELL, AG_BORDER);
        ag_text_clip(CALC_X + 10, CALC_Y + 25, CALC_W - 20, fbuf, AG_TEXT);

        char mbuf[36];
        mbuf[0] = 0;
        str_cat_fixed2(mbuf, (int)sizeof(mbuf), mix_total_mass_x100());
        str_cat(mbuf, (int)sizeof(mbuf), " g/mol");
        ag_text(CALC_X + 6, CALC_Y + 41, mbuf, AG_OK);

        char cbuf[32];
        cbuf[0] = 0;
        str_cat_int(cbuf, (int)sizeof(cbuf), (long)mix_total_atoms());
        str_cat(cbuf, (int)sizeof(cbuf), " atoms  (+/-:edit)");
        ag_text_clip(CALC_X + 6, CALC_Y + 54, CALC_W - 12, cbuf, AG_MUTED);
    }

    return changed;
}

/* =========================================================================
 * Tab 2: 3D Molecule Studio (Real-Time Depth-Sorted Ball-and-Stick Renderer)
 * ========================================================================= */

typedef struct {
    int type;       /* 0 = bond sub-segment, 1 = atom sphere */
    int z_sort;     /* Painter's sort depth (back-to-front: smaller z drawn first) */
    int ax, ay;     /* Start point (bond) or center (atom) */
    int bx, by;     /* End point (bond) */
    int radius;     /* Sphere radius or cylinder radius */
    int shade;      /* Depth illumination multiplier (150..256) */
    unsigned color;
    unsigned char z_elem;
} RenderPrim;

#define PRIM_MAX 128

static void select_molecule(int idx) {
    if (idx < 0 || idx >= MOL_COUNT) return;
    cur_mol = idx;
    mol_rx = molecules[idx].init_rx;
    mol_ry = molecules[idx].init_ry;
    mol_zoom = molecules[idx].default_zoom;
    char msg[80];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Loaded 3D molecule: ");
    str_cat(msg, (int)sizeof(msg), molecules[idx].name);
    str_cat(msg, (int)sizeof(msg), " (");
    str_cat(msg, (int)sizeof(msg), molecules[idx].formula);
    str_cat(msg, (int)sizeof(msg), ") - ");
    str_cat_fixed2(msg, (int)sizeof(msg), mol_molar_mass_x100(idx));
    str_cat(msg, (int)sizeof(msg), " g/mol");
    set_status(msg);
}

static void render_3d_molecule(const Molecule *m) {
    int vx0 = M3D_VIEW_X, vy0 = M3D_VIEW_Y;
    int vw = M3D_VIEW_W, vh = M3D_VIEW_H;
    int vx1 = vx0 + vw, vy1 = vy0 + vh;
    int vcx = vx0 + vw / 2;
    int vcy = vy0 + vh / 2 - 8;

    /* Studio gradient backdrop */
    ag_grad_v(vx0, vy0, vw, vh, 0x0b101cu, 0x121b2eu);
    ag_frame(vx0, vy0, vw, vh, AG_BORDER2);

    /* Perspective floor grid lines for 3D depth reference */
    int fy = vy1 - 24;
    for (int gy = 0; gy < 4; ++gy) {
        int y = fy - gy * 7;
        unsigned gc = ag_blend(0x121b2eu, AG_BORDER, 90 - gy * 18);
        ag_rect(vx0 + 18 + gy * 16, y, vw - 36 - gy * 32, 1, gc);
    }
    for (int gx = -3; gx <= 3; ++gx) {
        int bx = vcx + gx * 52;
        int tx = vcx + gx * 32;
        ag_line(tx, fy - 21, bx, fy, 0x1b263du);
    }

    /* Subtle corner reticle marks */
    ag_rect(vx0 + 6, vy0 + 6, 10, 1, AG_BORDER2);
    ag_rect(vx0 + 6, vy0 + 6, 1, 10, AG_BORDER2);
    ag_rect(vx1 - 16, vy0 + 6, 10, 1, AG_BORDER2);
    ag_rect(vx1 - 7, vy0 + 6, 1, 10, AG_BORDER2);

    /* Rotate & project all atoms using ag_sin256 / ag_cos256 */
    int sx_ry = ag_sin256(mol_ry), cx_ry = ag_cos256(mol_ry);
    int sx_rx = ag_sin256(mol_rx), cx_rx = ag_cos256(mol_rx);

    int tz[MOL_MAX_ATOMS];
    int px[MOL_MAX_ATOMS], py[MOL_MAX_ATOMS], pr[MOL_MAX_ATOMS];

    for (int i = 0; i < m->atom_count; ++i) {
        int x0 = (int)m->atoms[i].x;
        int y0 = (int)m->atoms[i].y;
        int z0 = (int)m->atoms[i].z3;

        /* Yaw around Y */
        int x1 = (x0 * cx_ry + z0 * sx_ry) >> 8;
        int z1 = (-x0 * sx_ry + z0 * cx_ry) >> 8;
        /* Pitch around X */
        int y2 = (y0 * cx_rx - z1 * sx_rx) >> 8;
        int z2 = (y0 * sx_rx + z1 * cx_rx) >> 8;

        tz[i] = z2;

        int denom = ag_max(520 - z2, 140);
        px[i] = vcx + (x1 * mol_zoom) / denom;
        py[i] = vcy + (y2 * mol_zoom) / denom;
        pr[i] = ag_clamp((cpk_radius(m->atoms[i].z) * mol_zoom) / denom, 7, 36);
    }

    /* Soft projected drop shadows on floor */
    for (int i = 0; i < m->atom_count; ++i) {
        int sh_x = px[i];
        int sh_y = fy - 8 + (tz[i] / 16);
        int rx_s = ag_max(pr[i] - 2, 5);
        int ry_s = ag_max(rx_s / 3, 2);
        for (int dy = -ry_s; dy <= ry_s; ++dy) {
            int sy = sh_y + dy;
            if (sy <= vy0 || sy >= vy1 - 1) continue;
            for (int dx = -rx_s; dx <= rx_s; ++dx) {
                int sx = sh_x + dx;
                if (sx <= vx0 || sx >= vx1 - 1) continue;
                int v = (dx * dx * 64) / (rx_s * rx_s) + (dy * dy * 64) / (ry_s * ry_s);
                if (v <= 64) {
                    int a = ((64 - v) * 80) / 64;
                    ag_px_a(sx, sy, 0x050810u, a);
                }
            }
        }
    }

    /* Build painter's depth-sorted primitive list (segmented bonds + spheres) */
    RenderPrim prims[PRIM_MAX];
    int pcount = 0;

    for (int b = 0; b < m->bond_count; ++b) {
        int ia = (int)m->bonds[b].a;
        int ib = (int)m->bonds[b].b;
        int ord = (int)m->bonds[b].order;

        int sdx = px[ib] - px[ia];
        int sdy = py[ib] - py[ia];
        int slen = (int)ag_isqrt((unsigned)(sdx * sdx + sdy * sdy));
        int offx = 0, offy = 0;
        if (ord == 2 && slen > 2) {
            int sep = ag_clamp(mol_zoom / 85, 3, 5);
            offx = (-sdy * sep) / slen;
            offy = (sdx * sep) / slen;
        }

        int copies = (ord == 2) ? 2 : 1;
        unsigned col_a = ag_blend(0x94a3b8u, cpk_color(m->atoms[ia].z), 105);
        unsigned col_b = ag_blend(0x94a3b8u, cpk_color(m->atoms[ib].z), 105);

        for (int cp = 0; cp < copies; ++cp) {
            int ox = (copies == 2) ? (cp == 0 ? offx : -offx) : 0;
            int oy = (copies == 2) ? (cp == 0 ? offy : -offy) : 0;

            /* Split each bond stick into 4 depth-sorted segments */
            const int segs = 4;
            for (int s = 0; s < segs; ++s) {
                if (pcount >= PRIM_MAX) break;
                int x_a = px[ia] + (sdx * s) / segs + ox;
                int y_a = py[ia] + (sdy * s) / segs + oy;
                int x_b = px[ia] + (sdx * (s + 1)) / segs + ox;
                int y_b = py[ia] + (sdy * (s + 1)) / segs + oy;
                int zm = tz[ia] + ((tz[ib] - tz[ia]) * (s * 2 + 1)) / (segs * 2);

                RenderPrim *p = &prims[pcount++];
                p->type = 0;
                p->z_sort = zm;
                p->ax = x_a; p->ay = y_a;
                p->bx = x_b; p->by = y_b;
                p->radius = (ord == 2) ? 2 : 3;
                p->shade = ag_clamp(195 + (zm * 55) / 140, 140, 255);
                p->color = (s < segs / 2) ? col_a : col_b;
                p->z_elem = 0;
            }
        }
    }

    for (int i = 0; i < m->atom_count && pcount < PRIM_MAX; ++i) {
        RenderPrim *p = &prims[pcount++];
        p->type = 1;
        p->z_sort = tz[i];
        p->ax = px[i]; p->ay = py[i];
        p->bx = 0; p->by = 0;
        p->radius = pr[i];
        p->shade = ag_clamp(205 + (tz[i] * 50) / 140, 150, 256);
        p->color = cpk_color(m->atoms[i].z);
        p->z_elem = m->atoms[i].z;
    }

    /* Insertion sort back-to-front by z_sort (larger z is closer to camera) */
    for (int i = 1; i < pcount; ++i) {
        RenderPrim key = prims[i];
        int j = i - 1;
        while (j >= 0 && prims[j].z_sort > key.z_sort) {
            prims[j + 1] = prims[j];
            --j;
        }
        prims[j + 1] = key;
    }

    /* Rasterize sorted 3D primitives */
    for (int i = 0; i < pcount; ++i) {
        const RenderPrim *p = &prims[i];
        if (p->type == 0) {
            /* Shaded cylinder bond segment: dark rim + lit core + specular line */
            unsigned dark = ag_blend(0x0b0f17u, p->color, (p->shade * 145) >> 8);
            unsigned mid  = ag_blend(0x101828u, p->color, p->shade);
            unsigned hi   = ag_blend(mid, 0xffffffu, 115);

            draw_clipped_thick_line(p->ax, p->ay, p->bx, p->by, p->radius, dark,
                                    vx0 + 1, vy0 + 1, vx1 - 1, vy1 - 1);
            if (p->radius >= 2) {
                draw_clipped_thick_line(p->ax, p->ay, p->bx, p->by, p->radius - 1, mid,
                                        vx0 + 1, vy0 + 1, vx1 - 1, vy1 - 1);
            }
            draw_clipped_thick_line(p->ax - 1, p->ay - 1, p->bx - 1, p->by - 1, 0, hi,
                                    vx0 + 1, vy0 + 1, vx1 - 1, vy1 - 1);
        } else {
            draw_shaded_sphere(p->ax, p->ay, p->radius, p->color, p->shade,
                               vx0 + 1, vy0 + 1, vx1 - 1, vy1 - 1);
            if (mol_labels && p->radius >= 10 && p->z_elem >= 1 && p->z_elem <= ELEM_COUNT) {
                const char *sym = elements[p->z_elem - 1].sym;
                int sw = ag_slen(sym) * 6 - 1;
                int lx = p->ax - sw / 2;
                int ly = p->ay - 3;
                if (lx > vx0 + 2 && lx + sw < vx1 - 2 && ly > vy0 + 2 && ly + 7 < vy1 - 2) {
                    unsigned txt_c = (p->z_elem == 1) ? 0x0f172au : 0xffffffu;
                    unsigned shd_c = (p->z_elem == 1) ? 0xffffffu : 0x0b0f17u;
                    ag_text(lx + 1, ly + 1, sym, shd_c);
                    ag_text(lx, ly, sym, txt_c);
                }
            }
        }
    }

    /* Viewport corner legends (CPK key & 3D orientation) */
    ag_text(vx0 + 12, vy0 + 10, "CPK:", AG_MUTED);
    ag_fill_circle(vx0 + 44, vy0 + 13, 3, 0xe6edf6u); ag_text(vx0 + 50, vy0 + 10, "H", AG_TEXT);
    ag_fill_circle(vx0 + 66, vy0 + 13, 3, 0x525d70u); ag_text(vx0 + 72, vy0 + 10, "C", AG_TEXT);
    ag_fill_circle(vx0 + 88, vy0 + 13, 3, 0x3b82f6u); ag_text(vx0 + 94, vy0 + 10, "N", AG_TEXT);
    ag_fill_circle(vx0 + 110, vy0 + 13, 3, 0xef4444u); ag_text(vx0 + 116, vy0 + 10, "O", AG_TEXT);

    char abuf[32];
    abuf[0] = 0;
    str_cat(abuf, (int)sizeof(abuf), "RX:");
    str_cat_int(abuf, (int)sizeof(abuf), (long)((mol_rx % 360 + 360) % 360));
    str_cat(abuf, (int)sizeof(abuf), " RY:");
    str_cat_int(abuf, (int)sizeof(abuf), (long)((mol_ry % 360 + 360) % 360));
    int aw = ag_slen(abuf) * 6;
    ag_text(vx1 - aw - 10, vy0 + 10, abuf, AG_MUTED);

    ag_text(vx0 + 10, vy1 - 12, "Click quadrant or W/A/S(Shift)/D/HJKL to rotate", AG_MUTED);
}

static int draw_molecule_tab(int clicked, int mx, int my) {
    int changed = 0;
    const Molecule *m = &molecules[cur_mol];
    unsigned mm_x100 = mol_molar_mass_x100(cur_mol);

    /* Left Panel: 3D Molecule Viewport + Controls */
    ag_panel(M3D_PANEL_X, M3D_PANEL_Y, M3D_PANEL_W, M3D_PANEL_H, AG_PANEL, AG_BORDER);

    /* Viewport title bar */
    char title[48];
    title[0] = 0;
    str_cat(title, (int)sizeof(title), m->name);
    str_cat(title, (int)sizeof(title), "  (");
    str_cat(title, (int)sizeof(title), m->formula);
    str_cat(title, (int)sizeof(title), ")");
    ag_text(M3D_PANEL_X + 10, M3D_PANEL_Y + 7, title, 0xffffffu);

    char mbadge[28];
    mbadge[0] = 0;
    str_cat_fixed2(mbadge, (int)sizeof(mbadge), mm_x100);
    str_cat(mbadge, (int)sizeof(mbadge), " g/mol");
    int bw = ag_slen(mbadge) * 6;
    ag_text(M3D_PANEL_X + M3D_PANEL_W - bw - 10, M3D_PANEL_Y + 7, mbadge, AG_OK);

    /* Render 3D scene */
    render_3d_molecule(m);

    /* Click on 3D viewport nudges rotation toward clicked direction */
    if (clicked && ag_hit(mx, my, M3D_VIEW_X, M3D_VIEW_Y, M3D_VIEW_W, M3D_VIEW_H)) {
        int dx = mx - (M3D_VIEW_X + M3D_VIEW_W / 2);
        int dy = my - (M3D_VIEW_Y + M3D_VIEW_H / 2);
        mol_spin = 0;
        mol_ry = (mol_ry + (dx / 8)) % 360;
        mol_rx = (mol_rx + (dy / 8)) % 360;
        set_status("Rotated 3D molecule (Space to resume auto-spin)");
        changed = 1;
    }

    /* Bottom 3D Controls Row (y = 312..334) */
    int cy = 312;
    if (ag_button(10, cy, 46, 22, "< Yaw", 0, AG_ACCENT, clicked, mx, my)) {
        mol_spin = 0; mol_ry -= 18; changed = 1;
    }
    if (ag_button(59, cy, 46, 22, "Yaw >", 0, AG_ACCENT, clicked, mx, my)) {
        mol_spin = 0; mol_ry += 18; changed = 1;
    }
    if (ag_button(108, cy, 50, 22, "^ Pit", 0, AG_ACCENT, clicked, mx, my)) {
        mol_spin = 0; mol_rx -= 18; changed = 1;
    }
    if (ag_button(161, cy, 50, 22, "v Pit", 0, AG_ACCENT, clicked, mx, my)) {
        mol_spin = 0; mol_rx += 18; changed = 1;
    }
    if (ag_button(215, cy, 62, 22, mol_spin ? "Spin ON" : "Spin OFF",
                  mol_spin, AG_OK, clicked, mx, my)) {
        mol_spin = !mol_spin;
        set_status(mol_spin ? "3D Auto-Spin ON" : "3D Auto-Spin OFF");
        changed = 1;
    }
    if (ag_button(280, cy, 52, 22, "Labels", mol_labels, AG_ACCENT2, clicked, mx, my)) {
        mol_labels = !mol_labels;
        changed = 1;
    }
    if (ag_button(335, cy, 24, 22, "-", 0, AG_BORDER2, clicked, mx, my)) {
        mol_zoom = ag_clamp(mol_zoom - 30, 200, 520);
        changed = 1;
    }
    if (ag_button(362, cy, 24, 22, "+", 0, AG_BORDER2, clicked, mx, my)) {
        mol_zoom = ag_clamp(mol_zoom + 30, 200, 520);
        changed = 1;
    }
    if (ag_button(389, cy, 29, 22, "Rst", 0, AG_WARN, clicked, mx, my)) {
        mol_rx = m->init_rx;
        mol_ry = m->init_ry;
        mol_zoom = m->default_zoom;
        changed = 1;
    }

    /* Right Panel: 1) Molecule Selector (y = 26..132, h = 106) */
    {
        ag_panel(M3D_RIGHT_X, 26, M3D_RIGHT_W, 106, AG_PANEL, AG_BORDER);
        ag_text(M3D_RIGHT_X + 8, 32, "CLASSIC MOLECULES (1-6)", AG_MUTED);

        for (int i = 0; i < MOL_COUNT; ++i) {
            int col = i % 2;
            int row = i / 2;
            int bx = M3D_RIGHT_X + 6 + col * 99;
            int by = 45 + row * 28;
            int act = (i == cur_mol);
            unsigned ac = act ? AG_ACCENT : AG_BORDER;

            ag_panel(bx, by, 95, 25,
                     act ? ag_blend(AG_PANEL2, AG_ACCENT, 85) : AG_WELL, ac);
            if (act) ag_rect(bx + 1, by + 1, 93, 2, AG_ACCENT);

            char flbl[20];
            flbl[0] = (char)('1' + i); flbl[1] = ' '; flbl[2] = 0;
            str_cat(flbl, (int)sizeof(flbl), molecules[i].formula);
            ag_text_clip(bx + 5, by + 4, 86, flbl, act ? 0xffffffu : AG_ACCENT);
            ag_text_clip(bx + 5, by + 14, 86, molecules[i].short_name,
                         act ? AG_TEXT : AG_MUTED);

            if (clicked && ag_hit(mx, my, bx, by, 95, 25)) {
                select_molecule(i);
                changed = 1;
            }
        }
    }

    /* Right Panel: 2) Molecular Properties Card (y = 136..240, h = 104) */
    {
        int py = 136;
        ag_panel(M3D_RIGHT_X, py, M3D_RIGHT_W, 104, AG_PANEL, AG_BORDER);
        ag_text(M3D_RIGHT_X + 8, py + 6, "MOLECULAR PROPERTIES", AG_MUTED);

        int lx = M3D_RIGHT_X + 8;
        int vx = M3D_RIGHT_X + 68;
        int vw = M3D_RIGHT_W - 74;

        ag_text(lx, py + 20, "Formula:", AG_MUTED);
        ag_text_clip(vx, py + 20, vw, m->formula, 0xffffffu);

        ag_text(lx, py + 33, "Mass:", AG_MUTED);
        char ms[24];
        ms[0] = 0;
        str_cat_fixed2(ms, (int)sizeof(ms), mm_x100);
        str_cat(ms, (int)sizeof(ms), " g/mol");
        ag_text_clip(vx, py + 33, vw, ms, AG_OK);

        ag_text(lx, py + 46, "Geometry:", AG_MUTED);
        ag_text_clip(vx, py + 46, vw, m->geometry, AG_ACCENT);

        ag_text(lx, py + 59, "Angle:", AG_MUTED);
        ag_text_clip(vx, py + 59, vw, m->bond_angle, AG_TEXT);

        ag_text(lx, py + 72, "Polarity:", AG_MUTED);
        ag_text_clip(vx, py + 72, vw, m->polarity,
                     ag_streq(m->polarity, "Polar") ? AG_WARN : AG_MUTED);

        ag_text(lx, py + 85, "State:", AG_MUTED);
        ag_text_clip(vx, py + 85, vw, m->state_info, AG_TEXT);
    }

    /* Right Panel: 3) Live Molar Mass Breakdown Card (y = 244..339, h = 96) */
    {
        int py = 244;
        ag_panel(M3D_RIGHT_X, py, M3D_RIGHT_W, 96, AG_PANEL, AG_BORDER);
        ag_text(M3D_RIGHT_X + 8, py + 6, "MOLAR MASS BREAKDOWN", AG_MUTED);

        /* Tally unique elements in current molecule */
        unsigned char uz[4];
        int ucnt[4];
        int ulen = 0;
        for (int i = 0; i < m->atom_count; ++i) {
            unsigned char z = m->atoms[i].z;
            int found = -1;
            for (int j = 0; j < ulen; ++j) if (uz[j] == z) { found = j; break; }
            if (found >= 0) ++ucnt[found];
            else if (ulen < 4) { uz[ulen] = z; ucnt[ulen] = 1; ++ulen; }
        }

        unsigned total_x1000 = mol_molar_mass_x1000(cur_mol);
        if (total_x1000 == 0u) total_x1000 = 1u;

        for (int i = 0; i < ulen; ++i) {
            int ry = py + 20 + i * 20;
            unsigned z = uz[i];
            unsigned part_x1000 = elements[z - 1u].mass_x1000 * (unsigned)ucnt[i];
            unsigned part_x100 = (part_x1000 + 5u) / 10u;
            unsigned pct_x10 = (part_x1000 * 1000u + total_x1000 / 2u) / total_x1000;
            unsigned ec = cpk_color(uz[i]);

            ag_rect(M3D_RIGHT_X + 8, ry + 1, 7, 7, ec);
            ag_frame(M3D_RIGHT_X + 8, ry + 1, 7, 7, AG_BORDER2);

            char row[40];
            row[0] = 0;
            str_cat(row, (int)sizeof(row), elements[z - 1u].sym);
            str_cat(row, (int)sizeof(row), " x");
            str_cat_int(row, (int)sizeof(row), (long)ucnt[i]);
            str_cat(row, (int)sizeof(row), "  ");
            str_cat_fixed2(row, (int)sizeof(row), part_x100);
            str_cat(row, (int)sizeof(row), "g");
            ag_text_clip(M3D_RIGHT_X + 19, ry + 1, 130, row, AG_TEXT);

            char pstr[12];
            pstr[0] = 0;
            str_cat_fixed1(pstr, (int)sizeof(pstr), pct_x10);
            str_cat(pstr, (int)sizeof(pstr), "%");
            int pw = ag_slen(pstr) * 6;
            ag_text(M3D_RIGHT_X + M3D_RIGHT_W - pw - 8, ry + 1, pstr, AG_ACCENT);

            /* Percentage bar */
            int bar_w = M3D_RIGHT_W - 16;
            int fill_w = (int)((part_x1000 * (unsigned)bar_w) / total_x1000);
            ag_rect(M3D_RIGHT_X + 8, ry + 11, bar_w, 4, AG_WELL);
            if (fill_w > 0) ag_rect(M3D_RIGHT_X + 8, ry + 11, fill_w, 4, ec);
        }

        /* Total footer */
        ag_rect(M3D_RIGHT_X + 8, py + 80, M3D_RIGHT_W - 16, 1, AG_BORDER);
        char tot[36];
        tot[0] = 0;
        str_cat(tot, (int)sizeof(tot), "Total: ");
        str_cat_fixed2(tot, (int)sizeof(tot), mm_x100);
        str_cat(tot, (int)sizeof(tot), " g/mol (");
        str_cat_int(tot, (int)sizeof(tot), (long)m->atom_count);
        str_cat(tot, (int)sizeof(tot), " atoms)");
        ag_text_clip(M3D_RIGHT_X + 8, py + 84, M3D_RIGHT_W - 16, tot, AG_OK);
    }

    return changed;
}

/* =========================================================================
 * BMP Export & Main Studio Frame
 * ========================================================================= */

static void export_current_view_bmp(void) {
    char path[64];
    long rc = ag_save_bmp_region("/home/user/vibechem.bmp", 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        set_status("Saved 24-bit BMP -> /home/user/vibechem.bmp");
        return;
    }
    if (rc == -VIBE_EEXIST) {
        for (int idx = 2; idx <= 99; ++idx) {
            path[0] = 0;
            str_cat(path, (int)sizeof(path), "/home/user/vibechem");
            str_cat_int(path, (int)sizeof(path), (long)idx);
            str_cat(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc >= 0) {
                char msg[88];
                msg[0] = 0;
                str_cat(msg, (int)sizeof(msg), "Saved 24-bit BMP -> ");
                str_cat(msg, (int)sizeof(msg), path);
                set_status(msg);
                return;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    char err[64];
    err[0] = 0;
    str_cat(err, (int)sizeof(err), "BMP export failed (err ");
    str_cat_int(err, (int)sizeof(err), rc);
    str_cat(err, (int)sizeof(err), ")");
    set_status(err);
}

static int render_studio(int clicked, int mx, int my) {
    int changed = 0;
    ag_clear(AG_BG);

    /* Custom Studio Top Bar (y = 0..23) with 2 Interactive Tab Buttons */
    ag_grad_h(0, 0, AG_W, 24, 0x161d2bu, 0x1e2840u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, "VibeChem", AG_TEXT);

    if (ag_button(74, 3, 148, 18, "Periodic & Atom Lab",
                  cur_tab == TAB_PERIODIC, AG_ACCENT, clicked, mx, my)) {
        cur_tab = TAB_PERIODIC;
        set_status("Periodic Table & Live Bohr Atom Lab (118 elements)");
        changed = 1;
    }
    if (ag_button(226, 3, 142, 18, "3D Molecule Studio",
                  cur_tab == TAB_MOLECULE, AG_ACCENT2, clicked, mx, my)) {
        cur_tab = TAB_MOLECULE;
        set_status("3D Molecule Studio: keys 1-6 select molecule, Space toggles spin");
        changed = 1;
    }
    if (ag_button(374, 3, 72, 18, "Save BMP", 0, AG_OK, clicked, mx, my)) {
        pending_bmp_export = 1;
        changed = 1;
    }

    /* Live header summary badge */
    char badge[32];
    badge[0] = 0;
    if (cur_tab == TAB_PERIODIC) {
        const Element *e = &elements[sel_elem];
        str_cat(badge, (int)sizeof(badge), "Z=");
        str_cat_int(badge, (int)sizeof(badge), (long)e->z);
        str_cat(badge, (int)sizeof(badge), " ");
        str_cat(badge, (int)sizeof(badge), e->sym);
        str_cat(badge, (int)sizeof(badge), " ");
        str_cat_fixed2(badge, (int)sizeof(badge), elem_mass_x100(e->z));
        str_cat(badge, (int)sizeof(badge), "u");
    } else {
        str_cat(badge, (int)sizeof(badge), molecules[cur_mol].formula);
        str_cat(badge, (int)sizeof(badge), " ");
        str_cat_fixed2(badge, (int)sizeof(badge), mol_molar_mass_x100(cur_mol));
    }
    ag_panel(452, 4, 134, 16, AG_WELL, AG_BORDER);
    ag_text_clip(457, 8, 124, badge, AG_ACCENT);

    if (ag_button(590, 3, 44, 18, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
        changed = 1;
    }

    /* Active Tab Workspace */
    if (cur_tab == TAB_PERIODIC) changed |= draw_periodic_tab(clicked, mx, my);
    else changed |= draw_molecule_tab(clicked, mx, my);

    /* Bottom Status Bar */
    ag_statusbar(status_msg,
                 cur_tab == TAB_PERIODIC
                 ? "Tab:3D  [/]:Z  s:BMP  Q:Quit"
                 : "Tab:Table  1-6:Mol  Space:Spin  s:BMP");
    return changed;
}

/* =========================================================================
 * Keyboard Input Handling
 * ========================================================================= */

static int handle_key(int k) {
    switch (k) {
    case 'q': case 'Q': case 27:
        want_quit = 1;
        return 1;
    case '\t':
        cur_tab = (cur_tab == TAB_PERIODIC) ? TAB_MOLECULE : TAB_PERIODIC;
        set_status(cur_tab == TAB_PERIODIC
                   ? "Switched to Periodic Table & Bohr Atom Lab"
                   : "Switched to 3D Molecule Studio (keys 1-6 select molecule)");
        return 1;
    case 's': case 'e': case 'E':
        render_studio(0, 0, 0);
        export_current_view_bmp();
        return 1;
    case ' ':
        if (cur_tab == TAB_PERIODIC) {
            bohr_anim = !bohr_anim;
            set_status(bohr_anim ? "Bohr orbital animation ON" : "Bohr orbital animation PAUSED");
        } else {
            mol_spin = !mol_spin;
            set_status(mol_spin ? "3D Auto-Spin ON" : "3D Auto-Spin PAUSED");
        }
        return 1;
    default:
        break;
    }

    if (cur_tab == TAB_PERIODIC) {
        switch (k) {
        case 'w': case 'W': case 'k': case 'K': nav_periodic(-1, 0); return 1;
        case 'S': case 'x': case 'X': case 'j': case 'J': nav_periodic(1, 0); return 1;
        case 'a': case 'A': case 'h': case 'H': nav_periodic(0, -1); return 1;
        case 'd': case 'D': case 'l': case 'L': nav_periodic(0, 1); return 1;
        case '[': case ',':
            sel_elem = (sel_elem + ELEM_COUNT - 1) % ELEM_COUNT;
            update_elem_status(sel_elem);
            return 1;
        case ']': case '.':
            sel_elem = (sel_elem + 1) % ELEM_COUNT;
            update_elem_status(sel_elem);
            return 1;
        case '+': case '=': case '\n':
            mix_add_elem(elements[sel_elem].z);
            return 1;
        case '-': case '_': case '\b':
            mix_remove_elem(elements[sel_elem].z);
            return 1;
        case 'c': case 'C':
            mix_clear();
            return 1;
        case 'f': case 'F':
            filter_fam = (filter_fam + 2 > FAM_COUNT) ? -1 : filter_fam + 1;
            return 1;
        case 'm': case 'M':
            cur_tab = TAB_MOLECULE;
            return 1;
        default:
            return 0;
        }
    } else {
        switch (k) {
        case '1': select_molecule(0); return 1;
        case '2': select_molecule(1); return 1;
        case '3': select_molecule(2); return 1;
        case '4': select_molecule(3); return 1;
        case '5': select_molecule(4); return 1;
        case '6': select_molecule(5); return 1;
        case '[': case ',':
            select_molecule((cur_mol + MOL_COUNT - 1) % MOL_COUNT);
            return 1;
        case ']': case '.':
            select_molecule((cur_mol + 1) % MOL_COUNT);
            return 1;
        case 'w': case 'W': case 'k': case 'K':
            mol_spin = 0; mol_rx -= 15; return 1;
        case 'S': case 'x': case 'X': case 'j': case 'J':
            mol_spin = 0; mol_rx += 15; return 1;
        case 'a': case 'A': case 'h': case 'H':
            mol_spin = 0; mol_ry -= 15; return 1;
        case 'd': case 'D': case 'l': case 'L':
            mol_spin = 0; mol_ry += 15; return 1;
        case '+': case '=':
            mol_zoom = ag_clamp(mol_zoom + 24, 200, 520); return 1;
        case '-': case '_':
            mol_zoom = ag_clamp(mol_zoom - 24, 200, 520); return 1;
        case 'r': case 'R':
            mol_rx = molecules[cur_mol].init_rx;
            mol_ry = molecules[cur_mol].init_ry;
            mol_zoom = molecules[cur_mol].default_zoom;
            return 1;
        case 'b': case 'B':
            mol_labels = !mol_labels; return 1;
        case 'p': case 'P': case 't': case 'T':
            cur_tab = TAB_PERIODIC; return 1;
        default:
            return 0;
        }
    }
}

/* =========================================================================
 * CLI Modes: --help & --self-test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("VibeChem - Interactive Periodic Table, Bohr Atom & 3D Molecule Studio\n");
    vibe_print("Usage: vibechem [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 Chemistry Studio\n");
    vibe_print("  --help       Show this usage help\n");
    vibe_print("  --self-test  Verify all 118 elements, molar masses (H2O, C6H6), and BMP export\n\n");
    vibe_print("Controls:\n");
    vibe_print("  Tab            Switch Periodic Table <-> 3D Molecule Studio\n");
    vibe_print("  W/A/S(Shift)/D Navigate periodic table or rotate 3D molecule (also H/J/K/L, X)\n");
    vibe_print("  [ / ]          Previous / Next element or molecule\n");
    vibe_print("  1-6            Select 3D molecule (H2O, CO2, CH4, NH3, C6H6, C2H5OH)\n");
    vibe_print("  Space          Toggle Bohr electron animation / 3D auto-spin\n");
    vibe_print("  + / - / C      Add / remove element in Molar Mass Calculator / Clear\n");
    vibe_print("  s              Export current view as 24-bit BMP (/home/user/vibechem.bmp)\n");
    vibe_print("  q / Esc        Quit\n");
}

static int alloc_offscreen_buffers(void) {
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
    if (alloc_offscreen_buffers() < 0) {
        vibe_print("vibechem: FAIL (alloc)\n");
        return 1;
    }

    init_grid_lookup();
    mix_reset_default();

    /* 1. Verify all 118 elements: numbering, names, symbols, masses, shells, grid */
    unsigned char seen_cell[9][18];
    vu_memset(seen_cell, 0, sizeof(seen_cell));

    if (!ag_streq(elements[0].sym, "H") || !ag_streq(elements[117].sym, "Og")) {
        vibe_print("vibechem: FAIL (endpoints)\n");
        return 1;
    }

    for (int i = 0; i < ELEM_COUNT; ++i) {
        const Element *e = &elements[i];
        if ((int)e->z != i + 1 || !e->sym || !e->sym[0] || !e->name || !e->name[0] ||
            e->mass_x1000 == 0u || e->family >= FAM_COUNT || e->phase > PHASE_SOLID ||
            e->row >= 9 || e->col >= 18 || e->period < 1 || e->period > 7 ||
            e->group < 1 || e->group > 18) {
            vibe_print("vibechem: FAIL (element metadata Z=");
            vu_print_i64((vu_i64)(i + 1));
            vibe_print(")\n");
            return 1;
        }
        int e_sum = 0;
        for (int s = 0; s < 7; ++s) e_sum += (int)e->shells[s];
        if (e_sum != (int)e->z) {
            vibe_print("vibechem: FAIL (electron shells Z=");
            vu_print_i64((vu_i64)e->z);
            vibe_print(")\n");
            return 1;
        }
        if (seen_cell[e->row][e->col]) {
            vibe_print("vibechem: FAIL (grid collision Z=");
            vu_print_i64((vu_i64)e->z);
            vibe_print(")\n");
            return 1;
        }
        seen_cell[e->row][e->col] = 1;
    }

    /* 2. Verify exact molar masses for all 6 molecules (H2O=18.02, C6H6=78.11) */
    unsigned mm_h2o    = mol_molar_mass_x100(MOL_H2O);
    unsigned mm_co2    = mol_molar_mass_x100(MOL_CO2);
    unsigned mm_ch4    = mol_molar_mass_x100(MOL_CH4);
    unsigned mm_nh3    = mol_molar_mass_x100(MOL_NH3);
    unsigned mm_c6h6   = mol_molar_mass_x100(MOL_C6H6);
    unsigned mm_c2h5oh = mol_molar_mass_x100(MOL_C2H5OH);

    if (mm_h2o != 1802u || mm_co2 != 4401u || mm_ch4 != 1604u ||
        mm_nh3 != 1703u || mm_c6h6 != 7811u || mm_c2h5oh != 4607u) {
        vibe_print("vibechem: FAIL (molar mass)\n");
        return 1;
    }
    if (mix_total_mass_x100() != 1802u) {
        vibe_print("vibechem: FAIL (mixer)\n");
        return 1;
    }

    /* 3. Render both tabs offscreen and export BMP */
    cur_tab = TAB_MOLECULE;
    cur_mol = MOL_C6H6;
    render_studio(0, 0, 0);

    cur_tab = TAB_PERIODIC;
    sel_elem = 5; /* Carbon */
    bohr_deg = 45;
    render_studio(0, 0, 0);

    const char *test_path = "/home/user/vibechem-test.bmp";
    long rc = ag_save_bmp_region(test_path, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibechem: FAIL (bmp save ");
        vu_print_i64((vu_i64)rc);
        vibe_print(")\n");
        return 1;
    }

    /* Validate exported 24-bit BMP header */
    long got = vibe_read_file(test_path, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u || ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibechem: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("vibechem: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    if (argc >= 2) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibechem: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibechem: failed to open 640x360 canvas\n");
        return 1;
    }

    init_grid_lookup();
    mix_reset_default();

    unsigned long last_anim_ms = (unsigned long)vibe_clock_ms();
    int dirty = 1;

    while (!want_quit) {
        /* 1. Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) return 0;
            if (k == 0) break;
            if (handle_key((int)k)) dirty = 1;
            if (want_quit) return 0;
        }

        /* 2. Advance live Bohr orbital / 3D molecule auto-spin animation (~30 FPS) */
        unsigned long now = (unsigned long)vibe_clock_ms();
        if (now - last_anim_ms >= 33ul) {
            last_anim_ms = now;
            if (cur_tab == TAB_PERIODIC && bohr_anim) {
                bohr_deg = (bohr_deg + 4) % 1440;
                dirty = 1;
            } else if (cur_tab == TAB_MOLECULE && mol_spin) {
                mol_ry = (mol_ry + 2) % 360;
                dirty = 1;
            }
        }

        /* 3. Poll mouse clicks */
        long clk = vibe_click();
        if (clk < 0) return 0;
        int clicked = (clk > 0);
        int mx = 0, my = 0;
        if (clicked) {
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            dirty = 1;
        }

        /* 4. Render & present */
        if (dirty) {
            int state_changed = render_studio(clicked, mx, my);
            if (want_quit) return 0;
            if (pending_bmp_export) {
                pending_bmp_export = 0;
                /* Save complete freshly-rendered frame, then show status */
                render_studio(0, 0, 0);
                export_current_view_bmp();
                state_changed = 1;
            }
            if (state_changed) {
                /* Re-render once with updated state so zero 1-frame lag */
                render_studio(0, 0, 0);
            }
            if (ag_present() < 0) return 0;
            dirty = 0;
        }

        vibe_sleep(16);
    }

    return 0;
}
