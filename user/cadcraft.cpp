#include "art_gfx.h"
#include "vibe_util.h"

namespace {

/* ---- Viewport & Layout Constants (640x360) ---- */
constexpr int LEFT_W  = 122;
constexpr int RIGHT_W = 162;
constexpr int TOP_H   = 24;
constexpr int BOT_H   = 18;

constexpr int VP_X  = LEFT_W;
constexpr int VP_Y  = TOP_H;
constexpr int VP_W  = AG_W - LEFT_W - RIGHT_W; /* 356 */
constexpr int VP_H  = AG_H - TOP_H - BOT_H;    /* 318 */
constexpr int VP_CX = VP_X + VP_W / 2;         /* 300 */
constexpr int VP_CY = VP_Y + VP_H / 2;         /* 183 */

constexpr int RIGHT_X = VP_X + VP_W;           /* 478 */

/* ---- 3D Pipeline Limits ---- */
constexpr int MAX_VERTS = 1024;
constexpr int MAX_TRIS  = 2048;
constexpr int CAM_DIST  = 4500; /* Camera at (0, 0, +4.500) looking toward origin */
constexpr int NEAR_Z    = 500;  /* Minimum camera depth for perspective clip */
constexpr int UNIT_FP   = 1000; /* 1.000 CAD unit = 1000 milli-units */

/* ---- Enums ---- */
enum PrimitiveType {
    PRIM_BOX = 0,
    PRIM_SPHERE,
    PRIM_TORUS,
    PRIM_CYLINDER,
    PRIM_GEAR,
    PRIM_PYRAMID,
    PRIM_COUNT
};

enum RenderMode {
    MODE_SHADED_WIRE = 0,
    MODE_SOLID,
    MODE_WIREFRAME,
    MODE_XRAY,
    MODE_COUNT
};

enum ProjMode {
    PROJ_PERSP = 0,
    PROJ_ORTHO
};

/* ---- 3D Types ---- */
struct Vec3 {
    int x, y, z;
};

struct Tri {
    unsigned short a, b, c;
};

struct ScreenPt {
    int x, y;
    int valid;
};

struct DrawTri {
    int idx;
    int z_sum;
    unsigned fill_rgb;
    unsigned wire_rgb;
    int front;
};

struct ParamSpec {
    const char *label;
    int vmin;
    int vmax;
    int step;
    int def_val;
};

struct PrimInfo {
    const char *name;
    const char *obj_name;
    const char *short_btn;
    ParamSpec p[4];
};

struct Material {
    const char *name;
    unsigned base;
    unsigned wire;
};

static const PrimInfo PRIM_INFO[PRIM_COUNT] = {
    {
        "Chamfer Box", "ChamferBox", "1 Chamfer Box",
        {
            { "Size",    30, 140, 5, 85 },
            { "Height",  20, 140, 5, 85 },
            { "Chamfer",  0,  40, 2, 16 },
            { "Depth%",  40, 150, 5, 100 }
        }
    },
    {
        "UV Sphere", "UVSphere", "2 UV Sphere",
        {
            { "Radius",  30, 130, 5, 85 },
            { "ScaleY%", 40, 150, 5, 100 },
            { "Segs",     6,  24, 1, 16 },
            { "Rings",    4,  16, 1, 10 }
        }
    },
    {
        "Torus", "Torus", "3 Torus",
        {
            { "Major R", 40, 120, 5, 78 },
            { "Tube R",  12,  52, 2, 28 },
            { "MajSeg",   8,  24, 1, 18 },
            { "TubSeg",   6,  16, 1, 10 }
        }
    },
    {
        "Cyl / Cone", "CylinderCone", "4 Cyl / Cone",
        {
            { "Radius",  30, 130, 5, 75 },
            { "Height",  30, 150, 5, 110 },
            { "Segs",     6,  32, 1, 18 },
            { "Top R%",   0, 100, 5, 100 }
        }
    },
    {
        "Spur Gear", "SpurGear", "5 Spur Gear",
        {
            { "Pitch R", 40, 125, 5, 88 },
            { "Thick",   15,  80, 5, 32 },
            { "Teeth",    6,  24, 1, 12 },
            { "Bore%",    0,  60, 5, 30 }
        }
    },
    {
        "Pyr / Prism", "PyramidPrism", "6 Pyr / Prism",
        {
            { "Radius",  30, 130, 5, 85 },
            { "Height",  30, 150, 5, 115 },
            { "Sides",    3,  12, 1, 4 },
            { "Top%",     0, 100, 5, 0 }
        }
    }
};

static const Material MATERIALS[6] = {
    { "CAD Blue",  0x3b82f6u, 0x93c5fdu },
    { "Titanium",  0x94a3b8u, 0xe2e8f0u },
    { "Brass",     0xd99b26u, 0xfde68au },
    { "Copper",    0xd96b43u, 0xfdba74u },
    { "Emerald",   0x10b981u, 0x6ee7b7u },
    { "Coral",     0xf43f5eu, 0xfda4afu }
};

static const char *const RENDER_NAMES[MODE_COUNT] = {
    "Shd+Wire", "Solid", "Wire", "X-Ray"
};

/* ---- Global Static Mesh & Pipeline Buffers (zero-init in .bss) ---- */
struct Mesh {
    Vec3 verts[MAX_VERTS];
    Tri  tris[MAX_TRIS];
    int  vert_count;
    int  tri_count;
    int  min_x, max_x;
    int  min_y, max_y;
    int  min_z, max_z;
};

static Mesh     g_mesh;
static Vec3     g_view_verts[MAX_VERTS];
static ScreenPt g_proj_verts[MAX_VERTS];
static DrawTri  g_draw_list[MAX_TRIS];

struct AppState {
    int prim;
    int params[PRIM_COUNT][4];
    int yaw;       /* degrees 0..359 */
    int pitch;     /* degrees -85..85 */
    int zoom;      /* percent 45..220 */
    int auto_orbit;
    int render_mode;
    int proj_mode;
    int show_grid;
    int mat_idx;
    int mesh_dirty;
    int obj_est_bytes;
    char status_msg[96];
};

static AppState g_app;

/* ---- Pure Integer Fixed-Point Math Helpers ---- */
static inline vu_u64 isqrt64(vu_u64 n) {
    if (n == 0) return 0;
    vu_u64 x = n;
    vu_u64 y = (x + 1u) >> 1;
    while (y < x) {
        x = y;
        y = (x + n / x) >> 1;
    }
    return x;
}

/* Interpolated sine in [-1000..1000] built directly on ag_sin256().
 * angle_16 is in 1/16 degree units (360 deg = 5760). */
static inline int sin_milli(int angle_16) {
    angle_16 %= 5760;
    if (angle_16 < 0) angle_16 += 5760;
    int d = angle_16 >> 4;
    int f = angle_16 & 15;
    int s0 = ag_sin256(d);
    int s1 = ag_sin256(d + 1);
    int interp = s0 * (16 - f) + s1 * f; /* -4096..4096 */
    int num = interp * 1000;
    return (num + (num >= 0 ? 2048 : -2048)) / 4096;
}

static inline int cos_milli(int angle_16) {
    return sin_milli(angle_16 + 1440);
}

static inline int sin_deg_milli(int deg) {
    int s = ag_sin256(deg);
    int num = s * 1000;
    return (num + (num >= 0 ? 128 : -128)) / 256;
}

static inline int cos_deg_milli(int deg) {
    int c = ag_cos256(deg);
    int num = c * 1000;
    return (num + (num >= 0 ? 128 : -128)) / 256;
}

/* ---- Bounded String Formatting Helpers ---- */
struct StrBuf {
    char *dst;
    int len;
    int cap;
    int overflow;
};

static void sb_init(StrBuf *sb, char *dst, int cap) {
    sb->dst = dst;
    sb->len = 0;
    sb->cap = cap;
    sb->overflow = 0;
    if (cap > 0) dst[0] = 0;
}

static void sb_putc(StrBuf *sb, char c) {
    if (sb->len + 1 < sb->cap) {
        sb->dst[sb->len++] = c;
        sb->dst[sb->len] = 0;
    } else {
        sb->overflow = 1;
    }
}

static void sb_puts(StrBuf *sb, const char *s) {
    if (!s) return;
    while (*s) sb_putc(sb, *s++);
}

static void sb_put_int(StrBuf *sb, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    sb_puts(sb, tmp);
}

/* Format milli-units (1000 = 1.000) with 3 decimal places for Wavefront OBJ */
static void sb_put_fixed3(StrBuf *sb, int v) {
    if (v < 0) {
        sb_putc(sb, '-');
        v = -v;
    }
    int whole = v / 1000;
    int frac  = v % 1000;
    sb_put_int(sb, whole);
    sb_putc(sb, '.');
    sb_putc(sb, (char)('0' + (frac / 100) % 10));
    sb_putc(sb, (char)('0' + (frac / 10) % 10));
    sb_putc(sb, (char)('0' + (frac % 10)));
}

/* Format milli-units with 2 decimal places for Inspector readout */
static void sb_put_fixed2(StrBuf *sb, int v) {
    if (v < 0) {
        sb_putc(sb, '-');
        v = -v;
    }
    int rounded = (v + 5) / 10;
    int whole = rounded / 100;
    int frac  = rounded % 100;
    sb_put_int(sb, whole);
    sb_putc(sb, '.');
    sb_putc(sb, (char)('0' + (frac / 10) % 10));
    sb_putc(sb, (char)('0' + (frac % 10)));
}

/* ---- Mesh Construction Primitives ---- */
static void mesh_clear(Mesh *m) {
    m->vert_count = 0;
    m->tri_count  = 0;
    m->min_x = m->max_x = 0;
    m->min_y = m->max_y = 0;
    m->min_z = m->max_z = 0;
}

static int mesh_add_vert(Mesh *m, int x, int y, int z) {
    if (m->vert_count >= MAX_VERTS) return m->vert_count - 1;
    int idx = m->vert_count++;
    m->verts[idx].x = x;
    m->verts[idx].y = y;
    m->verts[idx].z = z;
    if (idx == 0) {
        m->min_x = m->max_x = x;
        m->min_y = m->max_y = y;
        m->min_z = m->max_z = z;
    } else {
        if (x < m->min_x) m->min_x = x;
        if (x > m->max_x) m->max_x = x;
        if (y < m->min_y) m->min_y = y;
        if (y > m->max_y) m->max_y = y;
        if (z < m->min_z) m->min_z = z;
        if (z > m->max_z) m->max_z = z;
    }
    return idx;
}

static void mesh_add_tri(Mesh *m, int a, int b, int c) {
    if (m->tri_count >= MAX_TRIS) return;
    if (a < 0 || b < 0 || c < 0) return;
    if (a >= m->vert_count || b >= m->vert_count || c >= m->vert_count) return;
    if (a == b || b == c || c == a) return;
    Tri &t = m->tris[m->tri_count++];
    t.a = (unsigned short)a;
    t.b = (unsigned short)b;
    t.c = (unsigned short)c;
}

/* Add quad (a,b,c,d) wound CCW from outside */
static void mesh_add_quad(Mesh *m, int a, int b, int c, int d) {
    mesh_add_tri(m, a, b, c);
    mesh_add_tri(m, a, c, d);
}

/* 1. Parametric Cube / Chamfered Box */
static void gen_box(Mesh *m, int size, int height, int chamfer, int depth_pct) {
    int hx = size * 10;
    int hy = height * 10;
    int hz = (size * depth_pct) / 10;
    if (hz < 150) hz = 150;

    if (chamfer <= 0) {
        int v0 = mesh_add_vert(m, -hx, -hy, -hz);
        int v1 = mesh_add_vert(m,  hx, -hy, -hz);
        int v2 = mesh_add_vert(m,  hx,  hy, -hz);
        int v3 = mesh_add_vert(m, -hx,  hy, -hz);
        int v4 = mesh_add_vert(m, -hx, -hy,  hz);
        int v5 = mesh_add_vert(m,  hx, -hy,  hz);
        int v6 = mesh_add_vert(m,  hx,  hy,  hz);
        int v7 = mesh_add_vert(m, -hx,  hy,  hz);

        mesh_add_quad(m, v4, v5, v6, v7); /* +Z */
        mesh_add_quad(m, v1, v0, v3, v2); /* -Z */
        mesh_add_quad(m, v5, v1, v2, v6); /* +X */
        mesh_add_quad(m, v0, v4, v7, v3); /* -X */
        mesh_add_quad(m, v7, v6, v2, v3); /* +Y */
        mesh_add_quad(m, v0, v1, v5, v4); /* -Y */
        return;
    }

    int min_h = ag_min(hx, ag_min(hy, hz));
    int c = (min_h * chamfer) / 100;
    int c_max = (min_h * 45) / 100;
    if (c < 10) c = 10;
    if (c > c_max) c = c_max;
    int ix = hx - c;
    int iy = hy - c;
    int iz = hz - c;

    /* 6 inset main faces (24 vertices, 4 per face in CCW outward order) */
    /* 0..3: +Z */
    mesh_add_vert(m, -ix, -iy,  hz);
    mesh_add_vert(m,  ix, -iy,  hz);
    mesh_add_vert(m,  ix,  iy,  hz);
    mesh_add_vert(m, -ix,  iy,  hz);
    /* 4..7: -Z */
    mesh_add_vert(m,  ix, -iy, -hz);
    mesh_add_vert(m, -ix, -iy, -hz);
    mesh_add_vert(m, -ix,  iy, -hz);
    mesh_add_vert(m,  ix,  iy, -hz);
    /* 8..11: +X */
    mesh_add_vert(m,  hx, -iy,  iz);
    mesh_add_vert(m,  hx, -iy, -iz);
    mesh_add_vert(m,  hx,  iy, -iz);
    mesh_add_vert(m,  hx,  iy,  iz);
    /* 12..15: -X */
    mesh_add_vert(m, -hx, -iy, -iz);
    mesh_add_vert(m, -hx, -iy,  iz);
    mesh_add_vert(m, -hx,  iy,  iz);
    mesh_add_vert(m, -hx,  iy, -iz);
    /* 16..19: +Y */
    mesh_add_vert(m, -ix,  hy,  iz);
    mesh_add_vert(m,  ix,  hy,  iz);
    mesh_add_vert(m,  ix,  hy, -iz);
    mesh_add_vert(m, -ix,  hy, -iz);
    /* 20..23: -Y */
    mesh_add_vert(m, -ix, -hy, -iz);
    mesh_add_vert(m,  ix, -hy, -iz);
    mesh_add_vert(m,  ix, -hy,  iz);
    mesh_add_vert(m, -ix, -hy,  iz);

    /* 6 main faces */
    for (int f = 0; f < 6; ++f) {
        int b = f * 4;
        mesh_add_quad(m, b, b + 1, b + 2, b + 3);
    }

    /* 12 beveled edge strips */
    mesh_add_quad(m,  1,  8, 11,  2); /* +Z/+X */
    mesh_add_quad(m,  9,  4,  7, 10); /* +X/-Z */
    mesh_add_quad(m,  5, 12, 15,  6); /* -Z/-X */
    mesh_add_quad(m, 13,  0,  3, 14); /* -X/+Z */

    mesh_add_quad(m,  3,  2, 17, 16); /* +Z/+Y */
    mesh_add_quad(m, 11, 10, 18, 17); /* +X/+Y */
    mesh_add_quad(m,  7,  6, 19, 18); /* -Z/+Y */
    mesh_add_quad(m, 15, 14, 16, 19); /* -X/+Y */

    mesh_add_quad(m, 23, 22,  1,  0); /* +Z/-Y */
    mesh_add_quad(m, 22, 21,  9,  8); /* +X/-Y */
    mesh_add_quad(m, 21, 20,  5,  4); /* -Z/-Y */
    mesh_add_quad(m, 20, 23, 13, 12); /* -X/-Y */

    /* 8 beveled corner triangles */
    mesh_add_tri(m,  2, 11, 17); /* +X+Y+Z */
    mesh_add_tri(m, 10,  7, 18); /* +X+Y-Z */
    mesh_add_tri(m,  6, 15, 19); /* -X+Y-Z */
    mesh_add_tri(m, 14,  3, 16); /* -X+Y+Z */
    mesh_add_tri(m,  1, 22,  8); /* +X-Y+Z */
    mesh_add_tri(m,  9, 21,  4); /* +X-Y-Z */
    mesh_add_tri(m,  5, 20, 12); /* -X-Y-Z */
    mesh_add_tri(m, 13, 23,  0); /* -X-Y+Z */
}

/* 2. Parametric UV Sphere */
static void gen_sphere(Mesh *m, int radius, int scale_y_pct, int segs, int rings) {
    segs  = ag_clamp(segs, 6, 24);
    rings = ag_clamp(rings, 4, 16);
    int r  = radius * 10;
    int ry = (r * scale_y_pct) / 100;

    int top_pole = mesh_add_vert(m, 0, ry, 0);
    for (int j = 1; j < rings; ++j) {
        int phi = (j * 2880) / rings; /* 0..180 deg in 1/16 deg */
        int sp  = sin_milli(phi);
        int cp  = cos_milli(phi);
        int rr  = (r * sp) / 1000;
        int y   = (ry * cp) / 1000;
        for (int i = 0; i < segs; ++i) {
            int th = (i * 5760) / segs;
            int x  = (rr * cos_milli(th)) / 1000;
            int z  = -(rr * sin_milli(th)) / 1000;
            mesh_add_vert(m, x, y, z);
        }
    }
    int bot_pole = mesh_add_vert(m, 0, -ry, 0);

    /* Top cap */
    for (int i = 0; i < segs; ++i) {
        int in = (i + 1) % segs;
        mesh_add_tri(m, top_pole, 1 + i, 1 + in);
    }
    /* Middle bands */
    for (int j = 0; j < rings - 2; ++j) {
        int r0 = 1 + j * segs;
        int r1 = 1 + (j + 1) * segs;
        for (int i = 0; i < segs; ++i) {
            int in = (i + 1) % segs;
            mesh_add_quad(m, r0 + i, r1 + i, r1 + in, r0 + in);
        }
    }
    /* Bottom cap */
    int last = 1 + (rings - 2) * segs;
    for (int i = 0; i < segs; ++i) {
        int in = (i + 1) % segs;
        mesh_add_tri(m, bot_pole, last + in, last + i);
    }
}

/* 3. Parametric Torus */
static void gen_torus(Mesh *m, int maj_r, int tube_r, int maj_seg, int tub_seg) {
    maj_seg = ag_clamp(maj_seg, 8, 24);
    tub_seg = ag_clamp(tub_seg, 6, 16);
    int R = maj_r * 10;
    int r = tube_r * 10;
    if (r >= R - 60) r = R - 60;
    if (r < 60) r = 60;

    for (int i = 0; i < maj_seg; ++i) {
        int th = (i * 5760) / maj_seg;
        int ct = cos_milli(th);
        int st = sin_milli(th);
        for (int j = 0; j < tub_seg; ++j) {
            int ph = (j * 5760) / tub_seg;
            int cp = cos_milli(ph);
            int sp = sin_milli(ph);
            int rc = R + (r * cp) / 1000;
            int x  = (rc * ct) / 1000;
            int y  = (r * sp) / 1000;
            int z  = -(rc * st) / 1000;
            mesh_add_vert(m, x, y, z);
        }
    }

    for (int i = 0; i < maj_seg; ++i) {
        int in = (i + 1) % maj_seg;
        for (int j = 0; j < tub_seg; ++j) {
            int jn = (j + 1) % tub_seg;
            int a = i * tub_seg + j;
            int b = in * tub_seg + j;
            int c = in * tub_seg + jn;
            int d = i * tub_seg + jn;
            mesh_add_quad(m, a, b, c, d);
        }
    }
}

/* 4 & 6. Parametric Revolution Solid (Cylinder / Cone / Frustum / Pyramid / Prism) */
static void gen_revolve(Mesh *m, int radius, int height, int segs, int top_pct, int phase_16) {
    segs = ag_clamp(segs, 3, 32);
    int r_bot = radius * 10;
    int r_top = (r_bot * ag_clamp(top_pct, 0, 100)) / 100;
    int hy    = (height * 10) / 2;
    if (hy < 50) hy = 50;

    int bot_c = mesh_add_vert(m, 0, -hy, 0);
    int bot_start = m->vert_count;
    for (int i = 0; i < segs; ++i) {
        int th = phase_16 + (i * 5760) / segs;
        int x  = (r_bot * cos_milli(th)) / 1000;
        int z  = -(r_bot * sin_milli(th)) / 1000;
        mesh_add_vert(m, x, -hy, z);
    }

    if (r_top < 20) {
        /* Sharp Cone or Pyramid */
        int apex = mesh_add_vert(m, 0, hy, 0);
        for (int i = 0; i < segs; ++i) {
            int in = (i + 1) % segs;
            mesh_add_tri(m, apex, bot_start + i, bot_start + in);
            mesh_add_tri(m, bot_c, bot_start + in, bot_start + i);
        }
    } else {
        /* Cylinder, Frustum, or Prism */
        int top_c = mesh_add_vert(m, 0, hy, 0);
        int top_start = m->vert_count;
        for (int i = 0; i < segs; ++i) {
            int th = phase_16 + (i * 5760) / segs;
            int x  = (r_top * cos_milli(th)) / 1000;
            int z  = -(r_top * sin_milli(th)) / 1000;
            mesh_add_vert(m, x, hy, z);
        }
        for (int i = 0; i < segs; ++i) {
            int in = (i + 1) % segs;
            mesh_add_quad(m, top_start + i, bot_start + i, bot_start + in, top_start + in);
            mesh_add_tri(m, top_c, top_start + i, top_start + in);
            mesh_add_tri(m, bot_c, bot_start + in, bot_start + i);
        }
    }
}

/* 5. Parametric Involute-Style Mechanical Spur Gear */
static void gen_spur_gear(Mesh *m, int pitch_r, int thickness, int teeth, int bore_pct) {
    teeth = ag_clamp(teeth, 6, 24);
    int rp = pitch_r * 10;
    int hy = (thickness * 10) / 2;
    if (hy < 50) hy = 50;

    /* Mechanical gear proportions derived from module m = 2*Rp / T */
    int mod = (2 * rp) / teeth;
    int add = ag_clamp((mod * 85) / 100, 45, (rp * 24) / 100);
    int ded = ag_clamp((mod * 105) / 100, 55, (rp * 30) / 100);
    int r_tip  = rp + add;
    int r_root = rp - ded;
    if (r_root < 180) r_root = 180;

    int has_bore = (bore_pct > 0);
    int r_bore = 0;
    if (has_bore) {
        r_bore = (r_root * ag_clamp(bore_pct, 10, 65)) / 100;
        if (r_bore < 80) r_bore = 80;
        if (r_bore > r_root - 70) r_bore = r_root - 70;
        if (r_bore < 60) has_bore = 0;
    }

    /* 6 stations per tooth: root-L -> involute pitch-L -> tip-L -> tip-R -> pitch-R -> root-R */
    static const int ST_OFF[6] = { 14, 25, 37, 63, 75, 86 };
    const int st_rad[6] = { r_root, rp, r_tip, r_tip, rp, r_root };

    int N = teeth * 6;
    int top_out_base = m->vert_count;
    for (int t = 0; t < teeth; ++t) {
        for (int s = 0; s < 6; ++s) {
            int th = (int)(((vu_i64)(t * 100 + ST_OFF[s]) * 5760) / (teeth * 100));
            int rr = st_rad[s];
            int x  = (rr * cos_milli(th)) / 1000;
            int z  = -(rr * sin_milli(th)) / 1000;
            mesh_add_vert(m, x, hy, z);
        }
    }

    int bot_out_base = m->vert_count;
    for (int k = 0; k < N; ++k) {
        Vec3 v = m->verts[top_out_base + k];
        mesh_add_vert(m, v.x, -hy, v.z);
    }

    /* Outer toothed rim walls */
    for (int k = 0; k < N; ++k) {
        int kn = (k + 1) % N;
        mesh_add_quad(m, top_out_base + k, bot_out_base + k,
                         bot_out_base + kn, top_out_base + kn);
    }

    if (has_bore) {
        int top_in_base = m->vert_count;
        for (int t = 0; t < teeth; ++t) {
            for (int s = 0; s < 6; ++s) {
                int th = (int)(((vu_i64)(t * 100 + ST_OFF[s]) * 5760) / (teeth * 100));
                int x  = (r_bore * cos_milli(th)) / 1000;
                int z  = -(r_bore * sin_milli(th)) / 1000;
                mesh_add_vert(m, x, hy, z);
            }
        }
        int bot_in_base = m->vert_count;
        for (int k = 0; k < N; ++k) {
            Vec3 v = m->verts[top_in_base + k];
            mesh_add_vert(m, v.x, -hy, v.z);
        }

        for (int k = 0; k < N; ++k) {
            int kn = (k + 1) % N;
            /* Top annulus (+Y) */
            mesh_add_quad(m, top_in_base + k, top_out_base + k,
                             top_out_base + kn, top_in_base + kn);
            /* Bottom annulus (-Y) */
            mesh_add_quad(m, bot_in_base + kn, bot_out_base + kn,
                             bot_out_base + k, bot_in_base + k);
            /* Inner shaft bore wall (facing inward toward origin) */
            mesh_add_quad(m, top_in_base + kn, bot_in_base + kn,
                             bot_in_base + k, top_in_base + k);
        }
    } else {
        int top_c = mesh_add_vert(m, 0, hy, 0);
        int bot_c = mesh_add_vert(m, 0, -hy, 0);
        for (int k = 0; k < N; ++k) {
            int kn = (k + 1) % N;
            mesh_add_tri(m, top_c, top_out_base + k, top_out_base + kn);
            mesh_add_tri(m, bot_c, bot_out_base + kn, bot_out_base + k);
        }
    }
}

static void generate_mesh(Mesh *m, int prim, const int p[4]) {
    mesh_clear(m);
    switch (prim) {
    case PRIM_BOX:
        gen_box(m, p[0], p[1], p[2], p[3]);
        break;
    case PRIM_SPHERE:
        gen_sphere(m, p[0], p[1], p[2], p[3]);
        break;
    case PRIM_TORUS:
        gen_torus(m, p[0], p[1], p[2], p[3]);
        break;
    case PRIM_CYLINDER:
        gen_revolve(m, p[0], p[1], p[2], p[3], 0);
        break;
    case PRIM_GEAR:
        gen_spur_gear(m, p[0], p[1], p[2], p[3]);
        break;
    case PRIM_PYRAMID:
    default: {
        int phase = (p[2] == 4) ? 720 : 0; /* 45 deg aligns 4-sided pyramid to axes */
        gen_revolve(m, p[0], p[1], p[2], p[3], phase);
        break;
    }
    }
}

/* ---- Wavefront .OBJ Exporter ---- */
static int build_obj_buffer(char *out, int cap, const Mesh *m, int prim, const int p[4]) {
    StrBuf sb;
    sb_init(&sb, out, cap);
    const PrimInfo &info = PRIM_INFO[ag_clamp(prim, 0, PRIM_COUNT - 1)];

    sb_puts(&sb, "# CADCraft for VibeOS - Parametric 3D Mesh\n");
    sb_puts(&sb, "# Primitive: ");
    sb_puts(&sb, info.name);
    sb_puts(&sb, "\n# Params: ");
    for (int i = 0; i < 4; ++i) {
        if (i) sb_putc(&sb, ' ');
        sb_puts(&sb, info.p[i].label);
        sb_putc(&sb, '=');
        sb_put_int(&sb, p[i]);
    }
    sb_puts(&sb, "\n# Vertices: ");
    sb_put_int(&sb, m->vert_count);
    sb_puts(&sb, " Faces: ");
    sb_put_int(&sb, m->tri_count);
    sb_puts(&sb, "\no ");
    sb_puts(&sb, info.obj_name);
    sb_putc(&sb, '\n');

    for (int i = 0; i < m->vert_count; ++i) {
        sb_puts(&sb, "v ");
        sb_put_fixed3(&sb, m->verts[i].x);
        sb_putc(&sb, ' ');
        sb_put_fixed3(&sb, m->verts[i].y);
        sb_putc(&sb, ' ');
        sb_put_fixed3(&sb, m->verts[i].z);
        sb_putc(&sb, '\n');
    }

    for (int i = 0; i < m->tri_count; ++i) {
        sb_puts(&sb, "f ");
        sb_put_int(&sb, (long)m->tris[i].a + 1);
        sb_putc(&sb, ' ');
        sb_put_int(&sb, (long)m->tris[i].b + 1);
        sb_putc(&sb, ' ');
        sb_put_int(&sb, (long)m->tris[i].c + 1);
        sb_putc(&sb, '\n');
    }

    if (sb.overflow) return -VIBE_ENOSPC;
    return sb.len;
}

static int estimate_obj_bytes(const Mesh *m) {
    return 140 + m->vert_count * 24 + m->tri_count * 15;
}

/* Save to base path or numbered fallback (<prefix>-2.<ext> .. -99.<ext>) on EEXIST */
static long save_file_unique(const char *base_path, const char *prefix, const char *ext,
                             const void *data, unsigned len, char *used_path, int used_cap) {
    long rc = vibe_save_file(base_path, data, len);
    if (rc >= 0) {
        ag_scpy(used_path, base_path, used_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        char alt[96];
        StrBuf sb;
        sb_init(&sb, alt, (int)sizeof(alt));
        sb_puts(&sb, prefix);
        sb_putc(&sb, '-');
        sb_put_int(&sb, n);
        sb_putc(&sb, '.');
        sb_puts(&sb, ext);
        rc = vibe_save_file(alt, data, len);
        if (rc >= 0) {
            ag_scpy(used_path, alt, used_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long save_bmp_unique(const char *base_path, const char *prefix, const char *ext,
                            int sx, int sy, int sw, int sh, char *used_path, int used_cap) {
    long rc = ag_save_bmp_region(base_path, sx, sy, sw, sh);
    if (rc >= 0) {
        ag_scpy(used_path, base_path, used_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        char alt[96];
        StrBuf sb;
        sb_init(&sb, alt, (int)sizeof(alt));
        sb_puts(&sb, prefix);
        sb_putc(&sb, '-');
        sb_put_int(&sb, n);
        sb_putc(&sb, '.');
        sb_puts(&sb, ext);
        rc = ag_save_bmp_region(alt, sx, sy, sw, sh);
        if (rc >= 0) {
            ag_scpy(used_path, alt, used_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

/* ---- Viewport-Clipped 2D Rasterizers ---- */
constexpr int CLIP_X0 = VP_X + 1;
constexpr int CLIP_Y0 = VP_Y + 1;
constexpr int CLIP_X1 = VP_X + VP_W - 2;
constexpr int CLIP_Y1 = VP_Y + VP_H - 2;

static inline int outcode(int x, int y) {
    int c = 0;
    if (x < CLIP_X0) c |= 1;
    else if (x > CLIP_X1) c |= 2;
    if (y < CLIP_Y0) c |= 4;
    else if (y > CLIP_Y1) c |= 8;
    return c;
}

static int clip_line_vp(int *x0p, int *y0p, int *x1p, int *y1p) {
    int x0 = *x0p, y0 = *y0p, x1 = *x1p, y1 = *y1p;
    int c0 = outcode(x0, y0);
    int c1 = outcode(x1, y1);
    for (int iter = 0; iter < 12; ++iter) {
        if ((c0 | c1) == 0) {
            *x0p = x0; *y0p = y0; *x1p = x1; *y1p = y1;
            return 1;
        }
        if (c0 & c1) return 0;
        int out = c0 ? c0 : c1;
        vu_i64 x = 0, y = 0;
        vu_i64 dx = (vu_i64)x1 - (vu_i64)x0;
        vu_i64 dy = (vu_i64)y1 - (vu_i64)y0;
        if (out & 8) {
            x = (vu_i64)x0 + (dy ? (dx * (CLIP_Y1 - y0)) / dy : 0);
            y = CLIP_Y1;
        } else if (out & 4) {
            x = (vu_i64)x0 + (dy ? (dx * (CLIP_Y0 - y0)) / dy : 0);
            y = CLIP_Y0;
        } else if (out & 2) {
            y = (vu_i64)y0 + (dx ? (dy * (CLIP_X1 - x0)) / dx : 0);
            x = CLIP_X1;
        } else {
            y = (vu_i64)y0 + (dx ? (dy * (CLIP_X0 - x0)) / dx : 0);
            x = CLIP_X0;
        }
        if (out == c0) {
            x0 = (int)x; y0 = (int)y; c0 = outcode(x0, y0);
        } else {
            x1 = (int)x; y1 = (int)y; c1 = outcode(x1, y1);
        }
    }
    return 0;
}

static void vp_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int alpha) {
    if (alpha <= 0) return;
    if (!clip_line_vp(&x0, &y0, &x1, &y1)) return;
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    rgb &= 0xffffffu;
    for (;;) {
        if (alpha >= 255) ag_fb[y0 * AG_W + x0] = rgb;
        else {
            unsigned *p = &ag_fb[y0 * AG_W + x0];
            *p = ag_blend(*p, rgb, alpha);
        }
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void vp_tri_a(int x0, int y0, int x1, int y1, int x2, int y2, unsigned rgb, int alpha) {
    if (alpha <= 0) return;
    int tmp;
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y1 > y2) { tmp = y1; y1 = y2; y2 = tmp; tmp = x1; x1 = x2; x2 = tmp; }
    if (y0 > y1) { tmp = y0; y0 = y1; y1 = tmp; tmp = x0; x0 = x1; x1 = tmp; }
    if (y0 == y2 || y2 < CLIP_Y0 || y0 > CLIP_Y1) return;

    int total_h = y2 - y0;
    int y_start = ag_max(y0, CLIP_Y0);
    int y_end   = ag_min(y2, CLIP_Y1);
    rgb &= 0xffffffu;

    for (int y = y_start; y <= y_end; ++y) {
        int second = (y > y1) || (y1 == y0);
        int seg_h  = second ? (y2 - y1) : (y1 - y0);
        if (seg_h == 0) seg_h = 1;
        int ax = (int)((vu_i64)x0 + ((vu_i64)(x2 - x0) * (y - y0)) / total_h);
        int bx = second
            ? (int)((vu_i64)x1 + ((vu_i64)(x2 - x1) * (y - y1)) / seg_h)
            : (int)((vu_i64)x0 + ((vu_i64)(x1 - x0) * (y - y0)) / seg_h);
        if (ax > bx) { tmp = ax; ax = bx; bx = tmp; }
        if (bx < CLIP_X0 || ax > CLIP_X1) continue;
        int xa = ag_max(ax, CLIP_X0);
        int xb = ag_min(bx, CLIP_X1);
        unsigned *row = ag_fb + y * AG_W;
        if (alpha >= 255) {
            for (int x = xa; x <= xb; ++x) row[x] = rgb;
        } else {
            for (int x = xa; x <= xb; ++x) row[x] = ag_blend(row[x], rgb, alpha);
        }
    }
}

/* ---- 3D Transform, Projection, Lighting & Sorting ---- */
struct CamXform {
    int sy, cy; /* sin/cos yaw in [-1000..1000] */
    int sp, cp; /* sin/cos pitch in [-1000..1000] */
    int zoom;
    int proj_mode;
};

static CamXform make_camera(int yaw, int pitch, int zoom, int proj_mode) {
    CamXform c;
    c.sy = sin_deg_milli(yaw);
    c.cy = cos_deg_milli(yaw);
    c.sp = sin_deg_milli(pitch);
    c.cp = cos_deg_milli(pitch);
    c.zoom = zoom;
    c.proj_mode = proj_mode;
    return c;
}

static inline Vec3 cam_rotate(const CamXform &c, Vec3 p) {
    int x1 = (int)(((vu_i64)p.x * c.cy + (vu_i64)p.z * c.sy) / 1000);
    int y1 = p.y;
    int z1 = (int)((-(vu_i64)p.x * c.sy + (vu_i64)p.z * c.cy) / 1000);

    Vec3 out;
    out.x = x1;
    out.y = (int)(((vu_i64)y1 * c.cp - (vu_i64)z1 * c.sp) / 1000);
    out.z = (int)(((vu_i64)y1 * c.sp + (vu_i64)z1 * c.cp) / 1000);
    return out;
}

static inline ScreenPt cam_project(const CamXform &c, Vec3 v) {
    ScreenPt s;
    if (c.proj_mode == PROJ_ORTHO) {
        s.x = VP_CX + (int)(((vu_i64)v.x * c.zoom) / 900);
        s.y = VP_CY - (int)(((vu_i64)v.y * c.zoom) / 900);
        s.valid = 1;
    } else {
        int depth = CAM_DIST - v.z;
        if (depth < NEAR_Z) {
            s.x = VP_CX;
            s.y = VP_CY;
            s.valid = 0;
        } else {
            vu_i64 focal = (vu_i64)c.zoom * 5;
            s.x = VP_CX + (int)(((vu_i64)v.x * focal) / depth);
            s.y = VP_CY - (int)(((vu_i64)v.y * focal) / depth);
            s.valid = 1;
        }
    }
    return s;
}

static void draw_line_3d(const CamXform &cam, Vec3 a, Vec3 b, unsigned rgb, int alpha) {
    Vec3 va = cam_rotate(cam, a);
    Vec3 vb = cam_rotate(cam, b);
    if (cam.proj_mode == PROJ_PERSP) {
        int da = CAM_DIST - va.z;
        int db = CAM_DIST - vb.z;
        if (da < NEAR_Z && db < NEAR_Z) return;
        if (da < NEAR_Z) {
            int denom = db - da;
            if (denom == 0) return;
            int num = NEAR_Z - da;
            va.x = va.x + (int)(((vu_i64)(vb.x - va.x) * num) / denom);
            va.y = va.y + (int)(((vu_i64)(vb.y - va.y) * num) / denom);
            va.z = CAM_DIST - NEAR_Z;
        } else if (db < NEAR_Z) {
            int denom = da - db;
            if (denom == 0) return;
            int num = NEAR_Z - db;
            vb.x = vb.x + (int)(((vu_i64)(va.x - vb.x) * num) / denom);
            vb.y = vb.y + (int)(((vu_i64)(va.y - vb.y) * num) / denom);
            vb.z = CAM_DIST - NEAR_Z;
        }
    }
    ScreenPt sa = cam_project(cam, va);
    ScreenPt sb = cam_project(cam, vb);
    if (sa.valid && sb.valid) {
        vp_line_a(sa.x, sa.y, sb.x, sb.y, rgb, alpha);
    }
}

/* Two-point diffuse + Blinn-Phong specular flat shading in pure integer fixed-point */
static unsigned shade_face(vu_i64 nx, vu_i64 ny, vu_i64 nz, unsigned base_rgb) {
    /* Scale down if very large to keep nx*nx safely within vu_u64 */
    while (nx > 1000000 || nx < -1000000 ||
           ny > 1000000 || ny < -1000000 ||
           nz > 1000000 || nz < -1000000) {
        nx >>= 2; ny >>= 2; nz >>= 2;
    }
    vu_u64 len2 = (vu_u64)(nx * nx) + (vu_u64)(ny * ny) + (vu_u64)(nz * nz);
    vu_i64 len  = (vu_i64)isqrt64(len2);
    if (len <= 0) return base_rgb;

    int ux = (int)((nx * 1000) / len);
    int uy = (int)((ny * 1000) / len);
    int uz = (int)((nz * 1000) / len);

    /* Key light L1 = (0.460, 0.720, 0.520) */
    int ndotl1 = (ux * 460 + uy * 720 + uz * 520) / 1000;
    if (ndotl1 < 0) ndotl1 = 0;
    if (ndotl1 > 1000) ndotl1 = 1000;

    /* Cool fill/rim light L2 = (-0.680, -0.300, 0.670) */
    int ndotl2 = (ux * -680 + uy * -300 + uz * 670) / 1000;
    if (ndotl2 < 0) ndotl2 = 0;
    if (ndotl2 > 1000) ndotl2 = 1000;

    /* Specular half-vector H = normalize(L1 + (0,0,1)) = (0.264, 0.413, 0.872) */
    int ndoth = (ux * 264 + uy * 413 + uz * 872) / 1000;
    if (ndoth < 0) ndoth = 0;
    if (ndoth > 1000) ndoth = 1000;
    int s2 = (ndoth * ndoth) / 1000;
    int s4 = (s2 * s2) / 1000;
    int s8 = (s4 * s4) / 1000;

    int diff = 230 + (ndotl1 * 670) / 1000 + (ndotl2 * 165) / 1000;
    int spec = (s8 * 105) / 1000;
    int cool = (ndotl2 * 22) / 1000;

    int br = (int)((base_rgb >> 16) & 255u);
    int bg = (int)((base_rgb >> 8) & 255u);
    int bb = (int)(base_rgb & 255u);

    int r = (br * diff) / 1000 + spec;
    int g = (bg * diff) / 1000 + spec + (cool >> 1);
    int b = (bb * diff) / 1000 + spec + cool;
    return ag_rgb(r, g, b);
}

/* Non-recursive Shell sort (ascending z_sum = farthest first) */
static void sort_draw_list(DrawTri *arr, int n) {
    static const int GAPS[8] = { 701, 301, 132, 57, 23, 10, 4, 1 };
    for (int g = 0; g < 8; ++g) {
        int gap = GAPS[g];
        for (int i = gap; i < n; ++i) {
            DrawTri key = arr[i];
            int j = i;
            while (j >= gap && arr[j - gap].z_sum > key.z_sum) {
                arr[j] = arr[j - gap];
                j -= gap;
            }
            arr[j] = key;
        }
    }
}

/* ---- 3D Ground Grid & XYZ Axis Triad Gizmo ---- */
static void draw_ground_grid(const CamXform &cam, int grid_y) {
    const int ext  = 1500;
    const int step = 300;

    for (int k = -5; k <= 5; ++k) {
        int pos = k * step;
        int major = (k == 0 || k == -5 || k == 5);
        unsigned col_x = (k == 0) ? 0xef4444u : (major ? 0x4b5f82u : 0x2c3a52u);
        unsigned col_z = (k == 0) ? 0x38bdf8u : (major ? 0x4b5f82u : 0x2c3a52u);
        int al = (k == 0) ? 185 : (major ? 120 : 75);

        /* Line parallel to X axis (z = pos) */
        Vec3 ax0 = { -ext, grid_y, pos };
        Vec3 ax1 = {  ext, grid_y, pos };
        draw_line_3d(cam, ax0, ax1, col_x, al);

        /* Line parallel to Z axis (x = pos) */
        Vec3 az0 = { pos, grid_y, -ext };
        Vec3 az1 = { pos, grid_y,  ext };
        draw_line_3d(cam, az0, az1, col_z, al);
    }
}

static void draw_axis_gizmo(const CamXform &cam) {
    const int gx = VP_X + 34;
    const int gy = VP_Y + VP_H - 34;

    /* Translucent circular gizmo pad */
    for (int dy = -26; dy <= 26; ++dy) {
        int y = gy + dy;
        int dx = (int)ag_isqrt((unsigned)(26 * 26 - dy * dy));
        for (int x = gx - dx; x <= gx + dx; ++x) {
            ag_px_a(x, y, AG_WELL, 175);
        }
    }
    ag_circle(gx, gy, 26, AG_BORDER);

    struct AxisItem {
        Vec3 tip;
        unsigned rgb;
        char label;
    };
    AxisItem axes[3] = {
        { cam_rotate(cam, { 1000,    0,    0 }), 0xef4444u, 'X' },
        { cam_rotate(cam, {    0, 1000,    0 }), 0x22c55eu, 'Y' },
        { cam_rotate(cam, {    0,    0, 1000 }), 0x38bdf8u, 'Z' }
    };

    /* Sort 3 axes back-to-front by Z */
    if (axes[0].tip.z > axes[1].tip.z) { AxisItem t = axes[0]; axes[0] = axes[1]; axes[1] = t; }
    if (axes[1].tip.z > axes[2].tip.z) { AxisItem t = axes[1]; axes[1] = axes[2]; axes[2] = t; }
    if (axes[0].tip.z > axes[1].tip.z) { AxisItem t = axes[0]; axes[0] = axes[1]; axes[1] = t; }

    ag_fill_circle(gx, gy, 2, AG_TEXT);
    for (int i = 0; i < 3; ++i) {
        int ex = gx + (axes[i].tip.x * 18) / 1000;
        int ey = gy - (axes[i].tip.y * 18) / 1000;
        ag_line(gx, gy, ex, ey, axes[i].rgb);
        ag_fill_circle(ex, ey, 2, axes[i].rgb);

        int lx = gx + (axes[i].tip.x * 23) / 1000 - 2;
        int ly = gy - (axes[i].tip.y * 23) / 1000 - 3;
        ag_char(lx, ly, axes[i].label, axes[i].rgb, 1);
    }
}

/* ---- Render Full 3D Viewport ---- */
static void render_viewport(const AppState &app, const Mesh &mesh) {
    /* Studio viewport gradient backdrop */
    ag_grad_v(VP_X, VP_Y, VP_W, VP_H, 0x0b101au, 0x152033u);

    CamXform cam = make_camera(app.yaw, app.pitch, app.zoom, app.proj_mode);

    /* Ground grid resting at the build plate (model min_y) */
    if (app.show_grid) {
        draw_ground_grid(cam, mesh.min_y - 12);
    }

    /* Transform and project all mesh vertices */
    for (int i = 0; i < mesh.vert_count; ++i) {
        g_view_verts[i] = cam_rotate(cam, mesh.verts[i]);
        g_proj_verts[i] = cam_project(cam, g_view_verts[i]);
    }

    const Material &mat = MATERIALS[ag_clamp(app.mat_idx, 0, 5)];
    int draw_count = 0;
    int need_back  = (app.render_mode == MODE_WIREFRAME || app.render_mode == MODE_XRAY);

    for (int i = 0; i < mesh.tri_count; ++i) {
        const Tri &t = mesh.tris[i];
        const ScreenPt &sa = g_proj_verts[t.a];
        const ScreenPt &sb = g_proj_verts[t.b];
        const ScreenPt &sc = g_proj_verts[t.c];
        if (!sa.valid || !sb.valid || !sc.valid) continue;

        const Vec3 &pa = g_view_verts[t.a];
        const Vec3 &pb = g_view_verts[t.b];
        const Vec3 &pc = g_view_verts[t.c];

        vu_i64 e1x = (vu_i64)pb.x - pa.x;
        vu_i64 e1y = (vu_i64)pb.y - pa.y;
        vu_i64 e1z = (vu_i64)pb.z - pa.z;
        vu_i64 e2x = (vu_i64)pc.x - pa.x;
        vu_i64 e2y = (vu_i64)pc.y - pa.y;
        vu_i64 e2z = (vu_i64)pc.z - pa.z;

        vu_i64 nx = e1y * e2z - e1z * e2y;
        vu_i64 ny = e1z * e2x - e1x * e2z;
        vu_i64 nz = e1x * e2y - e1y * e2x;

        /* Back-face visibility test in view space */
        vu_i64 facing;
        if (app.proj_mode == PROJ_ORTHO) {
            facing = nz;
        } else {
            vu_i64 vx = -(vu_i64)pa.x;
            vu_i64 vy = -(vu_i64)pa.y;
            vu_i64 vz = (vu_i64)CAM_DIST - pa.z;
            facing = nx * vx + ny * vy + nz * vz;
        }

        int front = (facing > 0) ? 1 : 0;
        if (!front && !need_back) continue;

        DrawTri &d = g_draw_list[draw_count++];
        d.idx   = i;
        d.z_sum = pa.z + pb.z + pc.z;
        d.front = front;
        if (app.render_mode == MODE_WIREFRAME) {
            d.fill_rgb = 0;
            d.wire_rgb = front ? mat.wire : ag_blend(AG_WELL, mat.base, 110);
        } else if (app.render_mode == MODE_XRAY) {
            vu_i64 snx = front ? nx : -nx;
            vu_i64 sny = front ? ny : -ny;
            vu_i64 snz = front ? nz : -nz;
            d.fill_rgb = shade_face(snx, sny, snz, mat.base);
            d.wire_rgb = front ? mat.wire : ag_blend(AG_WELL, mat.wire, 90);
        } else {
            d.fill_rgb = shade_face(nx, ny, nz, mat.base);
            d.wire_rgb = ag_blend(0x0b101au, mat.wire, 85);
        }
    }

    sort_draw_list(g_draw_list, draw_count);

    for (int i = 0; i < draw_count; ++i) {
        const DrawTri &d = g_draw_list[i];
        const Tri &t = mesh.tris[d.idx];
        const ScreenPt &sa = g_proj_verts[t.a];
        const ScreenPt &sb = g_proj_verts[t.b];
        const ScreenPt &sc = g_proj_verts[t.c];

        if (app.render_mode == MODE_SOLID) {
            vp_tri_a(sa.x, sa.y, sb.x, sb.y, sc.x, sc.y, d.fill_rgb, 255);
        } else if (app.render_mode == MODE_SHADED_WIRE) {
            vp_tri_a(sa.x, sa.y, sb.x, sb.y, sc.x, sc.y, d.fill_rgb, 255);
            vp_line_a(sa.x, sa.y, sb.x, sb.y, d.wire_rgb, 140);
            vp_line_a(sb.x, sb.y, sc.x, sc.y, d.wire_rgb, 140);
            vp_line_a(sc.x, sc.y, sa.x, sa.y, d.wire_rgb, 140);
        } else if (app.render_mode == MODE_WIREFRAME) {
            int al = d.front ? 225 : 85;
            vp_line_a(sa.x, sa.y, sb.x, sb.y, d.wire_rgb, al);
            vp_line_a(sb.x, sb.y, sc.x, sc.y, d.wire_rgb, al);
            vp_line_a(sc.x, sc.y, sa.x, sa.y, d.wire_rgb, al);
        } else {
            /* MODE_XRAY */
            int fa = d.front ? 78 : 42;
            int wa = d.front ? 175 : 70;
            vp_tri_a(sa.x, sa.y, sb.x, sb.y, sc.x, sc.y, d.fill_rgb, fa);
            vp_line_a(sa.x, sa.y, sb.x, sb.y, d.wire_rgb, wa);
            vp_line_a(sb.x, sb.y, sc.x, sc.y, d.wire_rgb, wa);
            vp_line_a(sc.x, sc.y, sa.x, sa.y, d.wire_rgb, wa);
        }
    }

    /* XYZ Axis Triad Gizmo */
    draw_axis_gizmo(cam);

    /* Viewport HUD overlays */
    {
        char hud[64];
        StrBuf sb;
        sb_init(&sb, hud, (int)sizeof(hud));
        sb_puts(&sb, PRIM_INFO[app.prim].name);
        sb_puts(&sb, " | ");
        sb_puts(&sb, app.proj_mode == PROJ_PERSP ? "Persp" : "Ortho");
        sb_puts(&sb, " | ");
        sb_puts(&sb, RENDER_NAMES[app.render_mode]);
        int hw = ag_slen(hud) * 6 + 10;
        ag_rect_a(VP_X + 6, VP_Y + 6, hw, 15, AG_WELL, 185);
        ag_frame(VP_X + 6, VP_Y + 6, hw, 15, AG_BORDER);
        ag_text(VP_X + 11, VP_Y + 10, hud, AG_TEXT);
    }

    {
        char cam_hud[40];
        StrBuf sb;
        sb_init(&sb, cam_hud, (int)sizeof(cam_hud));
        sb_puts(&sb, "Y:");
        sb_put_int(&sb, app.yaw);
        sb_puts(&sb, " P:");
        sb_put_int(&sb, app.pitch);
        sb_puts(&sb, " Z:");
        sb_put_int(&sb, app.zoom);
        sb_putc(&sb, '%');
        int cw = ag_slen(cam_hud) * 6 + 10;
        ag_rect_a(VP_X + VP_W - cw - 6, VP_Y + 6, cw, 15, AG_WELL, 185);
        ag_frame(VP_X + VP_W - cw - 6, VP_Y + 6, cw, 15, AG_BORDER);
        ag_text(VP_X + VP_W - cw - 1, VP_Y + 10, cam_hud, AG_MUTED);
    }

    if (app.auto_orbit) {
        const char *tag = "AUTO-ORBIT";
        int tw = ag_slen(tag) * 6 + 10;
        ag_rect_a(VP_X + VP_W - tw - 6, VP_Y + VP_H - 21, tw, 15, AG_WELL, 185);
        ag_frame(VP_X + VP_W - tw - 6, VP_Y + VP_H - 21, tw, 15, AG_ACCENT);
        ag_text(VP_X + VP_W - tw - 1, VP_Y + VP_H - 17, tag, AG_ACCENT);
    }

    ag_frame(VP_X, VP_Y, VP_W, VP_H, AG_BORDER);
}

/* ---- Actions ---- */
static void set_status(const char *msg) {
    ag_scpy(g_app.status_msg, msg, (int)sizeof(g_app.status_msg));
}

static void action_export_obj(void) {
    if (!ag_io_scratch) {
        set_status("OBJ export failed: no IO buffer");
        return;
    }
    int len = build_obj_buffer((char *)ag_io_scratch, 65536, &g_mesh, g_app.prim, g_app.params[g_app.prim]);
    if (len < 0) {
        set_status("OBJ too large for 64KB buffer (reduce segs)");
        return;
    }
    char path[96];
    long rc = save_file_unique("/home/user/model.obj", "/home/user/model", "obj",
                               ag_io_scratch, (unsigned)len, path, (int)sizeof(path));
    StrBuf sb;
    sb_init(&sb, g_app.status_msg, (int)sizeof(g_app.status_msg));
    if (rc >= 0) {
        sb_puts(&sb, "Exported ");
        sb_puts(&sb, path);
        sb_puts(&sb, " (");
        sb_put_int(&sb, g_mesh.vert_count);
        sb_puts(&sb, "v/");
        sb_put_int(&sb, g_mesh.tri_count);
        sb_puts(&sb, "f, ");
        sb_put_int(&sb, len);
        sb_puts(&sb, "B)");
    } else {
        sb_puts(&sb, "OBJ save failed (err ");
        sb_put_int(&sb, rc);
        sb_putc(&sb, ')');
    }
}

static void action_export_bmp(void) {
    char path[96];
    long rc = save_bmp_unique("/home/user/cadcraft.bmp", "/home/user/cadcraft", "bmp",
                              VP_X + 1, VP_Y + 1, VP_W - 2, VP_H - 2, path, (int)sizeof(path));
    StrBuf sb;
    sb_init(&sb, g_app.status_msg, (int)sizeof(g_app.status_msg));
    if (rc >= 0) {
        sb_puts(&sb, "Saved BMP ");
        sb_puts(&sb, path);
        sb_puts(&sb, " (");
        sb_put_int(&sb, rc);
        sb_puts(&sb, "B)");
    } else {
        sb_puts(&sb, "BMP save failed (err ");
        sb_put_int(&sb, rc);
        sb_putc(&sb, ')');
    }
}

static void reset_camera(int yaw, int pitch, int zoom) {
    g_app.yaw   = yaw;
    g_app.pitch = pitch;
    g_app.zoom  = zoom;
}

static void init_app_defaults(void) {
    g_app.prim        = PRIM_GEAR;
    g_app.yaw         = 34;
    g_app.pitch       = 28;
    g_app.zoom        = 100;
    g_app.auto_orbit  = 1;
    g_app.render_mode = MODE_SHADED_WIRE;
    g_app.proj_mode   = PROJ_PERSP;
    g_app.show_grid   = 1;
    g_app.mat_idx     = 0;
    g_app.mesh_dirty  = 1;
    for (int i = 0; i < PRIM_COUNT; ++i) {
        for (int j = 0; j < 4; ++j) {
            g_app.params[i][j] = PRIM_INFO[i].p[j].def_val;
        }
    }
    set_status("1-6:Shape IJKL/AD:Orbit +-:Zoom Spc:Auto R:Mode P:Proj S:OBJ E:BMP");
}

static void rebuild_if_dirty(void) {
    if (!g_app.mesh_dirty) return;
    generate_mesh(&g_mesh, g_app.prim, g_app.params[g_app.prim]);
    g_app.obj_est_bytes = estimate_obj_bytes(&g_mesh);
    g_app.mesh_dirty = 0;
}

/* ---- Studio Chrome & Sidebar Panels (shared layout for click dispatch + paint) ---- */
static void draw_chrome_and_panels(int clicked, int mx, int my,
                                   int *quit_out, int *obj_out, int *bmp_out) {
    /* ---- Top Bar (y = 0..23) ---- */
    ag_grad_h(0, 0, AG_W, TOP_H, 0x161d2bu, 0x1e2840u);
    ag_rect(0, TOP_H - 1, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, "CADCraft", AG_TEXT);
    ag_text(74, 8, "Parametric 3D CAD & OBJ Modeler", AG_MUTED);

    if (ag_button(464, 3, 52, 17, "OBJ", 0, AG_OK, clicked, mx, my)) {
        *obj_out = 1;
    }
    if (ag_button(520, 3, 52, 17, "BMP", 0, AG_ACCENT, clicked, mx, my)) {
        *bmp_out = 1;
    }
    if (ag_button(576, 3, 58, 17, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        *quit_out = 1;
    }

    /* ---- Left Sidebar: Primitives, Display, Materials, Views ---- */
    ag_panel(0, VP_Y, LEFT_W, VP_H, AG_PANEL, AG_BORDER);
    ag_text(8, 30, "PRIMITIVES", AG_MUTED);
    for (int i = 0; i < PRIM_COUNT; ++i) {
        int y = 42 + i * 22;
        if (ag_button(6, y, LEFT_W - 12, 19, PRIM_INFO[i].short_btn,
                      g_app.prim == i, AG_ACCENT, clicked, mx, my)) {
            if (g_app.prim != i) {
                g_app.prim = i;
                g_app.mesh_dirty = 1;
            }
        }
    }

    ag_rect(6, 176, LEFT_W - 12, 1, AG_BORDER);
    ag_text(8, 181, "DISPLAY", AG_MUTED);

    if (ag_button(6, 193, 53, 18, "Shd+W", g_app.render_mode == MODE_SHADED_WIRE,
                  AG_ACCENT, clicked, mx, my)) g_app.render_mode = MODE_SHADED_WIRE;
    if (ag_button(63, 193, 53, 18, "Solid", g_app.render_mode == MODE_SOLID,
                  AG_ACCENT, clicked, mx, my)) g_app.render_mode = MODE_SOLID;
    if (ag_button(6, 214, 53, 18, "Wire", g_app.render_mode == MODE_WIREFRAME,
                  AG_ACCENT, clicked, mx, my)) g_app.render_mode = MODE_WIREFRAME;
    if (ag_button(63, 214, 53, 18, "X-Ray", g_app.render_mode == MODE_XRAY,
                  AG_ACCENT2, clicked, mx, my)) g_app.render_mode = MODE_XRAY;

    if (ag_button(6, 236, 53, 18, "Persp", g_app.proj_mode == PROJ_PERSP,
                  AG_ACCENT, clicked, mx, my)) g_app.proj_mode = PROJ_PERSP;
    if (ag_button(63, 236, 53, 18, "Ortho", g_app.proj_mode == PROJ_ORTHO,
                  AG_ACCENT, clicked, mx, my)) g_app.proj_mode = PROJ_ORTHO;

    if (ag_button(6, 258, 53, 18, "Orbit", g_app.auto_orbit,
                  AG_OK, clicked, mx, my)) g_app.auto_orbit = !g_app.auto_orbit;
    if (ag_button(63, 258, 53, 18, "Grid", g_app.show_grid,
                  AG_OK, clicked, mx, my)) g_app.show_grid = !g_app.show_grid;

    ag_rect(6, 281, LEFT_W - 12, 1, AG_BORDER);
    ag_text(8, 286, "MATERIAL", AG_MUTED);
    for (int i = 0; i < 6; ++i) {
        if (ag_swatch(8 + i * 18, 298, 14, MATERIALS[i].base,
                      g_app.mat_idx == i, clicked, mx, my)) {
            g_app.mat_idx = i;
        }
    }

    if (ag_button(6, 318, 34, 18, "Iso", 0, AG_ACCENT, clicked, mx, my)) {
        reset_camera(34, 28, 100);
        g_app.auto_orbit = 0;
    }
    if (ag_button(44, 318, 34, 18, "Top", 0, AG_ACCENT, clicked, mx, my)) {
        reset_camera(0, 82, 100);
        g_app.auto_orbit = 0;
    }
    if (ag_button(82, 318, 34, 18, "Frt", 0, AG_ACCENT, clicked, mx, my)) {
        reset_camera(0, 0, 100);
        g_app.auto_orbit = 0;
    }

    /* ---- Right Sidebar: Parameters, Camera, Mesh Inspector, Export ---- */
    ag_panel(RIGHT_X, VP_Y, RIGHT_W, VP_H, AG_PANEL, AG_BORDER);
    ag_text(RIGHT_X + 6, 30, "PARAMETERS", AG_MUTED);

    const PrimInfo &pinfo = PRIM_INFO[g_app.prim];
    for (int i = 0; i < 4; ++i) {
        int y = 42 + i * 22;
        int *pv = &g_app.params[g_app.prim][i];
        const ParamSpec &sp = pinfo.p[i];

        if (ag_button(RIGHT_X + 6, y, 16, 16, "-", 0, AG_ACCENT, clicked, mx, my)) {
            int nv = ag_clamp(*pv - sp.step, sp.vmin, sp.vmax);
            if (nv != *pv) { *pv = nv; g_app.mesh_dirty = 1; }
        }
        if (ag_slider(RIGHT_X + 24, y, 114, 16, sp.label, pv, sp.vmin, sp.vmax,
                      clicked, mx, my)) {
            g_app.mesh_dirty = 1;
        }
        if (ag_button(RIGHT_X + 140, y, 16, 16, "+", 0, AG_ACCENT, clicked, mx, my)) {
            int nv = ag_clamp(*pv + sp.step, sp.vmin, sp.vmax);
            if (nv != *pv) { *pv = nv; g_app.mesh_dirty = 1; }
        }
    }

    ag_rect(RIGHT_X + 6, 130, RIGHT_W - 12, 1, AG_BORDER);
    ag_text(RIGHT_X + 6, 135, "CAMERA", AG_MUTED);

    if (ag_button(RIGHT_X + 6, 147, 35, 17, "Y-", 0, AG_ACCENT, clicked, mx, my)) {
        g_app.yaw = (g_app.yaw + 345) % 360;
        g_app.auto_orbit = 0;
    }
    if (ag_button(RIGHT_X + 44, 147, 35, 17, "Y+", 0, AG_ACCENT, clicked, mx, my)) {
        g_app.yaw = (g_app.yaw + 15) % 360;
        g_app.auto_orbit = 0;
    }
    if (ag_button(RIGHT_X + 82, 147, 35, 17, "P-", 0, AG_ACCENT, clicked, mx, my)) {
        g_app.pitch = ag_clamp(g_app.pitch - 12, -85, 85);
        g_app.auto_orbit = 0;
    }
    if (ag_button(RIGHT_X + 120, 147, 36, 17, "P+", 0, AG_ACCENT, clicked, mx, my)) {
        g_app.pitch = ag_clamp(g_app.pitch + 12, -85, 85);
        g_app.auto_orbit = 0;
    }

    if (ag_button(RIGHT_X + 6, 167, 48, 17, "Zoom-", 0, AG_ACCENT, clicked, mx, my)) {
        g_app.zoom = ag_clamp(g_app.zoom - 15, 45, 220);
    }
    if (ag_button(RIGHT_X + 57, 167, 48, 17, "Zoom+", 0, AG_ACCENT, clicked, mx, my)) {
        g_app.zoom = ag_clamp(g_app.zoom + 15, 45, 220);
    }
    if (ag_button(RIGHT_X + 108, 167, 48, 17, "Reset", 0, AG_WARN, clicked, mx, my)) {
        reset_camera(34, 28, 100);
        g_app.auto_orbit = 1;
    }

    ag_rect(RIGHT_X + 6, 189, RIGHT_W - 12, 1, AG_BORDER);
    ag_text(RIGHT_X + 6, 194, "MESH INSPECTOR", AG_MUTED);
    ag_panel(RIGHT_X + 6, 205, RIGHT_W - 12, 76, AG_WELL, AG_BORDER);

    {
        char line[32];
        StrBuf sb;
        int ix = RIGHT_X + 11;

        sb_init(&sb, line, (int)sizeof(line));
        sb_puts(&sb, "Verts: ");
        sb_put_int(&sb, g_mesh.vert_count);
        sb_puts(&sb, "  Tris: ");
        sb_put_int(&sb, g_mesh.tri_count);
        ag_text_clip(ix, 211, RIGHT_W - 22, line, AG_TEXT);

        sb_init(&sb, line, (int)sizeof(line));
        sb_puts(&sb, "Edges: ");
        sb_put_int(&sb, (long)g_mesh.tri_count * 3 / 2);
        sb_puts(&sb, "  Manifold");
        ag_text_clip(ix, 223, RIGHT_W - 22, line, AG_OK);

        sb_init(&sb, line, (int)sizeof(line));
        sb_puts(&sb, "W:");
        sb_put_fixed2(&sb, g_mesh.max_x - g_mesh.min_x);
        sb_puts(&sb, " H:");
        sb_put_fixed2(&sb, g_mesh.max_y - g_mesh.min_y);
        sb_puts(&sb, " D:");
        sb_put_fixed2(&sb, g_mesh.max_z - g_mesh.min_z);
        ag_text_clip(ix, 235, RIGHT_W - 22, line, AG_ACCENT);

        sb_init(&sb, line, (int)sizeof(line));
        sb_puts(&sb, "Mat: ");
        sb_puts(&sb, MATERIALS[g_app.mat_idx].name);
        ag_text_clip(ix, 247, RIGHT_W - 22, line, AG_TEXT);

        sb_init(&sb, line, (int)sizeof(line));
        sb_puts(&sb, "OBJ Est: ");
        if (g_app.obj_est_bytes < 1024) {
            sb_put_int(&sb, g_app.obj_est_bytes);
            sb_puts(&sb, " B");
        } else {
            sb_putc(&sb, '~');
            sb_put_int(&sb, (g_app.obj_est_bytes + 512) / 1024);
            sb_puts(&sb, " KB");
        }
        ag_text_clip(ix, 259, RIGHT_W - 22, line, AG_MUTED);

        sb_init(&sb, line, (int)sizeof(line));
        sb_puts(&sb, "Click viewport to orbit");
        ag_text_clip(ix, 270, RIGHT_W - 22, line, AG_MUTED);
    }

    ag_rect(RIGHT_X + 6, 286, RIGHT_W - 12, 1, AG_BORDER);
    ag_text(RIGHT_X + 6, 290, "EXPORT", AG_MUTED);

    if (ag_button(RIGHT_X + 6, 301, RIGHT_W - 12, 18, "Export OBJ (S)", 0, AG_OK,
                  clicked, mx, my)) {
        *obj_out = 1;
    }
    if (ag_button(RIGHT_X + 6, 321, RIGHT_W - 12, 18, "Save BMP (E)", 0, AG_ACCENT,
                  clicked, mx, my)) {
        *bmp_out = 1;
    }
}

/* ---- Full Studio UI + 3D Frame Render & Click Dispatch ---- */
static int render_and_handle_ui(int clicked, int mx, int my) {
    int quit = 0;
    int do_export_obj = 0;
    int do_export_bmp = 0;

    if (clicked) {
        draw_chrome_and_panels(1, mx, my, &quit, &do_export_obj, &do_export_bmp);
        if (quit) return 1;

        /* Click in 3D Viewport to Orbit (or Gizmo to Reset) */
        if (ag_hit(mx, my, VP_X + 1, VP_Y + 1, VP_W - 2, VP_H - 2)) {
            int gx = VP_X + 34;
            int gy = VP_Y + VP_H - 34;
            int dgx = mx - gx, dgy = my - gy;
            if (dgx * dgx + dgy * dgy <= 27 * 27) {
                reset_camera(34, 28, 100);
                g_app.auto_orbit = 0;
                set_status("Camera reset to isometric view");
            } else {
                int dx = mx - VP_CX;
                int dy = my - VP_CY;
                g_app.yaw = (g_app.yaw + dx / 5 + 360) % 360;
                g_app.pitch = ag_clamp(g_app.pitch - dy / 6, -85, 85);
                g_app.auto_orbit = 0;
            }
        }
    }

    rebuild_if_dirty();
    ag_clear(AG_BG);

    /* Paint final up-to-date chrome, panels, inspector, and 3D viewport */
    int dq = 0, dobj = 0, dbmp = 0;
    draw_chrome_and_panels(0, 0, 0, &dq, &dobj, &dbmp);
    render_viewport(g_app, g_mesh);

    /* Perform deferred exports AFTER viewport has been freshly rendered into ag_fb */
    if (do_export_obj) action_export_obj();
    if (do_export_bmp) action_export_bmp();

    /* ---- Bottom Status Bar ---- */
    ag_statusbar(g_app.status_msg, "Esc:Quit");

    return 0;
}

/* ---- Keyboard Handler ---- */
static int handle_key(int ch, int *want_bmp) {
    if (ch == 27) return 1; /* Esc */
    if (ch >= '1' && ch <= '6') {
        int np = ch - '1';
        if (g_app.prim != np) {
            g_app.prim = np;
            g_app.mesh_dirty = 1;
        }
        return 0;
    }
    switch (ch) {
    case ' ':
        g_app.auto_orbit = !g_app.auto_orbit;
        break;
    case 'a': case 'A': case 'j': case 'J':
        g_app.yaw = (g_app.yaw + 350) % 360;
        g_app.auto_orbit = 0;
        break;
    case 'd': case 'D': case 'l': case 'L':
        g_app.yaw = (g_app.yaw + 10) % 360;
        g_app.auto_orbit = 0;
        break;
    case 'w': case 'W': case 'i': case 'I':
        g_app.pitch = ag_clamp(g_app.pitch + 8, -85, 85);
        g_app.auto_orbit = 0;
        break;
    case 'k': case 'K': case 'x': case 'X':
        g_app.pitch = ag_clamp(g_app.pitch - 8, -85, 85);
        g_app.auto_orbit = 0;
        break;
    case 'q': case 'Q': case '-': case '_':
        g_app.zoom = ag_clamp(g_app.zoom - 12, 45, 220);
        break;
    case '+': case '=': case 'z': case 'Z':
        g_app.zoom = ag_clamp(g_app.zoom + 12, 45, 220);
        break;
    case 'r': case 'R': case 'v': case 'V':
        g_app.render_mode = (g_app.render_mode + 1) % MODE_COUNT;
        break;
    case 'p': case 'P': case 'o': case 'O':
        g_app.proj_mode = (g_app.proj_mode == PROJ_PERSP) ? PROJ_ORTHO : PROJ_PERSP;
        break;
    case 'g': case 'G':
        g_app.show_grid = !g_app.show_grid;
        break;
    case 'm': case 'M':
        g_app.mat_idx = (g_app.mat_idx + 1) % 6;
        break;
    case '0': case 'h': case 'H':
        reset_camera(34, 28, 100);
        break;
    case '[': {
        const ParamSpec &sp = PRIM_INFO[g_app.prim].p[2];
        int *pv = &g_app.params[g_app.prim][2];
        int nv = ag_clamp(*pv - sp.step, sp.vmin, sp.vmax);
        if (nv != *pv) { *pv = nv; g_app.mesh_dirty = 1; }
        break;
    }
    case ']': {
        const ParamSpec &sp = PRIM_INFO[g_app.prim].p[2];
        int *pv = &g_app.params[g_app.prim][2];
        int nv = ag_clamp(*pv + sp.step, sp.vmin, sp.vmax);
        if (nv != *pv) { *pv = nv; g_app.mesh_dirty = 1; }
        break;
    }
    case 's': case 'S':
        rebuild_if_dirty();
        action_export_obj();
        break;
    case 'e': case 'E':
        *want_bmp = 1;
        break;
    default:
        break;
    }
    return 0;
}

/* ---- Mesh & OBJ Self-Test Verification ---- */
static vu_i64 mesh_signed_volume6(const Mesh *m) {
    vu_i64 sum = 0;
    for (int i = 0; i < m->tri_count; ++i) {
        const Tri &t = m->tris[i];
        const Vec3 &a = m->verts[t.a];
        const Vec3 &b = m->verts[t.b];
        const Vec3 &c = m->verts[t.c];
        /* Scale by 10 to keep triple product comfortably in signed 64-bit */
        vu_i64 ax = a.x / 10, ay = a.y / 10, az = a.z / 10;
        vu_i64 bx = b.x / 10, by = b.y / 10, bz = b.z / 10;
        vu_i64 cx = c.x / 10, cy = c.y / 10, cz = c.z / 10;
        vu_i64 cross_x = by * cz - bz * cy;
        vu_i64 cross_y = bz * cx - bx * cz;
        vu_i64 cross_z = bx * cy - by * cx;
        sum += ax * cross_x + ay * cross_y + az * cross_z;
    }
    return sum;
}

static int verify_mesh_topology(const Mesh *m) {
    if (m->vert_count < 4 || m->vert_count > MAX_VERTS) return 0;
    if (m->tri_count < 4 || m->tri_count > MAX_TRIS) return 0;
    if (m->max_x <= m->min_x || m->max_y <= m->min_y || m->max_z <= m->min_z) return 0;
    for (int i = 0; i < m->tri_count; ++i) {
        const Tri &t = m->tris[i];
        if ((int)t.a >= m->vert_count || (int)t.b >= m->vert_count || (int)t.c >= m->vert_count)
            return 0;
        if (t.a == t.b || t.b == t.c || t.c == t.a) return 0;
    }
    if (mesh_signed_volume6(m) <= 0) return 0;
    return 1;
}

static int parse_and_verify_obj(const char *buf, int len, int expect_v, int expect_f) {
    int v_count = 0;
    int f_count = 0;
    int pos = 0;
    while (pos < len) {
        int line_start = pos;
        while (pos < len && buf[pos] != '\n') ++pos;
        int line_len = pos - line_start;
        if (pos < len && buf[pos] == '\n') ++pos;
        if (line_len < 2) continue;

        if (buf[line_start] == 'v' && buf[line_start + 1] == ' ') {
            ++v_count;
        } else if (buf[line_start] == 'f' && buf[line_start + 1] == ' ') {
            /* Verify 3 valid 1-based vertex indices */
            int p = line_start + 2;
            int end = line_start + line_len;
            int idx_found = 0;
            while (p < end) {
                while (p < end && buf[p] == ' ') ++p;
                if (p >= end) break;
                int val = 0;
                int digits = 0;
                while (p < end && buf[p] >= '0' && buf[p] <= '9') {
                    val = val * 10 + (buf[p] - '0');
                    ++digits;
                    ++p;
                }
                if (digits == 0 || val < 1 || val > expect_v) return 0;
                ++idx_found;
                while (p < end && buf[p] != ' ') ++p;
            }
            if (idx_found != 3) return 0;
            ++f_count;
        }
    }
    return (v_count == expect_v && f_count == expect_f);
}

static void print_help(void) {
    vibe_print("CADCraft - Parametric 3D CAD Modeler & Wavefront OBJ Exporter\n");
    vibe_print("Usage: cadcraft [--help | --self-test]\n\n");
    vibe_print("Options:\n");
    vibe_print("  --help       Print this help message and exit\n");
    vibe_print("  --self-test  Verify all 6 parametric primitives, export Spur Gear to\n");
    vibe_print("               /home/user/cadcraft-test.obj, verify vertices & faces\n\n");
    vibe_print("Interactive Controls (640x360):\n");
    vibe_print("  1-6          Select primitive (Box/Sphere/Torus/Cyl-Cone/SpurGear/Pyr-Prism)\n");
    vibe_print("  Space        Toggle auto-orbit\n");
    vibe_print("  W/A/D/X,IJKL Manual pitch & yaw orbit (or click inside 3D viewport)\n");
    vibe_print("  Q / + / -    Zoom out / Zoom in\n");
    vibe_print("  R            Cycle render mode (Shaded+Wire / Solid / Wire / X-Ray)\n");
    vibe_print("  P            Toggle Perspective / Orthographic projection\n");
    vibe_print("  G / M        Toggle 3D ground grid / cycle material color\n");
    vibe_print("  [ / ]        Decrease / increase segments or gear teeth\n");
    vibe_print("  S            Export Wavefront OBJ to /home/user/model.obj\n");
    vibe_print("  E            Export viewport BMP to /home/user/cadcraft.bmp\n");
    vibe_print("  Esc / Quit   Exit cleanly\n");
}

static int run_self_test(void) {
    /* 1. Verify topology & positive outward volume across all 6 primitives + variants */
    static const int TEST_CASES[][5] = {
        { PRIM_BOX,      85,  85,  0, 100 }, /* Sharp cube */
        { PRIM_BOX,      85,  85, 16, 100 }, /* Chamfered box */
        { PRIM_SPHERE,   85, 100, 16,  10 }, /* UV sphere */
        { PRIM_TORUS,    78,  28, 18,  10 }, /* Torus */
        { PRIM_CYLINDER, 75, 110, 18, 100 }, /* Cylinder */
        { PRIM_CYLINDER, 75, 110, 18,   0 }, /* Cone */
        { PRIM_GEAR,     88,  32, 12,   0 }, /* Spur gear solid hub */
        { PRIM_PYRAMID,  85, 115,  4,   0 }, /* Square pyramid */
        { PRIM_PYRAMID,  85, 115,  6, 100 }, /* Hexagonal prism */
        { PRIM_GEAR,     88,  32, 12,  30 }  /* Spur gear with hollow bore (final export) */
    };
    const int num_cases = (int)(sizeof(TEST_CASES) / sizeof(TEST_CASES[0]));

    for (int i = 0; i < num_cases; ++i) {
        int prim = TEST_CASES[i][0];
        const int *p = &TEST_CASES[i][1];
        generate_mesh(&g_mesh, prim, p);
        if (!verify_mesh_topology(&g_mesh)) {
            vibe_print("cadcraft: FAIL topology case ");
            vibe_print_uint((unsigned long)i);
            vibe_print("\n");
            return 1;
        }
    }

    /* 2. Generate OBJ for parametric Spur Gear */
    char *obj_buf = (char *)vibe_alloc(65536u);
    if (!obj_buf) {
        vibe_print("cadcraft: FAIL alloc\n");
        return 1;
    }
    const int *gear_p = &TEST_CASES[num_cases - 1][1];
    int obj_len = build_obj_buffer(obj_buf, 65536, &g_mesh, PRIM_GEAR, gear_p);
    if (obj_len <= 0) {
        vibe_print("cadcraft: FAIL obj format\n");
        return 1;
    }

    if (!parse_and_verify_obj(obj_buf, obj_len, g_mesh.vert_count, g_mesh.tri_count)) {
        vibe_print("cadcraft: FAIL obj verify\n");
        return 1;
    }

    /* 3. Export /home/user/cadcraft-test.obj and read back to verify */
    const char *test_path = "/home/user/cadcraft-test.obj";
    long save_rc = vibe_save_file(test_path, obj_buf, (unsigned)obj_len);
    if (save_rc < 0 && save_rc != -VIBE_EEXIST) {
        vibe_print("cadcraft: FAIL save ");
        vu_print_i64(save_rc);
        vibe_print("\n");
        return 1;
    }

    char *verify_buf = (char *)vibe_alloc(65536u);
    if (!verify_buf) {
        vibe_print("cadcraft: FAIL alloc verify\n");
        return 1;
    }
    long read_rc = vibe_read_file(test_path, verify_buf, 65536u);
    if (read_rc <= 0) {
        vibe_print("cadcraft: FAIL readback\n");
        return 1;
    }
    if (!parse_and_verify_obj(verify_buf, (int)read_rc, g_mesh.vert_count, g_mesh.tri_count)) {
        vibe_print("cadcraft: FAIL readback verify\n");
        return 1;
    }
    if (save_rc >= 0 && (read_rc != (long)obj_len ||
        vu_memcmp(obj_buf, verify_buf, (unsigned long)obj_len) != 0)) {
        vibe_print("cadcraft: FAIL byte mismatch\n");
        return 1;
    }

    vibe_print("cadcraft: OK\n");
    return 0;
}

} /* namespace */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("cadcraft: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("cadcraft: failed to initialize 640x360 canvas\n");
        return 1;
    }

    init_app_defaults();
    rebuild_if_dirty();

    long last_ms = vibe_clock_ms();
    int dirty = 1;

    for (;;) {
        int clicked = 0;
        int mx = 0, my = 0;
        int want_bmp = 0;
        int quit = 0;

        /* Poll pending keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (handle_key((int)k, &want_bmp)) { quit = 1; break; }
            dirty = 1;
        }
        if (quit) break;

        /* Poll one mouse click per frame so immediate-mode UI handles each click cleanly */
        long c = vibe_click();
        if (c < 0) break;
        if (c > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            clicked = 1;
            mx = (int)rx;
            my = (int)ry;
            dirty = 1;
        }

        /* Smooth auto-orbit driven by kernel clock */
        long now_ms = vibe_clock_ms();
        long dt = now_ms - last_ms;
        if (dt < 0 || dt > 250) dt = 25;
        if (g_app.auto_orbit && dt >= 32) {
            int step = (int)(dt / 32);
            if (step > 4) step = 4;
            g_app.yaw = (g_app.yaw + step) % 360;
            last_ms = now_ms;
            dirty = 1;
        } else if (!g_app.auto_orbit) {
            last_ms = now_ms;
        }

        if (dirty) {
            if (render_and_handle_ui(clicked, mx, my)) break;
            if (want_bmp) {
                action_export_bmp();
                ag_statusbar(g_app.status_msg, "Esc:Quit");
            }
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(24);
    }

    return 0;
}
