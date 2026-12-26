/* VibeGeo - Interactive Computational Geometry Sandbox (640x360)
 * Native x86-64 ELF64 graphical application for VibeOS.
 * Pure integer computational geometry engine on a 440x308 interactive plane
 * holding up to 32 points with real-time overlays:
 *   1. Exact Voronoi Diagram (Euclidean L2 & Manhattan L1, tile-pruned shading)
 *   2. Exact Convex Hull (Andrew's Monotone Chain + Shoelace polygon area)
 *   3. Exact Delaunay Triangulation (Lexicographic sweep + Lawson incircle flips)
 *   4. Exact Euclidean Minimum Spanning Tree (Prim's algorithm on exact dist^2)
 *   5. Closest Pair, Geometric Centroid & Axis-Aligned Bounding Box
 * Includes 4 interactive presets (Random Cloud, Spiral Galaxy, Hex Lattice,
 * Circle Ring), gentle orbital drift animation (Space), Add/Move/Delete modes,
 * live geometry telemetry, and 24-bit BMP export (/home/user/vibegeo.bmp).
 * Freestanding C99/C11, zero host libc, pure integer math. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Studio Layout Constants (640x360) --- */
#define PLANE_X   6
#define PLANE_Y   29
#define PLANE_W   440
#define PLANE_H   308

#define PANEL_X   452
#define PANEL_Y   27
#define PANEL_W   183
#define PANEL_H   312

#define MAX_PTS   32
#define MAX_TRIS  128

/* --- Interaction Modes, Metrics & Presets --- */
#define MODE_ADD  0
#define MODE_MOVE 1
#define MODE_DEL  2

#define METRIC_L2 0
#define METRIC_L1 1

#define PRESET_RANDOM 0
#define PRESET_SPIRAL 1
#define PRESET_HEX    2
#define PRESET_CIRCLE 3
#define NUM_PRESETS   4

/* --- Overlay Accent Colors --- */
#define COL_VORONOI  0xa855f7u
#define COL_HULL     0x22d3eeu
#define COL_DELAUNAY 0x93c5fdu
#define COL_MST      0xf59e0bu
#define COL_CLOSEST  0xf43f5eu
#define COL_CENTROID 0x22c55eu

/* --- Geometry Data Structures --- */
typedef struct {
    int x;
    int y;
    int color_id;
    int orbit_r;    /* Elliptical normalized radius */
    int orbit_ang;  /* Angle in 1/16 degree units [0, 5760) */
    int orbit_spd;  /* Angular velocity in 1/16 deg per frame */
} GeoPoint;

typedef struct {
    int a;
    int b;
    int c;
} GeoTri;

typedef struct {
    int u;
    int v;
    long long d2;
} GeoEdge;

/* --- Application State --- */
static GeoPoint g_pts[MAX_PTS];
static int g_npts = 0;
static int g_next_color_id = 0;

/* Modes & Overlays */
static int g_mode = MODE_ADD;
static int g_selected = -1;
static int g_metric = METRIC_L2;
static int g_preset = PRESET_RANDOM;
static int g_drifting = 0;

static int g_show_voronoi  = 1;
static int g_show_hull     = 1;
static int g_show_delaunay = 1;
static int g_show_mst      = 1;
static int g_show_closest  = 1;

/* Computed Geometry Results */
static int g_hull[MAX_PTS];
static int g_hull_n = 0;
static long long g_hull_area2 = 0;   /* Exact 2 * Area */
static unsigned char g_on_hull[MAX_PTS];

static GeoTri g_tris[MAX_TRIS];
static int g_tri_n = 0;

static GeoEdge g_mst[MAX_PTS];
static int g_mst_n = 0;
static long long g_mst_len_x10 = 0;  /* Total Euclidean MST length * 10 */

static int g_cp_a = -1;
static int g_cp_b = -1;
static long long g_cp_d2 = 0;
static long long g_cp_dist_x10 = 0;  /* Closest pair distance * 10 */

static int g_has_cent = 0;
static int g_cent_x = 0;
static int g_cent_y = 0;
static int g_bbox_x0 = 0;
static int g_bbox_y0 = 0;
static int g_bbox_x1 = 0;
static int g_bbox_y1 = 0;

/* Deterministic PRNG & UI Toast */
static unsigned g_rng = 0x5647454fu;
static unsigned g_random_seed_seq = 1u;
static char g_toast[64];
static unsigned g_toast_until = 0u;

/* Voronoi 4-row strip buffers (2.2 KB total, zero dynamic heap needed) */
static unsigned char g_strip_owner[4][PLANE_W];
static unsigned short g_strip_dist[4][PLANE_W];
static unsigned char g_prev_owner[PLANE_W];

/* Precomputed per-point cell and node RGB tables for current frame */
static unsigned g_cell_rgb[MAX_PTS];
static unsigned g_node_rgb[MAX_PTS];

static const char *const g_preset_names[NUM_PRESETS] = {
    "RANDOM", "SPIRAL", "HEX GRID", "CIRCLE"
};

static const char *const g_preset_full[NUM_PRESETS] = {
    "Random Cloud", "Spiral Galaxy", "Hex Lattice", "Circle Ring"
};

/* --- Pure Integer Math & String Utilities --- */

static unsigned rng_next(void) {
    unsigned x = g_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    g_rng = x ? x : 0x12345678u;
    return g_rng;
}

static unsigned long long isqrt64(unsigned long long n) {
    unsigned long long res = 0ULL;
    unsigned long long bit = 1ULL << 62;
    while (bit > n) bit >>= 2;
    while (bit != 0ULL) {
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

/* Rounded Euclidean distance * 10 from exact squared distance d2 */
static long long dist_x10_from_d2(long long d2) {
    if (d2 <= 0) return 0;
    unsigned long long scaled = (unsigned long long)d2 * 100ULL;
    unsigned long long r = isqrt64(scaled);
    if (scaled - r * r > r) ++r;
    return (long long)r;
}

/* Smooth Q12 (-4096..4096) sine with 1/16th-degree resolution [0, 5760) */
static int sin_q12_deg16(int deg16) {
    deg16 %= 5760;
    if (deg16 < 0) deg16 += 5760;
    int sign = 1;
    if (deg16 >= 2880) {
        deg16 -= 2880;
        sign = -1;
    }
    if (deg16 > 1440) {
        deg16 = 2880 - deg16;
    }
    int d = deg16 >> 4;
    int f = deg16 & 15;
    int val;
    if (d >= 90) {
        val = 4096;
    } else {
        int a = (int)ag_sin_q[d];
        int b = (int)ag_sin_q[d + 1];
        val = a * 16 + (b - a) * f;
    }
    return sign * val;
}

static int cos_q12_deg16(int deg16) {
    return sin_q12_deg16(deg16 + 1440);
}

/* Exact monotonic integer atan2 returning 1/16th degrees in [0, 5760) */
static int atan2_deg16(int y, int x) {
    if (x == 0 && y == 0) return 0;
    int ax = ag_abs(x);
    int ay = ag_abs(y);
    int lo = 0, hi = 1440;
    while (lo < hi) {
        int mid = (lo + hi + 1) >> 1;
        long long lhs = (long long)ay * (long long)cos_q12_deg16(mid);
        long long rhs = (long long)ax * (long long)sin_q12_deg16(mid);
        if (lhs >= rhs) lo = mid;
        else hi = mid - 1;
    }
    if (x >= 0 && y >= 0) return lo;
    if (x < 0 && y >= 0) return 2880 - lo;
    if (x < 0 && y < 0) return 2880 + lo;
    return (lo == 0) ? 0 : (5760 - lo);
}

static void str_append(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len + i < cap - 1) {
        dst[len + i] = src[i];
        ++i;
    }
    dst[len + i] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_append(dst, cap, tmp);
}

static void str_append_fixed1(char *dst, int cap, long long val_x10) {
    if (val_x10 < 0) {
        str_append(dst, cap, "-");
        val_x10 = -val_x10;
    }
    str_append_int(dst, cap, (long)(val_x10 / 10));
    str_append(dst, cap, ".");
    str_append_int(dst, cap, (long)(val_x10 % 10));
}

static void set_toast(const char *msg, unsigned dur_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    long now = vibe_clock_ms();
    g_toast_until = (now >= 0) ? ((unsigned)now + dur_ms) : dur_ms;
}

static unsigned point_cell_color(int color_id) {
    /* Golden-angle hue spacing gives maximally distinct vivid jewel tones */
    int hue = ((color_id * 137) + 205) % 360;
    int sat = 178 + ((color_id * 29) % 36);
    int val = 112 + ((color_id * 19) % 32);
    return ag_hsv(hue, sat, val);
}

static unsigned point_node_color(int color_id) {
    int hue = ((color_id * 137) + 205) % 360;
    return ag_hsv(hue, 150, 250);
}

/* --- Exact Integer Computational Geometry Primitives --- */

/* Signed 2x area of triangle (a, b, c) */
static long long orient2d(int a, int b, int c) {
    long long ax = (long long)g_pts[a].x;
    long long ay = (long long)g_pts[a].y;
    long long bx = (long long)g_pts[b].x;
    long long by = (long long)g_pts[b].y;
    long long cx = (long long)g_pts[c].x;
    long long cy = (long long)g_pts[c].y;
    return (bx - ax) * (cy - ay) - (by - ay) * (cx - ax);
}

/* Exact 64-bit integer incircle predicate.
 * Assumes orient2d(a, b, c) > 0.
 * Returns > 0 iff d is STRICTLY inside the circumcircle of (a, b, c),
 *         = 0 iff d is cocircular with (a, b, c),
 *         < 0 iff d is strictly outside.
 * For coordinates in [0, 440] x [0, 308], max magnitude < 2.4e11 << INT64_MAX. */
static long long incircle_strict(int a, int b, int c, int d) {
    long long dx = (long long)g_pts[d].x;
    long long dy = (long long)g_pts[d].y;

    long long ax = (long long)g_pts[a].x - dx;
    long long ay = (long long)g_pts[a].y - dy;
    long long a2 = ax * ax + ay * ay;

    long long bx = (long long)g_pts[b].x - dx;
    long long by = (long long)g_pts[b].y - dy;
    long long b2 = bx * bx + by * by;

    long long cx = (long long)g_pts[c].x - dx;
    long long cy = (long long)g_pts[c].y - dy;
    long long c2 = cx * cx + cy * cy;

    long long det = a2 * (bx * cy - by * cx)
                  - b2 * (ax * cy - ay * cx)
                  + c2 * (ax * by - ay * bx);
    return det;
}

static long long dist2_pts(int i, int j) {
    long long dx = (long long)(g_pts[i].x - g_pts[j].x);
    long long dy = (long long)(g_pts[i].y - g_pts[j].y);
    return dx * dx + dy * dy;
}

/* Lexicographic sort of unique point coordinates (by x, then y) */
static int build_sorted_unique(int *out_idx) {
    int tmp[MAX_PTS];
    int n = g_npts;
    for (int i = 0; i < n; ++i) tmp[i] = i;

    /* Insertion sort (exact and tiny for n <= 32) */
    for (int i = 1; i < n; ++i) {
        int key = tmp[i];
        int kx = g_pts[key].x;
        int ky = g_pts[key].y;
        int j = i - 1;
        while (j >= 0) {
            int jx = g_pts[tmp[j]].x;
            int jy = g_pts[tmp[j]].y;
            if (jx > kx || (jx == kx && jy > ky)) {
                tmp[j + 1] = tmp[j];
                --j;
            } else {
                break;
            }
        }
        tmp[j + 1] = key;
    }

    int m = 0;
    for (int i = 0; i < n; ++i) {
        if (m == 0 ||
            g_pts[tmp[i]].x != g_pts[out_idx[m - 1]].x ||
            g_pts[tmp[i]].y != g_pts[out_idx[m - 1]].y) {
            out_idx[m++] = tmp[i];
        }
    }
    return m;
}

/* --- 1. Exact Convex Hull: Andrew's Monotone Chain --- */
static void compute_convex_hull(const int *uniq, int m) {
    for (int i = 0; i < MAX_PTS; ++i) g_on_hull[i] = 0;
    g_hull_n = 0;
    g_hull_area2 = 0;

    if (m <= 0) return;
    if (m == 1) {
        g_hull[0] = uniq[0];
        g_hull_n = 1;
        g_on_hull[uniq[0]] = 1;
        return;
    }
    if (m == 2) {
        g_hull[0] = uniq[0];
        g_hull[1] = uniq[1];
        g_hull_n = 2;
        g_on_hull[uniq[0]] = 1;
        g_on_hull[uniq[1]] = 1;
        return;
    }

    int chain[MAX_PTS * 2];
    int k = 0;

    /* Lower hull */
    for (int i = 0; i < m; ++i) {
        while (k >= 2 && orient2d(chain[k - 2], chain[k - 1], uniq[i]) <= 0) {
            --k;
        }
        chain[k++] = uniq[i];
    }

    /* Upper hull */
    int t = k + 1;
    for (int i = m - 2; i >= 0; --i) {
        while (k >= t && orient2d(chain[k - 2], chain[k - 1], uniq[i]) <= 0) {
            --k;
        }
        chain[k++] = uniq[i];
    }

    g_hull_n = k - 1;
    for (int i = 0; i < g_hull_n; ++i) {
        g_hull[i] = chain[i];
        g_on_hull[chain[i]] = 1;
    }

    /* Exact Shoelace 2 * Area */
    if (g_hull_n >= 3) {
        long long area2 = 0;
        for (int i = 0; i < g_hull_n; ++i) {
            int a = g_hull[i];
            int b = g_hull[(i + 1) % g_hull_n];
            area2 += (long long)g_pts[a].x * (long long)g_pts[b].y
                   - (long long)g_pts[b].x * (long long)g_pts[a].y;
        }
        g_hull_area2 = (area2 < 0) ? -area2 : area2;
    }
}

/* --- 2. Exact Delaunay Triangulation: Sweep + Lawson Incircle Legalization --- */
static void tri_push(int a, int b, int c) {
    if (g_tri_n >= MAX_TRIS) return;
    long long o = orient2d(a, b, c);
    if (o == 0) return;
    if (o < 0) {
        int tmp = b;
        b = c;
        c = tmp;
    }
    g_tris[g_tri_n].a = a;
    g_tris[g_tri_n].b = b;
    g_tris[g_tri_n].c = c;
    ++g_tri_n;
}

/* Check if triangle t has directed edge (u -> v); if so return opposite vertex */
static int tri_has_dir_edge(const GeoTri *t, int u, int v) {
    if (t->a == u && t->b == v) return t->c;
    if (t->b == u && t->c == v) return t->a;
    if (t->c == u && t->a == v) return t->b;
    return -1;
}

static void compute_delaunay(const int *uniq, int m) {
    g_tri_n = 0;
    if (m < 3) return;

    /* Find first point not collinear with uniq[0], uniq[1] */
    int k = 2;
    long long o0 = 0;
    while (k < m) {
        o0 = orient2d(uniq[0], uniq[1], uniq[k]);
        if (o0 != 0) break;
        ++k;
    }
    if (k >= m) return; /* All points are collinear */

    /* Build initial positively-oriented triangulation & boundary cycle */
    int bnd[MAX_PTS];
    int bnd_n = 0;

    if (o0 > 0) {
        for (int i = 0; i < k - 1; ++i) {
            tri_push(uniq[i], uniq[i + 1], uniq[k]);
        }
        for (int i = 0; i <= k; ++i) {
            bnd[bnd_n++] = uniq[i];
        }
    } else {
        for (int i = 0; i < k - 1; ++i) {
            tri_push(uniq[i + 1], uniq[i], uniq[k]);
        }
        for (int i = k - 1; i >= 0; --i) {
            bnd[bnd_n++] = uniq[i];
        }
        bnd[bnd_n++] = uniq[k];
    }

    /* Incrementally insert remaining sorted points outside current boundary */
    for (int idx = k + 1; idx < m; ++idx) {
        int p = uniq[idx];
        unsigned char vis[MAX_PTS];
        int vis_cnt = 0;
        for (int j = 0; j < bnd_n; ++j) {
            int jn = (j + 1 == bnd_n) ? 0 : (j + 1);
            if (orient2d(bnd[j], bnd[jn], p) < 0) {
                vis[j] = 1;
                ++vis_cnt;
            } else {
                vis[j] = 0;
            }
        }
        if (vis_cnt == 0 || vis_cnt == bnd_n) continue;

        /* Find unique start of visible contiguous cyclic chain */
        int start = -1;
        for (int j = 0; j < bnd_n; ++j) {
            int prev = (j == 0) ? (bnd_n - 1) : (j - 1);
            if (vis[j] && !vis[prev]) {
                start = j;
                break;
            }
        }
        if (start < 0) continue;

        /* Fan-connect p to every visible boundary edge */
        int cur = start;
        while (vis[cur]) {
            int nxt = (cur + 1 == bnd_n) ? 0 : (cur + 1);
            tri_push(bnd[nxt], bnd[cur], p);
            cur = nxt;
        }
        int end = cur;

        /* Splice p into boundary between bnd[start] and bnd[end] */
        int nbnd[MAX_PTS];
        int nn = 0;
        nbnd[nn++] = bnd[start];
        nbnd[nn++] = p;
        cur = end;
        while (cur != start && nn < MAX_PTS) {
            nbnd[nn++] = bnd[cur];
            cur = (cur + 1 == bnd_n) ? 0 : (cur + 1);
        }
        bnd_n = nn;
        for (int j = 0; j < bnd_n; ++j) bnd[j] = nbnd[j];
    }

    /* Exact Lawson Delaunay edge-flip legalization using exact integer incircle */
    for (int pass = 0; pass < 512; ++pass) {
        int flipped = 0;
        for (int i = 0; i < g_tri_n; ++i) {
            int ev[3][3] = {
                { g_tris[i].a, g_tris[i].b, g_tris[i].c },
                { g_tris[i].b, g_tris[i].c, g_tris[i].a },
                { g_tris[i].c, g_tris[i].a, g_tris[i].b }
            };
            for (int e = 0; e < 3; ++e) {
                int u = ev[e][0];
                int v = ev[e][1];
                int a = ev[e][2];
                for (int j = i + 1; j < g_tri_n; ++j) {
                    int b = tri_has_dir_edge(&g_tris[j], v, u);
                    if (b < 0) continue;

                    /* Strict convexity + strict incircle > 0 avoids cocircular cycles */
                    if (orient2d(a, u, b) > 0 &&
                        orient2d(b, v, a) > 0 &&
                        incircle_strict(u, v, a, b) > 0) {
                        g_tris[i].a = a;
                        g_tris[i].b = u;
                        g_tris[i].c = b;
                        g_tris[j].a = b;
                        g_tris[j].b = v;
                        g_tris[j].c = a;
                        flipped = 1;
                    }
                    break;
                }
                if (flipped) break;
            }
        }
        if (!flipped) break;
    }
}

/* --- 3. Exact Euclidean Minimum Spanning Tree (Prim's Algorithm) --- */
static void compute_mst(void) {
    g_mst_n = 0;
    g_mst_len_x10 = 0;
    if (g_npts < 2) return;

    unsigned char in_tree[MAX_PTS];
    long long best_d2[MAX_PTS];
    int parent[MAX_PTS];

    for (int i = 0; i < g_npts; ++i) {
        in_tree[i] = 0;
        best_d2[i] = 0x7fffffffffffffffLL;
        parent[i] = -1;
    }
    best_d2[0] = 0;

    unsigned long long total_q8 = 0ULL;

    for (int step = 0; step < g_npts; ++step) {
        int u = -1;
        long long min_d2 = 0x7fffffffffffffffLL;
        for (int i = 0; i < g_npts; ++i) {
            if (!in_tree[i] && best_d2[i] < min_d2) {
                min_d2 = best_d2[i];
                u = i;
            }
        }
        if (u < 0) break;
        in_tree[u] = 1;

        if (parent[u] >= 0) {
            g_mst[g_mst_n].u = parent[u];
            g_mst[g_mst_n].v = u;
            g_mst[g_mst_n].d2 = best_d2[u];
            ++g_mst_n;
            /* Accumulate exact Q8 Euclidean length for high-accuracy rounding */
            unsigned long long d2_q16 = (unsigned long long)best_d2[u] << 16;
            unsigned long long len_q8 = isqrt64(d2_q16);
            if (d2_q16 - len_q8 * len_q8 > len_q8) ++len_q8;
            total_q8 += len_q8;
        }

        for (int v = 0; v < g_npts; ++v) {
            if (!in_tree[v]) {
                long long d2 = dist2_pts(u, v);
                if (d2 < best_d2[v]) {
                    best_d2[v] = d2;
                    parent[v] = u;
                }
            }
        }
    }

    g_mst_len_x10 = (long long)((total_q8 * 10ULL + 128ULL) >> 8);
}

/* --- 4. Closest Pair, Geometric Centroid & Bounding Box --- */
static void compute_closest_and_centroid(void) {
    g_cp_a = -1;
    g_cp_b = -1;
    g_cp_d2 = 0;
    g_cp_dist_x10 = 0;
    g_has_cent = 0;

    if (g_npts <= 0) return;

    long long sx = 0, sy = 0;
    int x0 = g_pts[0].x, x1 = g_pts[0].x;
    int y0 = g_pts[0].y, y1 = g_pts[0].y;

    for (int i = 0; i < g_npts; ++i) {
        int px = g_pts[i].x;
        int py = g_pts[i].y;
        sx += (long long)px;
        sy += (long long)py;
        if (px < x0) x0 = px;
        if (px > x1) x1 = px;
        if (py < y0) y0 = py;
        if (py > y1) y1 = py;
    }

    g_has_cent = 1;
    g_cent_x = (int)((sx + (long long)(g_npts / 2)) / (long long)g_npts);
    g_cent_y = (int)((sy + (long long)(g_npts / 2)) / (long long)g_npts);
    g_bbox_x0 = x0;
    g_bbox_y0 = y0;
    g_bbox_x1 = x1;
    g_bbox_y1 = y1;

    if (g_npts < 2) return;

    long long best = 0x7fffffffffffffffLL;
    int ba = 0, bb = 1;
    for (int i = 0; i < g_npts; ++i) {
        for (int j = i + 1; j < g_npts; ++j) {
            long long d2 = dist2_pts(i, j);
            if (d2 < best) {
                best = d2;
                ba = i;
                bb = j;
            }
        }
    }
    g_cp_a = ba;
    g_cp_b = bb;
    g_cp_d2 = best;
    g_cp_dist_x10 = dist_x10_from_d2(best);
}

static void recompute_geometry(void) {
    int uniq[MAX_PTS];
    int m = build_sorted_unique(uniq);
    compute_convex_hull(uniq, m);
    compute_delaunay(uniq, m);
    compute_mst();
    compute_closest_and_centroid();
}

/* --- Point Editing, Orbital Drift & Presets --- */

static void init_point_orbit(int idx) {
    if (idx < 0 || idx >= g_npts) return;
    int cx = PLANE_W / 2;
    int cy = PLANE_H / 2;
    /* Aspect-normalized elliptical coords (440:308 = 10:7) keep orbits inside plane */
    int nx = (g_pts[idx].x - cx) * 7;
    int ny = (g_pts[idx].y - cy) * 10;
    unsigned long long r2 = (unsigned long long)((long long)nx * nx + (long long)ny * ny);
    int r = (int)isqrt64(r2);
    g_pts[idx].orbit_r = r;
    g_pts[idx].orbit_ang = atan2_deg16(ny, nx);

    /* Gentle Keplerian-like angular drift: slightly faster near core */
    int base_spd = 13 - (r / 180);
    if (base_spd < 5) base_spd = 5;
    if (base_spd > 15) base_spd = 15;
    g_pts[idx].orbit_spd = (idx & 3) == 0 ? -base_spd : base_spd;
}

static void init_all_orbits(void) {
    for (int i = 0; i < g_npts; ++i) {
        init_point_orbit(i);
    }
}

static void step_orbital_drift(void) {
    if (g_npts <= 0) return;
    int cx = PLANE_W / 2;
    int cy = PLANE_H / 2;
    for (int i = 0; i < g_npts; ++i) {
        if (g_pts[i].orbit_r < 24) continue; /* Anchor central core smoothly */
        int ang = g_pts[i].orbit_ang + g_pts[i].orbit_spd;
        if (ang >= 5760) ang -= 5760;
        if (ang < 0) ang += 5760;
        g_pts[i].orbit_ang = ang;

        int nx = (int)(((long long)g_pts[i].orbit_r * (long long)cos_q12_deg16(ang)) >> 12);
        int ny = (int)(((long long)g_pts[i].orbit_r * (long long)sin_q12_deg16(ang)) >> 12);

        int px = cx + (nx / 7);
        int py = cy + (ny / 10);
        g_pts[i].x = ag_clamp(px, 8, PLANE_W - 9);
        g_pts[i].y = ag_clamp(py, 8, PLANE_H - 9);
    }
    recompute_geometry();
}

static void clear_points(void) {
    g_npts = 0;
    g_selected = -1;
    g_next_color_id = 0;
    recompute_geometry();
}

static int add_point(int x, int y) {
    if (g_npts >= MAX_PTS) return -1;
    x = ag_clamp(x, 2, PLANE_W - 3);
    y = ag_clamp(y, 2, PLANE_H - 3);
    for (int i = 0; i < g_npts; ++i) {
        if (g_pts[i].x == x && g_pts[i].y == y) return -2;
    }
    int idx = g_npts++;
    g_pts[idx].x = x;
    g_pts[idx].y = y;
    g_pts[idx].color_id = g_next_color_id++;
    init_point_orbit(idx);
    return idx;
}

static int find_nearest_point(int px, int py, int max_radius) {
    int best = -1;
    long long best_d2 = (long long)max_radius * (long long)max_radius;
    for (int i = 0; i < g_npts; ++i) {
        long long dx = (long long)(g_pts[i].x - px);
        long long dy = (long long)(g_pts[i].y - py);
        long long d2 = dx * dx + dy * dy;
        if (d2 <= best_d2) {
            best_d2 = d2;
            best = i;
        }
    }
    return best;
}

static void delete_point(int idx) {
    if (idx < 0 || idx >= g_npts) return;
    for (int i = idx; i < g_npts - 1; ++i) {
        g_pts[i] = g_pts[i + 1];
    }
    --g_npts;
    g_selected = -1;
    recompute_geometry();
}

static void load_preset(int preset) {
    if (preset < 0 || preset >= NUM_PRESETS) preset = PRESET_RANDOM;
    g_preset = preset;
    g_npts = 0;
    g_selected = -1;
    g_next_color_id = 0;

    if (preset == PRESET_RANDOM) {
        g_rng = 0x3a91c24bu ^ (g_random_seed_seq * 0x9e3779b1u);
        ++g_random_seed_seq;
        int attempts = 0;
        while (g_npts < 16 && attempts < 1000) {
            ++attempts;
            int px = 26 + (int)(rng_next() % (unsigned)(PLANE_W - 52));
            int py = 24 + (int)(rng_next() % (unsigned)(PLANE_H - 48));
            int ok = 1;
            int min_sep2 = (attempts < 400) ? (38 * 38) : (20 * 20);
            for (int i = 0; i < g_npts; ++i) {
                int dx = g_pts[i].x - px;
                int dy = g_pts[i].y - py;
                if (dx * dx + dy * dy < min_sep2) { ok = 0; break; }
            }
            if (ok) add_point(px, py);
        }
    } else if (preset == PRESET_SPIRAL) {
        /* 2-arm golden spiral galaxy (24 points) */
        int cx = PLANE_W / 2;
        int cy = PLANE_H / 2;
        for (int i = 0; i < 24; ++i) {
            int arm = i & 1;
            int step = i >> 1; /* 0..11 along each arm */
            int deg = (step * 42 + arm * 180 + 12) % 360;
            int rx = 18 + step * 16;
            int ry = 13 + step * 11;
            int px = cx + (ag_cos256(deg) * rx) / 256;
            int py = cy + (ag_sin256(deg) * ry) / 256;
            add_point(px, py);
        }
    } else if (preset == PRESET_HEX) {
        /* Honeycomb hexagonal lattice (22 points, equilateral-like spacing) */
        int dx = 68;
        int dy = 59;
        int y_start = (PLANE_H - 3 * dy) / 2;
        for (int row = 0; row < 4; ++row) {
            int cols = (row & 1) ? 5 : 6;
            int row_w = (cols - 1) * dx;
            int x_start = (PLANE_W - row_w) / 2;
            for (int col = 0; col < cols; ++col) {
                add_point(x_start + col * dx, y_start + row * dy);
            }
        }
    } else if (preset == PRESET_CIRCLE) {
        /* Central hub + 15 points on a true circle (r = 112) */
        int cx = PLANE_W / 2;
        int cy = PLANE_H / 2;
        add_point(cx, cy);
        for (int i = 0; i < 15; ++i) {
            int deg16 = (i * 5760) / 15;
            int px = cx + (112 * cos_q12_deg16(deg16)) / 4096;
            int py = cy + (112 * sin_q12_deg16(deg16)) / 4096;
            add_point(px, py);
        }
    }

    init_all_orbits();
    recompute_geometry();
}

/* --- Clipped Plane Graphics Primitives --- */

static inline void plane_px(int x, int y, unsigned rgb) {
    if ((unsigned)x < (unsigned)PLANE_W && (unsigned)y < (unsigned)PLANE_H) {
        ag_fb[(PLANE_Y + y) * AG_W + (PLANE_X + x)] = rgb & 0xffffffu;
    }
}

static inline void plane_px_a(int x, int y, unsigned rgb, int a) {
    if ((unsigned)x < (unsigned)PLANE_W && (unsigned)y < (unsigned)PLANE_H) {
        unsigned *p = &ag_fb[(PLANE_Y + y) * AG_W + (PLANE_X + x)];
        *p = ag_blend(*p, rgb, a);
    }
}

static void plane_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        plane_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void plane_glow_line(int x0, int y0, int x1, int y1,
                            unsigned glow_rgb, int glow_a,
                            unsigned core_rgb, int core_a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    /* Outer soft halo pass */
    int tx = x0, ty = y0, te = err;
    for (;;) {
        plane_px_a(tx - 1, ty, glow_rgb, glow_a);
        plane_px_a(tx + 1, ty, glow_rgb, glow_a);
        plane_px_a(tx, ty - 1, glow_rgb, glow_a);
        plane_px_a(tx, ty + 1, glow_rgb, glow_a);
        if (tx == x1 && ty == y1) break;
        int e2 = te << 1;
        if (e2 >= dy) { te += dy; tx += sx; }
        if (e2 <= dx) { te += dx; ty += sy; }
    }
    /* Crisp bright core pass */
    for (;;) {
        plane_px_a(x0, y0, core_rgb, core_a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void plane_dashed_line(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int step = 0;
    for (;;) {
        if ((step & 7) < 4) plane_px_a(x0, y0, rgb, a);
        ++step;
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

static void plane_fill_circle(int cx, int cy, int r, unsigned rgb) {
    if (r <= 0) { plane_px(cx, cy, rgb); return; }
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)PLANE_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, PLANE_W - 1);
        unsigned *row = ag_fb + (PLANE_Y + y) * AG_W + PLANE_X;
        for (int x = x0; x <= x1; ++x) row[x] = rgb & 0xffffffu;
    }
}

static void plane_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0) { plane_px_a(cx, cy, rgb, a); return; }
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        plane_px_a(cx + x, cy + y, rgb, a);
        plane_px_a(cx + y, cy + x, rgb, a);
        plane_px_a(cx - y, cy + x, rgb, a);
        plane_px_a(cx - x, cy + y, rgb, a);
        plane_px_a(cx - x, cy - y, rgb, a);
        plane_px_a(cx - y, cy - x, rgb, a);
        plane_px_a(cx + y, cy - x, rgb, a);
        plane_px_a(cx + x, cy - y, rgb, a);
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

/* --- Exact Tile-Pruned Voronoi Diagram Renderer (L2 Euclidean & L1 Manhattan) --- */

/* Direct reference owner lookup (used in --self-test to verify tile pruning) */
static int voronoi_owner_exact(int px, int py) {
    if (g_npts <= 0) return -1;
    int best_i = 0;
    if (g_metric == METRIC_L2) {
        int dx = px - g_pts[0].x;
        int dy = py - g_pts[0].y;
        int best_d = dx * dx + dy * dy;
        for (int i = 1; i < g_npts; ++i) {
            dx = px - g_pts[i].x;
            dy = py - g_pts[i].y;
            int d = dx * dx + dy * dy;
            if (d < best_d) { best_d = d; best_i = i; }
        }
    } else {
        int best_d = ag_abs(px - g_pts[0].x) + ag_abs(py - g_pts[0].y);
        for (int i = 1; i < g_npts; ++i) {
            int d = ag_abs(px - g_pts[i].x) + ag_abs(py - g_pts[i].y);
            if (d < best_d) { best_d = d; best_i = i; }
        }
    }
    return best_i;
}

static inline unsigned shade_voronoi_cell(unsigned base_rgb, unsigned dist_px) {
    /* Subtle radial crystal shading: brighter near generator, deeper outward */
    int fade = (int)(dist_px * 3u) >> 2; /* ~0.75 per pixel */
    if (fade > 92) fade = 92;
    int mul = 286 - fade; /* 286..194 out of 256 */
    int r = ((((int)(base_rgb >> 16) & 255) * mul) >> 8);
    int g = ((((int)(base_rgb >> 8) & 255) * mul) >> 8);
    int b = ((((int)base_rgb & 255) * mul) >> 8);
    if (r > 255) r = 255;
    if (g > 255) g = 255;
    if (b > 255) b = 255;
    return ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
}

static void render_voronoi(void) {
    int n = g_npts;
    if (n <= 0) return;

    int px_arr[MAX_PTS];
    int py_arr[MAX_PTS];
    for (int i = 0; i < n; ++i) {
        px_arr[i] = g_pts[i].x;
        py_arr[i] = g_pts[i].y;
    }

    int is_l1 = (g_metric == METRIC_L1);
    const int tiles_x = PLANE_W / 4; /* 110 exact */
    const int tiles_y = PLANE_H / 4; /* 77 exact */

    for (int ty = 0; ty < tiles_y; ++ty) {
        int y0 = ty * 4;
        int cy = y0 + 1;

        for (int tx = 0; tx < tiles_x; ++tx) {
            int x0 = tx * 4;
            int cx = x0 + 1;

            if (n == 1) {
                int sx = px_arr[0], sy = py_arr[0];
                for (int dy = 0; dy < 4; ++dy) {
                    int yy = y0 + dy;
                    int ady = ag_abs(yy - sy);
                    for (int dx = 0; dx < 4; ++dx) {
                        int adx = ag_abs((x0 + dx) - sx);
                        g_strip_owner[dy][x0 + dx] = 0;
                        g_strip_dist[dy][x0 + dx] = is_l1
                            ? (unsigned short)(adx + ady)
                            : (unsigned short)ag_isqrt((unsigned)(adx * adx + ady * ady));
                    }
                }
                continue;
            }

            if (!is_l1) {
                /* Exact L2 triangle-inequality pruning on 4x4 tile (max r from anchor = sqrt(8) < 3) */
                int d_arr[MAX_PTS];
                int d1 = 0x7fffffff, d2 = 0x7fffffff;
                int c1 = 0;
                for (int i = 0; i < n; ++i) {
                    int dx = cx - px_arr[i];
                    int dy = cy - py_arr[i];
                    int d = dx * dx + dy * dy;
                    d_arr[i] = d;
                    if (d < d1) {
                        d2 = d1;
                        d1 = d;
                        c1 = i;
                    } else if (d < d2) {
                        d2 = d;
                    }
                }
                int r1 = (int)ag_isqrt((unsigned)d1);
                int lim = r1 + 7; /* ceil(sqrt(d1)) + 2*3 <= r1 + 7 */
                int lim2 = lim * lim;

                if (d2 >= lim2) {
                    /* Interior tile: site c1 strictly owns all 16 pixels */
                    int sx = px_arr[c1], sy = py_arr[c1];
                    for (int dy = 0; dy < 4; ++dy) {
                        int ddy = (y0 + dy) - sy;
                        int ddy2 = ddy * ddy;
                        for (int dx = 0; dx < 4; ++dx) {
                            int ddx = (x0 + dx) - sx;
                            g_strip_owner[dy][x0 + dx] = (unsigned char)c1;
                            g_strip_dist[dy][x0 + dx] =
                                (unsigned short)ag_isqrt((unsigned)(ddx * ddx + ddy2));
                        }
                    }
                } else {
                    /* Boundary tile: only test candidates with d_arr[i] < lim2 (in index order) */
                    int cand[MAX_PTS];
                    int nc = 0;
                    for (int i = 0; i < n; ++i) {
                        if (d_arr[i] < lim2) cand[nc++] = i;
                    }
                    for (int dy = 0; dy < 4; ++dy) {
                        int yy = y0 + dy;
                        for (int dx = 0; dx < 4; ++dx) {
                            int xx = x0 + dx;
                            int bi = cand[0];
                            int ddx = xx - px_arr[bi];
                            int ddy = yy - py_arr[bi];
                            int bd = ddx * ddx + ddy * ddy;
                            for (int k = 1; k < nc; ++k) {
                                int si = cand[k];
                                ddx = xx - px_arr[si];
                                ddy = yy - py_arr[si];
                                int d = ddx * ddx + ddy * ddy;
                                if (d < bd) { bd = d; bi = si; }
                            }
                            g_strip_owner[dy][xx] = (unsigned char)bi;
                            g_strip_dist[dy][xx] = (unsigned short)ag_isqrt((unsigned)bd);
                        }
                    }
                }
            } else {
                /* Exact L1 triangle-inequality pruning on 4x4 tile (max L1 r from anchor = 4) */
                int d_arr[MAX_PTS];
                int d1 = 0x7fffffff, d2 = 0x7fffffff;
                int c1 = 0;
                for (int i = 0; i < n; ++i) {
                    int d = ag_abs(cx - px_arr[i]) + ag_abs(cy - py_arr[i]);
                    d_arr[i] = d;
                    if (d < d1) {
                        d2 = d1;
                        d1 = d;
                        c1 = i;
                    } else if (d < d2) {
                        d2 = d;
                    }
                }
                int lim = d1 + 8; /* 2 * 4 = 8 */
                if (d2 > lim) {
                    int sx = px_arr[c1], sy = py_arr[c1];
                    for (int dy = 0; dy < 4; ++dy) {
                        int ady = ag_abs((y0 + dy) - sy);
                        for (int dx = 0; dx < 4; ++dx) {
                            int adx = ag_abs((x0 + dx) - sx);
                            g_strip_owner[dy][x0 + dx] = (unsigned char)c1;
                            g_strip_dist[dy][x0 + dx] = (unsigned short)(adx + ady);
                        }
                    }
                } else {
                    int cand[MAX_PTS];
                    int nc = 0;
                    for (int i = 0; i < n; ++i) {
                        if (d_arr[i] <= lim) cand[nc++] = i;
                    }
                    for (int dy = 0; dy < 4; ++dy) {
                        int yy = y0 + dy;
                        for (int dx = 0; dx < 4; ++dx) {
                            int xx = x0 + dx;
                            int bi = cand[0];
                            int bd = ag_abs(xx - px_arr[bi]) + ag_abs(yy - py_arr[bi]);
                            for (int k = 1; k < nc; ++k) {
                                int si = cand[k];
                                int d = ag_abs(xx - px_arr[si]) + ag_abs(yy - py_arr[si]);
                                if (d < bd) { bd = d; bi = si; }
                            }
                            g_strip_owner[dy][xx] = (unsigned char)bi;
                            g_strip_dist[dy][xx] = (unsigned short)bd;
                        }
                    }
                }
            }
        }

        /* Write 4 shaded scanlines to framebuffer with crisp etched Voronoi cell edges */
        for (int dy = 0; dy < 4; ++dy) {
            int yy = y0 + dy;
            unsigned *fb_row = ag_fb + (PLANE_Y + yy) * AG_W + PLANE_X;
            const unsigned char *cur_row = g_strip_owner[dy];
            const unsigned char *top_row = (dy == 0) ? g_prev_owner : g_strip_owner[dy - 1];
            const unsigned short *dist_row = g_strip_dist[dy];

            for (int x = 0; x < PLANE_W; ++x) {
                unsigned char own = cur_row[x];
                int is_edge = 0;
                if (x > 0 && cur_row[x - 1] != own) is_edge = 1;
                else if (yy > 0 && top_row[x] != own) is_edge = 1;

                if (is_edge) {
                    /* Crisp dark-etched glass seam between adjacent Voronoi cells */
                    fb_row[x] = ag_blend(g_cell_rgb[own], 0x070b14u, 190);
                } else {
                    fb_row[x] = shade_voronoi_cell(g_cell_rgb[own], (unsigned)dist_row[x]);
                }
            }
        }

        for (int x = 0; x < PLANE_W; ++x) {
            g_prev_owner[x] = g_strip_owner[3][x];
        }
    }
}

/* --- Plane Background & Geometric Overlays --- */

static void render_plane_grid(void) {
    ag_rect(PLANE_X, PLANE_Y, PLANE_W, PLANE_H, AG_WELL);
    for (int x = 44; x < PLANE_W; x += 44) {
        unsigned c = (x == PLANE_W / 2) ? 0x1e2a42u : 0x131b2bu;
        ag_rect(PLANE_X + x, PLANE_Y, 1, PLANE_H, c);
    }
    for (int y = 44; y < PLANE_H; y += 44) {
        ag_rect(PLANE_X, PLANE_Y + y, PLANE_W, 1, 0x131b2bu);
    }
    ag_rect(PLANE_X, PLANE_Y + PLANE_H / 2, PLANE_W, 1, 0x1e2a42u);
}

static void render_delaunay(void) {
    if (!g_show_delaunay || g_tri_n <= 0) return;

    /* Deduplicate undirected triangle edges with a small 32x32 bitmatrix */
    unsigned drawn[MAX_PTS];
    for (int i = 0; i < MAX_PTS; ++i) drawn[i] = 0u;

    unsigned edge_rgb = g_show_voronoi ? 0xe2e8f0u : 0x60a5fau;
    int edge_alpha = g_show_voronoi ? 148 : 170;

    for (int t = 0; t < g_tri_n; ++t) {
        int v[3] = { g_tris[t].a, g_tris[t].b, g_tris[t].c };
        for (int e = 0; e < 3; ++e) {
            int u = v[e];
            int w = v[(e == 2) ? 0 : (e + 1)];
            if (u > w) { int tmp = u; u = w; w = tmp; }
            if (drawn[u] & (1u << w)) continue;
            drawn[u] |= (1u << w);
            plane_line_a(g_pts[u].x, g_pts[u].y,
                         g_pts[w].x, g_pts[w].y,
                         edge_rgb, edge_alpha);
        }
    }
}

static void render_convex_hull(void) {
    if (!g_show_hull || g_hull_n < 2) return;
    int segs = (g_hull_n == 2) ? 1 : g_hull_n;
    for (int i = 0; i < segs; ++i) {
        int a = g_hull[i];
        int b = g_hull[(i + 1) % g_hull_n];
        plane_glow_line(g_pts[a].x, g_pts[a].y,
                        g_pts[b].x, g_pts[b].y,
                        0x06b6d4u, 130,
                        0x67e8f9u, 255);
    }
}

static void render_mst(void) {
    if (!g_show_mst || g_mst_n <= 0) return;
    for (int i = 0; i < g_mst_n; ++i) {
        int u = g_mst[i].u;
        int v = g_mst[i].v;
        plane_glow_line(g_pts[u].x, g_pts[u].y,
                        g_pts[v].x, g_pts[v].y,
                        0xd97706u, 140,
                        0xfbbf24u, 255);
    }
}

static void render_closest_and_centroid(void) {
    if (!g_show_closest || !g_has_cent) return;

    /* Axis-aligned bounding box with crisp corner brackets */
    if (g_npts >= 2) {
        int x0 = g_bbox_x0, y0 = g_bbox_y0;
        int x1 = g_bbox_x1, y1 = g_bbox_y1;
        plane_dashed_line(x0, y0, x1, y0, 0x94a3b8u, 165);
        plane_dashed_line(x0, y1, x1, y1, 0x94a3b8u, 165);
        plane_dashed_line(x0, y0, x0, y1, 0x94a3b8u, 165);
        plane_dashed_line(x1, y0, x1, y1, 0x94a3b8u, 165);

        int arm = ag_min(8, ag_min((x1 - x0) / 2, (y1 - y0) / 2));
        if (arm >= 2) {
            plane_line_a(x0, y0, x0 + arm, y0, COL_CENTROID, 230);
            plane_line_a(x0, y0, x0, y0 + arm, COL_CENTROID, 230);
            plane_line_a(x1, y0, x1 - arm, y0, COL_CENTROID, 230);
            plane_line_a(x1, y0, x1, y0 + arm, COL_CENTROID, 230);
            plane_line_a(x0, y1, x0 + arm, y1, COL_CENTROID, 230);
            plane_line_a(x0, y1, x0, y1 - arm, COL_CENTROID, 230);
            plane_line_a(x1, y1, x1 - arm, y1, COL_CENTROID, 230);
            plane_line_a(x1, y1, x1, y1 - arm, COL_CENTROID, 230);
        }
    }

    /* Closest pair highlighted segment + halos */
    if (g_cp_a >= 0 && g_cp_b >= 0) {
        int ax = g_pts[g_cp_a].x, ay = g_pts[g_cp_a].y;
        int bx = g_pts[g_cp_b].x, by = g_pts[g_cp_b].y;
        plane_glow_line(ax, ay, bx, by, 0xe11d48u, 180, 0xfda4afu, 255);
        plane_circle_a(ax, ay, 8, COL_CLOSEST, 235);
        plane_circle_a(ax, ay, 10, 0xfda4afu, 140);
        plane_circle_a(bx, by, 8, COL_CLOSEST, 235);
        plane_circle_a(bx, by, 10, 0xfda4afu, 140);
    }

    /* Geometric centroid crosshair */
    int cx = g_cent_x, cy = g_cent_y;
    plane_line_a(cx - 10, cy, cx - 3, cy, COL_CENTROID, 240);
    plane_line_a(cx + 3, cy, cx + 10, cy, COL_CENTROID, 240);
    plane_line_a(cx, cy - 10, cx, cy - 3, COL_CENTROID, 240);
    plane_line_a(cx, cy + 3, cx, cy + 10, COL_CENTROID, 240);
    plane_circle_a(cx, cy, 6, COL_CENTROID, 220);
    plane_fill_circle(cx, cy, 2, 0x07150du);
    plane_px(cx, cy, 0x86efacu);
}

static void render_closest_badge(void) {
    if (!g_show_closest || g_cp_a < 0 || g_cp_b < 0) return;
    int ax = g_pts[g_cp_a].x, ay = g_pts[g_cp_a].y;
    int bx = g_pts[g_cp_b].x, by = g_pts[g_cp_b].y;
    char tag[16];
    tag[0] = 0;
    str_append_fixed1(tag, (int)sizeof(tag), g_cp_dist_x10);
    int tw = ag_slen(tag) * 6 + 6;
    int mx = ag_clamp((ax + bx) / 2 + 10, 4, PLANE_W - tw - 4);
    int top_y = ag_min(ay, by) - 16;
    int my = (top_y >= 4) ? top_y : ag_clamp(ag_max(ay, by) + 10, 4, PLANE_H - 15);
    ag_panel(PLANE_X + mx, PLANE_Y + my, tw, 11, 0x160a14u, COL_CLOSEST);
    ag_text(PLANE_X + mx + 3, PLANE_Y + my + 2, tag, 0xfda4afu);
}

static void render_points(void) {
    for (int i = 0; i < g_npts; ++i) {
        int px = g_pts[i].x;
        int py = g_pts[i].y;

        /* Selection reticle in MOVE mode */
        if (g_mode == MODE_MOVE && g_selected == i) {
            plane_circle_a(px, py, 9, 0xfef08au, 240);
            plane_line_a(px - 12, py, px - 7, py, 0xfef08au, 240);
            plane_line_a(px + 7, py, px + 12, py, 0xfef08au, 240);
            plane_line_a(px, py - 12, px, py - 7, 0xfef08au, 240);
            plane_line_a(px, py + 7, px, py + 12, 0xfef08au, 240);
        }

        /* Crisp dark halo + vivid colored ring + luminous white core */
        plane_fill_circle(px, py, 5, 0x070b14u);
        unsigned ring = (g_show_hull && g_on_hull[i]) ? COL_HULL : g_node_rgb[i];
        plane_fill_circle(px, py, 3, ring);
        plane_fill_circle(px, py, 1, 0xffffffu);
    }

    if (g_npts == 0) {
        const char *m1 = "CLICK PLANE TO ADD POINTS";
        const char *m2 = "OR PICK A PRESET ON THE RIGHT";
        ag_text(PLANE_X + (PLANE_W - ag_slen(m1) * 6) / 2, PLANE_Y + PLANE_H / 2 - 10, m1, AG_TEXT);
        ag_text(PLANE_X + (PLANE_W - ag_slen(m2) * 6) / 2, PLANE_Y + PLANE_H / 2 + 4, m2, AG_MUTED);
    }
}

static void render_plane(void) {
    for (int i = 0; i < g_npts; ++i) {
        g_cell_rgb[i] = point_cell_color(g_pts[i].color_id);
        g_node_rgb[i] = point_node_color(g_pts[i].color_id);
    }

    ag_frame(PLANE_X - 1, PLANE_Y - 1, PLANE_W + 2, PLANE_H + 2, AG_BORDER2);

    if (g_show_voronoi && g_npts > 0) {
        render_voronoi();
    } else {
        render_plane_grid();
    }

    render_delaunay();
    render_convex_hull();
    render_mst();
    render_closest_and_centroid();
    render_points();
    render_closest_badge();
}

/* --- BMP Export Helper --- */

static long export_plane_bmp(const char *explicit_path, char *saved_path, int saved_cap) {
    if (explicit_path) {
        long rc = ag_save_bmp_region(explicit_path, PLANE_X, PLANE_Y, PLANE_W, PLANE_H);
        if (rc >= 0 && saved_path) ag_scpy(saved_path, explicit_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/vibegeo.bmp";
    long rc = ag_save_bmp_region(base, PLANE_X, PLANE_Y, PLANE_W, PLANE_H);
    if (rc >= 0) {
        if (saved_path) ag_scpy(saved_path, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/vibegeo-");
            str_append_int(alt, (int)sizeof(alt), n);
            str_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, PLANE_X, PLANE_Y, PLANE_W, PLANE_H);
            if (rc >= 0) {
                if (saved_path) ag_scpy(saved_path, alt, saved_cap);
                return rc;
            }
            if (rc != -VIBE_EEXIST) break;
        }
    }
    return rc;
}

static void trigger_interactive_export(void) {
    char saved[48];
    saved[0] = 0;
    long rc = export_plane_bmp((const char *)0, saved, (int)sizeof(saved));
    char msg[64];
    msg[0] = 0;
    if (rc >= 0) {
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), saved);
        set_toast(msg, 3200u);
    } else {
        str_append(msg, (int)sizeof(msg), "BMP ERR (");
        str_append_int(msg, (int)sizeof(msg), rc);
        str_append(msg, (int)sizeof(msg), ")");
        set_toast(msg, 3200u);
    }
}

/* --- Custom Studio Checkbox Widget --- */

static int draw_overlay_check(int x, int y, int w, int h, const char *label,
                              int *state, unsigned accent,
                              int clicked, int mx, int my) {
    int hit = clicked && ag_hit(mx, my, x, y, w, h);
    if (hit) *state = !(*state);

    int on = *state;
    unsigned bg = on ? ag_blend(AG_PANEL2, accent, 52) : AG_WELL;
    unsigned bd = on ? accent : AG_BORDER;
    ag_panel(x, y, w, h, bg, bd);

    /* Checkbox square */
    int bx = x + 4;
    int by = y + (h - 9) / 2;
    ag_panel(bx, by, 9, 9, on ? accent : AG_PANEL, on ? 0xffffffu : AG_BORDER2);
    if (on) {
        /* Crisp checkmark */
        ag_px(bx + 2, by + 4, 0x090d16u);
        ag_px(bx + 3, by + 5, 0x090d16u);
        ag_px(bx + 4, by + 6, 0x090d16u);
        ag_px(bx + 5, by + 4, 0x090d16u);
        ag_px(bx + 6, by + 3, 0x090d16u);
        ag_px(bx + 7, by + 2, 0x090d16u);
    }

    ag_text_clip(x + 17, y + (h - 7) / 2, w - 20, label, on ? AG_TEXT : AG_MUTED);
    return hit;
}

/* --- Plane Interaction Handler --- */

static void handle_plane_click(int mx, int my) {
    int px = ag_clamp(mx - PLANE_X, 2, PLANE_W - 3);
    int py = ag_clamp(my - PLANE_Y, 2, PLANE_H - 3);

    if (g_mode == MODE_ADD) {
        if (g_npts >= MAX_PTS) {
            set_toast("MAX 32 POINTS REACHED", 2000u);
            return;
        }
        int rc = add_point(px, py);
        if (rc >= 0) {
            recompute_geometry();
        } else if (rc == -2) {
            set_toast("POINT ALREADY AT PIXEL", 1600u);
        }
    } else if (g_mode == MODE_MOVE) {
        if (g_selected < 0) {
            int hit = find_nearest_point(px, py, 24);
            if (hit >= 0) {
                g_selected = hit;
                set_toast("CLICK DESTINATION TO MOVE", 2200u);
            } else {
                set_toast("CLICK NEAR A POINT TO PICK", 1800u);
            }
        } else {
            int dx = g_pts[g_selected].x - px;
            int dy = g_pts[g_selected].y - py;
            if (dx * dx + dy * dy <= 25) {
                g_selected = -1;
            } else {
                g_pts[g_selected].x = px;
                g_pts[g_selected].y = py;
                init_point_orbit(g_selected);
                g_selected = -1;
                recompute_geometry();
            }
        }
    } else if (g_mode == MODE_DEL) {
        int hit = find_nearest_point(px, py, 22);
        if (hit >= 0) {
            delete_point(hit);
        } else {
            set_toast("CLICK NEAR A POINT TO DEL", 1600u);
        }
    }
}

/* --- Studio Chrome & Control Panel --- */

static void render_and_handle_ui(int clicked, int mx, int my) {
    int do_export = 0;

    ag_clear(AG_BG);

    if (clicked && ag_hit(mx, my, PLANE_X, PLANE_Y, PLANE_W, PLANE_H)) {
        handle_plane_click(mx, my);
    }

    /* Right Control Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 171px */

    /* Section 1: Edit Mode */
    ag_text(ix, 31, "MODE", AG_MUTED);
    char pt_hdr[20];
    pt_hdr[0] = 0;
    str_append(pt_hdr, (int)sizeof(pt_hdr), "PTS ");
    str_append_int(pt_hdr, (int)sizeof(pt_hdr), g_npts);
    str_append(pt_hdr, (int)sizeof(pt_hdr), "/32");
    ag_text(ix + iw - ag_slen(pt_hdr) * 6, 31, pt_hdr, AG_ACCENT);

    if (ag_button(ix, 40, 55, 16, "ADD", g_mode == MODE_ADD, AG_ACCENT, clicked, mx, my)) {
        g_mode = MODE_ADD;
        g_selected = -1;
    }
    if (ag_button(ix + 58, 40, 55, 16, "MOVE", g_mode == MODE_MOVE, AG_WARN, clicked, mx, my)) {
        g_mode = MODE_MOVE;
        g_selected = -1;
    }
    if (ag_button(ix + 116, 40, 55, 16, "DEL", g_mode == MODE_DEL, AG_DANGER, clicked, mx, my)) {
        g_mode = MODE_DEL;
        g_selected = -1;
    }

    ag_rect(ix, 58, iw, 1, AG_BORDER);

    /* Section 2: Real-Time Overlays (1-5) + Voronoi Metric Toggle */
    ag_text(ix, 61, "OVERLAYS (1-5)", AG_MUTED);
    ag_text(ix + iw - 42, 61, "METRIC", AG_MUTED);

    draw_overlay_check(ix, 70, 111, 15, "1 VORONOI", &g_show_voronoi,
                       COL_VORONOI, clicked, mx, my);
    if (ag_button(ix + 114, 70, 57, 15,
                  g_metric == METRIC_L2 ? "L2 EUC" : "L1 MAN",
                  g_metric == METRIC_L1,
                  g_metric == METRIC_L2 ? COL_VORONOI : AG_WARN,
                  clicked, mx, my)) {
        g_metric = (g_metric == METRIC_L2) ? METRIC_L1 : METRIC_L2;
    }

    draw_overlay_check(ix, 87, iw, 15, "2 CONVEX HULL", &g_show_hull,
                       COL_HULL, clicked, mx, my);
    draw_overlay_check(ix, 104, iw, 15, "3 DELAUNAY TRI", &g_show_delaunay,
                       COL_DELAUNAY, clicked, mx, my);
    draw_overlay_check(ix, 121, iw, 15, "4 EUCLIDEAN MST", &g_show_mst,
                       COL_MST, clicked, mx, my);
    draw_overlay_check(ix, 138, iw, 15, "5 CLOSEST + CENT", &g_show_closest,
                       COL_CLOSEST, clicked, mx, my);

    ag_rect(ix, 155, iw, 1, AG_BORDER);

    /* Section 3: Presets */
    ag_text(ix, 158, "PRESETS", AG_MUTED);
    ag_text(ix + iw - 42, 158, "P:NEXT", AG_MUTED);

    const unsigned preset_acc[NUM_PRESETS] = {
        AG_ACCENT, COL_VORONOI, AG_OK, AG_WARN
    };
    for (int p = 0; p < NUM_PRESETS; ++p) {
        int bx = ix + (p & 1) * 88;
        int by = 167 + (p >> 1) * 17;
        if (ag_button(bx, by, 83, 15, g_preset_names[p],
                      g_preset == p, preset_acc[p], clicked, mx, my)) {
            load_preset(p);
        }
    }

    ag_rect(ix, 201, iw, 1, AG_BORDER);

    /* Section 4: Drift Animation & Clear */
    if (ag_button(ix, 204, 83, 16,
                  g_drifting ? "DRIFT:ON" : "DRIFT(SP)",
                  g_drifting, g_drifting ? AG_OK : AG_ACCENT, clicked, mx, my)) {
        g_drifting = !g_drifting;
        if (g_drifting) {
            g_selected = -1;
            init_all_orbits();
        }
    }
    if (ag_button(ix + 88, 204, 83, 16, "CLEAR (C)", 0, AG_DANGER, clicked, mx, my)) {
        clear_points();
    }

    ag_rect(ix, 222, iw, 1, AG_BORDER);

    /* Section 5: Live Geometry Telemetry Well */
    ag_panel(ix, 225, iw, 89, AG_WELL, AG_BORDER);
    char line[40];

    /* Row 1: Points & Metric */
    line[0] = 0;
    str_append(line, (int)sizeof(line), "POINTS: ");
    str_append_int(line, (int)sizeof(line), g_npts);
    str_append(line, (int)sizeof(line), "  (");
    str_append(line, (int)sizeof(line), g_metric == METRIC_L2 ? "L2)" : "L1)");
    ag_text_clip(ix + 5, 230, iw - 10, line, AG_TEXT);

    /* Row 2: Hull Vertices */
    line[0] = 0;
    str_append(line, (int)sizeof(line), "HULL VERTS: ");
    str_append_int(line, (int)sizeof(line), g_hull_n);
    ag_text_clip(ix + 5, 242, iw - 10, line, COL_HULL);

    /* Row 3: Hull Area (exact integer or .5) */
    line[0] = 0;
    str_append(line, (int)sizeof(line), "HULL AREA:  ");
    str_append_int(line, (int)sizeof(line), (long)(g_hull_area2 / 2));
    if (g_hull_area2 & 1) str_append(line, (int)sizeof(line), ".5");
    ag_text_clip(ix + 5, 254, iw - 10, line, COL_HULL);

    /* Row 4: Delaunay Triangles */
    line[0] = 0;
    str_append(line, (int)sizeof(line), "TRIANGLES:  ");
    str_append_int(line, (int)sizeof(line), g_tri_n);
    ag_text_clip(ix + 5, 266, iw - 10, line, COL_DELAUNAY);

    /* Row 5: Euclidean MST Length */
    line[0] = 0;
    str_append(line, (int)sizeof(line), "MST LEN:    ");
    if (g_mst_n > 0) {
        str_append_fixed1(line, (int)sizeof(line), g_mst_len_x10);
    } else {
        str_append(line, (int)sizeof(line), "--");
    }
    ag_text_clip(ix + 5, 278, iw - 10, line, COL_MST);

    /* Row 6: Closest Pair Distance */
    line[0] = 0;
    str_append(line, (int)sizeof(line), "CLOSEST:    ");
    if (g_cp_a >= 0) {
        str_append_fixed1(line, (int)sizeof(line), g_cp_dist_x10);
    } else {
        str_append(line, (int)sizeof(line), "--");
    }
    ag_text_clip(ix + 5, 290, iw - 10, line, COL_CLOSEST);

    /* Row 7: Centroid Coordinates */
    line[0] = 0;
    str_append(line, (int)sizeof(line), "CENTROID:   ");
    if (g_has_cent) {
        str_append_int(line, (int)sizeof(line), g_cent_x);
        str_append(line, (int)sizeof(line), ",");
        str_append_int(line, (int)sizeof(line), g_cent_y);
    } else {
        str_append(line, (int)sizeof(line), "--");
    }
    ag_text_clip(ix + 5, 302, iw - 10, line, COL_CENTROID);

    /* Section 6: Export BMP */
    if (ag_button(ix, 317, iw, 18, "EXPORT BMP (S)", 0, AG_OK, clicked, mx, my)) {
        do_export = 1;
    }

    /* Render 440x308 Computational Geometry Plane */
    render_plane();

    if (do_export) {
        trigger_interactive_export();
    }

    /* Topbar & Statusbar */
    long now_ms = vibe_clock_ms();
    int show_toast = (g_toast[0] != 0 && now_ms >= 0 && (unsigned)now_ms < g_toast_until);

    char pill[40];
    pill[0] = 0;
    if (show_toast) {
        ag_scpy(pill, g_toast, (int)sizeof(pill));
    } else {
        str_append(pill, (int)sizeof(pill), g_preset_names[g_preset]);
        str_append(pill, (int)sizeof(pill), g_drifting ? " DRIFT " : " READY ");
        str_append(pill, (int)sizeof(pill), g_metric == METRIC_L2 ? "L2" : "L1");
    }
    ag_topbar("VIBEGEO", "Computational Geometry Sandbox", pill);

    const char *left_stat = show_toast
        ? g_toast
        : "1-5:Layers E:L2/L1 A/M/D:Mode P:Preset Spc:Drift C:Clr S:BMP Q:Quit";
    ag_statusbar(left_stat, g_preset_full[g_preset]);
}

/* --- Buffer Initialization (Interactive vs Headless Self-Test) --- */

static int init_buffers(int open_canvas) {
    if (open_canvas) {
        return ag_init();
    }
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

/* --- CLI Help & Automated Self-Test --- */

static void print_usage(void) {
    vibe_print(
        "VibeGeo - Interactive Computational Geometry Sandbox (640x360)\n"
        "Usage: vibegeo [--help | --self-test]\n"
        "  --help       Print this usage information\n"
        "  --self-test  Verify exact Convex Hull, Delaunay Triangulation,\n"
        "               Closest Pair, Euclidean MST, and Voronoi rendering;\n"
        "               export /home/user/vibegeo-test.bmp and exit 0\n"
        "\n"
        "Interactive Controls:\n"
        "  Click plane  Add / Move / Delete point (up to 32 points)\n"
        "  1-5          Toggle Voronoi, Convex Hull, Delaunay, MST, Closest+Centroid\n"
        "  e            Toggle Voronoi metric (Euclidean L2 / Manhattan L1)\n"
        "  a / m / d    Switch edit mode (Add / Move / Delete)\n"
        "  p / r        Cycle preset / Reset current preset\n"
        "  Space        Toggle gentle orbital drift animation\n"
        "  c            Clear all points\n"
        "  s            Export 24-bit BMP (/home/user/vibegeo.bmp)\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int verify_delaunay_empty_circles(void) {
    long long tri_area2 = 0;
    for (int t = 0; t < g_tri_n; ++t) {
        int a = g_tris[t].a;
        int b = g_tris[t].b;
        int c = g_tris[t].c;
        long long o = orient2d(a, b, c);
        if (o <= 0) return 0;
        tri_area2 += o;
        for (int i = 0; i < g_npts; ++i) {
            if (i == a || i == b || i == c) continue;
            if (incircle_strict(a, b, c, i) > 0) return 0;
        }
    }
    if (tri_area2 != g_hull_area2) return 0;
    return 1;
}

static int run_self_test(void) {
    if (init_buffers(0) < 0) {
        vibe_print("vibegeo: FAIL alloc\n");
        return 1;
    }

    /* 1. Known 5-point configuration: 200x200 square + exact interior center */
    clear_points();
    add_point(120, 54);
    add_point(320, 54);
    add_point(320, 254);
    add_point(120, 254);
    add_point(220, 154); /* interior point */
    recompute_geometry();

    /* Verify exact Convex Hull: 4 corner vertices (interior excluded), area = 40000 */
    if (g_hull_n != 4 || g_hull_area2 != 80000LL || g_on_hull[4] != 0 ||
        !g_on_hull[0] || !g_on_hull[1] || !g_on_hull[2] || !g_on_hull[3]) {
        vibe_print("vibegeo: FAIL convex hull square+center\n");
        return 1;
    }

    /* Verify exact Centroid & Bounding Box */
    if (!g_has_cent || g_cent_x != 220 || g_cent_y != 154 ||
        g_bbox_x0 != 120 || g_bbox_x1 != 320 || g_bbox_y0 != 54 || g_bbox_y1 != 254) {
        vibe_print("vibegeo: FAIL centroid/bbox\n");
        return 1;
    }

    /* Verify exact Closest Pair: center to corner, d^2 = 20000, dist = 141.4 */
    if (g_cp_a < 0 || g_cp_b < 0 || g_cp_d2 != 20000LL || g_cp_dist_x10 != 1414LL) {
        vibe_print("vibegeo: FAIL closest pair square+center\n");
        return 1;
    }

    /* Verify exact Euclidean MST: 4-spoke star, each d^2 = 20000, len = 565.7 */
    if (g_mst_n != 4 || g_mst_len_x10 != 5657LL) {
        vibe_print("vibegeo: FAIL mst square+center\n");
        return 1;
    }
    for (int i = 0; i < g_mst_n; ++i) {
        if (g_mst[i].d2 != 20000LL) {
            vibe_print("vibegeo: FAIL mst edge weight\n");
            return 1;
        }
    }

    /* Verify exact Delaunay Triangulation: 4 triangles, empty circumcircles */
    if (g_tri_n != 4 || !verify_delaunay_empty_circles()) {
        vibe_print("vibegeo: FAIL delaunay square+center\n");
        return 1;
    }

    /* 2. Second known 5-point configuration: trapezoid + interior point (3-4-5 closest pair) */
    clear_points();
    add_point(100, 100); /* 0: A */
    add_point(130, 140); /* 1: B (interior, AB = 50 exact) */
    add_point(250, 140); /* 2: C */
    add_point(250, 220); /* 3: D */
    add_point(100, 220); /* 4: E */
    recompute_geometry();

    /* Hull = A,C,D,E (4 verts, B excluded), area = (120+80)*150/2 = 15000 (area2 = 30000) */
    if (g_hull_n != 4 || g_hull_area2 != 30000LL || g_on_hull[1] != 0) {
        vibe_print("vibegeo: FAIL convex hull trapezoid\n");
        return 1;
    }
    /* Unique closest pair: A-B, d^2 = 2500, dist = 50.0 */
    if (g_cp_d2 != 2500LL || g_cp_dist_x10 != 500LL ||
        !((g_cp_a == 0 && g_cp_b == 1) || (g_cp_a == 1 && g_cp_b == 0))) {
        vibe_print("vibegeo: FAIL closest pair 3-4-5\n");
        return 1;
    }
    /* Unique MST: AB(50) + CD(80) + BE(sqrt(7300)=85.44) + BC(120) = 335.44 -> 3354 */
    if (g_mst_n != 4 || g_mst_len_x10 != 3354LL) {
        vibe_print("vibegeo: FAIL mst asymmetric 5-pt\n");
        return 1;
    }
    if (!verify_delaunay_empty_circles()) {
        vibe_print("vibegeo: FAIL delaunay asymmetric 5-pt\n");
        return 1;
    }

    /* 3. Verify all 4 presets satisfy Delaunay empty-circle + area invariant */
    for (int p = 0; p < NUM_PRESETS; ++p) {
        load_preset(p);
        if (g_npts < 12 || g_hull_n < 3 || g_tri_n < 10 || !verify_delaunay_empty_circles()) {
            vibe_print("vibegeo: FAIL preset geometry\n");
            return 1;
        }
    }

    /* 4. Render Spiral Galaxy with all 5 overlays, verify Voronoi L2 & L1 exactness */
    load_preset(PRESET_SPIRAL);
    g_show_voronoi = 1;
    g_show_hull = 1;
    g_show_delaunay = 1;
    g_show_mst = 1;
    g_show_closest = 1;

    for (int met = 0; met <= 1; ++met) {
        g_metric = met;
        render_and_handle_ui(0, 0, 0);
        /* Cross-check tile-pruned Voronoi strip output on final 4 rows vs exact lookup */
        for (int dy = 0; dy < 4; ++dy) {
            int yy = PLANE_H - 4 + dy;
            for (int x = 0; x < PLANE_W; x += 7) {
                if ((int)g_strip_owner[dy][x] != voronoi_owner_exact(x, yy)) {
                    vibe_print("vibegeo: FAIL voronoi exactness\n");
                    return 1;
                }
            }
        }
    }

    /* Render final showcase scene in Euclidean L2 mode */
    g_metric = METRIC_L2;
    load_preset(PRESET_RANDOM);
    render_and_handle_ui(0, 0, 0);

    /* Verify rendered plane has vivid multi-hue variation */
    int vivid_px = 0, dark_px = 0;
    for (int y = 0; y < PLANE_H; y += 2) {
        for (int x = 0; x < PLANE_W; x += 2) {
            unsigned px = ag_getpx(PLANE_X + x, PLANE_Y + y);
            int r = (int)((px >> 16) & 255u);
            int g = (int)((px >> 8) & 255u);
            int b = (int)(px & 255u);
            int lum = r + g + b;
            if (lum >= 240) ++vivid_px;
            else if (lum <= 140) ++dark_px;
        }
    }
    if (vivid_px < 400 || dark_px < 200) {
        vibe_print("vibegeo: FAIL viewport contrast\n");
        return 1;
    }

    /* 5. Export verified 24-bit BMP snapshot */
    const char *out_path = "/home/user/vibegeo-test.bmp";
    long rc = export_plane_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2];
        hdr[0] = 0;
        hdr[1] = 0;
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibegeo: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibegeo: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibegeo: OK\n");
    return 0;
}

/* --- Main Interactive Studio Loop --- */

int main(int argc, char **argv) {
    if (argc > 1) {
        if (ag_streq(argv[1], "--help") || ag_streq(argv[1], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[1], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibegeo: unknown option\n");
        print_usage();
        return 1;
    }

    if (init_buffers(1) < 0) {
        vibe_print("vibegeo: unable to open 640x360 canvas\n");
        return 1;
    }

    /* Launch with Random Cloud & all 5 real-time geometry overlays active */
    g_mode = MODE_ADD;
    g_metric = METRIC_L2;
    g_drifting = 0;
    g_show_voronoi = 1;
    g_show_hull = 1;
    g_show_delaunay = 1;
    g_show_mst = 1;
    g_show_closest = 1;
    load_preset(PRESET_RANDOM);

    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;
        int do_key_export = 0;

        /* Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k == '1') {
                g_show_voronoi = !g_show_voronoi;
                dirty = 1;
            } else if (k == '2') {
                g_show_hull = !g_show_hull;
                dirty = 1;
            } else if (k == '3') {
                g_show_delaunay = !g_show_delaunay;
                dirty = 1;
            } else if (k == '4') {
                g_show_mst = !g_show_mst;
                dirty = 1;
            } else if (k == '5') {
                g_show_closest = !g_show_closest;
                dirty = 1;
            } else if (k == 'e' || k == 'E') {
                g_metric = (g_metric == METRIC_L2) ? METRIC_L1 : METRIC_L2;
                dirty = 1;
            } else if (k == 'a' || k == 'A') {
                g_mode = MODE_ADD;
                g_selected = -1;
                dirty = 1;
            } else if (k == 'm' || k == 'M') {
                g_mode = MODE_MOVE;
                g_selected = -1;
                dirty = 1;
            } else if (k == 'd' || k == 'D') {
                g_mode = MODE_DEL;
                g_selected = -1;
                dirty = 1;
            } else if (k == 'p' || k == 'P') {
                load_preset((g_preset + 1) % NUM_PRESETS);
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                load_preset(g_preset);
                dirty = 1;
            } else if (k == 'c' || k == 'C') {
                clear_points();
                dirty = 1;
            } else if (k == ' ') {
                g_drifting = !g_drifting;
                if (g_drifting) {
                    g_selected = -1;
                    init_all_orbits();
                }
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                do_key_export = 1;
                dirty = 1;
            }
        }
        if (!running) break;

        /* Poll mouse click */
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long x = vibe_mouse_x();
            long y = vibe_mouse_y();
            if (x < 0 || y < 0) break;
            mx = (int)x;
            my = (int)y;
            clicked = 1;
            dirty = 1;
        }

        /* Expire toast banner cleanly */
        long now = vibe_clock_ms();
        if (g_toast[0] != 0 && now >= 0 && (unsigned)now >= g_toast_until) {
            g_toast[0] = 0;
            dirty = 1;
        }

        /* Gentle orbital drift animation */
        if (g_drifting && g_npts > 0) {
            step_orbital_drift();
            dirty = 1;
        }

        if (dirty) {
            long t0 = vibe_clock_ms();
            render_and_handle_ui(clicked, mx, my);
            if (do_key_export) {
                trigger_interactive_export();
                render_and_handle_ui(0, 0, 0);
            }
            if (ag_present() < 0) break;
            dirty = 0;

            if (g_drifting) {
                long t1 = vibe_clock_ms();
                long dt = (t0 >= 0 && t1 >= t0) ? (t1 - t0) : 0;
                unsigned wait_ms = (dt < 26) ? (unsigned)(30 - dt) : 6u;
                vibe_sleep(wait_ms);
            } else {
                vibe_sleep(24u);
            }
        } else {
            vibe_sleep(24u);
        }
    }

    return 0;
}
