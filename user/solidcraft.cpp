/* SolidCraft: Native x86-64 ELF64 3D Voxel Solid & CSG Sculpting Studio for VibeOS.
 * Pure integer math, zero libc/STL, 640x360 software framebuffer via art_gfx.h. */

#include "vibe_util.h"
#include "art_gfx.h"

namespace {

static constexpr int DIM = 16;
static constexpr int VOX_BYTES = DIM * DIM * DIM;
static constexpr int VOX_HEADER_SIZE = 16;
static constexpr int VOX_FILE_SIZE = VOX_HEADER_SIZE + VOX_BYTES; /* 4112 B <= 5 KiB */
static constexpr int NUM_MATS = 12;
static constexpr int UNDO_CAP = 8;

/* Layout constants (640 x 360) */
static constexpr int LEFT_W = 128;
static constexpr int RIGHT_W = 144;
static constexpr int TOP_H = 24;
static constexpr int BOT_H = 18;
static constexpr int VP_X = LEFT_W;
static constexpr int VP_Y = TOP_H;
static constexpr int VP_W = AG_W - LEFT_W - RIGHT_W; /* 368 */
static constexpr int VP_H = AG_H - TOP_H - BOT_H;    /* 318 */
static constexpr int VP_CX = VP_X + VP_W / 2;        /* 312 */
static constexpr int VP_CY = VP_Y + VP_H / 2 + 2;    /* 185 */
static constexpr int RIGHT_X = AG_W - RIGHT_W;       /* 496 */

/* Isometric projection constants (fixed-point /256 and scale /16) */
static constexpr int PITCH_COS = 220; /* ~cos(31 deg) * 256 */
static constexpr int PITCH_SIN = 132; /* ~sin(31 deg) * 256 */
static constexpr int SCALE_Q4 = 184;  /* 11.5 px per voxel unit */

enum ClickMode {
    CLICK_PICK = 0,
    CLICK_ADD  = 1,
    CLICK_CUT  = 2
};

enum PresetId {
    PRESET_CITADEL = 0,
    PRESET_ARCH    = 1,
    PRESET_MECH    = 2,
    PRESET_CLEAR   = 3
};

struct MaterialDef {
    unsigned rgb;
    const char *name;
};

/* Index 0 unused (empty); 1..12 are valid sculptural materials */
static const MaterialDef MATS[NUM_MATS + 1] = {
    {0x000000u, "Empty"},
    {0xe6edf5u, "Titanium"},
    {0x6e8098u, "Slate"},
    {0x3b82f6u, "Cobalt"},
    {0x22d3eeu, "Cyan Core"},
    {0x10b981u, "Emerald"},
    {0xf59e0bu, "Amber Gold"},
    {0xef4444u, "Crimson"},
    {0xa855f7u, "Violet"},
    {0xd97745u, "Terracotta"},
    {0xd8ccb4u, "Limestone"},
    {0x333c4eu, "Obsidian"},
    {0xec4899u, "Magenta"}
};

/* Freestanding byte copy/zero loops with compiler barriers so GCC -Os
 * never emits external libc memcpy/memset references. */
static void sc_zero(void *dst, unsigned n) {
    unsigned char *p = (unsigned char *)dst;
    for (unsigned i = 0; i < n; ++i) {
        p[i] = 0;
        __asm__ volatile("" : "+r"(p) :: "memory");
    }
}

static void sc_copy(void *dst, const void *src, unsigned n) {
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned i = 0; i < n; ++i) {
        d[i] = s[i];
        __asm__ volatile("" : "+r"(d) :: "memory");
    }
}

/* Bounded string builder (zero libc) */
struct StrBuf {
    char buf[96];
    int len;

    void clear() { len = 0; buf[0] = 0; }

    void push(char c) {
        if (len < (int)sizeof(buf) - 1) {
            buf[len++] = c;
            buf[len] = 0;
        }
    }

    void add(const char *s) {
        if (!s) return;
        while (*s && len < (int)sizeof(buf) - 1) {
            buf[len++] = *s++;
        }
        buf[len] = 0;
    }

    void add_int(long v) {
        char tmp[24];
        ag_int_str(tmp, v);
        add(tmp);
    }

    void add_pad2(int v) {
        if (v < 0) { push('-'); v = -v; }
        if (v < 10) push('0');
        add_int(v);
    }

    void add_pad3(int v) {
        if (v < 0) { push('-'); v = -v; }
        if (v < 100) push('0');
        if (v < 10) push('0');
        add_int(v);
    }
};

struct PickHit {
    int hit;
    int x, y, z;
    int nx, ny, nz;
    int is_floor;
};

/* Core SolidCraft studio state */
struct Studio {
    vu_u8 vox[DIM][DIM][DIM];
    vu_u8 undo_ring[UNDO_CAP][VOX_BYTES];
    int undo_head;
    int undo_count;

    /* Projected integer vertex cache for all 17x17x17 grid corners */
    short proj_x[DIM + 1][DIM + 1][DIM + 1];
    short proj_y[DIM + 1][DIM + 1][DIM + 1];

    int cx, cy, cz;
    int cur_mat;
    int csg_r;
    int yaw_deg;
    int auto_spin;
    int ao_on;
    int edge_on;
    int click_mode;
    int active_preset;
    long last_spin_ms;

    char last_vox_path[64];
    char status[96];
};

static Studio S;

static inline int in_bounds(int x, int y, int z) {
    return (unsigned)x < (unsigned)DIM &&
           (unsigned)y < (unsigned)DIM &&
           (unsigned)z < (unsigned)DIM;
}

static inline vu_u8 vox_get(int x, int y, int z) {
    if (!in_bounds(x, y, z)) return 0;
    return S.vox[x][y][z];
}

static inline void vox_set(int x, int y, int z, vu_u8 m) {
    if (in_bounds(x, y, z)) S.vox[x][y][z] = m;
}

static void set_status(const char *msg) {
    ag_scpy(S.status, msg, (int)sizeof(S.status));
}

static void undo_push() {
    sc_copy(S.undo_ring[S.undo_head], &S.vox[0][0][0], VOX_BYTES);
    S.undo_head = (S.undo_head + 1) % UNDO_CAP;
    if (S.undo_count < UNDO_CAP) ++S.undo_count;
}

static int undo_pop() {
    if (S.undo_count <= 0) {
        set_status("Nothing to undo");
        return 0;
    }
    S.undo_head = (S.undo_head + UNDO_CAP - 1) % UNDO_CAP;
    --S.undo_count;
    sc_copy(&S.vox[0][0][0], S.undo_ring[S.undo_head], VOX_BYTES);
    set_status("Undid last operation");
    return 1;
}

static int count_voxels() {
    int n = 0;
    for (int x = 0; x < DIM; ++x)
        for (int y = 0; y < DIM; ++y)
            for (int z = 0; z < DIM; ++z)
                if (S.vox[x][y][z]) ++n;
    return n;
}

static int count_layer_voxels(int y) {
    if ((unsigned)y >= (unsigned)DIM) return 0;
    int n = 0;
    for (int x = 0; x < DIM; ++x)
        for (int z = 0; z < DIM; ++z)
            if (S.vox[x][y][z]) ++n;
    return n;
}

static int is_symmetric_x() {
    for (int x = 0; x < DIM / 2; ++x)
        for (int y = 0; y < DIM; ++y)
            for (int z = 0; z < DIM; ++z)
                if (S.vox[x][y][z] != S.vox[DIM - 1 - x][y][z]) return 0;
    return 1;
}

/* =========================================================================
 * CSG Solid Operations
 * ========================================================================= */

static int csg_sphere_at(int cx, int cy, int cz, int radius, vu_u8 mat) {
    int r = ag_clamp(radius, 1, 8);
    int thresh = r * r + (r >= 2 ? 1 : 0);
    int changed = 0;
    for (int x = 0; x < DIM; ++x) {
        int dx = x - cx;
        int dx2 = dx * dx;
        if (dx2 > thresh) continue;
        for (int y = 0; y < DIM; ++y) {
            int dy = y - cy;
            int dxy2 = dx2 + dy * dy;
            if (dxy2 > thresh) continue;
            for (int z = 0; z < DIM; ++z) {
                int dz = z - cz;
                if (dxy2 + dz * dz <= thresh) {
                    if (S.vox[x][y][z] != mat) {
                        S.vox[x][y][z] = mat;
                        ++changed;
                    }
                }
            }
        }
    }
    return changed;
}

static int csg_box_at(int cx, int cy, int cz, int half_ext, vu_u8 mat) {
    int h = ag_clamp(half_ext, 1, 7);
    int x0 = ag_max(0, cx - h), x1 = ag_min(DIM - 1, cx + h);
    int y0 = ag_max(0, cy - h), y1 = ag_min(DIM - 1, cy + h);
    int z0 = ag_max(0, cz - h), z1 = ag_min(DIM - 1, cz + h);
    int changed = 0;
    for (int x = x0; x <= x1; ++x)
        for (int y = y0; y <= y1; ++y)
            for (int z = z0; z <= z1; ++z)
                if (S.vox[x][y][z] != mat) {
                    S.vox[x][y][z] = mat;
                    ++changed;
                }
    return changed;
}

static void op_csg_sphere(int add_mode) {
    undo_push();
    int n = csg_sphere_at(S.cx, S.cy, S.cz, S.csg_r, add_mode ? (vu_u8)S.cur_mat : 0);
    StrBuf sb;
    sb.clear();
    sb.add(add_mode ? "CSG +Sphere R=" : "CSG -Sphere R=");
    sb.add_int(S.csg_r);
    sb.add(add_mode ? " (+" : " (-");
    sb.add_int(n);
    sb.add(" vox)");
    set_status(sb.buf);
}

static void op_csg_box(int add_mode) {
    undo_push();
    int n = csg_box_at(S.cx, S.cy, S.cz, S.csg_r, add_mode ? (vu_u8)S.cur_mat : 0);
    StrBuf sb;
    sb.clear();
    sb.add(add_mode ? "CSG +Box R=" : "CSG -Box R=");
    sb.add_int(S.csg_r);
    sb.add(add_mode ? " (+" : " (-");
    sb.add_int(n);
    sb.add(" vox)");
    set_status(sb.buf);
}

static int op_hollow_shell() {
    static vu_u8 snap[DIM][DIM][DIM];
    undo_push();
    sc_copy(&snap[0][0][0], &S.vox[0][0][0], VOX_BYTES);
    int carved = 0;
    for (int x = 1; x < DIM - 1; ++x) {
        for (int y = 1; y < DIM - 1; ++y) {
            for (int z = 1; z < DIM - 1; ++z) {
                if (!snap[x][y][z]) continue;
                if (snap[x - 1][y][z] && snap[x + 1][y][z] &&
                    snap[x][y - 1][z] && snap[x][y + 1][z] &&
                    snap[x][y][z - 1] && snap[x][y][z + 1]) {
                    S.vox[x][y][z] = 0;
                    ++carved;
                }
            }
        }
    }
    StrBuf sb;
    sb.clear();
    sb.add("Hollow Shell: carved ");
    sb.add_int(carved);
    sb.add(" interior vox");
    set_status(sb.buf);
    return carved;
}

static int op_mirror_x() {
    undo_push();
    int right_to_left = (S.cx >= DIM / 2);
    int changed = 0;
    for (int x = 0; x < DIM / 2; ++x) {
        int mx = DIM - 1 - x;
        for (int y = 0; y < DIM; ++y) {
            for (int z = 0; z < DIM; ++z) {
                if (right_to_left) {
                    if (S.vox[x][y][z] != S.vox[mx][y][z]) {
                        S.vox[x][y][z] = S.vox[mx][y][z];
                        ++changed;
                    }
                } else {
                    if (S.vox[mx][y][z] != S.vox[x][y][z]) {
                        S.vox[mx][y][z] = S.vox[x][y][z];
                        ++changed;
                    }
                }
            }
        }
    }
    StrBuf sb;
    sb.clear();
    sb.add(right_to_left ? "Mirror X (R->L): " : "Mirror X (L->R): ");
    sb.add_int(changed);
    sb.add(" vox");
    set_status(sb.buf);
    return changed;
}

/* =========================================================================
 * Built-in 3D Sculptural Presets
 * ========================================================================= */

static void fill_box_raw(int x0, int y0, int z0, int x1, int y1, int z1, vu_u8 m) {
    for (int x = ag_max(0, x0); x <= ag_min(DIM - 1, x1); ++x)
        for (int y = ag_max(0, y0); y <= ag_min(DIM - 1, y1); ++y)
            for (int z = ag_max(0, z0); z <= ag_min(DIM - 1, z1); ++z)
                S.vox[x][y][z] = m;
}

/* Miniature futuristic citadel & grand vaulted archway */
static void build_preset_citadel() {
    sc_zero(&S.vox[0][0][0], VOX_BYTES);

    /* Stepped obsidian & slate foundation plinth with chamfered corners */
    fill_box_raw(1, 0, 1, 14, 0, 14, 11);
    S.vox[1][0][1] = S.vox[14][0][1] = S.vox[1][0][14] = S.vox[14][0][14] = 0;
    fill_box_raw(2, 1, 2, 13, 1, 13, 2);

    /* Glowing cyan energy channels across plinth */
    for (int i = 2; i <= 13; ++i) {
        S.vox[i][1][7] = 4;
        S.vox[i][1][8] = 4;
        S.vox[7][1][i] = 4;
        S.vox[8][1][i] = 4;
    }

    /* Four corner bastion towers */
    static const int tx[2] = {2, 11};
    static const int tz[2] = {2, 11};
    for (int i = 0; i < 2; ++i) {
        for (int j = 0; j < 2; ++j) {
            int bx = tx[i], bz = tz[j];
            fill_box_raw(bx, 2, bz, bx + 2, 9, bz + 2, 1);
            /* Cobalt armor belt & slate base trim */
            fill_box_raw(bx, 2, bz, bx + 2, 2, bz + 2, 2);
            fill_box_raw(bx, 6, bz, bx + 2, 6, bz + 2, 3);
            /* Glowing amber/cyan observation slits */
            S.vox[bx + 1][4][bz] = 6;
            S.vox[bx + 1][4][bz + 2] = 6;
            S.vox[bx][4][bz + 1] = 6;
            S.vox[bx + 2][4][bz + 1] = 6;
            S.vox[bx + 1][8][bz] = 4;
            S.vox[bx + 1][8][bz + 2] = 4;
            S.vox[bx][8][bz + 1] = 4;
            S.vox[bx + 2][8][bz + 1] = 4;
            /* Battlement crenellations on tower tops */
            S.vox[bx][10][bz] = 2;
            S.vox[bx + 2][10][bz] = 2;
            S.vox[bx][10][bz + 2] = 2;
            S.vox[bx + 2][10][bz + 2] = 2;
            S.vox[bx + 1][10][bz + 1] = 3;
        }
    }

    /* Curtain walls & grand vaulted archway on all 4 facades */
    fill_box_raw(5, 2, 3, 10, 7, 12, 1);
    fill_box_raw(3, 2, 5, 12, 7, 10, 1);
    /* Cobalt & slate cornice belt at y=7 */
    fill_box_raw(4, 7, 3, 11, 7, 12, 3);
    fill_box_raw(3, 7, 4, 12, 7, 11, 3);
    /* Parapet teeth along bridges */
    for (int k = 5; k <= 10; k += 2) {
        S.vox[k][8][3] = 2;
        S.vox[k][8][12] = 2;
        S.vox[3][8][k] = 2;
        S.vox[12][8][k] = 2;
    }

    /* Carve crossing semicircular vaulted archways cleanly through the keep */
    for (int z = 2; z <= 13; ++z) {
        fill_box_raw(6, 2, z, 9, 4, z, 0);
        S.vox[7][5][z] = 0;
        S.vox[8][5][z] = 0;
    }
    for (int x = 2; x <= 13; ++x) {
        fill_box_raw(x, 2, 6, x, 4, 9, 0);
        S.vox[x][5][7] = 0;
        S.vox[x][5][8] = 0;
    }
    /* Amber keystone highlights above arches */
    S.vox[7][6][3] = 6; S.vox[8][6][3] = 6;
    S.vox[7][6][12] = 6; S.vox[8][6][12] = 6;
    S.vox[3][6][7] = 6; S.vox[3][6][8] = 6;
    S.vox[12][6][7] = 6; S.vox[12][6][8] = 6;

    /* Central elevated command keep & glowing energy spire */
    fill_box_raw(5, 8, 5, 10, 10, 10, 1);
    /* Chamfer keep corners */
    for (int y = 8; y <= 10; ++y) {
        S.vox[5][y][5] = S.vox[10][y][5] = S.vox[5][y][10] = S.vox[10][y][10] = 0;
    }
    /* Upper deck & cobalt halo */
    fill_box_raw(6, 11, 6, 9, 12, 9, 3);
    S.vox[6][12][6] = S.vox[9][12][6] = S.vox[6][12][9] = S.vox[9][12][9] = 0;
    /* Glowing beacon crystal */
    fill_box_raw(7, 13, 7, 8, 14, 8, 4);
    S.vox[7][15][7] = 6;
    S.vox[8][15][8] = 6;
    /* Central holo-orb inside the crossing archway */
    S.vox[7][3][7] = 4; S.vox[8][3][7] = 4;
    S.vox[7][3][8] = 4; S.vox[8][3][8] = 4;

    S.active_preset = PRESET_CITADEL;
}

/* Monumental triumphal archway carved with real CSG geometry */
static void build_preset_arch() {
    sc_zero(&S.vox[0][0][0], VOX_BYTES);

    /* Wide stepped sandstone & terracotta plinth */
    fill_box_raw(1, 0, 4, 14, 0, 11, 9);
    fill_box_raw(2, 1, 5, 13, 1, 10, 10);

    /* Main limestone monolith body */
    fill_box_raw(2, 2, 5, 13, 11, 10, 10);

    /* Carve grand central archway (rectangular portal + semicircular crown) */
    fill_box_raw(6, 2, 4, 9, 6, 11, 0);
    for (int x = 5; x <= 10; ++x) {
        for (int y = 6; y <= 9; ++y) {
            int dx2 = (2 * x - 15);
            int dy2 = (2 * y - 12);
            if (dx2 * dx2 + dy2 * dy2 <= 25) {
                for (int z = 4; z <= 11; ++z) S.vox[x][y][z] = 0;
            }
        }
    }

    /* Recessed decorative side niches carved into piers */
    fill_box_raw(3, 4, 5, 4, 7, 5, 0);
    fill_box_raw(11, 4, 5, 12, 7, 5, 0);
    fill_box_raw(3, 4, 10, 4, 7, 10, 0);
    fill_box_raw(11, 4, 10, 12, 7, 10, 0);
    /* Emerald decorative pillars inside niches */
    fill_box_raw(3, 4, 6, 4, 6, 6, 5);
    fill_box_raw(11, 4, 6, 12, 6, 6, 5);
    fill_box_raw(3, 4, 9, 4, 6, 9, 5);
    fill_box_raw(11, 4, 9, 12, 6, 9, 5);

    /* Ornate overhanging terracotta & gold entablature */
    fill_box_raw(1, 11, 4, 14, 11, 11, 9);
    fill_box_raw(2, 12, 5, 13, 13, 10, 10);
    fill_box_raw(1, 13, 4, 14, 13, 11, 6);
    /* Recessed attic inscription band */
    fill_box_raw(4, 12, 5, 11, 12, 5, 11);
    fill_box_raw(4, 12, 10, 11, 12, 10, 11);
    /* Golden keystone & crest finials */
    S.vox[7][9][5] = 6; S.vox[8][9][5] = 6;
    S.vox[7][9][10] = 6; S.vox[8][9][10] = 6;
    S.vox[2][14][5] = 6; S.vox[13][14][5] = 6;
    S.vox[2][14][10] = 6; S.vox[13][14][10] = 6;
    fill_box_raw(6, 14, 7, 9, 14, 8, 6);
    S.vox[7][15][7] = 1; S.vox[8][15][8] = 1;

    S.active_preset = PRESET_ARCH;
}

/* Industrial Sci-Fi Fusion Reactor / Heavy Mech Torso with CSG spherical cavity */
static void build_preset_mech() {
    sc_zero(&S.vox[0][0][0], VOX_BYTES);

    /* Heavy armored base & leg mountings */
    fill_box_raw(3, 0, 5, 6, 2, 10, 11);
    fill_box_raw(9, 0, 5, 12, 2, 10, 11);
    fill_box_raw(4, 2, 5, 11, 3, 10, 2);

    /* Octagonal armored torso chassis */
    fill_box_raw(3, 4, 4, 12, 11, 11, 3);
    /* Bevel chassis corners */
    for (int y = 4; y <= 11; ++y) {
        S.vox[3][y][4] = S.vox[12][y][4] = S.vox[3][y][11] = S.vox[12][y][11] = 0;
    }
    /* Crimson armored shoulder pauldrons */
    fill_box_raw(1, 7, 5, 3, 11, 10, 7);
    fill_box_raw(12, 7, 5, 14, 11, 10, 7);
    fill_box_raw(1, 11, 6, 2, 12, 9, 6);
    fill_box_raw(13, 11, 6, 14, 12, 9, 6);

    /* Carve deep spherical core chamber from front using real CSG subtraction */
    csg_sphere_at(7, 7, 10, 3, 0);
    csg_sphere_at(8, 7, 10, 3, 0);

    /* Insert glowing cyan/emerald fusion core inside carved chamber */
    csg_sphere_at(7, 7, 8, 2, 4);
    S.vox[8][7][8] = 5; S.vox[7][8][8] = 5; S.vox[8][8][8] = 4;
    S.vox[7][7][9] = 5; S.vox[8][7][9] = 4;

    /* Amber containment struts framing the reactor aperture */
    S.vox[5][7][11] = 6; S.vox[10][7][11] = 6;
    S.vox[7][5][11] = 6; S.vox[8][5][11] = 6;
    S.vox[7][10][11] = 6; S.vox[8][10][11] = 6;

    /* Dorsal radiator fins on rear (z = 2..3) */
    for (int x = 4; x <= 11; x += 2) {
        fill_box_raw(x, 5, 2, x, 10, 3, 2);
        S.vox[x][7][2] = 8;
        S.vox[x][8][2] = 8;
    }

    /* Articulated command head dome & neon visor */
    fill_box_raw(5, 12, 5, 10, 14, 10, 1);
    S.vox[5][14][5] = S.vox[10][14][5] = S.vox[5][14][10] = S.vox[10][14][10] = 0;
    fill_box_raw(6, 13, 10, 9, 13, 10, 12); /* Magenta visor strip */
    S.vox[6][15][7] = 6; S.vox[9][15][7] = 6; /* Dual sensor antennae */

    S.active_preset = PRESET_MECH;
}

static void load_preset(int id, int record_undo) {
    if (record_undo) undo_push();
    switch (id) {
    case PRESET_CITADEL:
        build_preset_citadel();
        set_status("Loaded Preset: Citadel");
        break;
    case PRESET_ARCH:
        build_preset_arch();
        set_status("Loaded Preset: Triumphal Arch");
        break;
    case PRESET_MECH:
        build_preset_mech();
        set_status("Loaded Preset: Mech Core");
        break;
    default:
        sc_zero(&S.vox[0][0][0], VOX_BYTES);
        S.active_preset = PRESET_CLEAR;
        set_status("Cleared 16x16x16 voxel volume");
        break;
    }
}

/* =========================================================================
 * File I/O (.vox compact binary <= 5 KiB + 24-bit BMP export)
 * ========================================================================= */

static void make_numbered_path(char *out, int cap, const char *prefix,
                               int idx, const char *ext) {
    StrBuf sb;
    sb.clear();
    sb.add(prefix);
    if (idx > 1) sb.add_int(idx);
    sb.add(ext);
    ag_scpy(out, sb.buf, cap);
}

/* Save compact SVOX file (4112 bytes <= 5 KiB). If the target already exists
 * (VibeFS VIBE_SAVE_FILE is create-only), try numbered suffixes up to 99. */
static long save_vox_file(const char *base_prefix, const char *ext,
                          char *saved_path_out, int path_cap) {
    static unsigned char buf[VOX_FILE_SIZE];
    buf[0] = 'S'; buf[1] = 'V'; buf[2] = 'O'; buf[3] = 'X';
    buf[4] = 1;
    buf[5] = DIM; buf[6] = DIM; buf[7] = DIM;
    buf[8] = (unsigned char)ag_clamp(S.cx, 0, DIM - 1);
    buf[9] = (unsigned char)ag_clamp(S.cy, 0, DIM - 1);
    buf[10] = (unsigned char)ag_clamp(S.cz, 0, DIM - 1);
    buf[11] = (unsigned char)ag_clamp(S.cur_mat, 1, NUM_MATS);
    sc_copy(buf + VOX_HEADER_SIZE, &S.vox[0][0][0], VOX_BYTES);
    vu_u32 crc = vu_crc32_update(0u, buf + VOX_HEADER_SIZE, VOX_BYTES);
    ag_wr32(buf + 12, crc);

    char path[64];
    long rc = -VIBE_EEXIST;
    for (int idx = 1; idx <= 99; ++idx) {
        make_numbered_path(path, (int)sizeof(path), base_prefix, idx, ext);
        rc = vibe_save_file(path, buf, VOX_FILE_SIZE);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc >= 0 && saved_path_out) ag_scpy(saved_path_out, path, path_cap);
    return rc;
}

static long load_vox_file(const char *path) {
    static unsigned char buf[VOX_FILE_SIZE + 16];
    long n = vibe_read_file(path, buf, sizeof(buf));
    if (n < 0) return n;
    if (n != VOX_FILE_SIZE) return -VIBE_EINVAL;
    if (buf[0] != 'S' || buf[1] != 'V' || buf[2] != 'O' || buf[3] != 'X')
        return -VIBE_EINVAL;
    if (buf[4] != 1 || buf[5] != DIM || buf[6] != DIM || buf[7] != DIM)
        return -VIBE_EINVAL;
    vu_u32 expected_crc = ag_rd32(buf + 12);
    vu_u32 actual_crc = vu_crc32_update(0u, buf + VOX_HEADER_SIZE, VOX_BYTES);
    if (expected_crc != actual_crc) return -VIBE_EINVAL;
    for (int i = 0; i < VOX_BYTES; ++i) {
        if (buf[VOX_HEADER_SIZE + i] > NUM_MATS) return -VIBE_EINVAL;
    }
    sc_copy(&S.vox[0][0][0], buf + VOX_HEADER_SIZE, VOX_BYTES);
    S.cx = ag_clamp((int)buf[8], 0, DIM - 1);
    S.cy = ag_clamp((int)buf[9], 0, DIM - 1);
    S.cz = ag_clamp((int)buf[10], 0, DIM - 1);
    S.cur_mat = ag_clamp((int)buf[11], 1, NUM_MATS);
    return n;
}

static void action_save_vox() {
    char saved[64];
    long rc = save_vox_file("/home/user/solid", ".vox", saved, (int)sizeof(saved));
    if (rc >= 0) {
        ag_scpy(S.last_vox_path, saved, (int)sizeof(S.last_vox_path));
        StrBuf sb;
        sb.clear();
        sb.add("Saved ");
        sb.add(saved);
        sb.add(" (");
        sb.add_int(rc);
        sb.add(" B)");
        set_status(sb.buf);
    } else {
        StrBuf sb;
        sb.clear();
        sb.add("Save VOX failed (err ");
        sb.add_int(rc);
        sb.add(")");
        set_status(sb.buf);
    }
}

static void action_load_vox() {
    const char *path = S.last_vox_path[0] ? S.last_vox_path : "/home/user/solid.vox";
    undo_push();
    long rc = load_vox_file(path);
    if (rc < 0 && !ag_streq(path, "/home/user/solid.vox")) {
        path = "/home/user/solid.vox";
        rc = load_vox_file(path);
    }
    if (rc >= 0) {
        StrBuf sb;
        sb.clear();
        sb.add("Loaded ");
        sb.add(path);
        sb.add(" (");
        sb.add_int(count_voxels());
        sb.add(" vox)");
        set_status(sb.buf);
    } else {
        /* Restore undo slot on failed load */
        S.undo_head = (S.undo_head + UNDO_CAP - 1) % UNDO_CAP;
        if (S.undo_count > 0) --S.undo_count;
        StrBuf sb;
        sb.clear();
        sb.add("Load failed: ");
        sb.add(path);
        set_status(sb.buf);
    }
}

static void action_export_bmp() {
    char path[64];
    long rc = -VIBE_EEXIST;
    for (int idx = 1; idx <= 99; ++idx) {
        make_numbered_path(path, (int)sizeof(path), "/home/user/solidcraft", idx, ".bmp");
        rc = ag_save_bmp_region(path, VP_X, VP_Y, VP_W, VP_H);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc >= 0) {
        StrBuf sb;
        sb.clear();
        sb.add("Exported ");
        sb.add(path);
        set_status(sb.buf);
    } else {
        StrBuf sb;
        sb.clear();
        sb.add("Export BMP failed (err ");
        sb.add_int(rc);
        sb.add(")");
        set_status(sb.buf);
    }
}

/* =========================================================================
 * Fast Integer Isometric 3D Voxel Renderer (Octant Painter + Corner AO)
 * ========================================================================= */

static inline void vp_px(int x, int y, unsigned rgb) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H)
        ag_fb[y * AG_W + x] = rgb & 0xffffffu;
}

static inline void vp_px_a(int x, int y, unsigned rgb, int a) {
    if (x >= VP_X && x < VP_X + VP_W && y >= VP_Y && y < VP_Y + VP_H) {
        unsigned *p = &ag_fb[y * AG_W + x];
        *p = ag_blend(*p, rgb, a);
    }
}

static void vp_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        vp_px(x0, y0, rgb);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a, int dashed) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    for (;;) {
        if (!dashed || ((step & 2) == 0)) vp_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
        ++step;
    }
}

static inline int div_round4096(int v) {
    return v >= 0 ? (v + 2048) / 4096 : (v - 2048) / 4096;
}

static void update_projection_cache() {
    int c = ag_cos256(S.yaw_deg);
    int s = ag_sin256(S.yaw_deg);
    for (int x = 0; x <= DIM; ++x) {
        int wx = x - DIM / 2;
        for (int z = 0; z <= DIM; ++z) {
            int wz = z - DIM / 2;
            int rx = wx * c - wz * s;
            int dz = wx * s + wz * c;
            short sx = (short)(VP_CX + div_round4096(rx * SCALE_Q4));
            int dz_sin = dz * PITCH_SIN;
            for (int y = 0; y <= DIM; ++y) {
                int wy = y - DIM / 2;
                int ry256 = (dz_sin - (wy * 256) * PITCH_COS) / 256;
                short sy = (short)(VP_CY + div_round4096(ry256 * SCALE_Q4));
                S.proj_x[x][y][z] = sx;
                S.proj_y[x][y][z] = sy;
            }
        }
    }
}

/* Integer Gouraud-shaded triangle rasterizer clipped to 3D viewport.
 * l0, l1, l2 are vertex luminance multipliers (256 = 100%). */
static void draw_tri_shaded(int x0, int y0, int l0,
                            int x1, int y1, int l1,
                            int x2, int y2, int l2,
                            unsigned base_rgb) {
    int tmp;
    if (y0 > y1) {
        tmp = y0; y0 = y1; y1 = tmp;
        tmp = x0; x0 = x1; x1 = tmp;
        tmp = l0; l0 = l1; l1 = tmp;
    }
    if (y1 > y2) {
        tmp = y1; y1 = y2; y2 = tmp;
        tmp = x1; x1 = x2; x2 = tmp;
        tmp = l1; l1 = l2; l2 = tmp;
    }
    if (y0 > y1) {
        tmp = y0; y0 = y1; y1 = tmp;
        tmp = x0; x0 = x1; x1 = tmp;
        tmp = l0; l0 = l1; l1 = tmp;
    }
    if (y0 == y2) return;
    if (y2 < VP_Y || y0 >= VP_Y + VP_H) return;

    int br = (int)((base_rgb >> 16) & 255u);
    int bg = (int)((base_rgb >> 8) & 255u);
    int bb = (int)(base_rgb & 255u);
    int flat = (l0 == l1 && l1 == l2);
    unsigned flat_col = 0;
    if (flat) {
        int rr = (br * l0) >> 8; if (rr > 255) rr = 255;
        int gg = (bg * l0) >> 8; if (gg > 255) gg = 255;
        int b0 = (bb * l0) >> 8; if (b0 > 255) b0 = 255;
        flat_col = ((unsigned)rr << 16) | ((unsigned)gg << 8) | (unsigned)b0;
    }

    int total_h = y2 - y0;
    int y_start = ag_max(y0, VP_Y);
    int y_end = ag_min(y2, VP_Y + VP_H - 1);
    int l0f = l0 << 8, l1f = l1 << 8, l2f = l2 << 8;

    for (int y = y_start; y <= y_end; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;

        int dy_tot = y - y0;
        int dy_seg = second ? (y - y1) : (y - y0);
        int ax = x0 + ((x2 - x0) * dy_tot) / total_h;
        int bx = second ? (x1 + ((x2 - x1) * dy_seg) / seg_h)
                        : (x0 + ((x1 - x0) * dy_seg) / seg_h);

        int al = 0, bl = 0;
        if (!flat) {
            al = l0f + ((l2f - l0f) * dy_tot) / total_h;
            bl = second ? (l1f + ((l2f - l1f) * dy_seg) / seg_h)
                        : (l0f + ((l1f - l0f) * dy_seg) / seg_h);
        }

        if (ax > bx) {
            tmp = ax; ax = bx; bx = tmp;
            tmp = al; al = bl; bl = tmp;
        }
        int xa = ag_max(ax, VP_X);
        int xb = ag_min(bx, VP_X + VP_W - 1);
        if (xa > xb) continue;

        unsigned *row = ag_fb + y * AG_W;
        if (flat) {
            for (int x = xa; x <= xb; ++x) row[x] = flat_col;
        } else {
            int span = bx - ax;
            int dl = span > 0 ? (bl - al) / span : 0;
            int cur_l = al + (xa - ax) * dl;
            for (int x = xa; x <= xb; ++x) {
                int lum = cur_l >> 8;
                if (lum < 0) lum = 0;
                int rr = (br * lum) >> 8; if (rr > 255) rr = 255;
                int gg = (bg * lum) >> 8; if (gg > 255) gg = 255;
                int b0 = (bb * lum) >> 8; if (b0 > 255) b0 = 255;
                row[x] = ((unsigned)rr << 16) | ((unsigned)gg << 8) | (unsigned)b0;
                cur_l += dl;
            }
        }
    }
}

static void draw_quad_alpha(int x0, int y0, int x1, int y1,
                            int x2, int y2, int x3, int y3,
                            unsigned rgb, int a) {
    /* Fill two triangles with alpha blending for floor highlight */
    int ys[3], xs[3];
    for (int tri = 0; tri < 2; ++tri) {
        if (tri == 0) {
            xs[0] = x0; ys[0] = y0; xs[1] = x1; ys[1] = y1; xs[2] = x2; ys[2] = y2;
        } else {
            xs[0] = x0; ys[0] = y0; xs[1] = x2; ys[1] = y2; xs[2] = x3; ys[2] = y3;
        }
        int tmp;
        if (ys[0] > ys[1]) { tmp=ys[0]; ys[0]=ys[1]; ys[1]=tmp; tmp=xs[0]; xs[0]=xs[1]; xs[1]=tmp; }
        if (ys[1] > ys[2]) { tmp=ys[1]; ys[1]=ys[2]; ys[2]=tmp; tmp=xs[1]; xs[1]=xs[2]; xs[2]=tmp; }
        if (ys[0] > ys[1]) { tmp=ys[0]; ys[0]=ys[1]; ys[1]=tmp; tmp=xs[0]; xs[0]=xs[1]; xs[1]=tmp; }
        if (ys[0] == ys[2]) continue;
        int th = ys[2] - ys[0];
        for (int y = ag_max(ys[0], VP_Y); y <= ag_min(ys[2], VP_Y + VP_H - 1); ++y) {
            int sec = (y > ys[1]) || (ys[1] == ys[0]);
            int sh = sec ? (ys[2] - ys[1]) : (ys[1] - ys[0]);
            if (sh == 0) sh = 1;
            int ax = xs[0] + ((xs[2] - xs[0]) * (y - ys[0])) / th;
            int bx = sec ? (xs[1] + ((xs[2] - xs[1]) * (y - ys[1])) / sh)
                         : (xs[0] + ((xs[1] - xs[0]) * (y - ys[0])) / sh);
            if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
            int xa = ag_max(ax, VP_X), xb = ag_min(bx, VP_X + VP_W - 1);
            unsigned *row = ag_fb + y * AG_W;
            for (int x = xa; x <= xb; ++x) row[x] = ag_blend(row[x], rgb, a);
        }
    }
}

static inline int edge_cross(int ax, int ay, int bx, int by, int px, int py) {
    return (px - ax) * (by - ay) - (py - ay) * (bx - ax);
}

static inline int pt_in_tri(int px, int py,
                            int x0, int y0, int x1, int y1, int x2, int y2) {
    int area2 = (x1 - x0) * (y2 - y0) - (y1 - y0) * (x2 - x0);
    if (area2 == 0) return 0;
    int e0 = edge_cross(x0, y0, x1, y1, px, py);
    int e1 = edge_cross(x1, y1, x2, y2, px, py);
    int e2 = edge_cross(x2, y2, x0, y0, px, py);
    int neg = (e0 < 0) || (e1 < 0) || (e2 < 0);
    int pos = (e0 > 0) || (e1 > 0) || (e2 > 0);
    return !(neg && pos);
}

static inline int pt_in_quad(int px, int py,
                             int x0, int y0, int x1, int y1,
                             int x2, int y2, int x3, int y3) {
    return pt_in_tri(px, py, x0, y0, x1, y1, x2, y2) ||
           pt_in_tri(px, py, x0, y0, x2, y2, x3, y3);
}

static inline int is_ao_occluder(int x, int y, int z) {
    if (y == -1 && (unsigned)x < (unsigned)DIM && (unsigned)z < (unsigned)DIM)
        return 1; /* Soft ground contact shadow along studio baseplate */
    return vox_get(x, y, z) != 0;
}

static void draw_voxel_face(int x, int y, int z,
                            int nx, int ny, int nz,
                            int ux, int uy, int uz,
                            int vx, int vy, int vz,
                            int base_light, unsigned rgb,
                            int pick_req, int pmx, int pmy, PickHit *pick) {
    static const int SU[4] = {-1, 1, 1, -1};
    static const int SV[4] = {-1, -1, 1, 1};
    static const int AO_TABLE[4] = {256, 206, 162, 122};

    int px_q[4], py_q[4], lum[4];
    int ox = x + nx, oy = y + ny, oz = z + nz;

    for (int i = 0; i < 4; ++i) {
        int su = SU[i], sv = SV[i];
        int cx = (2 * x + 1 + nx + su * ux + sv * vx) >> 1;
        int cy = (2 * y + 1 + ny + su * uy + sv * vy) >> 1;
        int cz = (2 * z + 1 + nz + su * uz + sv * vz) >> 1;
        px_q[i] = S.proj_x[cx][cy][cz];
        py_q[i] = S.proj_y[cx][cy][cz];

        int ao = 256;
        if (S.ao_on) {
            int s1 = is_ao_occluder(ox + su * ux, oy + su * uy, oz + su * uz);
            int s2 = is_ao_occluder(ox + sv * vx, oy + sv * vy, oz + sv * vz);
            int cr = is_ao_occluder(ox + su * ux + sv * vx,
                                    oy + su * uy + sv * vy,
                                    oz + su * uz + sv * vz);
            int occ = (s1 && s2) ? 3 : (s1 + s2 + cr);
            ao = AO_TABLE[occ];
        }
        lum[i] = (base_light * ao) >> 8;
    }

    /* Flip diagonal to avoid ambient occlusion anisotropy artifacts */
    if (lum[0] + lum[2] >= lum[1] + lum[3]) {
        draw_tri_shaded(px_q[0], py_q[0], lum[0],
                        px_q[1], py_q[1], lum[1],
                        px_q[2], py_q[2], lum[2], rgb);
        draw_tri_shaded(px_q[0], py_q[0], lum[0],
                        px_q[2], py_q[2], lum[2],
                        px_q[3], py_q[3], lum[3], rgb);
    } else {
        draw_tri_shaded(px_q[0], py_q[0], lum[0],
                        px_q[1], py_q[1], lum[1],
                        px_q[3], py_q[3], lum[3], rgb);
        draw_tri_shaded(px_q[1], py_q[1], lum[1],
                        px_q[2], py_q[2], lum[2],
                        px_q[3], py_q[3], lum[3], rgb);
    }

    if (S.edge_on) {
        /* Crisp subtle voxel facet border */
        vp_line_a(px_q[0], py_q[0], px_q[1], py_q[1], 0x050810u, 30, 0);
        vp_line_a(px_q[1], py_q[1], px_q[2], py_q[2], 0x050810u, 30, 0);
        vp_line_a(px_q[2], py_q[2], px_q[3], py_q[3], 0x050810u, 30, 0);
        vp_line_a(px_q[3], py_q[3], px_q[0], py_q[0], 0x050810u, 30, 0);
    }

    if (pick_req && pt_in_quad(pmx, pmy,
                               px_q[0], py_q[0], px_q[1], py_q[1],
                               px_q[2], py_q[2], px_q[3], py_q[3])) {
        pick->hit = 1;
        pick->x = x; pick->y = y; pick->z = z;
        pick->nx = nx; pick->ny = ny; pick->nz = nz;
        pick->is_floor = 0;
    }
}

static void draw_wireframe_cube(int x, int y, int z, unsigned rgb, int alpha, int dashed) {
    /* 8 corners of unit cube [x..x+1, y..y+1, z..z+1] */
    static const int E[12][2][3] = {
        {{0,0,0},{1,0,0}}, {{1,0,0},{1,0,1}}, {{1,0,1},{0,0,1}}, {{0,0,1},{0,0,0}},
        {{0,1,0},{1,1,0}}, {{1,1,0},{1,1,1}}, {{1,1,1},{0,1,1}}, {{0,1,1},{0,1,0}},
        {{0,0,0},{0,1,0}}, {{1,0,0},{1,1,0}}, {{1,0,1},{1,1,1}}, {{0,0,1},{0,1,1}}
    };
    for (int i = 0; i < 12; ++i) {
        int x0 = S.proj_x[x + E[i][0][0]][y + E[i][0][1]][z + E[i][0][2]];
        int y0 = S.proj_y[x + E[i][0][0]][y + E[i][0][1]][z + E[i][0][2]];
        int x1 = S.proj_x[x + E[i][1][0]][y + E[i][1][1]][z + E[i][1][2]];
        int y1 = S.proj_y[x + E[i][1][0]][y + E[i][1][1]][z + E[i][1][2]];
        if (alpha >= 255 && !dashed) vp_line(x0, y0, x1, y1, rgb);
        else vp_line_a(x0, y0, x1, y1, rgb, alpha, dashed);
    }
}

static void draw_floor_grid(int pick_req, int pmx, int pmy, PickHit *pick) {
    /* Subtle dark studio baseplate fill */
    draw_quad_alpha(S.proj_x[0][0][0],     S.proj_y[0][0][0],
                    S.proj_x[DIM][0][0],   S.proj_y[DIM][0][0],
                    S.proj_x[DIM][0][DIM], S.proj_y[DIM][0][DIM],
                    S.proj_x[0][0][DIM],   S.proj_y[0][0][DIM],
                    0x070b14u, 170);

    /* Grid lines on y = 0 */
    for (int i = 0; i <= DIM; ++i) {
        unsigned col = (i == 0 || i == DIM) ? 0x3b4d70u
                     : ((i == DIM / 2) ? 0x2c3c5au : 0x1b263bu);
        vp_line(S.proj_x[i][0][0], S.proj_y[i][0][0],
                S.proj_x[i][0][DIM], S.proj_y[i][0][DIM], col);
        vp_line(S.proj_x[0][0][i], S.proj_y[0][0][i],
                S.proj_x[DIM][0][i], S.proj_y[DIM][0][i], col);
    }

    /* Subtle bounding-volume vertical corner pillars for spatial framing */
    static const int C4[4][2] = {{0, 0}, {DIM, 0}, {DIM, DIM}, {0, DIM}};
    for (int i = 0; i < 4; ++i) {
        int gx = C4[i][0], gz = C4[i][1];
        vp_line_a(S.proj_x[gx][0][gz], S.proj_y[gx][0][gz],
                  S.proj_x[gx][DIM][gz], S.proj_y[gx][DIM][gz], 0x334768u, 55, 1);
    }

    /* Highlight cursor's floor projection (cx, 0, cz) & drop guide */
    draw_quad_alpha(S.proj_x[S.cx][0][S.cz],         S.proj_y[S.cx][0][S.cz],
                    S.proj_x[S.cx + 1][0][S.cz],     S.proj_y[S.cx + 1][0][S.cz],
                    S.proj_x[S.cx + 1][0][S.cz + 1], S.proj_y[S.cx + 1][0][S.cz + 1],
                    S.proj_x[S.cx][0][S.cz + 1],     S.proj_y[S.cx][0][S.cz + 1],
                    AG_ACCENT, 85);
    if (S.cy > 0) {
        int fx = (S.proj_x[S.cx][0][S.cz] + S.proj_x[S.cx + 1][0][S.cz + 1]) / 2;
        int fy = (S.proj_y[S.cx][0][S.cz] + S.proj_y[S.cx + 1][0][S.cz + 1]) / 2;
        int tx = (S.proj_x[S.cx][S.cy][S.cz] + S.proj_x[S.cx + 1][S.cy][S.cz + 1]) / 2;
        int ty = (S.proj_y[S.cx][S.cy][S.cz] + S.proj_y[S.cx + 1][S.cy][S.cz + 1]) / 2;
        vp_line_a(fx, fy, tx, ty, AG_ACCENT, 140, 1);
    }

    /* Optional floor cell click hit-test (overridden by any solid voxel in front) */
    if (pick_req) {
        for (int x = 0; x < DIM; ++x) {
            for (int z = 0; z < DIM; ++z) {
                if (pt_in_quad(pmx, pmy,
                               S.proj_x[x][0][z],     S.proj_y[x][0][z],
                               S.proj_x[x + 1][0][z], S.proj_y[x + 1][0][z],
                               S.proj_x[x + 1][0][z + 1], S.proj_y[x + 1][0][z + 1],
                               S.proj_x[x][0][z + 1], S.proj_y[x][0][z + 1])) {
                    pick->hit = 1;
                    pick->x = x; pick->y = 0; pick->z = z;
                    pick->nx = 0; pick->ny = 1; pick->nz = 0;
                    pick->is_floor = 1;
                }
            }
        }
    }
}

static void draw_axis_triad() {
    int ox = VP_X + 26, oy = VP_Y + VP_H - 24;
    int c = ag_cos256(S.yaw_deg);
    int s = ag_sin256(S.yaw_deg);
    int len = 18;

    /* +X axis (red) */
    int xx = ox + (c * len) / 256;
    int xy = oy + (((s * PITCH_SIN) / 256) * len) / 256;
    vp_line(ox, oy, xx, xy, 0xf87171u);
    ag_char(xx + (xx >= ox ? 2 : -6), xy - 3, 'X', 0xf87171u, 1);

    /* +Y axis (green) */
    int yx = ox;
    int yy = oy - (PITCH_COS * len) / 256;
    vp_line(ox, oy, yx, yy, 0x4ade80u);
    ag_char(yx - 2, yy - 9, 'Y', 0x4ade80u, 1);

    /* +Z axis (blue) */
    int zx = ox - (s * len) / 256;
    int zy = oy + (((c * PITCH_SIN) / 256) * len) / 256;
    vp_line(ox, oy, zx, zy, 0x60a5fau);
    ag_char(zx + (zx >= ox ? 2 : -6), zy - 3, 'Z', 0x60a5fau, 1);

    ag_rect(ox - 1, oy - 1, 3, 3, AG_TEXT);
}

static void render_viewport_3d(int pick_req, int pmx, int pmy, PickHit *pick) {
    /* Studio backdrop gradient */
    ag_grad_v(VP_X, VP_Y, VP_W, VP_H, 0x0b101cu, 0x172338u);
    ag_frame(VP_X, VP_Y, VP_W, VP_H, AG_BORDER);

    update_projection_cache();
    draw_floor_grid(pick_req, pmx, pmy, pick);

    int c = ag_cos256(S.yaw_deg);
    int s = ag_sin256(S.yaw_deg);

    /* Exact back-to-front octant traversal */
    int x_start = (s >= 0) ? 0 : DIM - 1;
    int x_end   = (s >= 0) ? DIM : -1;
    int x_step  = (s >= 0) ? 1 : -1;

    int z_start = (c >= 0) ? 0 : DIM - 1;
    int z_end   = (c >= 0) ? DIM : -1;
    int z_step  = (c >= 0) ? 1 : -1;

    /* Per-face directional studio lighting:
     * Top bright (~264), Left-facing mid (~220), Right-facing shaded (~148) */
    int light_px = 184 - (c * 52) / 256; /* +X face */
    int light_nx = 184 + (c * 52) / 256; /* -X face */
    int light_pz = 184 + (s * 52) / 256; /* +Z face */
    int light_nz = 184 - (s * 52) / 256; /* -Z face */

    for (int y = 0; y < DIM; ++y) {
        int lift = y - 6; /* Subtle elevation studio light lift */
        for (int z = z_start; z != z_end; z += z_step) {
            for (int x = x_start; x != x_end; x += x_step) {
                int is_cursor = (x == S.cx && y == S.cy && z == S.cz);
                vu_u8 m = S.vox[x][y][z];
                if (m) {
                    unsigned rgb = MATS[ag_clamp((int)m, 1, NUM_MATS)].rgb;
                    if (s > 0 && vox_get(x + 1, y, z) == 0) {
                        draw_voxel_face(x, y, z, 1, 0, 0, 0, 0, 1, 0, 1, 0,
                                        light_px + lift, rgb, pick_req, pmx, pmy, pick);
                    } else if (s < 0 && vox_get(x - 1, y, z) == 0) {
                        draw_voxel_face(x, y, z, -1, 0, 0, 0, 0, 1, 0, 1, 0,
                                        light_nx + lift, rgb, pick_req, pmx, pmy, pick);
                    }
                    if (c > 0 && vox_get(x, y, z + 1) == 0) {
                        draw_voxel_face(x, y, z, 0, 0, 1, 1, 0, 0, 0, 1, 0,
                                        light_pz + lift, rgb, pick_req, pmx, pmy, pick);
                    } else if (c < 0 && vox_get(x, y, z - 1) == 0) {
                        draw_voxel_face(x, y, z, 0, 0, -1, 1, 0, 0, 0, 1, 0,
                                        light_nz + lift, rgb, pick_req, pmx, pmy, pick);
                    }
                    if (vox_get(x, y + 1, z) == 0) {
                        draw_voxel_face(x, y, z, 0, 1, 0, 1, 0, 0, 0, 0, 1,
                                        264 + lift, rgb, pick_req, pmx, pmy, pick);
                    }
                }
                if (is_cursor) {
                    /* Solid in-depth wireframe cursor highlight */
                    draw_wireframe_cube(x, y, z, 0xfef08au, 240, 0);
                }
            }
        }
    }

    /* Ghost X-ray cursor overlay so cursor stays visible even inside solid blocks */
    draw_wireframe_cube(S.cx, S.cy, S.cz, 0x38bdf8u, 155, 1);

    /* Viewport corner HUD overlays */
    draw_axis_triad();

    StrBuf hud;
    hud.clear();
    hud.add("YAW ");
    hud.add_pad3(S.yaw_deg);
    hud.add(S.auto_spin ? " SPIN" : " ISO");
    ag_panel(VP_X + 6, VP_Y + 6, hud.len * 6 + 10, 15, 0x0b101bu, AG_BORDER);
    ag_text(VP_X + 11, VP_Y + 10, hud.buf, AG_ACCENT);

    hud.clear();
    hud.add("VOX ");
    hud.add_int(count_voxels());
    int bw = hud.len * 6 + 10;
    ag_panel(VP_X + VP_W - bw - 6, VP_Y + 6, bw, 15, 0x0b101bu, AG_BORDER);
    ag_text(VP_X + VP_W - bw - 1, VP_Y + 10, hud.buf, AG_TEXT);

    const char *mstr = (S.click_mode == CLICK_ADD) ? "CLICK: ADD"
                     : (S.click_mode == CLICK_CUT) ? "CLICK: CUT"
                                                   : "CLICK: PICK";
    ag_text(VP_X + VP_W - ag_slen(mstr) * 6 - 8, VP_Y + VP_H - 12, mstr, AG_MUTED);
}

/* =========================================================================
 * Camera & Sculpting Helpers
 * ========================================================================= */

static void rotate_cam_90(int dir) {
    /* Snap cleanly to the 4 canonical isometric corners: 45, 135, 225, 315 */
    int q = ((S.yaw_deg % 360) + 360) % 360;
    int idx = (q / 90 + (dir > 0 ? 1 : 3)) & 3;
    S.yaw_deg = idx * 90 + 45;
    S.auto_spin = 0;
    StrBuf sb;
    sb.clear();
    sb.add("Camera yaw ");
    sb.add_int(S.yaw_deg);
    sb.add(" deg");
    set_status(sb.buf);
}

static void move_cursor_wasd(int key) {
    /* Map WASD intuitively relative to nearest 90-degree camera quadrant */
    int q = (((S.yaw_deg % 360) + 360) % 360) / 90;
    int dx = 0, dz = 0;
    if (key == 'w' || key == 'W') dz = -1;
    else if (key == 's' || key == 'S') dz = 1;
    else if (key == 'a' || key == 'A') dx = -1;
    else if (key == 'd' || key == 'D') dx = 1;

    /* Rotate (dx, dz) by q quarter-turns */
    for (int i = 0; i < q; ++i) {
        int nx = dz;
        int nz = -dx;
        dx = nx;
        dz = nz;
    }
    S.cx = ag_clamp(S.cx + dx, 0, DIM - 1);
    S.cz = ag_clamp(S.cz + dz, 0, DIM - 1);
}

static void action_place_voxel() {
    undo_push();
    S.vox[S.cx][S.cy][S.cz] = (vu_u8)S.cur_mat;
    StrBuf sb;
    sb.clear();
    sb.add("Placed ");
    sb.add(MATS[S.cur_mat].name);
    sb.add(" at ");
    sb.add_int(S.cx); sb.push(','); sb.add_int(S.cy); sb.push(','); sb.add_int(S.cz);
    set_status(sb.buf);
}

static void action_carve_voxel() {
    undo_push();
    S.vox[S.cx][S.cy][S.cz] = 0;
    StrBuf sb;
    sb.clear();
    sb.add("Carved voxel at ");
    sb.add_int(S.cx); sb.push(','); sb.add_int(S.cy); sb.push(','); sb.add_int(S.cz);
    set_status(sb.buf);
}

static void action_paint_voxel() {
    undo_push();
    S.vox[S.cx][S.cy][S.cz] = (vu_u8)S.cur_mat;
    StrBuf sb;
    sb.clear();
    sb.add("Painted ");
    sb.add(MATS[S.cur_mat].name);
    set_status(sb.buf);
}

/* =========================================================================
 * Studio UI Frame Render & Immediate-Mode Interaction
 * ========================================================================= */

static int render_studio(int clicked, int mx, int my) {
    int mutated = 0;
    ag_clear(AG_BG);

    StrBuf top_badge;
    top_badge.clear();
    top_badge.add("16x16x16  Y=");
    top_badge.add_pad2(S.cy);
    ag_topbar("SOLIDCRAFT", "3D Voxel & CSG Studio", top_badge.buf);

    /* ---------- Left Panel: Cursor, Sculpting, Materials, Camera ---------- */
    ag_panel(0, TOP_H, LEFT_W, VP_H, AG_PANEL, AG_BORDER);

    ag_text(8, 29, "3D CURSOR", AG_MUTED);
    ag_panel(6, 39, 116, 15, AG_WELL, AG_BORDER);
    StrBuf pos;
    pos.clear();
    pos.add("X:"); pos.add_pad2(S.cx);
    pos.add(" Y:"); pos.add_pad2(S.cy);
    pos.add(" Z:"); pos.add_pad2(S.cz);
    ag_text(14, 43, pos.buf, AG_ACCENT);

    if (ag_button(6,  58, 36, 17, "X- A", 0, AG_ACCENT, clicked, mx, my)) {
        S.cx = ag_clamp(S.cx - 1, 0, DIM - 1); mutated = 1;
    }
    if (ag_button(46, 58, 36, 17, "Z- W", 0, AG_ACCENT, clicked, mx, my)) {
        S.cz = ag_clamp(S.cz - 1, 0, DIM - 1); mutated = 1;
    }
    if (ag_button(86, 58, 36, 17, "Y+ R", 0, AG_OK, clicked, mx, my)) {
        S.cy = ag_clamp(S.cy + 1, 0, DIM - 1); mutated = 1;
    }
    if (ag_button(6,  77, 36, 17, "X+ D", 0, AG_ACCENT, clicked, mx, my)) {
        S.cx = ag_clamp(S.cx + 1, 0, DIM - 1); mutated = 1;
    }
    if (ag_button(46, 77, 36, 17, "Z+ S", 0, AG_ACCENT, clicked, mx, my)) {
        S.cz = ag_clamp(S.cz + 1, 0, DIM - 1); mutated = 1;
    }
    if (ag_button(86, 77, 36, 17, "Y- F", 0, AG_WARN, clicked, mx, my)) {
        S.cy = ag_clamp(S.cy - 1, 0, DIM - 1); mutated = 1;
    }

    ag_rect(6, 98, 116, 1, AG_BORDER);
    ag_text(8, 102, "SCULPT", AG_MUTED);
    if (ag_button(6,  112, 56, 19, "Place", 0, AG_OK, clicked, mx, my)) {
        action_place_voxel(); mutated = 1;
    }
    if (ag_button(66, 112, 56, 19, "Carve", 0, AG_DANGER, clicked, mx, my)) {
        action_carve_voxel(); mutated = 1;
    }
    if (ag_button(6,  134, 56, 18, "Paint", 0, AG_ACCENT, clicked, mx, my)) {
        action_paint_voxel(); mutated = 1;
    }
    if (ag_button(66, 134, 56, 18, "Undo", 0, AG_ACCENT2, clicked, mx, my)) {
        undo_pop(); mutated = 1;
    }

    if (ag_button(6,  155, 36, 16, "Pick", S.click_mode == CLICK_PICK, AG_ACCENT, clicked, mx, my)) {
        S.click_mode = CLICK_PICK; set_status("3D Click Mode: Pick Cursor"); mutated = 1;
    }
    if (ag_button(46, 155, 36, 16, "Add",  S.click_mode == CLICK_ADD,  AG_OK,     clicked, mx, my)) {
        S.click_mode = CLICK_ADD;  set_status("3D Click Mode: Add Voxel"); mutated = 1;
    }
    if (ag_button(86, 155, 36, 16, "Cut",  S.click_mode == CLICK_CUT,  AG_DANGER, clicked, mx, my)) {
        S.click_mode = CLICK_CUT;  set_status("3D Click Mode: Cut Voxel"); mutated = 1;
    }

    /* 12-material palette */
    ag_rect(6, 175, 116, 1, AG_BORDER);
    ag_text(8, 179, "MAT:", AG_MUTED);
    ag_text_clip(34, 179, 88, MATS[S.cur_mat].name, AG_TEXT);
    for (int m = 1; m <= NUM_MATS; ++m) {
        int col = (m - 1) & 3;
        int row = (m - 1) >> 2;
        int sx = 9 + col * 29;
        int sy = 191 + row * 24;
        if (ag_swatch(sx, sy, 22, MATS[m].rgb, S.cur_mat == m, clicked, mx, my)) {
            S.cur_mat = m;
            StrBuf sb;
            sb.clear();
            sb.add("Material: ");
            sb.add(MATS[m].name);
            set_status(sb.buf);
            mutated = 1;
        }
    }

    /* Camera & shading toggles */
    ag_rect(6, 264, 116, 1, AG_BORDER);
    ag_text(8, 268, "CAMERA", AG_MUTED);
    StrBuf ystr;
    ystr.clear();
    ystr.add_pad3(S.yaw_deg);
    ystr.push('d');
    ag_text(94, 268, ystr.buf, AG_ACCENT);

    if (ag_button(6,  279, 56, 18, "[ -90", 0, AG_ACCENT, clicked, mx, my)) {
        rotate_cam_90(-1); mutated = 1;
    }
    if (ag_button(66, 279, 56, 18, "+90 ]", 0, AG_ACCENT, clicked, mx, my)) {
        rotate_cam_90(1); mutated = 1;
    }
    if (ag_button(6,  300, 56, 18, "Spin", S.auto_spin, AG_OK, clicked, mx, my)) {
        S.auto_spin = !S.auto_spin;
        S.last_spin_ms = vibe_clock_ms();
        set_status(S.auto_spin ? "Auto-Spin ON" : "Auto-Spin OFF");
        mutated = 1;
    }
    if (ag_button(66, 300, 56, 18, "Reset", 0, AG_ACCENT2, clicked, mx, my)) {
        S.yaw_deg = 45; S.auto_spin = 0; S.cx = 8; S.cy = 6; S.cz = 8;
        set_status("Reset camera & cursor");
        mutated = 1;
    }
    if (ag_button(6,  320, 56, 17, "AO", S.ao_on, AG_ACCENT, clicked, mx, my)) {
        S.ao_on = !S.ao_on;
        set_status(S.ao_on ? "Ambient Occlusion ON" : "Ambient Occlusion OFF");
        mutated = 1;
    }
    if (ag_button(66, 320, 56, 17, "Edge", S.edge_on, AG_ACCENT, clicked, mx, my)) {
        S.edge_on = !S.edge_on;
        set_status(S.edge_on ? "Facet Edges ON" : "Facet Edges OFF");
        mutated = 1;
    }

    /* ---------- Center 3D Voxel Viewport ---------- */
    PickHit pick;
    pick.hit = 0; pick.x = 0; pick.y = 0; pick.z = 0;
    pick.nx = 0; pick.ny = 0; pick.nz = 0; pick.is_floor = 0;
    int vp_clicked = clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H);
    render_viewport_3d(vp_clicked, mx, my, &pick);

    if (vp_clicked && pick.hit) {
        if (S.click_mode == CLICK_PICK) {
            S.cx = pick.x;
            S.cy = pick.is_floor ? 0 : pick.y;
            S.cz = pick.z;
            StrBuf sb;
            sb.clear();
            sb.add("Cursor -> ");
            sb.add_int(S.cx); sb.push(','); sb.add_int(S.cy); sb.push(','); sb.add_int(S.cz);
            set_status(sb.buf);
            mutated = 1;
        } else if (S.click_mode == CLICK_ADD) {
            int tx = pick.is_floor ? pick.x : (pick.x + pick.nx);
            int ty = pick.is_floor ? 0      : (pick.y + pick.ny);
            int tz = pick.is_floor ? pick.z : (pick.z + pick.nz);
            if (in_bounds(tx, ty, tz)) {
                S.cx = tx; S.cy = ty; S.cz = tz;
                action_place_voxel();
                mutated = 1;
            }
        } else if (S.click_mode == CLICK_CUT && !pick.is_floor) {
            S.cx = pick.x; S.cy = pick.y; S.cz = pick.z;
            action_carve_voxel();
            mutated = 1;
        }
    }

    /* ---------- Right Panel: CSG Ops, Presets, File I/O, Y-Slice ---------- */
    ag_panel(RIGHT_X, TOP_H, RIGHT_W, VP_H, AG_PANEL, AG_BORDER);

    ag_text(RIGHT_X + 8, 29, "CSG SOLID OPS", AG_MUTED);
    if (ag_slider(RIGHT_X + 6, 40, 132, 16, "Radius", &S.csg_r, 1, 6, clicked, mx, my)) {
        StrBuf sb;
        sb.clear();
        sb.add("CSG Radius = ");
        sb.add_int(S.csg_r);
        set_status(sb.buf);
        mutated = 1;
    }

    if (ag_button(RIGHT_X + 6,  59, 64, 19, "+ Sphere", 0, AG_OK, clicked, mx, my)) {
        op_csg_sphere(1); mutated = 1;
    }
    if (ag_button(RIGHT_X + 74, 59, 64, 19, "- Sphere", 0, AG_DANGER, clicked, mx, my)) {
        op_csg_sphere(0); mutated = 1;
    }
    if (ag_button(RIGHT_X + 6,  81, 64, 19, "+ Box", 0, AG_ACCENT, clicked, mx, my)) {
        op_csg_box(1); mutated = 1;
    }
    if (ag_button(RIGHT_X + 74, 81, 64, 19, "- Box", 0, AG_WARN, clicked, mx, my)) {
        op_csg_box(0); mutated = 1;
    }
    if (ag_button(RIGHT_X + 6, 103, 132, 19, "Hollow Shell", 0, AG_ACCENT2, clicked, mx, my)) {
        op_hollow_shell(); mutated = 1;
    }
    if (ag_button(RIGHT_X + 6, 125, 132, 19, "Mirror X", 0, AG_ACCENT, clicked, mx, my)) {
        op_mirror_x(); mutated = 1;
    }

    /* Presets */
    ag_rect(RIGHT_X + 6, 148, 132, 1, AG_BORDER);
    ag_text(RIGHT_X + 8, 152, "PRESETS", AG_MUTED);
    if (ag_button(RIGHT_X + 6,  163, 64, 18, "Citadel",  S.active_preset == PRESET_CITADEL, AG_ACCENT, clicked, mx, my)) {
        load_preset(PRESET_CITADEL, 1); mutated = 1;
    }
    if (ag_button(RIGHT_X + 74, 163, 64, 18, "Arch",     S.active_preset == PRESET_ARCH,    AG_ACCENT, clicked, mx, my)) {
        load_preset(PRESET_ARCH, 1); mutated = 1;
    }
    if (ag_button(RIGHT_X + 6,  184, 64, 18, "MechCore", S.active_preset == PRESET_MECH,    AG_ACCENT, clicked, mx, my)) {
        load_preset(PRESET_MECH, 1); mutated = 1;
    }
    if (ag_button(RIGHT_X + 74, 184, 64, 18, "Clear",    S.active_preset == PRESET_CLEAR,   AG_DANGER, clicked, mx, my)) {
        load_preset(PRESET_CLEAR, 1); mutated = 1;
    }

    /* File I/O */
    ag_rect(RIGHT_X + 6, 206, 132, 1, AG_BORDER);
    ag_text(RIGHT_X + 8, 210, "FILE I/O", AG_MUTED);
    if (ag_button(RIGHT_X + 6,  221, 64, 18, "Save VOX", 0, AG_OK, clicked, mx, my)) {
        action_save_vox(); mutated = 1;
    }
    if (ag_button(RIGHT_X + 74, 221, 64, 18, "Load VOX", 0, AG_ACCENT, clicked, mx, my)) {
        action_load_vox(); mutated = 1;
    }
    if (ag_button(RIGHT_X + 6,  242, 132, 18, "Export BMP", 0, AG_ACCENT2, clicked, mx, my)) {
        action_export_bmp(); mutated = 1;
    }

    /* Interactive Y-Slice Mini-Map */
    ag_rect(RIGHT_X + 6, 264, 132, 1, AG_BORDER);
    StrBuf sl;
    sl.clear();
    sl.add("SLICE Y=");
    sl.add_pad2(S.cy);
    ag_text(RIGHT_X + 8, 268, sl.buf, AG_MUTED);

    int map_x = RIGHT_X + 8;
    int map_y = 280;
    ag_panel(map_x - 1, map_y - 1, DIM * 3 + 2, DIM * 3 + 2, AG_WELL, AG_BORDER2);
    for (int z = 0; z < DIM; ++z) {
        for (int x = 0; x < DIM; ++x) {
            vu_u8 m = S.vox[x][S.cy][z];
            unsigned col;
            if (m) {
                col = MATS[ag_clamp((int)m, 1, NUM_MATS)].rgb;
            } else if (S.cy > 0 && S.vox[x][S.cy - 1][z]) {
                col = ag_blend(0x0b101cu, MATS[S.vox[x][S.cy - 1][z]].rgb, 55);
            } else {
                col = ((x + z) & 1) ? 0x101725u : 0x0c111cu;
            }
            ag_rect(map_x + x * 3, map_y + z * 3, 3, 3, col);
        }
    }
    ag_frame(map_x + S.cx * 3, map_y + S.cz * 3, 3, 3, 0xfef08au);

    if (clicked && ag_hit(mx, my, map_x, map_y, DIM * 3, DIM * 3)) {
        S.cx = ag_clamp((mx - map_x) / 3, 0, DIM - 1);
        S.cz = ag_clamp((my - map_y) / 3, 0, DIM - 1);
        mutated = 1;
    }

    /* Compact live model telemetry beside slice map */
    int tx = map_x + DIM * 3 + 8;
    int total_v = count_voxels();
    int lyr_v = count_layer_voxels(S.cy);
    int sym = is_symmetric_x();
    StrBuf st;

    st.clear(); st.add("VOX:"); st.add_int(total_v);
    ag_text(tx, 282, st.buf, AG_TEXT);

    st.clear(); st.add("LYR:"); st.add_int(lyr_v);
    ag_text(tx, 295, st.buf, AG_MUTED);

    st.clear(); st.add("SYM:"); st.add(sym ? "YES" : "NO");
    ag_text(tx, 308, st.buf, sym ? AG_OK : AG_MUTED);

    st.clear(); st.add("UND:"); st.add_int(S.undo_count);
    ag_text(tx, 321, st.buf, AG_ACCENT);

    /* Bottom Status Bar */
    ag_statusbar(S.status, "WASD/RF Move  Space/X Edit  [/] Rot  Q Quit");
    return mutated;
}

static void init_state() {
    sc_zero(&S, sizeof(S));
    S.cx = 7;
    S.cy = 7;
    S.cz = 7;
    S.cur_mat = 4; /* Cyan Core */
    S.csg_r = 3;
    S.yaw_deg = 45;
    S.auto_spin = 0;
    S.ao_on = 1;
    S.edge_on = 1;
    S.click_mode = CLICK_PICK;
    build_preset_citadel();
    set_status("SolidCraft ready - Sculpt or apply CSG ops");
}

/* =========================================================================
 * CLI Usage & Self-Test
 * ========================================================================= */

static void print_usage() {
    vibe_print("SolidCraft - 3D Voxel Solid & CSG Sculpting Studio (VibeOS)\n");
    vibe_print("Usage: solidcraft [OPTIONS | FILE.vox]\n");
    vibe_print("Options:\n");
    vibe_print("  --help       Show this help message and exit\n");
    vibe_print("  --self-test  Run automated CSG & .vox file I/O verification\n");
    vibe_print("\nInteractive Controls:\n");
    vibe_print("  W/A/S/D      Move 3D cursor in X/Z plane\n");
    vibe_print("  R / F        Move 3D cursor Up / Down (Y layer)\n");
    vibe_print("  Space / X    Place / Carve voxel at cursor\n");
    vibe_print("  [ / ]        Rotate camera -90 / +90 degrees\n");
    vibe_print("  O / Z        Toggle Auto-Spin / Undo last op\n");
    vibe_print("  1..9,0,-,=   Select material color 1..12\n");
    vibe_print("  U/C/B/N/H/M  CSG +Sphere/-Sphere/+Box/-Box/Hollow/Mirror X\n");
    vibe_print("  Q / Esc      Quit cleanly\n");
    vibe_print("Files:\n");
    vibe_print("  /home/user/solid.vox       Compact 4112-byte voxel model\n");
    vibe_print("  /home/user/solidcraft.bmp  24-bit viewport render export\n");
}

static int run_self_test() {
    init_state();

    /* 1. Verify Citadel preset built cleanly */
    int n_preset = count_voxels();
    if (n_preset <= 0) {
        vibe_print("solidcraft: FAIL: preset empty\n");
        return 1;
    }

    /* 2. Run CSG Subtract Sphere in solid heart of Citadel keep */
    S.cx = 7;
    S.cy = 8;
    S.cz = 7;
    S.csg_r = 3;
    op_csg_sphere(0);
    int n_carved = count_voxels();
    if (n_carved <= 0 || n_carved >= n_preset) {
        vibe_print("solidcraft: FAIL: CSG subtract sphere invalid count\n");
        return 1;
    }

    /* 3. Save /home/user/solidcraft-test.vox (<= 5 KiB) */
    char saved_path[64];
    long wrc = save_vox_file("/home/user/solidcraft-test", ".vox",
                             saved_path, (int)sizeof(saved_path));
    if (wrc != VOX_FILE_SIZE) {
        vibe_print("solidcraft: FAIL: save vox error\n");
        return 1;
    }

    /* 4. Clear volume, load back, and verify exact match & non-zero count */
    static vu_u8 expected[DIM][DIM][DIM];
    sc_copy(&expected[0][0][0], &S.vox[0][0][0], VOX_BYTES);
    sc_zero(&S.vox[0][0][0], VOX_BYTES);

    long rrc = load_vox_file(saved_path);
    if (rrc != VOX_FILE_SIZE) {
        vibe_print("solidcraft: FAIL: load vox error\n");
        return 1;
    }
    int n_loaded = count_voxels();
    if (n_loaded <= 0 || n_loaded != n_carved) {
        vibe_print("solidcraft: FAIL: loaded voxel count mismatch\n");
        return 1;
    }
    for (int x = 0; x < DIM; ++x)
        for (int y = 0; y < DIM; ++y)
            for (int z = 0; z < DIM; ++z)
                if (S.vox[x][y][z] != expected[x][y][z]) {
                    vibe_print("solidcraft: FAIL: voxel data mismatch\n");
                    return 1;
                }

    /* 5. Verify Hollow Shell & Mirror X CSG invariants in memory */
    sc_zero(&S.vox[0][0][0], VOX_BYTES);
    S.cx = 7; S.cy = 7; S.cz = 7; S.csg_r = 3; S.cur_mat = 3;
    op_csg_box(1); /* 7x7x7 solid cube = 343 voxels */
    int hollowed = op_hollow_shell(); /* 5x5x5 interior = 125 voxels carved */
    if (hollowed != 125 || count_voxels() != 218) {
        vibe_print("solidcraft: FAIL: hollow shell invariant\n");
        return 1;
    }
    sc_zero(&S.vox[0][0][0], VOX_BYTES);
    S.vox[2][5][6] = 6;
    S.cx = 2;
    op_mirror_x();
    if (S.vox[13][5][6] != 6 || !is_symmetric_x()) {
        vibe_print("solidcraft: FAIL: mirror X invariant\n");
        return 1;
    }

    vibe_print("solidcraft: OK\n");
    return 0;
}

} /* namespace */

int main(int argc, char **argv) {
    const char *startup_vox = (const char *)0;
    for (int i = 1; i < argc; ++i) {
        if (vu_strcmp(argv[i], "--help") == 0 || vu_strcmp(argv[i], "-h") == 0) {
            print_usage();
            return 0;
        }
        if (vu_strcmp(argv[i], "--self-test") == 0) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("solidcraft: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_usage();
            return 1;
        }
        startup_vox = argv[i];
    }

    init_state();
    if (startup_vox) {
        if (load_vox_file(startup_vox) >= 0) {
            ag_scpy(S.last_vox_path, startup_vox, (int)sizeof(S.last_vox_path));
            StrBuf sb;
            sb.clear();
            sb.add("Loaded ");
            sb.add(startup_vox);
            set_status(sb.buf);
        } else {
            StrBuf sb;
            sb.clear();
            sb.add("Could not load ");
            sb.add(startup_vox);
            set_status(sb.buf);
        }
    }

    if (ag_init() < 0) {
        vibe_print("solidcraft: failed to open 640x360 graphics canvas\n");
        return 1;
    }

    int running = 1;
    int needs_redraw = 1;
    S.last_spin_ms = vibe_clock_ms();

    while (running) {
        /* Drain pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            needs_redraw = 1;
            int ch = (int)k;
            if (ch == 'q' || ch == 'Q' || ch == 27) {
                running = 0;
                break;
            } else if (ch == 'w' || ch == 'W' || ch == 's' || ch == 'S' ||
                       ch == 'a' || ch == 'A' || ch == 'd' || ch == 'D') {
                move_cursor_wasd(ch);
            } else if (ch == 'r' || ch == 'R') {
                S.cy = ag_clamp(S.cy + 1, 0, DIM - 1);
            } else if (ch == 'f' || ch == 'F') {
                S.cy = ag_clamp(S.cy - 1, 0, DIM - 1);
            } else if (ch == ' ' || ch == '\n') {
                action_place_voxel();
            } else if (ch == 'x' || ch == 'X' || ch == '\b') {
                action_carve_voxel();
            } else if (ch == 'p' || ch == 'P') {
                action_paint_voxel();
            } else if (ch == '[') {
                rotate_cam_90(-1);
            } else if (ch == ']') {
                rotate_cam_90(1);
            } else if (ch == ',') {
                S.auto_spin = 0;
                S.yaw_deg = (S.yaw_deg + 345) % 360;
            } else if (ch == '.') {
                S.auto_spin = 0;
                S.yaw_deg = (S.yaw_deg + 15) % 360;
            } else if (ch == 'o' || ch == 'O') {
                S.auto_spin = !S.auto_spin;
                S.last_spin_ms = vibe_clock_ms();
                set_status(S.auto_spin ? "Auto-Spin ON" : "Auto-Spin OFF");
            } else if (ch == 'z' || ch == 'Z') {
                undo_pop();
            } else if (ch == 'u' || ch == 'U') {
                op_csg_sphere(1);
            } else if (ch == 'c' || ch == 'C') {
                op_csg_sphere(0);
            } else if (ch == 'b' || ch == 'B') {
                op_csg_box(1);
            } else if (ch == 'n' || ch == 'N') {
                op_csg_box(0);
            } else if (ch == 'h' || ch == 'H') {
                op_hollow_shell();
            } else if (ch == 'm' || ch == 'M') {
                op_mirror_x();
            } else if (ch == 'v' || ch == 'V') {
                S.ao_on = !S.ao_on;
                set_status(S.ao_on ? "Ambient Occlusion ON" : "Ambient Occlusion OFF");
            } else if (ch == 'g' || ch == 'G') {
                S.edge_on = !S.edge_on;
                set_status(S.edge_on ? "Facet Edges ON" : "Facet Edges OFF");
            } else if (ch >= '1' && ch <= '9') {
                S.cur_mat = ch - '0';
                set_status(MATS[S.cur_mat].name);
            } else if (ch == '0') {
                S.cur_mat = 10; set_status(MATS[10].name);
            } else if (ch == '-') {
                S.cur_mat = 11; set_status(MATS[11].name);
            } else if (ch == '=') {
                S.cur_mat = 12; set_status(MATS[12].name);
            }
        }
        if (!running) break;

        /* Poll mouse click */
        int clicked = 0, mx = 0, my = 0;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            needs_redraw = 1;
        }

        /* Advance smooth camera auto-spin */
        if (S.auto_spin) {
            long now = vibe_clock_ms();
            long dt = now - S.last_spin_ms;
            if (dt < 0 || dt > 500) dt = 30;
            if (dt >= 25) {
                int step = (int)(dt / 22);
                if (step < 1) step = 1;
                if (step > 8) step = 8;
                S.yaw_deg = (S.yaw_deg + step) % 360;
                S.last_spin_ms = now;
                needs_redraw = 1;
            }
        }

        if (needs_redraw) {
            int mutated = render_studio(clicked, mx, my);
            if (mutated) {
                /* Re-render immediately so updated 3D solid & HUD show with zero lag */
                render_studio(0, 0, 0);
            }
            if (ag_present() < 0) break;
            needs_redraw = 0;
        }

        vibe_sleep(30);
    }

    return 0;
}
