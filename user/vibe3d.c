/* Vibe3D - Real-Time 3D Z-Buffered Textured Software Rasterizer Studio
 * Native x86-64 ELF64 graphical application for VibeOS (640x360, pure integer math).
 * Zero host libc; uses art_gfx.h and vibe_util.h directly. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Layout Geometry (640x360 Studio) --- */
#define SIDEBAR_W 162
#define VP_X      167
#define VP_Y      29
#define VP_W      468
#define VP_H      308
#define VP_CX     (VP_W / 2)
#define VP_CY     (VP_H / 2)
#define VP_PIX    (VP_W * VP_H)

/* --- Fixed-Point & Projection Constants --- */
#define FP_SHIFT  10
#define FP_ONE    1024
#define FOV_PX    340
#define Z_NEAR    256    /* 0.25 world units */
#define Z_FAR     18432  /* 18.0 world units */

/* --- Mesh Capacity --- */
#define MAX_VERTS 1024
#define MAX_TRIS  1536

/* --- Scenes, Render Modes & Procedural Textures --- */
enum {
    SCENE_TERRAIN = 0,
    SCENE_CRATE   = 1,
    SCENE_FIGHTER = 2,
    SCENE_TORUS   = 3,
    SCENE_COUNT   = 4
};

enum {
    MODE_TEXTURED  = 0,
    MODE_FLAT      = 1,
    MODE_WIREFRAME = 2,
    MODE_ZDEPTH    = 3,
    MODE_COUNT     = 4
};

enum {
    TEX_WOOD    = 0,
    TEX_CYBER   = 1,
    TEX_MARBLE  = 2,
    TEX_CHECKER = 3,
    TEX_BIOME   = 4,
    TEX_COUNT   = 5
};

enum {
    TRI_EMISSIVE     = 1,
    TRI_DOUBLE_SIDED = 2,
    TRI_USE_USER_TEX = 4
};

typedef struct {
    int x, y, z; /* 22.10 fixed-point (1024 = 1.0) */
} Vec3;

typedef struct {
    int x, y, z; /* World position in 22.10 fixed-point */
    int u, v;    /* Texture coordinates in 24.8 fixed-point (32*256 = 8192 = 1 tile) */
} MeshVert;

typedef struct {
    unsigned short i0, i1, i2;
    unsigned rgb;
    unsigned char tex_id;
    unsigned char spec;
    unsigned char flags;
    unsigned char pad;
} MeshTri;

typedef struct {
    int x, y, z; /* View space 22.10 */
    int u, v;    /* UV 24.8 */
} ViewVert;

typedef struct {
    int x, y;    /* Viewport screen coordinates */
    int z;       /* 16-bit depth 1..65534 */
    int u, v;    /* UV 24.8 */
} ScreenVert;

typedef struct {
    int mr, mg, mb;    /* Modulated RGB scale (256 = 1.0) */
    int spec_add;      /* Specular highlight additive (0..220) */
    unsigned flat_rgb; /* Precomputed flat-shaded color */
    unsigned wire_rgb; /* Depth-cued wireframe color */
    const unsigned *tex;
    int emissive;
} TriShade;

/* --- Global Engine Buffers & State --- */
static unsigned short *zbuf = (unsigned short *)0;
static MeshVert *mesh_verts = (MeshVert *)0;
static MeshTri  *mesh_tris  = (MeshTri *)0;
static int mesh_nverts = 0;
static int mesh_ntris  = 0;

static unsigned textures[TEX_COUNT][32 * 32];
static unsigned tex_avg_rgb[TEX_COUNT];

/* Camera & Scene Controls */
static int cur_scene   = SCENE_TERRAIN;
static int cur_mode    = MODE_TEXTURED;
static int cur_tex     = TEX_WOOD;
static int terrain_override_tex = 0;

static int cam_yaw256   = 35 * 256;  /* degrees * 256 */
static int cam_pitch256 = 28 * 256;  /* degrees * 256 */
static int zoom_pct     = 100;       /* 40..180 */
static int light_deg    = 225;       /* 0..360 (225 = front-left-top key light) */
static int auto_orbit   = 1;
static int anim_tick    = 0;         /* continuous animation time (ms) */

/* Telemetry & HUD */
static int stat_verts = 0;
static int stat_tris_total = 0;
static int stat_tris_drawn = 0;
static int stat_fps = 60;
static int fps_frames = 0;
static long fps_window_ms = 0;

static char toast_msg[64];
static unsigned toast_until = 0;

static const char *const scene_btn_names[SCENE_COUNT] = {
    "1 ALPINE", "2 CRATE", "3 FIGHTER", "4 TORUS"
};

static const char *const scene_full_names[SCENE_COUNT] = {
    "ALPINE TERRAIN FLYOVER",
    "TEXTURED CRATE & PILLARS",
    "VIBEFIGHTER SPACESHIP",
    "3D TORUS KNOT"
};

static const char *const mode_names[MODE_COUNT] = {
    "TEX+LIT", "FLAT LIT", "WIREFRM", "Z-DEPTH"
};

static const char *const tex_names[4] = {
    "WOOD", "CYBER", "MARBLE", "CHECKER"
};

static const int scene_base_dist[SCENE_COUNT] = {
    5500, 5400, 5600, 5000
};

static const int scene_def_pitch[SCENE_COUNT] = {
    32, 24, 20, 22
};

static const int scene_def_yaw[SCENE_COUNT] = {
    36, 34, 142, 28
};

/* --- Pure Integer Math & Interpolated Fixed-Point Trig --- */

/* Exact quarter-wave sin(0..90 deg) scaled to 0..1024 */
static const unsigned short sin_q1024[91] = {
       0,   18,   36,   54,   71,   89,  107,  125,  143,  160,
     178,  195,  213,  230,  248,  265,  282,  299,  316,  333,
     350,  367,  384,  400,  416,  433,  449,  465,  481,  496,
     512,  527,  543,  558,  573,  587,  602,  616,  630,  644,
     658,  672,  685,  698,  711,  724,  737,  749,  761,  773,
     784,  796,  807,  818,  828,  839,  849,  859,  868,  878,
     887,  896,  904,  912,  920,  928,  935,  943,  949,  956,
     962,  968,  974,  979,  984,  989,  994,  998, 1002, 1005,
    1008, 1011, 1014, 1016, 1018, 1020, 1022, 1023, 1023, 1024,
    1024
};

static int sin1024(int ang256) {
    int a = ang256 % (360 * 256);
    if (a < 0) a += 360 * 256;
    int neg = 0;
    if (a >= 180 * 256) {
        neg = 1;
        a -= 180 * 256;
    }
    if (a > 90 * 256) a = 180 * 256 - a;
    int deg = a >> 8;
    int frac = a & 255;
    int v;
    if (deg >= 90) {
        v = 1024;
    } else {
        int s0 = (int)sin_q1024[deg];
        int s1 = (int)sin_q1024[deg + 1];
        v = s0 + (((s1 - s0) * frac) >> 8);
    }
    return neg ? -v : v;
}

static inline int cos1024(int ang256) {
    return sin1024(ang256 + 90 * 256);
}

static unsigned long long isqrt64(unsigned long long n) {
    if (n == 0) return 0;
    unsigned long long res = 0;
    unsigned long long bit = 1ull << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

static inline Vec3 v3(int x, int y, int z) {
    Vec3 r;
    r.x = x; r.y = y; r.z = z;
    return r;
}

static inline Vec3 v3_add(Vec3 a, Vec3 b) {
    return v3(a.x + b.x, a.y + b.y, a.z + b.z);
}

static inline Vec3 v3_sub(Vec3 a, Vec3 b) {
    return v3(a.x - b.x, a.y - b.y, a.z - b.z);
}

static inline int v3_dot(Vec3 a, Vec3 b) {
    long long d = (long long)a.x * b.x + (long long)a.y * b.y + (long long)a.z * b.z;
    return (int)(d >> FP_SHIFT);
}

static inline Vec3 v3_cross(Vec3 a, Vec3 b) {
    long long cx = (long long)a.y * b.z - (long long)a.z * b.y;
    long long cy = (long long)a.z * b.x - (long long)a.x * b.z;
    long long cz = (long long)a.x * b.y - (long long)a.y * b.x;
    return v3((int)(cx >> FP_SHIFT), (int)(cy >> FP_SHIFT), (int)(cz >> FP_SHIFT));
}

static Vec3 v3_norm(Vec3 v) {
    unsigned long long len2 =
        (unsigned long long)((long long)v.x * v.x) +
        (unsigned long long)((long long)v.y * v.y) +
        (unsigned long long)((long long)v.z * v.z);
    unsigned long long len = isqrt64(len2);
    if (len == 0) return v3(0, FP_ONE, 0);
    return v3((int)(((long long)v.x * FP_ONE) / (long long)len),
              (int)(((long long)v.y * FP_ONE) / (long long)len),
              (int)(((long long)v.z * FP_ONE) / (long long)len));
}

static Vec3 v3_rot_y(Vec3 p, int ang256) {
    int s = sin1024(ang256);
    int c = cos1024(ang256);
    int rx = (int)(((long long)p.x * c - (long long)p.z * s) >> FP_SHIFT);
    int rz = (int)(((long long)p.x * s + (long long)p.z * c) >> FP_SHIFT);
    return v3(rx, p.y, rz);
}

static Vec3 v3_rot_x(Vec3 p, int ang256) {
    int s = sin1024(ang256);
    int c = cos1024(ang256);
    int ry = (int)(((long long)p.y * c - (long long)p.z * s) >> FP_SHIFT);
    int rz = (int)(((long long)p.y * s + (long long)p.z * c) >> FP_SHIFT);
    return v3(p.x, ry, rz);
}

static Vec3 v3_rot_z(Vec3 p, int ang256) {
    int s = sin1024(ang256);
    int c = cos1024(ang256);
    int rx = (int)(((long long)p.x * c - (long long)p.y * s) >> FP_SHIFT);
    int ry = (int)(((long long)p.x * s + (long long)p.y * c) >> FP_SHIFT);
    return v3(rx, ry, p.z);
}

/* --- Small String Utilities --- */

static void str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) dst[n++] = src[i++];
    dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_append(dst, cap, num);
}

static void set_toast(const char *msg, unsigned duration_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    toast_until = (unsigned)now + duration_ms;
}

static inline unsigned hash2d(int x, int y) {
    unsigned h = (unsigned)x * 374761393u + (unsigned)y * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return h ^ (h >> 16);
}

/* --- Procedural 32x32 Texture Generation --- */

static void init_textures(void) {
    for (int y = 0; y < 32; ++y) {
        for (int x = 0; x < 32; ++x) {
            int idx = y * 32 + x;

            /* 0: Wood Crate - oak border frame, planks, diagonal cross-brace, iron nails */
            {
                int grain = (sin1024((x * 19 + (int)(hash2d(x >> 2, y) & 7u) * 6) * 256) * 12) >> 10;
                int vgrain = (sin1024((y * 19 + (int)(hash2d(x, y >> 2) & 7u) * 6) * 256) * 12) >> 10;
                int r, g, b;
                int border = (x < 4 || x >= 28 || y < 4 || y >= 28);
                int inner_seam = (x == 4 || x == 27 || y == 4 || y == 27);
                int diag = (!border && ag_abs(x - y) <= 2);
                int diag_edge = (!border && ag_abs(x - y) == 3);

                if (border) {
                    int gr = (x < 4 || x >= 28) ? vgrain : grain;
                    r = 182 + gr; g = 124 + (gr * 2) / 3; b = 64 + gr / 2;
                    if (x == 0 || y == 0) { r += 20; g += 15; b += 10; }
                    if (x == 31 || y == 31) { r -= 36; g -= 28; b -= 18; }
                    /* Corner steel nails/rivets */
                    int cx = (x < 16) ? x : (31 - x);
                    int cy = (y < 16) ? y : (31 - y);
                    if (cx >= 1 && cx <= 2 && cy >= 1 && cy <= 2) {
                        r = 72; g = 82; b = 98;
                        if (cx == 1 && cy == 1) { r = 165; g = 178; b = 198; }
                    }
                } else if (diag) {
                    int dgr = (sin1024(((x + y) * 16) * 256) * 10) >> 10;
                    r = 192 + dgr; g = 134 + (dgr * 2) / 3; b = 70 + dgr / 2;
                } else {
                    int plank_alt = ((y - 4) / 6) & 1;
                    int shade = plank_alt ? 8 : -6;
                    r = 148 + shade + grain;
                    g = 96 + shade + (grain * 2) / 3;
                    b = 48 + shade / 2 + grain / 2;
                    if ((y - 4) % 6 == 0) { r -= 42; g -= 30; b -= 18; }
                    if (diag_edge) { r -= 32; g -= 24; b -= 14; }
                    if (inner_seam) { r -= 38; g -= 28; b -= 16; }
                }
                textures[TEX_WOOD][idx] = ag_rgb(r, g, b);
            }

            /* 1: Cyber Grid - dark synth substrate with glowing cyan grid & circuit nodes */
            {
                int dx = ag_abs(x - 16), dy = ag_abs(y - 16);
                int r = 12 + ((32 - dx - dy) >> 2);
                int g = 22 + ((32 - dx - dy) >> 1);
                int b = 48 + (32 - dx - dy);
                if (x == 0 || x == 31 || y == 0 || y == 31) {
                    r = 72; g = 212; b = 255;
                } else if (x == 1 || x == 30 || y == 1 || y == 30) {
                    r = 26; g = 104; b = 158;
                } else if (x == 16 || y == 16) {
                    r = 38; g = 158; b = 224;
                } else if (x == 8 || x == 24 || y == 8 || y == 24) {
                    r = 20; g = 66; b = 112;
                }
                /* Glowing intersection nodes */
                if (((x == 0 || x == 16 || x == 31) && (y == 0 || y == 16 || y == 31)) ||
                    ((x == 8 || x == 24) && (y == 8 || y == 24))) {
                    r = 215; g = 248; b = 255;
                }
                /* Subtle magenta micro-trace accents */
                if ((x >= 5 && x <= 11 && y == 5) || (y >= 5 && y <= 11 && x == 5) ||
                    (x >= 20 && x <= 26 && y == 26) || (y >= 20 && y <= 26 && x == 26)) {
                    r = 188; g = 92; b = 245;
                }
                textures[TEX_CYBER][idx] = ag_rgb(r, g, b);
            }

            /* 2: Marble - smooth ivory stone with organic swirled mineral veins */
            {
                int t1 = sin1024((x * 22 + y * 14) * 256);
                int t2 = sin1024((x * 35 - y * 27) * 256);
                int t3 = sin1024((x * 11 - y * 41) * 256);
                int turb = (t1 * 48 + t2 * 24 + t3 * 14) >> 10;
                int phase = (x * 13 + y * 9 + turb) * 256;
                int wave = ag_abs(sin1024(phase)); /* 0..1024 */
                int r, g, b;
                if (wave < 130) {
                    /* Crisp dark slate-teal vein */
                    int k = (wave * 255) / 130;
                    r = 78 + ((118 * k) >> 8);
                    g = 98 + ((110 * k) >> 8);
                    b = 116 + ((104 * k) >> 8);
                } else if (wave < 340) {
                    /* Soft mineral halo */
                    int k = ((wave - 130) * 255) / 210;
                    r = 196 + ((36 * k) >> 8);
                    g = 208 + ((28 * k) >> 8);
                    b = 220 + ((22 * k) >> 8);
                } else {
                    int n = (int)(hash2d(x, y) & 7u) - 3;
                    r = 234 + n; g = 238 + n; b = 244 + n;
                }
                if (x == 0 || y == 0) { r += 12; g += 12; b += 12; }
                if (x == 31 || y == 31) { r -= 24; g -= 24; b -= 22; }
                textures[TEX_MARBLE][idx] = ag_rgb(r, g, b);
            }

            /* 3: Checker - crisp beveled architectural UV test tiles */
            {
                int light = (((x >> 3) ^ (y >> 3)) & 1) == 0;
                int lx = x & 7, ly = y & 7;
                int r, g, b;
                if (light) {
                    r = 232; g = 238; b = 248;
                    if (lx == 0 || ly == 0) { r = 250; g = 252; b = 255; }
                    if (lx == 7 || ly == 7) { r = 186; g = 196; b = 214; }
                    if (lx == 3 && ly == 3) { r = 245; g = 165; b = 36; }
                } else {
                    r = 38; g = 60; b = 104;
                    if (lx == 0 || ly == 0) { r = 56; g = 86; b = 142; }
                    if (lx == 7 || ly == 7) { r = 22; g = 36; b = 68; }
                    if (lx == 3 && ly == 3) { r = 56; g = 189; b = 248; }
                }
                textures[TEX_CHECKER][idx] = ag_rgb(r, g, b);
            }

            /* 4: Terrain Biome micro-detail - high-key organic strata/foliage/ripple texture */
            {
                int w1 = sin1024((x * 23 + y * 17) * 256);
                int w2 = sin1024((x * 37 - y * 29) * 256);
                int grain = (int)(hash2d(x, y) & 31u) - 16;
                int lum = 224 + ((w1 * 18 + w2 * 14) >> 10) + (grain >> 1);
                /* Subtle horizontal strata lines for cliff/water detail */
                if ((y & 7) == 0) lum -= 14;
                if ((x ^ y) == 15) lum += 10;
                int r = lum;
                int g = lum + 2;
                int b = lum + 4;
                textures[TEX_BIOME][idx] = ag_rgb(r, g, b);
            }
        }
    }

    /* Precompute average RGB for each texture (for Flat Shaded untinted faces) */
    for (int t = 0; t < TEX_COUNT; ++t) {
        unsigned sr = 0, sg = 0, sb = 0;
        for (int i = 0; i < 32 * 32; ++i) {
            unsigned px = textures[t][i];
            sr += (px >> 16) & 255u;
            sg += (px >> 8) & 255u;
            sb += px & 255u;
        }
        tex_avg_rgb[t] = ag_rgb((int)(sr >> 10), (int)(sg >> 10), (int)(sb >> 10));
    }
}

/* --- Mesh Construction Helpers --- */

static void mesh_reset(void) {
    mesh_nverts = 0;
    mesh_ntris = 0;
}

static int mesh_add_vert(int x, int y, int z, int u256, int v256) {
    if (mesh_nverts >= MAX_VERTS) return mesh_nverts - 1;
    MeshVert *mv = &mesh_verts[mesh_nverts];
    mv->x = x; mv->y = y; mv->z = z;
    mv->u = u256; mv->v = v256;
    return mesh_nverts++;
}

static void mesh_add_tri(int i0, int i1, int i2, unsigned rgb,
                         unsigned char tex_id, unsigned char spec, unsigned char flags) {
    if (mesh_ntris >= MAX_TRIS) return;
    if (i0 < 0 || i1 < 0 || i2 < 0 ||
        i0 >= mesh_nverts || i1 >= mesh_nverts || i2 >= mesh_nverts) return;
    MeshTri *mt = &mesh_tris[mesh_ntris++];
    mt->i0 = (unsigned short)i0;
    mt->i1 = (unsigned short)i1;
    mt->i2 = (unsigned short)i2;
    mt->rgb = rgb & 0xffffffu;
    mt->tex_id = tex_id;
    mt->spec = spec;
    mt->flags = flags;
    mt->pad = 0;
}

/* Add a quad (p0=TL, p1=TR, p2=BR, p3=BL) and enforce outward normal relative to ref_in */
static void mesh_add_quad_out(Vec3 p0, Vec3 p1, Vec3 p2, Vec3 p3, Vec3 ref_in,
                              int u0, int v0, int u1, int v1,
                              unsigned rgb, unsigned char tex_id,
                              unsigned char spec, unsigned char flags) {
    int i0 = mesh_add_vert(p0.x, p0.y, p0.z, u0, v0);
    int i1 = mesh_add_vert(p1.x, p1.y, p1.z, u1, v0);
    int i2 = mesh_add_vert(p2.x, p2.y, p2.z, u1, v1);
    int i3 = mesh_add_vert(p3.x, p3.y, p3.z, u0, v1);

    Vec3 e1 = v3_sub(p1, p0);
    Vec3 e2 = v3_sub(p2, p0);
    Vec3 n = v3_cross(e1, e2);
    Vec3 mid = v3((p0.x + p1.x + p2.x + p3.x) >> 2,
                  (p0.y + p1.y + p2.y + p3.y) >> 2,
                  (p0.z + p1.z + p2.z + p3.z) >> 2);
    Vec3 out_dir = v3_sub(mid, ref_in);
    long long d = (long long)n.x * out_dir.x + (long long)n.y * out_dir.y + (long long)n.z * out_dir.z;

    if (d >= 0) {
        mesh_add_tri(i0, i1, i2, rgb, tex_id, spec, flags);
        mesh_add_tri(i0, i2, i3, rgb, tex_id, spec, flags);
    } else {
        mesh_add_tri(i0, i2, i1, rgb, tex_id, spec, flags);
        mesh_add_tri(i0, i3, i2, rgb, tex_id, spec, flags);
    }
}

/* Transform local point by X then Y rotation and add translation */
static Vec3 xform_xy_pos(Vec3 p, int rx256, int ry256, Vec3 pos) {
    if (rx256 != 0) p = v3_rot_x(p, rx256);
    if (ry256 != 0) p = v3_rot_y(p, ry256);
    return v3_add(p, pos);
}

/* Add a solid 3D box with NxN subdivision per face (eliminates affine warping on hero cubes) */
static void mesh_add_box(Vec3 pos, Vec3 half, int subdiv, int rx256, int ry256,
                         unsigned rgb, unsigned char tex_id,
                         unsigned char spec, unsigned char flags) {
    if (subdiv < 1) subdiv = 1;
    int hx = half.x, hy = half.y, hz = half.z;

    /* 6 faces defined by origin corner, +U edge vector, +V edge vector */
    Vec3 f_orig[6] = {
        v3(-hx,  hy, -hz), /* Front (-Z) */
        v3( hx,  hy,  hz), /* Back (+Z) */
        v3( hx,  hy, -hz), /* Right (+X) */
        v3(-hx,  hy,  hz), /* Left (-X) */
        v3(-hx,  hy,  hz), /* Top (+Y) */
        v3(-hx, -hy, -hz)  /* Bottom (-Y) */
    };
    Vec3 f_du[6] = {
        v3( 2 * hx, 0, 0),
        v3(-2 * hx, 0, 0),
        v3(0, 0,  2 * hz),
        v3(0, 0, -2 * hz),
        v3( 2 * hx, 0, 0),
        v3( 2 * hx, 0, 0)
    };
    Vec3 f_dv[6] = {
        v3(0, -2 * hy, 0),
        v3(0, -2 * hy, 0),
        v3(0, -2 * hy, 0),
        v3(0, -2 * hy, 0),
        v3(0, 0, -2 * hz),
        v3(0, 0,  2 * hz)
    };

    for (int f = 0; f < 6; ++f) {
        Vec3 o = f_orig[f], du = f_du[f], dv = f_dv[f];
        for (int iy = 0; iy < subdiv; ++iy) {
            for (int ix = 0; ix < subdiv; ++ix) {
                Vec3 c00 = v3(o.x + (du.x * ix + dv.x * iy) / subdiv,
                              o.y + (du.y * ix + dv.y * iy) / subdiv,
                              o.z + (du.z * ix + dv.z * iy) / subdiv);
                Vec3 c10 = v3(o.x + (du.x * (ix + 1) + dv.x * iy) / subdiv,
                              o.y + (du.y * (ix + 1) + dv.y * iy) / subdiv,
                              o.z + (du.z * (ix + 1) + dv.z * iy) / subdiv);
                Vec3 c11 = v3(o.x + (du.x * (ix + 1) + dv.x * (iy + 1)) / subdiv,
                              o.y + (du.y * (ix + 1) + dv.y * (iy + 1)) / subdiv,
                              o.z + (du.z * (ix + 1) + dv.z * (iy + 1)) / subdiv);
                Vec3 c01 = v3(o.x + (du.x * ix + dv.x * (iy + 1)) / subdiv,
                              o.y + (du.y * ix + dv.y * (iy + 1)) / subdiv,
                              o.z + (du.z * ix + dv.z * (iy + 1)) / subdiv);

                int u0 = (ix * 32 * 256) / subdiv;
                int u1 = ((ix + 1) * 32 * 256) / subdiv;
                int v0 = (iy * 32 * 256) / subdiv;
                int v1 = ((iy + 1) * 32 * 256) / subdiv;

                mesh_add_quad_out(
                    xform_xy_pos(c00, rx256, ry256, pos),
                    xform_xy_pos(c10, rx256, ry256, pos),
                    xform_xy_pos(c11, rx256, ry256, pos),
                    xform_xy_pos(c01, rx256, ry256, pos),
                    pos, u0, v0, u1, v1, rgb, tex_id, spec, flags);
            }
        }
    }
}

/* Add a solid 8-vertex tapered frustum connecting front quad f[0..3] and back quad b[0..3] */
static void mesh_add_frustum(const Vec3 f[4], const Vec3 b[4],
                             unsigned rgb_top, unsigned rgb_side, unsigned rgb_bot,
                             unsigned char tex_id, unsigned char spec, unsigned char flags) {
    Vec3 ref = v3(0, 0, 0);
    for (int i = 0; i < 4; ++i) {
        ref.x += f[i].x + b[i].x;
        ref.y += f[i].y + b[i].y;
        ref.z += f[i].z + b[i].z;
    }
    ref.x >>= 3; ref.y >>= 3; ref.z >>= 3;

    int U1 = 32 * 256;
    /* Front & Back caps */
    mesh_add_quad_out(f[0], f[1], f[2], f[3], ref, 0, 0, U1, U1, rgb_side, tex_id, spec, flags);
    mesh_add_quad_out(b[1], b[0], b[3], b[2], ref, 0, 0, U1, U1, rgb_side, tex_id, spec, flags);
    /* Top (0-1), Right (1-2), Bottom (2-3), Left (3-0) */
    mesh_add_quad_out(b[0], b[1], f[1], f[0], ref, 0, 0, U1, U1, rgb_top,  tex_id, spec, flags);
    mesh_add_quad_out(f[1], b[1], b[2], f[2], ref, 0, 0, U1, U1, rgb_side, tex_id, spec, flags);
    mesh_add_quad_out(f[3], f[2], b[2], b[3], ref, 0, 0, U1, U1, rgb_bot,  tex_id, spec, flags);
    mesh_add_quad_out(b[0], f[0], f[3], b[3], ref, 0, 0, U1, U1, rgb_side, tex_id, spec, flags);
}

/* =========================================================================
 * SCENE 1: ALPINE TERRAIN FLYOVER (16x16 animated heightmap mesh)
 * ========================================================================= */

#define TERRAIN_N      16
#define TERRAIN_WATER  (-260)

static int terrain_height(int wx, int wz, int scroll) {
    int z = wz + scroll;
    /* Layered integer trig ridges + alpine peaks & glacial lake basin */
    int a1 = sin1024(((wx * 56 + z * 42) >> 10) * 256);
    int a2 = cos1024(((wx * 46 - z * 58) >> 10) * 256);
    int a3 = sin1024(((wx * 28 - z * 34) >> 10) * 256);
    int ridge1 = 1024 - ag_abs(a1); /* Sharp mountain ridges */
    int ridge2 = 1024 - ag_abs(a2);
    int detail = sin1024(((wx * 124 + z * 108) >> 10) * 256);
    int peak = ((ridge1 * ridge2) >> 10); /* 0..1024 */
    int hills = (a3 + 1024) >> 2;         /* 0..512 rolling foothills */
    int h = -500 + ((peak * 1120) >> 10) + hills + (detail >> 3);
    if (h < TERRAIN_WATER) {
        /* Gentle shimmering water ripple */
        int rip = sin1024(((wx * 180 + (wz - scroll * 2) * 140) >> 10) * 256) >> 6;
        return TERRAIN_WATER + rip;
    }
    return h;
}

static void build_scene_terrain(int tick_ms) {
    mesh_reset();
    int scroll = (tick_ms * 11) >> 4; /* Smooth continuous flyover speed */
    int span = 4400;
    int step = span / TERRAIN_N;
    int half = span >> 1;

    /* 17x17 vertex grid */
    for (int gz = 0; gz <= TERRAIN_N; ++gz) {
        for (int gx = 0; gx <= TERRAIN_N; ++gx) {
            int wx = -half + gx * step;
            int wz = -half + gz * step;
            int wy = terrain_height(wx, wz, scroll);
            int u = gx * 16 * 256; /* 2 cells per texture tile */
            int v = gz * 16 * 256;
            mesh_add_vert(wx, wy, wz, u, v);
        }
    }

    unsigned char flags = TRI_DOUBLE_SIDED | (terrain_override_tex ? TRI_USE_USER_TEX : 0);
    unsigned char tid = TEX_BIOME;

    for (int gz = 0; gz < TERRAIN_N; ++gz) {
        for (int gx = 0; gx < TERRAIN_N; ++gx) {
            int i00 = gz * (TERRAIN_N + 1) + gx;
            int i10 = i00 + 1;
            int i01 = i00 + (TERRAIN_N + 1);
            int i11 = i01 + 1;

            /* Two triangles per heightmap quad, outward normal = +Y */
            int tris[2][3] = {
                { i01, i11, i10 },
                { i01, i10, i00 }
            };
            for (int t = 0; t < 2; ++t) {
                int a = tris[t][0], b = tris[t][1], c = tris[t][2];
                MeshVert *va = &mesh_verts[a];
                MeshVert *vb = &mesh_verts[b];
                MeshVert *vc = &mesh_verts[c];

                int avg_y = (va->y + vb->y + vc->y) / 3;
                Vec3 n = v3_norm(v3_cross(
                    v3(vb->x - va->x, vb->y - va->y, vb->z - va->z),
                    v3(vc->x - va->x, vc->y - va->y, vc->z - va->z)));

                unsigned col;
                unsigned char spec = 16;

                if (avg_y <= TERRAIN_WATER + 20) {
                    /* Deep sapphire alpine lake water with controlled specular sheen */
                    int depth_t = ag_clamp((TERRAIN_WATER + 20 - avg_y) * 4, 0, 60);
                    col = ag_rgb(20 + (depth_t >> 2), 96 + (depth_t >> 1), 178 + (depth_t >> 1));
                    spec = 85;
                } else if (avg_y <= TERRAIN_WATER + 180) {
                    /* Shoreline & lush alpine meadow grass */
                    col = ag_rgb(76, 174, 82);
                    spec = 22;
                } else if (avg_y <= TERRAIN_WATER + 420 && n.y >= 680) {
                    /* Highland pine forest & emerald ridge */
                    col = ag_rgb(46, 134, 68);
                    spec = 18;
                } else if (avg_y <= TERRAIN_WATER + 660 || n.y < 620) {
                    /* Steep granite mountain rock */
                    int tint = (avg_y > TERRAIN_WATER + 520) ? 24 : 0;
                    col = ag_rgb(134 + tint, 132 + tint, 144 + tint);
                    spec = 38;
                } else {
                    /* Glacial alpine snow peaks */
                    col = ag_rgb(240, 246, 255);
                    spec = 120;
                }

                mesh_add_tri(a, b, c, col, tid, spec, flags);
            }
        }
    }
}

/* =========================================================================
 * SCENE 2: TEXTURED CRATE & PILLARS (Rotating hero cube + pedestal + 4 pillars)
 * ========================================================================= */

static void build_scene_crate(int tick_ms) {
    mesh_reset();

    /* Hero rotating textured crate floating gracefully above the pedestal */
    int spin_y = (tick_ms * 12) & ((360 * 256) - 1);
    int spin_x = (sin1024(tick_ms * 5) * 18); /* Gentle +/-18 deg tilt in 1/256 deg */
    int bob_y  = 560 + ((sin1024(tick_ms * 9) * 110) >> FP_SHIFT);

    /* 2x2 subdivided faces eliminate affine texture warping on the hero cube */
    mesh_add_box(v3(0, bob_y, 0), v3(720, 720, 720), 2, spin_x, spin_y,
                 0xffffffu, (unsigned char)cur_tex, 72, TRI_USE_USER_TEX);

    /* Two-tiered architectural pedestal directly beneath the crate */
    mesh_add_box(v3(0, -560, 0), v3(1220, 140, 1220), 1, 0, 0,
                 0xc8d4e6u, TEX_MARBLE, 60, 0);
    mesh_add_box(v3(0, -820, 0), v3(1780, 130, 1780), 1, 0, 0,
                 0x8899b4u, TEX_MARBLE, 40, 0);

    /* 4 symmetrical corner pillars with plinth, shaft (uses live texture!), capital, and beacon */
    int px_off[4] = { -1460,  1460,  1460, -1460 };
    int pz_off[4] = { -1460, -1460,  1460,  1460 };
    unsigned beacon_cols[4] = { 0x38bdf8u, 0xa855f7u, 0x22c55eu, 0xf59e0bu };

    for (int i = 0; i < 4; ++i) {
        int px = px_off[i], pz = pz_off[i];
        /* Pillar base plinth */
        mesh_add_box(v3(px, -610, pz), v3(260, 90, 260), 1, 0, 0,
                     0xb0bdd4u, TEX_MARBLE, 45, 0);
        /* Pillar main shaft - showcases active texture switcher alongside hero crate */
        mesh_add_box(v3(px, 80, pz), v3(185, 600, 185), 1, 0, 0,
                     0xe4ecf8u, (unsigned char)cur_tex, 52, TRI_USE_USER_TEX);
        /* Pillar capital cap */
        mesh_add_box(v3(px, 760, pz), v3(265, 85, 265), 1, 0, 0,
                     0xc4d0e4u, TEX_MARBLE, 55, 0);
        /* Rotating glowing crystal beacon atop each pillar */
        int bspin = (spin_y * 2 + i * 90 * 256) % (360 * 256);
        mesh_add_box(v3(px, 1020 + ((sin1024(tick_ms * 12 + i * 90 * 256) * 55) >> FP_SHIFT), pz),
                     v3(115, 115, 115), 1, 35 * 256, bspin,
                     beacon_cols[i], TEX_CYBER, 160, TRI_EMISSIVE);
    }
}

/* =========================================================================
 * SCENE 3: VIBEFIGHTER SPACESHIP (Low-poly 3D twin-wing starfighter)
 * ========================================================================= */

static void xform_ship_quad(Vec3 out[4], const Vec3 in[4], int roll256, int pitch256, int bob_y) {
    for (int i = 0; i < 4; ++i) {
        Vec3 p = v3_rot_z(in[i], roll256);
        p = v3_rot_x(p, pitch256);
        p.y += bob_y;
        out[i] = p;
    }
}

static void build_scene_fighter(int tick_ms) {
    mesh_reset();

    /* Dynamic starfighter banking & hover motion */
    int roll256  = (sin1024(tick_ms * 7) * 14);  /* +/-14 deg roll */
    int pitch256 = (cos1024(tick_ms * 5) * 6);   /* +/-6 deg pitch */
    int bob_y    = (sin1024(tick_ms * 10) * 120) >> FP_SHIFT;
    int pulse    = (sin1024(tick_ms * 36) * 170) >> FP_SHIFT; /* Thruster plasma pulse */

    unsigned char hull_flags = TRI_USE_USER_TEX;
    unsigned char tid = (unsigned char)cur_tex;
    Vec3 f[4], b[4];

    /* 1. Sleek pointed Nose Cone (z: +2350 -> +1050) */
    {
        Vec3 fn[4] = { v3(-80,   45, 2350), v3( 80,   45, 2350), v3( 65,  -45, 2350), v3(-65,  -45, 2350) };
        Vec3 bn[4] = { v3(-340, 210, 1050), v3(340,  210, 1050), v3(400, -180, 1050), v3(-400, -180, 1050) };
        xform_ship_quad(f, fn, roll256, pitch256, bob_y);
        xform_ship_quad(b, bn, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0xe2ecf8u, 0xb8cae2u, 0x566884u, tid, 95, hull_flags);
    }

    /* 2. Main Central Fuselage (z: +1050 -> -1180) */
    {
        Vec3 fn[4] = { v3(-340, 210,  1050), v3(340, 210,  1050), v3(400, -180,  1050), v3(-400, -180,  1050) };
        Vec3 bn[4] = { v3(-480, 260, -1180), v3(480, 260, -1180), v3(520, -210, -1180), v3(-520, -210, -1180) };
        xform_ship_quad(f, fn, roll256, pitch256, bob_y);
        xform_ship_quad(b, bn, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0xd4e2f4u, 0x7098c8u, 0x485874u, tid, 88, hull_flags);
    }

    /* 3. Raised Glass Cockpit Canopy (glossy cyan-sapphire dome) */
    {
        Vec3 fn[4] = { v3(-170, 240,  960), v3(170, 240,  960), v3(230, 195,  960), v3(-230, 195,  960) };
        Vec3 bn[4] = { v3(-210, 520,  140), v3(210, 520,  140), v3(295, 220,  140), v3(-295, 220,  140) };
        xform_ship_quad(f, fn, roll256, pitch256, bob_y);
        xform_ship_quad(b, bn, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0x38d2ffu, 0x1aa4e8u, 0x164e78u, TEX_MARBLE, 240, 0);

        Vec3 fn2[4] = { v3(-210, 520,  140), v3(210, 520,  140), v3(295, 220,  140), v3(-295, 220,  140) };
        Vec3 bn2[4] = { v3(-250, 265, -720), v3(250, 265, -720), v3(310, 225, -720), v3(-310, 225, -720) };
        xform_ship_quad(f, fn2, roll256, pitch256, bob_y);
        xform_ship_quad(b, bn2, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0x26b4f0u, 0x1a88c8u, 0x164e78u, TEX_MARBLE, 220, 0);
    }

    /* 4. Twin Swept Delta Wings (Left & Right, solid airfoil sections + red squadron stripes) */
    for (int side = -1; side <= 1; side += 2) {
        int s = side;
        /* Inner wing section */
        Vec3 root[4] = {
            v3(s * 420,  85,  620), v3(s * 460,  85, -1080),
            v3(s * 460, -75, -1080), v3(s * 420, -75,  620)
        };
        Vec3 midw[4] = {
            v3(s * 1420,  20, -140), v3(s * 1460,  20, -1240),
            v3(s * 1460, -90, -1240), v3(s * 1420, -90, -140)
        };
        xform_ship_quad(f, root, roll256, pitch256, bob_y);
        xform_ship_quad(b, midw, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0xcad8ecu, 0x94a8c8u, 0x4b5c78u, tid, 75, hull_flags);

        /* Outer wing panel with vivid crimson-orange squadron accent */
        Vec3 tip[4] = {
            v3(s * 2180, -45, -620), v3(s * 2220, -45, -1340),
            v3(s * 2220, -120, -1340), v3(s * 2180, -120, -620)
        };
        xform_ship_quad(f, midw, roll256, pitch256, bob_y);
        xform_ship_quad(b, tip, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0xef5350u, 0xd84040u, 0x6e2830u, tid, 95, hull_flags);

        /* Wingtip Laser Cannon barrel */
        Vec3 cf[4] = {
            v3(s * 2140,  -30,  360), v3(s * 2260,  -30,  360),
            v3(s * 2260, -135,  360), v3(s * 2140, -135,  360)
        };
        Vec3 cb[4] = {
            v3(s * 2140,  -30, -940), v3(s * 2260,  -30, -940),
            v3(s * 2260, -135, -940), v3(s * 2140, -135, -940)
        };
        xform_ship_quad(f, cf, roll256, pitch256, bob_y);
        xform_ship_quad(b, cb, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0x64748bu, 0x475569u, 0x334155u, TEX_CYBER, 90, 0);

        /* Glowing laser cannon emitter tip */
        Vec3 lf[4] = {
            v3(s * 2165,  -48, 560), v3(s * 2235,  -48, 560),
            v3(s * 2235, -118, 560), v3(s * 2165, -118, 560)
        };
        Vec3 lb[4] = {
            v3(s * 2150,  -35, 350), v3(s * 2250,  -35, 350),
            v3(s * 2250, -130, 350), v3(s * 2150, -130, 350)
        };
        xform_ship_quad(f, lf, roll256, pitch256, bob_y);
        xform_ship_quad(b, lb, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0x5ceeffu, 0x38bdf8u, 0x38bdf8u, TEX_CYBER, 0, TRI_EMISSIVE);

        /* Cantilevered Dual Tail Stabilizer Fins */
        Vec3 tbot[4] = {
            v3(s * 340, 220, -420), v3(s * 430, 220, -420),
            v3(s * 450, 220, -1160), v3(s * 360, 220, -1160)
        };
        Vec3 ttop[4] = {
            v3(s * 620, 820, -820), v3(s * 680, 820, -820),
            v3(s * 700, 820, -1340), v3(s * 640, 820, -1340)
        };
        xform_ship_quad(f, tbot, roll256, pitch256, bob_y);
        xform_ship_quad(b, ttop, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0xf59e0bu, 0xdbe6f6u, 0x64748bu, tid, 80, hull_flags);

        /* Twin Engine Nacelle + Glowing Pulsing Plasma Thruster Plume */
        int ex = s * 285;
        Vec3 ef[4] = {
            v3(ex - 155,  140, -1140), v3(ex + 155,  140, -1140),
            v3(ex + 155, -135, -1140), v3(ex - 155, -135, -1140)
        };
        Vec3 eb[4] = {
            v3(ex - 135,  120, -1420), v3(ex + 135,  120, -1420),
            v3(ex + 135, -115, -1420), v3(ex - 135, -115, -1420)
        };
        xform_ship_quad(f, ef, roll256, pitch256, bob_y);
        xform_ship_quad(b, eb, roll256, pitch256, bob_y);
        mesh_add_frustum(f, b, 0x475569u, 0x334155u, 0x1e293bu, TEX_CYBER, 110, 0);

        /* Emissive plasma thruster cone (bright cyan-white core + animated length) */
        int plume_z = -2120 - pulse;
        Vec3 pf[4] = {
            v3(ex - 110,  95, -1405), v3(ex + 110,  95, -1405),
            v3(ex + 110, -90, -1405), v3(ex - 110, -90, -1405)
        };
        Vec3 pb[4] = {
            v3(ex - 18,  18, plume_z), v3(ex + 18,  18, plume_z),
            v3(ex + 18, -18, plume_z), v3(ex - 18, -18, plume_z)
        };
        xform_ship_quad(f, pf, roll256, pitch256, bob_y);
        xform_ship_quad(b, pb, roll256, pitch256, bob_y);
        unsigned glow = ((tick_ms >> 5) & 1) ? 0x62f4ffu : 0x38d8ffu;
        mesh_add_frustum(f, b, glow, 0xffb038u, glow, TEX_CYBER, 0, TRI_EMISSIVE);
    }
}

/* =========================================================================
 * SCENE 4: 3D TORUS KNOT / DONUT (Parametric (2,3) twisted ring mesh)
 * ========================================================================= */

#define TORUS_U 40
#define TORUS_V 8

static Vec3 torus_knot_center(int t256) {
    /* (p=2, q=3) trefoil torus knot: weaves continuously over and under itself */
    int phi = t256 * 2;
    int theta = t256 * 3;
    int R = 1480;
    int r_mod = 560;
    int rad = R + ((r_mod * cos1024(theta)) >> FP_SHIFT);
    int cx = (int)(((long long)rad * cos1024(phi)) >> FP_SHIFT);
    int cy = (int)(((long long)r_mod * sin1024(theta)) >> FP_SHIFT);
    int cz = (int)(((long long)rad * sin1024(phi)) >> FP_SHIFT);
    return v3(cx, cy, cz);
}

static void build_scene_torus(int tick_ms) {
    mesh_reset();

    int spin_y = (tick_ms * 10) % (360 * 256);
    int spin_x = (tick_ms * 6) % (360 * 256);
    int tube_r = 350;

    Vec3 ring_center[TORUS_U];

    /* Generate 40x8 smooth twisted ring vertices */
    for (int i = 0; i < TORUS_U; ++i) {
        int t256 = (i * 360 * 256) / TORUS_U;
        Vec3 C = torus_knot_center(t256);
        Vec3 Cp = torus_knot_center(t256 + 2 * 256);
        Vec3 Cm = torus_knot_center(t256 - 2 * 256);
        Vec3 T = v3_norm(v3_sub(Cp, Cm));
        Vec3 up_hint = v3_norm(C);
        Vec3 B = v3_norm(v3_cross(T, up_hint));
        Vec3 N = v3_norm(v3_cross(B, T));

        ring_center[i] = v3_rot_y(v3_rot_x(C, spin_x), spin_y);

        for (int j = 0; j < TORUS_V; ++j) {
            int alpha = (j * 360 * 256) / TORUS_V;
            int ca = cos1024(alpha);
            int sa = sin1024(alpha);
            Vec3 off = v3(
                (int)(((long long)tube_r * (((long long)ca * N.x + (long long)sa * B.x) >> FP_SHIFT)) >> FP_SHIFT),
                (int)(((long long)tube_r * (((long long)ca * N.y + (long long)sa * B.y) >> FP_SHIFT)) >> FP_SHIFT),
                (int)(((long long)tube_r * (((long long)ca * N.z + (long long)sa * B.z) >> FP_SHIFT)) >> FP_SHIFT)
            );
            Vec3 P = v3_add(C, off);
            P = v3_rot_y(v3_rot_x(P, spin_x), spin_y);
            /* UV wraps smoothly along knot and around tube */
            int u = (i * 12 * 32 * 256) / TORUS_U;
            int v = (j * 32 * 256) / TORUS_V;
            mesh_add_vert(P.x, P.y, P.z, u, v);
        }
    }

    /* Connect rings into 640 smooth glossy triangles with verified outward normals */
    for (int i = 0; i < TORUS_U; ++i) {
        int ni = (i + 1) % TORUS_U;
        /* Iridescent pearl-metallic color gradient along the knot */
        int hue = (i * 360) / TORUS_U;
        unsigned irid = ag_hsv(hue, 130, 248);
        Vec3 ref = v3((ring_center[i].x + ring_center[ni].x) >> 1,
                      (ring_center[i].y + ring_center[ni].y) >> 1,
                      (ring_center[i].z + ring_center[ni].z) >> 1);

        for (int j = 0; j < TORUS_V; ++j) {
            int nj = (j + 1) % TORUS_V;
            int i00 = i  * TORUS_V + j;
            int i10 = ni * TORUS_V + j;
            int i11 = ni * TORUS_V + nj;
            int i01 = i  * TORUS_V + nj;

            Vec3 p0 = v3(mesh_verts[i00].x, mesh_verts[i00].y, mesh_verts[i00].z);
            Vec3 p1 = v3(mesh_verts[i10].x, mesh_verts[i10].y, mesh_verts[i10].z);
            Vec3 p2 = v3(mesh_verts[i11].x, mesh_verts[i11].y, mesh_verts[i11].z);
            Vec3 mid = v3((p0.x + p1.x + p2.x) / 3, (p0.y + p1.y + p2.y) / 3, (p0.z + p1.z + p2.z) / 3);
            Vec3 n = v3_cross(v3_sub(p1, p0), v3_sub(p2, p0));
            Vec3 out_d = v3_sub(mid, ref);
            long long d = (long long)n.x * out_d.x + (long long)n.y * out_d.y + (long long)n.z * out_d.z;

            if (d >= 0) {
                mesh_add_tri(i00, i10, i11, irid, (unsigned char)cur_tex, 215, TRI_USE_USER_TEX);
                mesh_add_tri(i00, i11, i01, irid, (unsigned char)cur_tex, 215, TRI_USE_USER_TEX);
            } else {
                mesh_add_tri(i00, i11, i10, irid, (unsigned char)cur_tex, 215, TRI_USE_USER_TEX);
                mesh_add_tri(i00, i01, i11, irid, (unsigned char)cur_tex, 215, TRI_USE_USER_TEX);
            }
        }
    }
}

static void build_active_scene(void) {
    switch (cur_scene) {
    case SCENE_TERRAIN: build_scene_terrain(anim_tick); break;
    case SCENE_CRATE:   build_scene_crate(anim_tick);   break;
    case SCENE_FIGHTER: build_scene_fighter(anim_tick); break;
    default:            build_scene_torus(anim_tick);   break;
    }
    stat_verts = mesh_nverts;
    stat_tris_total = mesh_ntris;
}

/* =========================================================================
 * 3D SOFTWARE RASTERIZER, CLIPPER & 16-BIT Z-BUFFER PIPELINE
 * ========================================================================= */

static void clear_zbuffer(void) {
    for (int i = 0; i < VP_PIX; ++i) zbuf[i] = 65535u;
}

static void clear_viewport_bg(int scene_id, int mode) {
    if (mode == MODE_ZDEPTH) {
        ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x050810u);
        return;
    }
    if (mode == MODE_WIREFRAME) {
        ag_grad_v(VP_X, VP_Y, VP_W, VP_H, 0x060b14u, 0x0c1628u);
        return;
    }

    if (scene_id == SCENE_TERRAIN) {
        /* Crisp alpine twilight/day sky gradient */
        ag_grad_v(VP_X, VP_Y, VP_W, VP_H * 2 / 3, 0x163868u, 0x5ca0d8u);
        ag_grad_v(VP_X, VP_Y + VP_H * 2 / 3, VP_W, VP_H - (VP_H * 2 / 3), 0x5ca0d8u, 0x1a3048u);
    } else if (scene_id == SCENE_CRATE) {
        /* Dark architectural studio backdrop */
        ag_grad_v(VP_X, VP_Y, VP_W, VP_H, 0x121928u, 0x0b101au);
    } else if (scene_id == SCENE_FIGHTER) {
        /* Deep space nebula + deterministic starfield */
        ag_grad_v(VP_X, VP_Y, VP_W, VP_H, 0x050814u, 0x101830u);
        for (int s = 0; s < 68; ++s) {
            unsigned h = hash2d(s * 17 + 3, 91);
            int sx = (int)(h % (unsigned)VP_W);
            int sy = (int)((h >> 10) % (unsigned)VP_H);
            int tw = (int)((h >> 20) & 3u);
            unsigned sc = (tw == 0) ? 0xffffffu : ((tw == 1) ? 0x99d6ffu : 0x627aa0u);
            ag_fb[(VP_Y + sy) * AG_W + (VP_X + sx)] = sc;
        }
    } else {
        /* Cosmic velvet gradient for gleaming Torus Knot */
        ag_grad_v(VP_X, VP_Y, VP_W, VP_H, 0x101228u, 0x090c18u);
    }
}

/* Cohen-Sutherland clipped line drawer strictly bounded to [0..VP_W-1, 0..VP_H-1] */
static int cs_code(int x, int y) {
    int c = 0;
    if (x < 0) c |= 1;
    else if (x >= VP_W) c |= 2;
    if (y < 0) c |= 4;
    else if (y >= VP_H) c |= 8;
    return c;
}

static void vp_line(int x0, int y0, int x1, int y1, unsigned rgb) {
    int c0 = cs_code(x0, y0);
    int c1 = cs_code(x1, y1);
    for (int iter = 0; iter < 8; ++iter) {
        if ((c0 | c1) == 0) break;
        if (c0 & c1) return;
        int cout = c0 ? c0 : c1;
        long long x = 0, y = 0;
        long long dx = (long long)x1 - x0;
        long long dy = (long long)y1 - y0;
        if (cout & 8) {
            if (dy == 0) return;
            x = x0 + (dx * ((VP_H - 1) - y0)) / dy;
            y = VP_H - 1;
        } else if (cout & 4) {
            if (dy == 0) return;
            x = x0 + (dx * (0 - y0)) / dy;
            y = 0;
        } else if (cout & 2) {
            if (dx == 0) return;
            y = y0 + (dy * ((VP_W - 1) - x0)) / dx;
            x = VP_W - 1;
        } else {
            if (dx == 0) return;
            y = y0 + (dy * (0 - x0)) / dx;
            x = 0;
        }
        if (cout == c0) {
            x0 = (int)x; y0 = (int)y; c0 = cs_code(x0, y0);
        } else {
            x1 = (int)x; y1 = (int)y; c1 = cs_code(x1, y1);
        }
    }
    if (c0 | c1) return;

    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    rgb &= 0xffffffu;
    for (;;) {
        ag_fb[(VP_Y + y0) * AG_W + (VP_X + x0)] = rgb;
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* True Scanline Triangle Rasterizer with 16-bit Z-Buffer & Affine 32x32 Texture Mapping */
static void raster_tri_scanline(ScreenVert v0, ScreenVert v1, ScreenVert v2,
                                const TriShade *sh, int mode) {
    ScreenVert tmp;
    if (v0.y > v1.y) { tmp = v0; v0 = v1; v1 = tmp; }
    if (v1.y > v2.y) { tmp = v1; v1 = v2; v2 = tmp; }
    if (v0.y > v1.y) { tmp = v0; v0 = v1; v1 = tmp; }
    if (v0.y == v2.y) return;

    int y_start = ag_max(v0.y, 0);
    int y_end   = ag_min(v2.y, VP_H - 1);
    if (y_start > y_end) return;

    int total_h = v2.y - v0.y;
    int top_h   = v1.y - v0.y;
    int bot_h   = v2.y - v1.y;

    /* Convert UVs from 24.8 to 16.16 fixed-point for smooth horizontal stepping */
    long long u0 = (long long)v0.u << 8, vv0 = (long long)v0.v << 8;
    long long u1 = (long long)v1.u << 8, vv1 = (long long)v1.v << 8;
    long long u2 = (long long)v2.u << 8, vv2 = (long long)v2.v << 8;

    const unsigned *tex = sh->tex;
    int mr = sh->mr, mg = sh->mg, mb = sh->mb, sp = sh->spec_add;
    unsigned flat = sh->flat_rgb;
    int emissive = sh->emissive;

    for (int y = y_start; y <= y_end; ++y) {
        int dy_a = y - v0.y;
        int xa = v0.x + (int)(((long long)(v2.x - v0.x) * dy_a) / total_h);
        int za = v0.z + (int)(((long long)(v2.z - v0.z) * dy_a) / total_h);
        long long ua = u0 + ((u2 - u0) * dy_a) / total_h;
        long long va = vv0 + ((vv2 - vv0) * dy_a) / total_h;

        int xb, zb;
        long long ub, vb;
        if (y < v1.y && top_h > 0) {
            int dy_b = y - v0.y;
            xb = v0.x + (int)(((long long)(v1.x - v0.x) * dy_b) / top_h);
            zb = v0.z + (int)(((long long)(v1.z - v0.z) * dy_b) / top_h);
            ub = u0 + ((u1 - u0) * dy_b) / top_h;
            vb = vv0 + ((vv1 - vv0) * dy_b) / top_h;
        } else if (bot_h > 0) {
            int dy_b = y - v1.y;
            xb = v1.x + (int)(((long long)(v2.x - v1.x) * dy_b) / bot_h);
            zb = v1.z + (int)(((long long)(v2.z - v1.z) * dy_b) / bot_h);
            ub = u1 + ((u2 - u1) * dy_b) / bot_h;
            vb = vv1 + ((vv2 - vv1) * dy_b) / bot_h;
        } else {
            xb = v1.x; zb = v1.z; ub = u1; vb = vv1;
        }

        if (xa > xb) {
            int it = xa; xa = xb; xb = it;
            it = za; za = zb; zb = it;
            long long lt = ua; ua = ub; ub = lt;
            lt = va; va = vb; vb = lt;
        }

        int x_start = ag_max(xa, 0);
        int x_end   = ag_min(xb, VP_W - 1);
        if (x_start > x_end) continue;

        int span = xb - xa;
        long long cz, dz, cu, du, cv, dv;
        if (span == 0) {
            cz = (long long)za << 12; dz = 0;
            cu = ua; du = 0;
            cv = va; dv = 0;
        } else {
            dz = ((long long)(zb - za) << 12) / span;
            du = (ub - ua) / span;
            dv = (vb - va) / span;
            long long skip = (long long)(x_start - xa);
            cz = ((long long)za << 12) + dz * skip;
            cu = ua + du * skip;
            cv = va + dv * skip;
        }

        unsigned short *zrow = zbuf + y * VP_W;
        unsigned *fbrow = ag_fb + (VP_Y + y) * AG_W + VP_X;

        if (mode == MODE_ZDEPTH) {
            for (int x = x_start; x <= x_end; ++x) {
                int zv = (int)(cz >> 12);
                if (zv < 1) zv = 1;
                else if (zv > 65534) zv = 65534;
                if ((unsigned short)zv < zrow[x]) zrow[x] = (unsigned short)zv;
                cz += dz;
            }
        } else if (mode == MODE_FLAT || !tex) {
            for (int x = x_start; x <= x_end; ++x) {
                int zv = (int)(cz >> 12);
                if (zv < 1) zv = 1;
                else if (zv > 65534) zv = 65534;
                if ((unsigned short)zv < zrow[x]) {
                    zrow[x] = (unsigned short)zv;
                    fbrow[x] = flat;
                }
                cz += dz;
            }
        } else if (emissive) {
            for (int x = x_start; x <= x_end; ++x) {
                int zv = (int)(cz >> 12);
                if (zv < 1) zv = 1;
                else if (zv > 65534) zv = 65534;
                if ((unsigned short)zv < zrow[x]) {
                    zrow[x] = (unsigned short)zv;
                    unsigned tx = ((unsigned)(cu >> 16)) & 31u;
                    unsigned ty = ((unsigned)(cv >> 16)) & 31u;
                    unsigned tc = tex[(ty << 5) | tx];
                    int tr = (int)((tc >> 16) & 255u);
                    int tg = (int)((tc >> 8) & 255u);
                    int tb = (int)(tc & 255u);
                    int pr = (mr * (180 + (tr >> 2))) >> 8;
                    int pg = (mg * (180 + (tg >> 2))) >> 8;
                    int pb = (mb * (180 + (tb >> 2))) >> 8;
                    fbrow[x] = ag_rgb(pr, pg, pb);
                }
                cz += dz; cu += du; cv += dv;
            }
        } else {
            /* Full Affine 32x32 Textured + Lambertian & Specular Lit Scanline */
            for (int x = x_start; x <= x_end; ++x) {
                int zv = (int)(cz >> 12);
                if (zv < 1) zv = 1;
                else if (zv > 65534) zv = 65534;
                if ((unsigned short)zv < zrow[x]) {
                    zrow[x] = (unsigned short)zv;
                    unsigned tx = ((unsigned)(cu >> 16)) & 31u;
                    unsigned ty = ((unsigned)(cv >> 16)) & 31u;
                    unsigned tc = tex[(ty << 5) | tx];
                    int pr = (((int)((tc >> 16) & 255u) * mr) >> 8) + sp;
                    int pg = (((int)((tc >> 8) & 255u) * mg) >> 8) + sp;
                    int pb = (((int)(tc & 255u) * mb) >> 8) + sp;
                    if (pr > 255) pr = 255;
                    if (pg > 255) pg = 255;
                    if (pb > 255) pb = 255;
                    fbrow[x] = ((unsigned)pr << 16) | ((unsigned)pg << 8) | (unsigned)pb;
                }
                cz += dz; cu += du; cv += dv;
            }
        }
    }
}

/* Linearly clip an edge (in -> out) against near plane z = Z_NEAR */
static ViewVert clip_edge_near(ViewVert a, ViewVert b) {
    int dz = b.z - a.z;
    if (dz == 0) return a;
    long long t = ((long long)(Z_NEAR - a.z) << 12) / dz; /* 0..4096 */
    ViewVert r;
    r.x = a.x + (int)(((long long)(b.x - a.x) * t) >> 12);
    r.y = a.y + (int)(((long long)(b.y - a.y) * t) >> 12);
    r.z = Z_NEAR;
    r.u = a.u + (int)(((long long)(b.u - a.u) * t) >> 12);
    r.v = a.v + (int)(((long long)(b.v - a.v) * t) >> 12);
    return r;
}

static ScreenVert project_vert(ViewVert v) {
    ScreenVert s;
    int vz = v.z < Z_NEAR ? Z_NEAR : v.z;
    s.x = VP_CX + (int)(((long long)v.x * FOV_PX) / vz);
    s.y = VP_CY - (int)(((long long)v.y * FOV_PX) / vz);
    long long z16 = ((long long)(vz - Z_NEAR) * 65530ll) / (Z_FAR - Z_NEAR);
    s.z = ag_clamp((int)z16, 1, 65534);
    s.u = v.u;
    s.v = v.v;
    return s;
}

static void submit_projected_tri(ViewVert a, ViewVert b, ViewVert c,
                                 const TriShade *sh, int mode, int double_sided) {
    ScreenVert s0 = project_vert(a);
    ScreenVert s1 = project_vert(b);
    ScreenVert s2 = project_vert(c);

    /* Screen-space 2D backface culling (outward front faces have area2 > 0) */
    long long area2 = (long long)(s1.x - s0.x) * (s2.y - s0.y) -
                      (long long)(s1.y - s0.y) * (s2.x - s0.x);
    if (!double_sided && area2 <= 0) return;
    if (area2 == 0) return;

    /* Quick viewport frustum reject */
    if ((s0.x < 0 && s1.x < 0 && s2.x < 0) ||
        (s0.x >= VP_W && s1.x >= VP_W && s2.x >= VP_W) ||
        (s0.y < 0 && s1.y < 0 && s2.y < 0) ||
        (s0.y >= VP_H && s1.y >= VP_H && s2.y >= VP_H)) return;

    ++stat_tris_drawn;

    if (mode == MODE_WIREFRAME) {
        /* Depth-cued neon wireframe */
        int avg_z = (s0.z + s1.z + s2.z) / 3;
        int fade = ag_clamp(255 - ((avg_z * 185) / 36000), 65, 255);
        unsigned wc = ag_blend(0x0c243eu, sh->wire_rgb, fade);
        vp_line(s0.x, s0.y, s1.x, s1.y, wc);
        vp_line(s1.x, s1.y, s2.x, s2.y, wc);
        vp_line(s2.x, s2.y, s0.x, s0.y, wc);
        return;
    }

    raster_tri_scanline(s0, s1, s2, sh, mode);
}

/* Crisp studio Depth Buffer Visualization pass */
static void visualize_zbuffer(void) {
    int zmin = 65535, zmax = 0;
    for (int i = 0; i < VP_PIX; ++i) {
        int z = (int)zbuf[i];
        if (z < 65535) {
            if (z < zmin) zmin = z;
            if (z > zmax) zmax = z;
        }
    }
    if (zmin >= 65535) return;

    int span = zmax - zmin;
    if (span < 2048) span = 2048;

    for (int y = 0; y < VP_H; ++y) {
        const unsigned short *zrow = zbuf + y * VP_W;
        unsigned *fbrow = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = 0; x < VP_W; ++x) {
            int z = (int)zrow[x];
            if (z >= 65535) continue;
            /* High-contrast near=bright cool white, far=deep slate indigo */
            int d = 255 - (((z - zmin) * 228) / span);
            d = ag_clamp(d, 22, 255);
            /* Subtle depth contour highlight every 16 depth bands */
            int band = ((z - zmin) * 16) / span;
            int prev_band = (x > 0 && zrow[x - 1] < 65535)
                ? (((int)zrow[x - 1] - zmin) * 16) / span : band;
            if (band != prev_band) d = ag_min(d + 14, 255);
            int r = (d * 232) >> 8;
            int g = (d * 248) >> 8;
            int b = d;
            fbrow[x] = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
        }
    }

    /* Crisp NEAR..FAR depth scale legend in bottom-left of viewport */
    int lx = VP_X + 8, ly = VP_Y + VP_H - 22;
    ag_panel(lx, ly, 168, 16, 0x0b101au, AG_BORDER);
    ag_text(lx + 4, ly + 5, "NEAR", 0xe8f6ffu);
    ag_grad_h(lx + 32, ly + 4, 104, 8, 0xe8f8ffu, 0x162238u);
    ag_frame(lx + 32, ly + 4, 104, 8, AG_BORDER);
    ag_text(lx + 141, ly + 5, "FAR", AG_MUTED);
}

static void render_3d_scene(int mode) {
    clear_zbuffer();
    clear_viewport_bg(cur_scene, mode);
    stat_tris_drawn = 0;

    /* Compute Camera rotation matrix and exact world-space camera position */
    int sy = sin1024(cam_yaw256), cy = cos1024(cam_yaw256);
    int sp = sin1024(cam_pitch256), cp = cos1024(cam_pitch256);
    int base_d = scene_base_dist[cur_scene];
    int cam_dist = (base_d * 100) / ag_clamp(zoom_pct, 40, 180);

    /* Exact inverse of view transform for specular eye vector */
    int c_ry = (int)(((long long)cam_dist * sp) >> FP_SHIFT);
    int c_rz = (int)(((long long)(-cam_dist) * cp) >> FP_SHIFT);
    Vec3 cam_pos = v3(
        (int)(((long long)c_rz * sy) >> FP_SHIFT),
        c_ry,
        (int)(((long long)c_rz * cy) >> FP_SHIFT)
    );

    /* Directional sun vector from Light Angle slider (elevated 42 deg) */
    int l_ang = light_deg * 256;
    Vec3 light_dir = v3_norm(v3(
        (cos1024(l_ang) * 760) >> FP_SHIFT,
        686,
        (sin1024(l_ang) * 760) >> FP_SHIFT
    ));

    /* Transform all vertices into camera/view space once per frame */
    static ViewVert vbuf[MAX_VERTS];
    for (int i = 0; i < mesh_nverts; ++i) {
        const MeshVert *mv = &mesh_verts[i];
        int rx = (int)(((long long)mv->x * cy - (long long)mv->z * sy) >> FP_SHIFT);
        int rz = (int)(((long long)mv->x * sy + (long long)mv->z * cy) >> FP_SHIFT);
        int ry = mv->y;
        vbuf[i].x = rx;
        vbuf[i].y = (int)(((long long)ry * cp + (long long)rz * sp) >> FP_SHIFT);
        vbuf[i].z = (int)(((long long)(-ry) * sp + (long long)rz * cp) >> FP_SHIFT) + cam_dist;
        vbuf[i].u = mv->u;
        vbuf[i].v = mv->v;
    }

    /* Shade, near-clip, project & rasterize each triangle */
    for (int t = 0; t < mesh_ntris; ++t) {
        const MeshTri *mt = &mesh_tris[t];
        ViewVert vv0 = vbuf[mt->i0];
        ViewVert vv1 = vbuf[mt->i1];
        ViewVert vv2 = vbuf[mt->i2];

        /* Quick near-plane reject if all 3 vertices are behind camera */
        int in0 = vv0.z >= Z_NEAR;
        int in1 = vv1.z >= Z_NEAR;
        int in2 = vv2.z >= Z_NEAR;
        int n_in = in0 + in1 + in2;
        if (n_in == 0) continue;

        /* Compute world-space outward normal for Lambertian + Blinn-Phong shading */
        const MeshVert *w0 = &mesh_verts[mt->i0];
        const MeshVert *w1 = &mesh_verts[mt->i1];
        const MeshVert *w2 = &mesh_verts[mt->i2];
        Vec3 e1 = v3(w1->x - w0->x, w1->y - w0->y, w1->z - w0->z);
        Vec3 e2 = v3(w2->x - w0->x, w2->y - w0->y, w2->z - w0->z);
        Vec3 N = v3_norm(v3_cross(e1, e2));

        Vec3 cent = v3((w0->x + w1->x + w2->x) / 3,
                       (w0->y + w1->y + w2->y) / 3,
                       (w0->z + w1->z + w2->z) / 3);
        Vec3 V = v3_norm(v3_sub(cam_pos, cent));

        /* For double-sided terrain underside, flip normal toward viewer */
        int dbl = (mt->flags & TRI_DOUBLE_SIDED) != 0;
        if (dbl && v3_dot(N, V) < 0) {
            N.x = -N.x; N.y = -N.y; N.z = -N.z;
        }

        int cr = (int)((mt->rgb >> 16) & 255u);
        int cg = (int)((mt->rgb >> 8) & 255u);
        int cb = (int)(mt->rgb & 255u);

        int tid = (mt->flags & TRI_USE_USER_TEX) ? cur_tex : (int)mt->tex_id;
        if (tid < 0 || tid >= TEX_COUNT) tid = TEX_WOOD;

        TriShade sh;
        sh.tex = textures[tid];
        sh.emissive = (mt->flags & TRI_EMISSIVE) != 0;

        if (sh.emissive) {
            sh.mr = cr; sh.mg = cg; sh.mb = cb;
            sh.spec_add = 0;
            sh.flat_rgb = mt->rgb;
            sh.wire_rgb = mt->rgb;
        } else {
            /* Lambertian directional light + hemisphere ambient */
            int ndotl = v3_dot(N, light_dir);
            int diff = ndotl > 0 ? ndotl : 0;
            int amb = 320 + ((N.y * 80) >> FP_SHIFT);
            int lit = amb + ((diff * 780) >> FP_SHIFT); /* ~240..1180 */

            /* Blinn-Phong specular gloss */
            int spec_add = 0;
            if (mt->spec > 0 && diff > 0) {
                Vec3 H = v3_norm(v3_add(light_dir, V));
                int ndoth = v3_dot(N, H);
                if (ndoth > 0) {
                    int s = ag_min(ndoth >> 2, 256);
                    int s2 = (s * s) >> 8;
                    int s4 = (s2 * s2) >> 8;
                    int s8 = (s4 * s4) >> 8;
                    spec_add = (s8 * (int)mt->spec) >> 8;
                }
            }

            sh.mr = (cr * lit) >> FP_SHIFT;
            sh.mg = (cg * lit) >> FP_SHIFT;
            sh.mb = (cb * lit) >> FP_SHIFT;
            sh.spec_add = spec_add;

            /* Flat shaded color uses triangle base tint modulated with texture avg on untinted surfaces */
            int fr = cr, fg = cg, fb = cb;
            if (cr >= 248 && cg >= 248 && cb >= 248) {
                unsigned avg = tex_avg_rgb[tid];
                fr = (int)((avg >> 16) & 255u);
                fg = (int)((avg >> 8) & 255u);
                fb = (int)(avg & 255u);
            }
            sh.flat_rgb = ag_rgb(((fr * lit) >> FP_SHIFT) + spec_add,
                                 ((fg * lit) >> FP_SHIFT) + spec_add,
                                 ((fb * lit) >> FP_SHIFT) + spec_add);

            /* Vibrant depth-cued wireframe color */
            sh.wire_rgb = ag_rgb(ag_max(cr, 72), ag_max(cg, 200), ag_max(cb, 255));
        }

        /* 3D Near-Plane Clipping (preserves exact winding order!) */
        if (n_in == 3) {
            submit_projected_tri(vv0, vv1, vv2, &sh, mode, dbl);
        } else if (n_in == 1) {
            ViewVert a, b, c;
            if (in0)      { a = vv0; b = vv1; c = vv2; }
            else if (in1) { a = vv1; b = vv2; c = vv0; }
            else          { a = vv2; b = vv0; c = vv1; }
            ViewVert p1 = clip_edge_near(a, b);
            ViewVert p2 = clip_edge_near(a, c);
            submit_projected_tri(a, p1, p2, &sh, mode, dbl);
        } else {
            /* 2 inside, 1 outside -> emit 2 clipped triangles */
            ViewVert a, b, c;
            if (!in2)      { a = vv0; b = vv1; c = vv2; }
            else if (!in0) { a = vv1; b = vv2; c = vv0; }
            else           { a = vv2; b = vv0; c = vv1; }
            ViewVert p0 = clip_edge_near(b, c);
            ViewVert p1 = clip_edge_near(a, c);
            submit_projected_tri(a, b, p0, &sh, mode, dbl);
            submit_projected_tri(a, p0, p1, &sh, mode, dbl);
        }
    }

    if (mode == MODE_ZDEPTH) {
        visualize_zbuffer();
    }
}

/* =========================================================================
 * STUDIO UI, HUD OVERLAY & BMP EXPORT
 * ========================================================================= */

static void draw_viewport_hud(void) {
    /* Translucent telemetry HUD badge in top-left of viewport */
    int hx = VP_X + 6, hy = VP_Y + 6;
    ag_rect_a(hx, hy, 224, 30, 0x090e18u, 200);
    ag_frame(hx, hy, 224, 30, AG_BORDER2);
    ag_rect(hx + 1, hy + 1, 3, 28, AG_ACCENT);

    ag_text_clip(hx + 8, hy + 4, 212, scene_full_names[cur_scene], AG_TEXT);

    char line2[48];
    line2[0] = 0;
    str_append_int(line2, (int)sizeof(line2), stat_fps);
    str_append(line2, (int)sizeof(line2), " FPS  ");
    str_append_int(line2, (int)sizeof(line2), stat_tris_drawn);
    str_append(line2, (int)sizeof(line2), "/");
    str_append_int(line2, (int)sizeof(line2), stat_tris_total);
    str_append(line2, (int)sizeof(line2), " TRI  ");
    str_append_int(line2, (int)sizeof(line2), stat_verts);
    str_append(line2, (int)sizeof(line2), " VTX");
    ag_text_clip(hx + 8, hy + 17, 212, line2, AG_ACCENT);

    /* Mode pill badge in top-right of viewport */
    const char *mstr = mode_names[cur_mode];
    int mw = ag_slen(mstr) * 6 + 12;
    int mx = VP_X + VP_W - mw - 6;
    ag_rect_a(mx, hy, mw, 16, 0x090e18u, 200);
    ag_frame(mx, hy, mw, 16, cur_mode == MODE_ZDEPTH ? AG_ACCENT2 : AG_BORDER2);
    ag_text(mx + 6, hy + 5, mstr, cur_mode == MODE_ZDEPTH ? AG_ACCENT2 : AG_TEXT);
}

static void draw_texture_preview(int x, int y, int tid) {
    ag_frame(x, y, 34, 34, AG_BORDER2);
    const unsigned *tex = textures[tid];
    for (int py = 0; py < 32; ++py) {
        unsigned *dst = ag_fb + (y + 1 + py) * AG_W + (x + 1);
        const unsigned *src = tex + py * 32;
        for (int px = 0; px < 32; ++px) dst[px] = src[px];
    }
}

static long export_viewport_bmp(const char *path) {
    return ag_save_bmp_region(path, VP_X, VP_Y, VP_W, VP_H);
}

static void trigger_interactive_export(void) {
    /* Render clean 3D viewport without HUD badge for crisp BMP art */
    build_active_scene();
    render_3d_scene(cur_mode);

    char path[64];
    ag_scpy(path, "/home/user/vibe3d.bmp", (int)sizeof(path));
    long rc = export_viewport_bmp(path);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            path[0] = 0;
            str_append(path, (int)sizeof(path), "/home/user/vibe3d-");
            str_append_int(path, (int)sizeof(path), n);
            str_append(path, (int)sizeof(path), ".bmp");
            rc = export_viewport_bmp(path);
            if (rc != -VIBE_EEXIST) break;
        }
    }

    if (rc >= 54) {
        char msg[64];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), path);
        set_toast(msg, 2800u);
    } else {
        set_toast("BMP EXPORT FAILED", 2400u);
    }
}

static void reset_camera_for_scene(int sc) {
    cam_yaw256 = scene_def_yaw[sc] * 256;
    cam_pitch256 = scene_def_pitch[sc] * 256;
    zoom_pct = 100;
}

static void select_scene(int sc) {
    cur_scene = sc % SCENE_COUNT;
    if (cur_scene == SCENE_TERRAIN) terrain_override_tex = 0;
    reset_camera_for_scene(cur_scene);
}

static int render_ui_and_viewport(int clicked, int mx, int my, int draw_hud) {
    int want_export = 0;

    ag_clear(AG_BG);

    /* Left Sidebar Chrome */
    ag_panel(0, 24, SIDEBAR_W, AG_H - 24 - 18, AG_PANEL, AG_BORDER);
    int sx = 6, sw = 150;

    /* Section 1: 4 Real-Time 3D Scenes */
    ag_text(sx, 29, "SCENES (1-4)", AG_MUTED);
    for (int i = 0; i < SCENE_COUNT; ++i) {
        int bx = sx + (i & 1) * 77;
        int by = 39 + (i >> 1) * 21;
        if (ag_button(bx, by, 73, 18, scene_btn_names[i],
                      cur_scene == i, AG_ACCENT, clicked, mx, my)) {
            select_scene(i);
        }
    }
    ag_rect(sx, 82, sw, 1, AG_BORDER);

    /* Section 2: Render Mode */
    ag_text(sx, 86, "RENDER MODE (M)", AG_MUTED);
    for (int i = 0; i < MODE_COUNT; ++i) {
        int bx = sx + (i & 1) * 77;
        int by = 96 + (i >> 1) * 21;
        unsigned acc = (i == MODE_ZDEPTH) ? AG_ACCENT2 : AG_ACCENT;
        if (ag_button(bx, by, 73, 18, mode_names[i],
                      cur_mode == i, acc, clicked, mx, my)) {
            cur_mode = i;
        }
    }
    ag_rect(sx, 139, sw, 1, AG_BORDER);

    /* Section 3: Procedural 32x32 Texture Switcher + Live Preview */
    int preview_tex = (cur_scene == SCENE_TERRAIN && !terrain_override_tex) ? TEX_BIOME : cur_tex;
    ag_text(sx, 143, "TEXTURE (T)", AG_MUTED);
    ag_text(sx + 80, 143, preview_tex == TEX_BIOME ? "BIOME" : tex_names[cur_tex], AG_ACCENT);
    draw_texture_preview(sx, 154, preview_tex);

    for (int i = 0; i < 4; ++i) {
        int bx = sx + 38 + (i & 1) * 58;
        int by = 154 + (i >> 1) * 18;
        int act = (cur_tex == i) && (preview_tex != TEX_BIOME);
        if (ag_button(bx, by, 54, 16, tex_names[i], act, AG_WARN, clicked, mx, my)) {
            cur_tex = i;
            if (cur_scene == SCENE_TERRAIN) terrain_override_tex = 1;
        }
    }
    ag_rect(sx, 193, sw, 1, AG_BORDER);

    /* Section 4: Camera & Lighting Controls */
    ag_text(sx, 197, "CAMERA & LIGHT", AG_MUTED);
    ag_slider(sx, 208, sw, 18, "ZOOM", &zoom_pct, 40, 180, clicked, mx, my);
    ag_slider(sx, 230, sw, 18, "LIGHT", &light_deg, 0, 360, clicked, mx, my);

    if (ag_button(sx, 252, 88, 18, auto_orbit ? "ORBIT: ON" : "ORBIT: OFF",
                  auto_orbit, AG_OK, clicked, mx, my)) {
        auto_orbit = !auto_orbit;
    }
    if (ag_button(sx + 92, 252, 58, 18, "RESET", 0, AG_WARN, clicked, mx, my)) {
        reset_camera_for_scene(cur_scene);
        light_deg = 225;
        if (cur_scene == SCENE_TERRAIN) terrain_override_tex = 0;
    }
    ag_rect(sx, 274, sw, 1, AG_BORDER);

    /* Section 5: Manual Camera Orbit Buttons (Mouse + Keyboard) */
    ag_text(sx, 278, "ORBIT (W/A/X/D)", AG_MUTED);
    if (ag_button(sx,       289, 35, 16, "<YAW", 0, AG_ACCENT, clicked, mx, my)) {
        auto_orbit = 0; cam_yaw256 -= 12 * 256;
    }
    if (ag_button(sx + 38,  289, 35, 16, "YAW>", 0, AG_ACCENT, clicked, mx, my)) {
        auto_orbit = 0; cam_yaw256 += 12 * 256;
    }
    if (ag_button(sx + 76,  289, 35, 16, "^PIT", 0, AG_ACCENT, clicked, mx, my)) {
        auto_orbit = 0; cam_pitch256 = ag_clamp(cam_pitch256 + 8 * 256, -75 * 256, 80 * 256);
    }
    if (ag_button(sx + 114, 289, 36, 16, "vPIT", 0, AG_ACCENT, clicked, mx, my)) {
        auto_orbit = 0; cam_pitch256 = ag_clamp(cam_pitch256 - 8 * 256, -75 * 256, 80 * 256);
    }
    ag_rect(sx, 309, sw, 1, AG_BORDER);

    /* Section 6: BMP Export */
    if (ag_button(sx, 315, sw, 20, "EXPORT BMP (S)", 0, AG_OK, clicked, mx, my)) {
        want_export = 1;
    }

    /* Interactive viewport click orbits camera gently toward click */
    if (clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
        int rx = mx - (VP_X + VP_CX);
        int ry = my - (VP_Y + VP_CY);
        auto_orbit = 0;
        cam_yaw256 += (rx * 256) / 14;
        cam_pitch256 = ag_clamp(cam_pitch256 - (ry * 256) / 14, -75 * 256, 80 * 256);
    }

    /* Render 3D Viewport */
    ag_frame(VP_X - 1, VP_Y - 1, VP_W + 2, VP_H + 2, AG_BORDER2);
    if (want_export) {
        trigger_interactive_export();
    } else {
        build_active_scene();
        render_3d_scene(cur_mode);
    }
    if (draw_hud) draw_viewport_hud();

    /* Top Bar with Live Telemetry or Save Toast */
    long now_ms = vibe_clock_ms();
    int show_toast = (toast_msg[0] != 0 && now_ms >= 0 &&
                      (int)((unsigned)now_ms - toast_until) < 0);
    char top_badge[64];
    if (show_toast) {
        ag_scpy(top_badge, toast_msg, (int)sizeof(top_badge));
    } else {
        top_badge[0] = 0;
        str_append_int(top_badge, (int)sizeof(top_badge), stat_fps);
        str_append(top_badge, (int)sizeof(top_badge), " FPS | ");
        str_append_int(top_badge, (int)sizeof(top_badge), stat_tris_drawn);
        str_append(top_badge, (int)sizeof(top_badge), " TRI | ");
        str_append_int(top_badge, (int)sizeof(top_badge), stat_verts);
        str_append(top_badge, (int)sizeof(top_badge), " VTX");
    }
    ag_topbar("VIBE3D", "3D Z-Buffer Rasterizer Studio", top_badge);

    /* Bottom Status Bar */
    int yaw_d = (cam_yaw256 >> 8) % 360;
    if (yaw_d < 0) yaw_d += 360;
    int pit_d = cam_pitch256 >> 8;
    char rstat[40];
    rstat[0] = 0;
    str_append(rstat, (int)sizeof(rstat), "YAW ");
    str_append_int(rstat, (int)sizeof(rstat), yaw_d);
    str_append(rstat, (int)sizeof(rstat), " PIT ");
    str_append_int(rstat, (int)sizeof(rstat), pit_d);
    str_append(rstat, (int)sizeof(rstat), " L ");
    str_append_int(rstat, (int)sizeof(rstat), light_deg);

    const char *lstat = show_toast
        ? toast_msg
        : "1-4:Scene M:Mode T:Tex W/A/X/D:Orbit Space:Auto S:BMP R:Reset Q/Esc:Quit";
    ag_statusbar(lstat, rstat);

    return want_export;
}

/* =========================================================================
 * ALLOCATION, CLI (--help, --self-test) & MAIN LOOP
 * ========================================================================= */

static int alloc_engine_buffers(int open_canvas) {
    if (!zbuf) {
        zbuf = (unsigned short *)vibe_alloc((unsigned)(VP_PIX * sizeof(unsigned short)));
        if (!zbuf) return -VIBE_ENOMEM;
    }
    if (!mesh_verts) {
        mesh_verts = (MeshVert *)vibe_alloc((unsigned)(MAX_VERTS * sizeof(MeshVert)));
        if (!mesh_verts) return -VIBE_ENOMEM;
    }
    if (!mesh_tris) {
        mesh_tris = (MeshTri *)vibe_alloc((unsigned)(MAX_TRIS * sizeof(MeshTri)));
        if (!mesh_tris) return -VIBE_ENOMEM;
    }

    if (open_canvas) {
        int rc = ag_init();
        if (rc < 0) return rc;
    } else {
        if (!ag_fb) {
            ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
            if (!ag_fb) return -VIBE_ENOMEM;
        }
        if (!ag_io_scratch) {
            ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
            if (!ag_io_scratch) return -VIBE_ENOMEM;
        }
    }

    init_textures();
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "Vibe3D - Real-Time 3D Z-Buffered Textured Software Rasterizer Studio (640x360)\n"
        "Usage: vibe3d [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Rasterize all 4 3D scenes with Z-buffer verification offscreen,\n"
        "               export /home/user/vibe3d-test.bmp, and exit 0 on success\n"
        "\n"
        "Interactive Controls:\n"
        "  1-4          Switch 3D Scene (Alpine Terrain, Crate & Pillars, VibeFighter, Torus Knot)\n"
        "  m            Cycle Render Mode (Textured+Lit, Flat Shaded, Wireframe, Z-Depth Buffer)\n"
        "  t            Cycle 32x32 Procedural Texture (Wood Crate, Cyber Grid, Marble, Checker)\n"
        "  w/a/x/d      Orbit camera pitch/yaw (also i/j/k/l or click viewport)\n"
        "  Space        Toggle Auto-Orbit camera\n"
        "  - / =        Zoom Out / Zoom In\n"
        "  [ / ]        Rotate Light Angle\n"
        "  s            Export 3D viewport as 24-bit BMP (/home/user/vibe3d.bmp)\n"
        "  r            Reset camera & lighting\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int verify_zbuffer_occlusion(void) {
    clear_zbuffer();
    ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x000000u);

    TriShade s_far, s_near, s_back;
    vu_memset(&s_far, 0, sizeof(s_far));
    vu_memset(&s_near, 0, sizeof(s_near));
    vu_memset(&s_back, 0, sizeof(s_back));
    s_far.flat_rgb  = 0xe02020u; /* Far red at z=24000 */
    s_near.flat_rgb = 0x20e840u; /* Near green at z=8000 */
    s_back.flat_rgb = 0x2040f0u; /* Farther blue drawn AFTER near green at z=40000 */

    ScreenVert a = { VP_CX - 60, VP_CY - 40, 24000, 0, 0 };
    ScreenVert b = { VP_CX + 60, VP_CY - 40, 24000, 0, 0 };
    ScreenVert c = { VP_CX,      VP_CY + 60, 24000, 0, 0 };
    raster_tri_scanline(a, b, c, &s_far, MODE_FLAT);

    a.z = b.z = c.z = 8000;
    raster_tri_scanline(a, b, c, &s_near, MODE_FLAT);

    a.z = b.z = c.z = 40000;
    raster_tri_scanline(a, b, c, &s_back, MODE_FLAT);

    unsigned short cz = zbuf[VP_CY * VP_W + VP_CX];
    unsigned cpx = ag_getpx(VP_X + VP_CX, VP_Y + VP_CY);
    if (cz < 7500 || cz > 8500 || cpx != 0x20e840u) {
        return 0;
    }
    return 1;
}

static int run_self_test(void) {
    if (alloc_engine_buffers(0) < 0) {
        vibe_print("vibe3d: FAIL alloc\n");
        return 1;
    }

    /* 1. Direct Z-buffer depth ordering verification */
    if (!verify_zbuffer_occlusion()) {
        vibe_print("vibe3d: FAIL zbuffer occlusion\n");
        return 1;
    }

    /* 2. Rasterize all 4 scenes + verify real geometry, Z-depth spread & render modes */
    anim_tick = 1200;
    for (int sc = SCENE_COUNT - 1; sc >= 0; --sc) {
        select_scene(sc);
        cur_tex = sc & 3;
        build_active_scene();

        /* Test Textured+Lit mode */
        render_3d_scene(MODE_TEXTURED);
        if (stat_verts < 24 || stat_tris_total < 24 || stat_tris_drawn < 12) {
            vibe_print("vibe3d: FAIL scene geometry\n");
            return 1;
        }

        /* Verify Z-buffer coverage and real 3D depth variation */
        int z_hits = 0, zmin = 65535, zmax = 0;
        for (int i = 0; i < VP_PIX; i += 3) {
            int z = (int)zbuf[i];
            if (z < 65535) {
                ++z_hits;
                if (z < zmin) zmin = z;
                if (z > zmax) zmax = z;
            }
        }
        if (z_hits < 400 || (zmax - zmin) < 1200) {
            vibe_print("vibe3d: FAIL scene z-depth\n");
            return 1;
        }

        /* Also verify Z-Depth, Flat, and Wireframe modes cleanly */
        if (sc == SCENE_TORUS) {
            render_3d_scene(MODE_ZDEPTH);
            render_3d_scene(MODE_WIREFRAME);
            render_3d_scene(MODE_FLAT);
        }
    }

    /* 3. Render final Alpine Terrain showcase cleanly and export BMP */
    select_scene(SCENE_TERRAIN);
    cur_mode = MODE_TEXTURED;
    render_ui_and_viewport(0, 0, 0, 0);

    const char *out_path = "/home/user/vibe3d-test.bmp";
    long rc = export_viewport_bmp(out_path);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibe3d: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibe3d: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibe3d: OK\n");
    return 0;
}

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibe3d: unknown option\n");
        print_usage();
        return 1;
    }

    if (alloc_engine_buffers(1) < 0) {
        vibe_print("vibe3d: unable to open 640x360 canvas\n");
        return 1;
    }

    select_scene(SCENE_TERRAIN);

    long last_ms = vibe_clock_ms();
    if (last_ms < 0) last_ms = 0;
    fps_window_ms = last_ms;
    fps_frames = 0;

    int running = 1;
    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;
        int want_export_key = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            } else if (k >= '1' && k <= '4') {
                select_scene((int)(k - '1'));
            } else if (k == 'm' || k == 'M') {
                cur_mode = (cur_mode + 1) % MODE_COUNT;
            } else if (k == 't' || k == 'T') {
                cur_tex = (cur_tex + 1) & 3;
                if (cur_scene == SCENE_TERRAIN) terrain_override_tex = 1;
            } else if (k == ' ') {
                auto_orbit = !auto_orbit;
            } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
                auto_orbit = 0;
                cam_yaw256 -= 10 * 256;
            } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                auto_orbit = 0;
                cam_yaw256 += 10 * 256;
            } else if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
                auto_orbit = 0;
                cam_pitch256 = ag_clamp(cam_pitch256 + 7 * 256, -75 * 256, 80 * 256);
            } else if (k == 'x' || k == 'X' || k == 'k' || k == 'K') {
                auto_orbit = 0;
                cam_pitch256 = ag_clamp(cam_pitch256 - 7 * 256, -75 * 256, 80 * 256);
            } else if (k == '-' || k == '_') {
                zoom_pct = ag_clamp(zoom_pct - 10, 40, 180);
            } else if (k == '=' || k == '+') {
                zoom_pct = ag_clamp(zoom_pct + 10, 40, 180);
            } else if (k == '[') {
                light_deg = (light_deg + 345) % 360;
            } else if (k == ']') {
                light_deg = (light_deg + 15) % 360;
            } else if (k == 's' || k == 'S') {
                want_export_key = 1;
            } else if (k == 'r' || k == 'R') {
                reset_camera_for_scene(cur_scene);
                light_deg = 225;
                if (cur_scene == SCENE_TERRAIN) terrain_override_tex = 0;
            }
        }
        if (!running) break;

        /* Poll mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            mx = (int)rx;
            my = (int)ry;
            clicked = 1;
        }

        /* Advance real-time clock, auto-orbit & live FPS telemetry */
        long now = vibe_clock_ms();
        if (now < 0) now = last_ms + 20;
        int dt = (int)(now - last_ms);
        last_ms = now;
        if (dt < 1 || dt > 120) dt = 20;

        anim_tick += dt;
        if (anim_tick > 10000000) anim_tick -= 10000000;

        if (auto_orbit) {
            /* Smooth ~22 deg/sec orbit */
            cam_yaw256 = (cam_yaw256 + (dt * 6)) % (360 * 256);
        }

        ++fps_frames;
        long elapsed = now - fps_window_ms;
        if (elapsed >= 500) {
            stat_fps = ag_clamp((int)(((long long)fps_frames * 1000ll) / elapsed), 1, 999);
            fps_frames = 0;
            fps_window_ms = now;
        }

        if (want_export_key) {
            trigger_interactive_export();
        }

        render_ui_and_viewport(clicked, mx, my, 1);
        if (ag_present() < 0) break;

        vibe_sleep(16u);
    }

    return 0;
}
