/* VibeMaze - Interactive Maze Generator, Pathfinding Algorithm Visualizer
 * (BFS, A*, Bidirectional BFS, Dijkstra, DFS) & Playable 3D First-Person
 * DDA Raycaster Maze Walker for VibeOS (640x360, pure integer math).
 * Freestanding x86-64 C99; zero host libc; uses art_gfx.h and vibe_util.h. */

#include "art_gfx.h"
#include "vibe_util.h"

/* --- Viewport & Studio Layout (640 x 360) --- */
#define MAZE_W      25
#define MAZE_H      19
#define MAZE_CELLS  (MAZE_W * MAZE_H) /* 475 */
#define CELL_SZ     16

#define VP_X        12
#define VP_Y        32
#define VP_W        (MAZE_W * CELL_SZ) /* 400 */
#define VP_H        (MAZE_H * CELL_SZ) /* 304 */

#define PANEL_X     420
#define PANEL_Y     30
#define PANEL_W     212
#define PANEL_H     308

/* --- Fixed-point math (16.16) --- */
#define FP_SHIFT    16
#define FP_ONE      (1 << FP_SHIFT) /* 65536 */
#define FP_HALF     (FP_ONE >> 1)   /* 32768 */
#define ANG_FULL    4096
#define ANG_MASK    4095
#define ANG_90      1024
#define ANG_180     2048
#define ANG_270     3072
#define PLANE_SCALE 43254 /* 0.66 * 65536 -> exact ~1:1 aspect on 400x304 */
#define INF_COST    30000
#define INF_DIST64  (1LL << 36)

/* --- Modes, Generators, Algorithms, Tools --- */
enum { MODE_2D = 0, MODE_3D = 1 };
enum { GEN_DFS = 0, GEN_PRIM = 1, GEN_BRAID = 2, GEN_COUNT = 3 };
enum { ALG_BFS = 0, ALG_ASTAR = 1, ALG_BIBFS = 2, ALG_DIJK = 3, ALG_DFS = 4, ALG_COUNT = 5 };
enum { TOOL_WALL = 0, TOOL_GOAL = 1, TOOL_START = 2 };
enum { SOLVE_IDLE = 0, SOLVE_RUN = 1, SOLVE_PAUSED = 2, SOLVE_FOUND = 3, SOLVE_NONE = 4 };

/* Quarter-wave sine table (0..90 deg in 64 steps, scaled to 0..65536) */
static const int sin_q65[65] = {
        0,  1608,  3216,  4821,  6424,  8022,  9616, 11204,
    12785, 14359, 15924, 17479, 19024, 20557, 22078, 23586,
    25080, 26558, 28020, 29466, 30893, 32303, 33692, 35062,
    36410, 37736, 39040, 40320, 41576, 42806, 44011, 45190,
    46341, 47464, 48559, 49624, 50660, 51665, 52639, 53581,
    54491, 55368, 56212, 57022, 57798, 58538, 59244, 59914,
    60547, 61145, 61705, 62228, 62714, 63162, 63572, 63944,
    64277, 64571, 64827, 65043, 65220, 65358, 65457, 65516,
    65536
};

static const int dir_dx[4] = { 1, 0, -1, 0 };
static const int dir_dy[4] = { 0, 1, 0, -1 };

static const char *const gen_names[GEN_COUNT] = { "DFS", "PRIM", "BRAID" };
static const char *const gen_full[GEN_COUNT]  = { "DFS Backtrack", "Rand Prim's", "Braided Loops" };
static const char *const alg_names[ALG_COUNT] = { "BFS", "A*", "BiBFS", "DIJK", "DFS" };
static const char *const alg_full[ALG_COUNT]  = {
    "Breadth-First", "A* Manhattan", "Bidirect BFS", "Dijkstra", "Depth-First"
};

/* --- Fixed-point trig & small helpers --- */
static int fp_sin(int ang) {
    int a = ang & ANG_MASK;
    int neg = 0;
    if (a >= ANG_180) { a -= ANG_180; neg = 1; }
    if (a > ANG_90) a = ANG_180 - a;
    if (a >= ANG_90) return neg ? -FP_ONE : FP_ONE;
    int idx = a >> 4;
    int frac = a & 15;
    int v = sin_q65[idx] + (((sin_q65[idx + 1] - sin_q65[idx]) * frac) >> 4);
    return neg ? -v : v;
}

static int fp_cos(int ang) {
    return fp_sin(ang + ANG_90);
}

static void str_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    if (cap > 0) dst[n] = 0;
}

static void str_append_int(char *dst, int cap, long v) {
    char buf[24];
    ag_int_str(buf, v);
    str_append(dst, cap, buf);
}

/* Deterministic xorshift32 PRNG */
static unsigned rng_state = 0x13579bdfu;

static void rng_seed(unsigned s) {
    rng_state = s ? (s * 2654435761u ^ 0x9e3779b9u) : 0x6d2b79f5u;
    if (rng_state == 0u) rng_state = 0x13579bdfu;
}

static unsigned rng_next(void) {
    unsigned x = rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    rng_state = x;
    return x;
}

static int rng_range(int n) {
    if (n <= 1) return 0;
    return (int)(rng_next() % (unsigned)n);
}

/* --- Maze & Solver State --- */
static unsigned char maze[MAZE_H][MAZE_W]; /* 0 = corridor, 1 = wall */
static int start_x = 1, start_y = 1;
static int goal_x = MAZE_W - 2, goal_y = MAZE_H - 2;
static int gen_kind = GEN_BRAID;
static int cur_alg = ALG_ASTAR;
static int click_tool = TOOL_WALL;
static int app_mode = MODE_2D;
static int anim_speed = 5; /* 1..10 */
static unsigned maze_seed = 1042u;
static int level_num = 1;
static int open_cell_count = 0;
static int ref_shortest_len = -1; /* Reference optimal path length via silent A* */

/* Min-heap node for A* / Dijkstra */
typedef struct {
    short cell;
    short f;
    short h;
} HeapNode;

/* Animated 2D Pathfinding Visualizer State */
typedef struct {
    int state;              /* SOLVE_* */
    int alg;                /* ALG_* */
    int visited_cnt;
    int frontier_cnt;
    int path_len;
    int steps_taken;
    long start_ms;
    long elapsed_ms;

    unsigned char vis_a[MAZE_CELLS];    /* 1 = expanded from start */
    unsigned char vis_b[MAZE_CELLS];    /* 1 = expanded from goal (Bi-BFS) */
    unsigned char open_a[MAZE_CELLS];   /* 1 = currently in start frontier */
    unsigned char open_b[MAZE_CELLS];   /* 1 = currently in goal frontier */
    unsigned char on_path[MAZE_CELLS];  /* 1 = on final reconstructed path */
    short dist_a[MAZE_CELLS];
    short dist_b[MAZE_CELLS];
    short parent_a[MAZE_CELLS];
    short parent_b[MAZE_CELLS];
    short order[MAZE_CELLS];            /* expansion sequence number */
    short path_cells[MAZE_CELLS];

    /* Queue / stack / heap storage */
    short qa[MAZE_CELLS * 4];
    int qa_head, qa_tail;
    short qb[MAZE_CELLS * 2];
    int qb_head, qb_tail;

    HeapNode heap[MAZE_CELLS * 4];
    int heap_sz;

    /* Bidirectional BFS optimal meeting tracker */
    int best_meet_len;
    int best_meet_u;
    int best_meet_v;
} Solver;

static Solver sol;

/* Separate lightweight A* breadcrumb path for 3D hint & optimal reference */
static short hint_path[MAZE_CELLS];
static unsigned char hint_mark[MAZE_CELLS];
static int hint_len = -1;
static int hint_from_cell = -1;
static int hint_goal_cell = -1;
static unsigned hint_maze_ver = 0;
static unsigned maze_ver = 1;

/* --- 3D Raycaster & Player State --- */
static int p_x = (1 << FP_SHIFT) + FP_HALF;
static int p_y = (1 << FP_SHIFT) + FP_HALF;
static int p_ang = 0;
static int p_vel_fwd = 0;   /* smooth glide forward/back velocity */
static int p_vel_turn = 0;  /* smooth angular glide velocity */
static int p_steps = 0;
static int p_last_cell = -1;
static long level_start_ms = 0;

static int hint_3d_on = 1;
static int minimap_3d_on = 1;
static int victory_active = 0;
static long victory_start_ms = 0;
static int victory_steps = 0;
static long victory_time_ms = 0;

/* Precomputed textures & raycaster buffers */
static unsigned tex_stone[32][32];
static unsigned tex_gold[32][32];
static int zbuf[VP_W];
static long long floor_row_dist[VP_H];
static unsigned anim_tick = 0;

/* Toast notification */
static char toast_msg[48];
static long toast_until = 0;

static void set_toast(const char *msg, long now_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    toast_until = now_ms + 2600;
}

static inline int cell_idx(int x, int y) { return y * MAZE_W + x; }
static inline int idx_x(int idx) { return idx % MAZE_W; }
static inline int idx_y(int idx) { return idx / MAZE_W; }

/* --- Lightweight Silent A* (for 3D Breadcrumbs & Reference Optimal Length) --- */
static int silent_astar(int sx, int sy, int gx, int gy,
                        short *out_path, unsigned char *out_mark) {
    static short g_cost[MAZE_CELLS];
    static short parent[MAZE_CELLS];
    static unsigned char closed[MAZE_CELLS];
    static HeapNode hp[MAZE_CELLS * 4];
    int hp_sz = 0;

    if (out_mark) vu_memset(out_mark, 0, MAZE_CELLS);
    if (sx < 0 || sx >= MAZE_W || sy < 0 || sy >= MAZE_H) return -1;
    if (gx < 0 || gx >= MAZE_W || gy < 0 || gy >= MAZE_H) return -1;
    if (maze[sy][sx] != 0 || maze[gy][gx] != 0) return -1;

    for (int i = 0; i < MAZE_CELLS; ++i) {
        g_cost[i] = INF_COST;
        parent[i] = -1;
        closed[i] = 0;
    }

    int s_idx = cell_idx(sx, sy);
    int g_idx = cell_idx(gx, gy);
    g_cost[s_idx] = 0;
    short h0 = (short)(ag_abs(sx - gx) + ag_abs(sy - gy));
    hp[hp_sz].cell = (short)s_idx;
    hp[hp_sz].f = h0;
    hp[hp_sz].h = h0;
    ++hp_sz;

    while (hp_sz > 0) {
        HeapNode top = hp[0];
        hp[0] = hp[--hp_sz];
        int pos = 0;
        for (;;) {
            int l = pos * 2 + 1, r = l + 1, best = pos;
            if (l < hp_sz && (hp[l].f < hp[best].f ||
                (hp[l].f == hp[best].f && hp[l].h < hp[best].h))) best = l;
            if (r < hp_sz && (hp[r].f < hp[best].f ||
                (hp[r].f == hp[best].f && hp[r].h < hp[best].h))) best = r;
            if (best == pos) break;
            HeapNode tmp = hp[pos]; hp[pos] = hp[best]; hp[best] = tmp;
            pos = best;
        }

        int u = top.cell;
        if (closed[u]) continue;
        closed[u] = 1;
        if (u == g_idx) break;

        int ux = idx_x(u), uy = idx_y(u);
        int ng = g_cost[u] + 1;
        for (int d = 0; d < 4; ++d) {
            int vx = ux + dir_dx[d], vy = uy + dir_dy[d];
            if (vx <= 0 || vx >= MAZE_W - 1 || vy <= 0 || vy >= MAZE_H - 1) continue;
            if (maze[vy][vx] != 0) continue;
            int v = cell_idx(vx, vy);
            if (closed[v]) continue;
            if (ng < g_cost[v]) {
                g_cost[v] = (short)ng;
                parent[v] = (short)u;
                short hv = (short)(ag_abs(vx - gx) + ag_abs(vy - gy));
                if (hp_sz < MAZE_CELLS * 4) {
                    int c = hp_sz++;
                    hp[c].cell = (short)v;
                    hp[c].f = (short)(ng + hv);
                    hp[c].h = hv;
                    while (c > 0) {
                        int p = (c - 1) >> 1;
                        if (hp[c].f < hp[p].f ||
                            (hp[c].f == hp[p].f && hp[c].h < hp[p].h)) {
                            HeapNode tmp = hp[c]; hp[c] = hp[p]; hp[p] = tmp;
                            c = p;
                        } else break;
                    }
                }
            }
        }
    }

    if (g_cost[g_idx] >= INF_COST) return -1;
    int len = g_cost[g_idx];
    if (out_path || out_mark) {
        int cur = g_idx;
        int k = len;
        while (cur != -1 && k >= 0) {
            if (out_path) out_path[k] = (short)cur;
            if (out_mark) out_mark[cur] = 1;
            if (cur == s_idx) break;
            cur = parent[cur];
            --k;
        }
    }
    return len;
}

static void refresh_maze_metrics(void) {
    int cnt = 0;
    for (int y = 0; y < MAZE_H; ++y)
        for (int x = 0; x < MAZE_W; ++x)
            if (maze[y][x] == 0) ++cnt;
    open_cell_count = cnt;
    ++maze_ver;
    ref_shortest_len = silent_astar(start_x, start_y, goal_x, goal_y,
                                    (short *)0, (unsigned char *)0);
    hint_maze_ver = 0; /* force 3D hint refresh */
}

static void ensure_3d_hint(void) {
    int pcx = ag_clamp(p_x >> FP_SHIFT, 1, MAZE_W - 2);
    int pcy = ag_clamp(p_y >> FP_SHIFT, 1, MAZE_H - 2);
    int pcell = cell_idx(pcx, pcy);
    int gcell = cell_idx(goal_x, goal_y);
    if (hint_maze_ver == maze_ver && hint_from_cell == pcell && hint_goal_cell == gcell)
        return;
    hint_len = silent_astar(pcx, pcy, goal_x, goal_y, hint_path, hint_mark);
    hint_from_cell = pcell;
    hint_goal_cell = gcell;
    hint_maze_ver = maze_ver;
}

/* --- 3D Player Placement --- */
static void reset_player_to_start(void) {
    p_x = (start_x << FP_SHIFT) + FP_HALF;
    p_y = (start_y << FP_SHIFT) + FP_HALF;
    p_vel_fwd = 0;
    p_vel_turn = 0;
    p_steps = 0;
    p_last_cell = cell_idx(start_x, start_y);
    victory_active = 0;
    long now = vibe_clock_ms();
    level_start_ms = (now > 0) ? now : 0;

    /* Face down the longest open corridor (tie-break toward A* first step) */
    ensure_3d_hint();
    int hint_next = (hint_len >= 1) ? (int)hint_path[1] : -1;
    int best_dir = 0;
    int best_score = -1;
    for (int d = 0; d < 4; ++d) {
        int dist = 0;
        int cx = start_x + dir_dx[d];
        int cy = start_y + dir_dy[d];
        while (cx > 0 && cx < MAZE_W - 1 && cy > 0 && cy < MAZE_H - 1 && maze[cy][cx] == 0) {
            ++dist;
            cx += dir_dx[d];
            cy += dir_dy[d];
        }
        if (dist <= 0) continue;
        int score = dist * 4;
        if (cell_idx(start_x + dir_dx[d], start_y + dir_dy[d]) == hint_next) score += 100;
        if (score > best_score) {
            best_score = score;
            best_dir = d;
        }
    }
    /* dir 0: E (0), 1: S (1024), 2: W (2048), 3: N (3072) */
    p_ang = (best_dir * ANG_90) & ANG_MASK;
}

/* --- Maze Generators (25 x 19) --- */
static void maze_fill_walls(void) {
    for (int y = 0; y < MAZE_H; ++y)
        for (int x = 0; x < MAZE_W; ++x)
            maze[y][x] = 1;
}

static void generate_dfs_backtracker(void) {
    static unsigned char st_x[MAZE_CELLS];
    static unsigned char st_y[MAZE_CELLS];
    int top = 0;

    maze_fill_walls();
    maze[1][1] = 0;
    st_x[top] = 1;
    st_y[top] = 1;
    ++top;

    while (top > 0) {
        int cx = st_x[top - 1];
        int cy = st_y[top - 1];
        int nb[4];
        int ncnt = 0;
        for (int d = 0; d < 4; ++d) {
            int nx = cx + dir_dx[d] * 2;
            int ny = cy + dir_dy[d] * 2;
            if (nx > 0 && nx < MAZE_W - 1 && ny > 0 && ny < MAZE_H - 1 && maze[ny][nx] == 1) {
                nb[ncnt++] = d;
            }
        }
        if (ncnt > 0) {
            int d = nb[rng_range(ncnt)];
            int mx = cx + dir_dx[d];
            int my = cy + dir_dy[d];
            int nx = cx + dir_dx[d] * 2;
            int ny = cy + dir_dy[d] * 2;
            maze[my][mx] = 0;
            maze[ny][nx] = 0;
            st_x[top] = (unsigned char)nx;
            st_y[top] = (unsigned char)ny;
            ++top;
        } else {
            --top;
        }
    }
}

typedef struct {
    unsigned char wx, wy;
    unsigned char nx, ny;
} PrimEdge;

static void generate_randomized_prim(void) {
    static PrimEdge front[MAZE_CELLS * 4];
    int fcnt = 0;

    maze_fill_walls();
    int sx = 11, sy = 9; /* central seed produces organic radial branching */
    maze[sy][sx] = 0;
    for (int d = 0; d < 4; ++d) {
        int nx = sx + dir_dx[d] * 2;
        int ny = sy + dir_dy[d] * 2;
        if (nx > 0 && nx < MAZE_W - 1 && ny > 0 && ny < MAZE_H - 1) {
            front[fcnt].wx = (unsigned char)(sx + dir_dx[d]);
            front[fcnt].wy = (unsigned char)(sy + dir_dy[d]);
            front[fcnt].nx = (unsigned char)nx;
            front[fcnt].ny = (unsigned char)ny;
            ++fcnt;
        }
    }

    while (fcnt > 0) {
        int pick = rng_range(fcnt);
        PrimEdge e = front[pick];
        front[pick] = front[--fcnt];
        if (maze[e.ny][e.nx] == 0) continue;

        maze[e.wy][e.wx] = 0;
        maze[e.ny][e.nx] = 0;
        for (int d = 0; d < 4; ++d) {
            int nx = (int)e.nx + dir_dx[d] * 2;
            int ny = (int)e.ny + dir_dy[d] * 2;
            if (nx > 0 && nx < MAZE_W - 1 && ny > 0 && ny < MAZE_H - 1 &&
                maze[ny][nx] == 1 && fcnt < MAZE_CELLS * 4) {
                front[fcnt].wx = (unsigned char)((int)e.nx + dir_dx[d]);
                front[fcnt].wy = (unsigned char)((int)e.ny + dir_dy[d]);
                front[fcnt].nx = (unsigned char)nx;
                front[fcnt].ny = (unsigned char)ny;
                ++fcnt;
            }
        }
    }
}

static void generate_braided_loops(void) {
    /* Start with a perfect DFS spanning-tree maze */
    generate_dfs_backtracker();

    /* Pass 1: braid ~65% of dead ends into loops */
    for (int y = 1; y < MAZE_H - 1; y += 2) {
        for (int x = 1; x < MAZE_W - 1; x += 2) {
            int open_nb = 0;
            int closed_dirs[4];
            int ccnt = 0;
            for (int d = 0; d < 4; ++d) {
                int wx = x + dir_dx[d], wy = y + dir_dy[d];
                int nx = x + dir_dx[d] * 2, ny = y + dir_dy[d] * 2;
                if (maze[wy][wx] == 0) {
                    ++open_nb;
                } else if (nx > 0 && nx < MAZE_W - 1 && ny > 0 && ny < MAZE_H - 1) {
                    closed_dirs[ccnt++] = d;
                }
            }
            if (open_nb == 1 && ccnt > 0 && rng_range(100) < 65) {
                int d = closed_dirs[rng_range(ccnt)];
                maze[y + dir_dy[d]][x + dir_dx[d]] = 0;
            }
        }
    }

    /* Pass 2: carve ~18 extra internal divider walls for rich multi-route cycles */
    int carved = 0;
    for (int tries = 0; tries < 240 && carved < 18; ++tries) {
        int x = 1 + rng_range(MAZE_W - 2);
        int y = 1 + rng_range(MAZE_H - 2);
        if (maze[y][x] != 1) continue;
        /* Only carve walls separating two corridors (never create 2x2 open rooms) */
        int horiz_sep = ((x & 1) == 0 && (y & 1) == 1 &&
                         maze[y][x - 1] == 0 && maze[y][x + 1] == 0 &&
                         maze[y - 1][x] == 1 && maze[y + 1][x] == 1);
        int vert_sep  = ((x & 1) == 1 && (y & 1) == 0 &&
                         maze[y - 1][x] == 0 && maze[y + 1][x] == 0 &&
                         maze[y][x - 1] == 1 && maze[y][x + 1] == 1);
        if (horiz_sep || vert_sep) {
            maze[y][x] = 0;
            ++carved;
        }
    }
}

static void solver_reset(void) {
    sol.state = SOLVE_IDLE;
    sol.alg = cur_alg;
    sol.visited_cnt = 0;
    sol.frontier_cnt = 0;
    sol.path_len = 0;
    sol.steps_taken = 0;
    sol.start_ms = 0;
    sol.elapsed_ms = 0;
    sol.qa_head = 0;
    sol.qa_tail = 0;
    sol.qb_head = 0;
    sol.qb_tail = 0;
    sol.heap_sz = 0;
    sol.best_meet_len = INF_COST;
    sol.best_meet_u = -1;
    sol.best_meet_v = -1;

    vu_memset(sol.vis_a, 0, MAZE_CELLS);
    vu_memset(sol.vis_b, 0, MAZE_CELLS);
    vu_memset(sol.open_a, 0, MAZE_CELLS);
    vu_memset(sol.open_b, 0, MAZE_CELLS);
    vu_memset(sol.on_path, 0, MAZE_CELLS);
    for (int i = 0; i < MAZE_CELLS; ++i) {
        sol.dist_a[i] = INF_COST;
        sol.dist_b[i] = INF_COST;
        sol.parent_a[i] = -1;
        sol.parent_b[i] = -1;
        sol.order[i] = 0;
    }
}

static void generate_maze(int kind, unsigned seed) {
    gen_kind = kind % GEN_COUNT;
    maze_seed = seed;
    rng_seed(seed);

    if (gen_kind == GEN_DFS) generate_dfs_backtracker();
    else if (gen_kind == GEN_PRIM) generate_randomized_prim();
    else generate_braided_loops();

    /* Enforce solid outer border and open Start/Goal */
    for (int x = 0; x < MAZE_W; ++x) { maze[0][x] = 1; maze[MAZE_H - 1][x] = 1; }
    for (int y = 0; y < MAZE_H; ++y) { maze[y][0] = 1; maze[y][MAZE_W - 1] = 1; }

    start_x = 1; start_y = 1;
    goal_x = MAZE_W - 2; goal_y = MAZE_H - 2;
    maze[start_y][start_x] = 0;
    maze[goal_y][goal_x] = 0;

    refresh_maze_metrics();
    solver_reset();
    reset_player_to_start();
}

/* --- Step-by-Step Animated Pathfinding Engine --- */
static void sol_heap_push(short cell, short f, short h) {
    if (sol.heap_sz >= MAZE_CELLS * 4) return;
    int c = sol.heap_sz++;
    sol.heap[c].cell = cell;
    sol.heap[c].f = f;
    sol.heap[c].h = h;
    while (c > 0) {
        int p = (c - 1) >> 1;
        if (sol.heap[c].f < sol.heap[p].f ||
            (sol.heap[c].f == sol.heap[p].f && sol.heap[c].h < sol.heap[p].h)) {
            HeapNode tmp = sol.heap[c];
            sol.heap[c] = sol.heap[p];
            sol.heap[p] = tmp;
            c = p;
        } else break;
    }
}

static HeapNode sol_heap_pop(void) {
    HeapNode top = sol.heap[0];
    sol.heap[0] = sol.heap[--sol.heap_sz];
    int pos = 0;
    for (;;) {
        int l = pos * 2 + 1, r = l + 1, best = pos;
        if (l < sol.heap_sz && (sol.heap[l].f < sol.heap[best].f ||
            (sol.heap[l].f == sol.heap[best].f && sol.heap[l].h < sol.heap[best].h)))
            best = l;
        if (r < sol.heap_sz && (sol.heap[r].f < sol.heap[best].f ||
            (sol.heap[r].f == sol.heap[best].f && sol.heap[r].h < sol.heap[best].h)))
            best = r;
        if (best == pos) break;
        HeapNode tmp = sol.heap[pos];
        sol.heap[pos] = sol.heap[best];
        sol.heap[best] = tmp;
        pos = best;
    }
    return top;
}

static void sol_count_frontier(void) {
    int f = 0;
    for (int i = 0; i < MAZE_CELLS; ++i)
        if (sol.open_a[i] || sol.open_b[i]) ++f;
    sol.frontier_cnt = f;
}

static void sol_reconstruct_single(int g_idx) {
    static short rev[MAZE_CELLS];
    int n = 0;
    int cur = g_idx;
    int s_idx = cell_idx(start_x, start_y);
    while (cur != -1 && n < MAZE_CELLS) {
        rev[n++] = (short)cur;
        if (cur == s_idx) break;
        cur = sol.parent_a[cur];
    }
    sol.path_len = (n > 0) ? (n - 1) : 0;
    for (int i = 0; i < n; ++i) {
        short c = rev[n - 1 - i];
        sol.path_cells[i] = c;
        sol.on_path[c] = 1;
    }
}

static void sol_reconstruct_bibfs(void) {
    /* Path: start -> ... -> best_meet_u -> best_meet_v -> ... -> goal
     * (If best_meet_u == best_meet_v, do not duplicate the meeting cell.) */
    static short left_rev[MAZE_CELLS];
    int ln = 0;
    int cur = sol.best_meet_u;
    int s_idx = cell_idx(start_x, start_y);
    int g_idx = cell_idx(goal_x, goal_y);

    while (cur != -1 && ln < MAZE_CELLS) {
        left_rev[ln++] = (short)cur;
        if (cur == s_idx) break;
        cur = sol.parent_a[cur];
    }

    int total = 0;
    for (int i = ln - 1; i >= 0 && total < MAZE_CELLS; --i) {
        sol.path_cells[total++] = left_rev[i];
        sol.on_path[left_rev[i]] = 1;
    }

    cur = (sol.best_meet_v == sol.best_meet_u) ? sol.parent_b[sol.best_meet_v] : sol.best_meet_v;
    while (cur != -1 && total < MAZE_CELLS) {
        sol.path_cells[total++] = (short)cur;
        sol.on_path[cur] = 1;
        if (cur == g_idx) break;
        cur = sol.parent_b[cur];
    }
    sol.path_len = (total > 0) ? (total - 1) : 0;
}

static void solver_start(int alg) {
    cur_alg = alg % ALG_COUNT;
    solver_reset();
    sol.alg = cur_alg;
    sol.state = SOLVE_RUN;
    long now = vibe_clock_ms();
    sol.start_ms = (now > 0) ? now : 0;
    sol.elapsed_ms = 0;

    int s_idx = cell_idx(start_x, start_y);
    int g_idx = cell_idx(goal_x, goal_y);

    if (maze[start_y][start_x] != 0 || maze[goal_y][goal_x] != 0) {
        sol.state = SOLVE_NONE;
        return;
    }
    if (s_idx == g_idx) {
        sol.vis_a[s_idx] = 1;
        sol.on_path[s_idx] = 1;
        sol.path_cells[0] = (short)s_idx;
        sol.visited_cnt = 1;
        sol.path_len = 0;
        sol.state = SOLVE_FOUND;
        return;
    }

    if (sol.alg == ALG_BFS) {
        sol.dist_a[s_idx] = 0;
        sol.open_a[s_idx] = 1;
        sol.qa[sol.qa_tail++] = (short)s_idx;
    } else if (sol.alg == ALG_ASTAR || sol.alg == ALG_DIJK) {
        sol.dist_a[s_idx] = 0;
        sol.open_a[s_idx] = 1;
        short h0 = (sol.alg == ALG_ASTAR)
            ? (short)(ag_abs(start_x - goal_x) + ag_abs(start_y - goal_y))
            : 0;
        sol_heap_push((short)s_idx, h0, h0);
    } else if (sol.alg == ALG_BIBFS) {
        sol.dist_a[s_idx] = 0;
        sol.open_a[s_idx] = 1;
        sol.qa[sol.qa_tail++] = (short)s_idx;
        sol.dist_b[g_idx] = 0;
        sol.open_b[g_idx] = 1;
        sol.qb[sol.qb_tail++] = (short)g_idx;
    } else { /* ALG_DFS */
        sol.dist_a[s_idx] = 0;
        sol.open_a[s_idx] = 1;
        sol.qa[sol.qa_tail++] = (short)s_idx;
    }
    sol_count_frontier();
}

/* Advance active solver by exactly one node expansion. Returns 1 if progressed. */
static int solver_step(void) {
    if (sol.state != SOLVE_RUN && sol.state != SOLVE_PAUSED) return 0;

    int g_idx = cell_idx(goal_x, goal_y);
    long now = vibe_clock_ms();
    if (now >= sol.start_ms) sol.elapsed_ms = now - sol.start_ms;

    if (sol.alg == ALG_BFS) {
        if (sol.qa_head >= sol.qa_tail) {
            sol.state = SOLVE_NONE;
            sol_count_frontier();
            return 0;
        }
        int u = sol.qa[sol.qa_head++];
        sol.open_a[u] = 0;
        sol.vis_a[u] = 1;
        ++sol.visited_cnt;
        ++sol.steps_taken;
        sol.order[u] = (short)sol.visited_cnt;

        if (u == g_idx) {
            sol_reconstruct_single(g_idx);
            sol.state = SOLVE_FOUND;
            sol_count_frontier();
            return 1;
        }

        int ux = idx_x(u), uy = idx_y(u);
        for (int d = 0; d < 4; ++d) {
            int vx = ux + dir_dx[d], vy = uy + dir_dy[d];
            if (vx <= 0 || vx >= MAZE_W - 1 || vy <= 0 || vy >= MAZE_H - 1) continue;
            if (maze[vy][vx] != 0) continue;
            int v = cell_idx(vx, vy);
            if (sol.dist_a[v] < INF_COST) continue;
            sol.dist_a[v] = (short)(sol.dist_a[u] + 1);
            sol.parent_a[v] = (short)u;
            sol.open_a[v] = 1;
            if (sol.qa_tail < MAZE_CELLS * 4) sol.qa[sol.qa_tail++] = (short)v;
        }
        sol_count_frontier();
        return 1;
    }

    if (sol.alg == ALG_ASTAR || sol.alg == ALG_DIJK) {
        int u = -1;
        while (sol.heap_sz > 0) {
            HeapNode top = sol_heap_pop();
            if (!sol.vis_a[top.cell]) { u = top.cell; break; }
        }
        if (u < 0) {
            sol.state = SOLVE_NONE;
            sol_count_frontier();
            return 0;
        }
        sol.open_a[u] = 0;
        sol.vis_a[u] = 1;
        ++sol.visited_cnt;
        ++sol.steps_taken;
        sol.order[u] = (short)sol.visited_cnt;

        if (u == g_idx) {
            sol_reconstruct_single(g_idx);
            sol.state = SOLVE_FOUND;
            sol_count_frontier();
            return 1;
        }

        int ux = idx_x(u), uy = idx_y(u);
        int ng = sol.dist_a[u] + 1;
        for (int d = 0; d < 4; ++d) {
            int vx = ux + dir_dx[d], vy = uy + dir_dy[d];
            if (vx <= 0 || vx >= MAZE_W - 1 || vy <= 0 || vy >= MAZE_H - 1) continue;
            if (maze[vy][vx] != 0) continue;
            int v = cell_idx(vx, vy);
            if (sol.vis_a[v]) continue;
            if (ng < sol.dist_a[v]) {
                sol.dist_a[v] = (short)ng;
                sol.parent_a[v] = (short)u;
                sol.open_a[v] = 1;
                short hv = (sol.alg == ALG_ASTAR)
                    ? (short)(ag_abs(vx - goal_x) + ag_abs(vy - goal_y))
                    : 0;
                sol_heap_push((short)v, (short)(ng + hv), hv);
            }
        }
        sol_count_frontier();
        return 1;
    }

    if (sol.alg == ALG_BIBFS) {
        int min_a = (sol.qa_head < sol.qa_tail) ? sol.dist_a[sol.qa[sol.qa_head]] : INF_COST;
        int min_b = (sol.qb_head < sol.qb_tail) ? sol.dist_b[sol.qb[sol.qb_head]] : INF_COST;

        /* Optimal termination check: once shortest meeting <= lower bound on
         * any remaining unexpanded pair, we are 100% guaranteed exact shortest path */
        if (sol.best_meet_len < INF_COST && sol.best_meet_len <= min_a + min_b) {
            sol_reconstruct_bibfs();
            sol.state = SOLVE_FOUND;
            sol_count_frontier();
            return 1;
        }
        if (sol.qa_head >= sol.qa_tail || sol.qb_head >= sol.qb_tail) {
            if (sol.best_meet_len < INF_COST) {
                sol_reconstruct_bibfs();
                sol.state = SOLVE_FOUND;
            } else {
                sol.state = SOLVE_NONE;
            }
            sol_count_frontier();
            return 1;
        }

        /* Expand whichever side currently has the smaller frontier depth */
        if (min_a <= min_b) {
            int u = sol.qa[sol.qa_head++];
            sol.open_a[u] = 0;
            sol.vis_a[u] = 1;
            ++sol.visited_cnt;
            ++sol.steps_taken;
            sol.order[u] = (short)sol.visited_cnt;

            if (sol.dist_b[u] < INF_COST) {
                int cand = sol.dist_a[u] + sol.dist_b[u];
                if (cand < sol.best_meet_len) {
                    sol.best_meet_len = cand;
                    sol.best_meet_u = u;
                    sol.best_meet_v = u;
                }
            }
            int ux = idx_x(u), uy = idx_y(u);
            for (int d = 0; d < 4; ++d) {
                int vx = ux + dir_dx[d], vy = uy + dir_dy[d];
                if (vx <= 0 || vx >= MAZE_W - 1 || vy <= 0 || vy >= MAZE_H - 1) continue;
                if (maze[vy][vx] != 0) continue;
                int v = cell_idx(vx, vy);
                if (sol.dist_a[v] >= INF_COST) {
                    sol.dist_a[v] = (short)(sol.dist_a[u] + 1);
                    sol.parent_a[v] = (short)u;
                    sol.open_a[v] = 1;
                    if (sol.qa_tail < MAZE_CELLS * 4) sol.qa[sol.qa_tail++] = (short)v;
                }
                if (sol.dist_b[v] < INF_COST) {
                    int cand = sol.dist_a[u] + 1 + sol.dist_b[v];
                    if (cand < sol.best_meet_len) {
                        sol.best_meet_len = cand;
                        sol.best_meet_u = u;
                        sol.best_meet_v = v;
                    }
                }
            }
        } else {
            int v = sol.qb[sol.qb_head++];
            sol.open_b[v] = 0;
            sol.vis_b[v] = 1;
            ++sol.visited_cnt;
            ++sol.steps_taken;
            sol.order[v] = (short)sol.visited_cnt;

            if (sol.dist_a[v] < INF_COST) {
                int cand = sol.dist_a[v] + sol.dist_b[v];
                if (cand < sol.best_meet_len) {
                    sol.best_meet_len = cand;
                    sol.best_meet_u = v;
                    sol.best_meet_v = v;
                }
            }
            int vx = idx_x(v), vy = idx_y(v);
            for (int d = 0; d < 4; ++d) {
                int ux = vx + dir_dx[d], uy = vy + dir_dy[d];
                if (ux <= 0 || ux >= MAZE_W - 1 || uy <= 0 || uy >= MAZE_H - 1) continue;
                if (maze[uy][ux] != 0) continue;
                int u = cell_idx(ux, uy);
                if (sol.dist_b[u] >= INF_COST) {
                    sol.dist_b[u] = (short)(sol.dist_b[v] + 1);
                    sol.parent_b[u] = (short)v;
                    sol.open_b[u] = 1;
                    if (sol.qb_tail < MAZE_CELLS * 2) sol.qb[sol.qb_tail++] = (short)u;
                }
                if (sol.dist_a[u] < INF_COST) {
                    int cand = sol.dist_a[u] + 1 + sol.dist_b[v];
                    if (cand < sol.best_meet_len) {
                        sol.best_meet_len = cand;
                        sol.best_meet_u = u;
                        sol.best_meet_v = v;
                    }
                }
            }
        }

        min_a = (sol.qa_head < sol.qa_tail) ? sol.dist_a[sol.qa[sol.qa_head]] : INF_COST;
        min_b = (sol.qb_head < sol.qb_tail) ? sol.dist_b[sol.qb[sol.qb_head]] : INF_COST;
        if (sol.best_meet_len < INF_COST && sol.best_meet_len <= min_a + min_b) {
            sol_reconstruct_bibfs();
            sol.state = SOLVE_FOUND;
        }
        sol_count_frontier();
        return 1;
    }

    /* ALG_DFS: explicit LIFO stack (order N, W, E, S for distinctive winding paths) */
    {
        int u = -1;
        while (sol.qa_tail > 0) {
            int cand = sol.qa[--sol.qa_tail];
            if (!sol.vis_a[cand]) { u = cand; break; }
        }
        if (u < 0) {
            sol.state = SOLVE_NONE;
            sol_count_frontier();
            return 0;
        }
        sol.open_a[u] = 0;
        sol.vis_a[u] = 1;
        ++sol.visited_cnt;
        ++sol.steps_taken;
        sol.order[u] = (short)sol.visited_cnt;

        if (u == g_idx) {
            sol_reconstruct_single(g_idx);
            sol.state = SOLVE_FOUND;
            sol_count_frontier();
            return 1;
        }

        static const int dfs_order[4] = { 1, 0, 2, 3 };
        int ux = idx_x(u), uy = idx_y(u);
        for (int k = 0; k < 4; ++k) {
            int d = dfs_order[k];
            int vx = ux + dir_dx[d], vy = uy + dir_dy[d];
            if (vx <= 0 || vx >= MAZE_W - 1 || vy <= 0 || vy >= MAZE_H - 1) continue;
            if (maze[vy][vx] != 0) continue;
            int v = cell_idx(vx, vy);
            if (sol.vis_a[v]) continue;
            sol.parent_a[v] = (short)u;
            sol.dist_a[v] = (short)(sol.dist_a[u] + 1);
            sol.open_a[v] = 1;
            if (sol.qa_tail < MAZE_CELLS * 4) sol.qa[sol.qa_tail++] = (short)v;
        }
        sol_count_frontier();
        return 1;
    }
}

static void solver_run_instant(int alg) {
    solver_start(alg);
    int guard = MAZE_CELLS * 8;
    while (sol.state == SOLVE_RUN && guard-- > 0) {
        solver_step();
    }
}

/* --- Procedural 32x32 Architectural Stone & Gold-Trim Wall Textures --- */
static void init_textures_and_luts(void) {
    for (int y = 0; y < 32; ++y) {
        int brick_row = y >> 3; /* 4 courses of 8px tall stone blocks */
        int row_y = y & 7;
        int x_off = (brick_row & 1) ? 8 : 0;
        for (int x = 0; x < 32; ++x) {
            int bx = (x + x_off) & 15;
            unsigned h = (unsigned)((x * 37 + y * 91 + brick_row * 13) ^ (x * y * 7));
            int grain = (int)((h * 2654435761u) >> 28) - 8; /* -8..+7 */

            int r = 74 + grain;
            int g = 92 + grain;
            int b = 122 + grain;

            /* Subtle variation per stone block */
            int block_id = ((x + x_off) >> 4) + brick_row * 3;
            int tint = ((block_id * 19) & 15) - 7;
            r += tint; g += tint; b += tint + 4;

            /* Mortar joints */
            if (row_y == 0 || bx == 0) {
                r = 32; g = 40; b = 56;
            } else if (row_y == 1 || bx == 1) {
                /* Top/left crisp stone bevel highlight */
                r += 18; g += 22; b += 28;
            } else if (row_y == 7 || bx == 15) {
                /* Bottom/right bevel shadow */
                r -= 16; g -= 18; b -= 20;
            }

            /* Architectural top cornice & bottom baseboard trim */
            if (y == 0 || y == 1 || y == 30 || y == 31) {
                r = 46; g = 58; b = 78;
            } else if (y == 2 || y == 29) {
                r += 14; g += 20; b += 30;
            }

            tex_stone[y][x] = ag_rgb(r, g, b);

            /* Gold-accented stone near the Goal chamber */
            int gr = r + 14, gg = g + 6, gb = b - 10;
            if (y == 4 || y == 5 || y == 26 || y == 27) {
                gr = 235; gg = 178; gb = 48;
                if (((x + y) & 3) == 0) { gr = 255; gg = 228; gb = 130; }
            } else if (y == 3 || y == 6 || y == 25 || y == 28) {
                gr = 110; gg = 80; gb = 24;
            }
            tex_gold[y][x] = ag_rgb(gr, gg, gb);
        }
    }

    int half_h = VP_H >> 1;
    floor_row_dist[0] = INF_DIST64;
    for (int dy = 1; dy < VP_H; ++dy) {
        floor_row_dist[dy] = ((long long)VP_H * FP_ONE) / (2LL * dy);
    }
    (void)half_h;
}

/* --- 2D Algorithm Lab Renderer --- */
static void render_2d_maze(void) {
    /* Subtle dark background well */
    ag_rect(VP_X, VP_Y, VP_W, VP_H, 0x0a0f18u);

    int pulse = (int)(anim_tick & 31u);
    if (pulse > 15) pulse = 31 - pulse; /* 0..15 triangle wave */

    /* Draw every cell in 25x19 grid */
    for (int y = 0; y < MAZE_H; ++y) {
        for (int x = 0; x < MAZE_W; ++x) {
            int cx = VP_X + x * CELL_SZ;
            int cy = VP_Y + y * CELL_SZ;
            int idx = cell_idx(x, y);

            if (maze[y][x] != 0) {
                /* Beveled architectural stone wall cell */
                int is_border = (x == 0 || x == MAZE_W - 1 || y == 0 || y == MAZE_H - 1);
                unsigned base = is_border ? 0x1e293bu : 0x28364fu;
                unsigned hi   = is_border ? 0x2d3c56u : 0x3b4f70u;
                unsigned lo   = 0x141c2bu;
                ag_rect(cx, cy, CELL_SZ, CELL_SZ, base);
                ag_rect(cx, cy, CELL_SZ, 1, hi);
                ag_rect(cx, cy, 1, CELL_SZ, hi);
                ag_rect(cx, cy + CELL_SZ - 1, CELL_SZ, 1, lo);
                ag_rect(cx + CELL_SZ - 1, cy, 1, CELL_SZ, lo);
                /* Subtle inner masonry groove */
                ag_rect(cx + 3, cy + 7, CELL_SZ - 6, 1, 0x1b2639u);
            } else {
                /* Floor cell base */
                unsigned floor_c = ((x + y) & 1) ? 0x0e1522u : 0x111928u;

                /* Visited cell coloring (tailored per algorithm!) */
                if (sol.vis_a[idx] && sol.vis_b[idx]) {
                    floor_c = 0x7c3aedu; /* Bi-BFS meeting collision glow */
                } else if (sol.vis_a[idx]) {
                    if (sol.alg == ALG_DIJK) {
                        /* Distance contour gradient (teal -> emerald -> warm gold) */
                        int d = ag_clamp(sol.dist_a[idx] * 4, 0, 220);
                        int hue = 195 - (d * 140) / 220;
                        floor_c = ag_blend(0x0f1726u, ag_hsv(hue, 185, 195), 145);
                    } else {
                        int age = sol.visited_cnt - sol.order[idx];
                        int fresh = ag_clamp(255 - age * 8, 90, 220);
                        unsigned tint = (sol.alg == ALG_DFS) ? 0x6366f1u : 0x1d4ed8u;
                        floor_c = ag_blend(0x101c34u, tint, fresh);
                    }
                } else if (sol.vis_b[idx]) {
                    /* Bi-BFS goal-side wave in vibrant violet/magenta */
                    int age = sol.visited_cnt - sol.order[idx];
                    int fresh = ag_clamp(255 - age * 8, 95, 225);
                    floor_c = ag_blend(0x1f1135u, 0xc026d3u, fresh);
                }

                ag_rect(cx, cy, CELL_SZ, CELL_SZ, floor_c);

                /* Frontier wave cells: bright energetic ring/fill */
                if (sol.open_a[idx] || sol.open_b[idx]) {
                    unsigned fc = sol.open_b[idx] ? 0xf472b6u : 0xf59e0bu;
                    if (sol.open_a[idx] && sol.open_b[idx]) fc = 0xfef08au;
                    int alpha = 155 + pulse * 6;
                    ag_rect_a(cx + 2, cy + 2, CELL_SZ - 4, CELL_SZ - 4, fc, alpha);
                    ag_frame(cx + 1, cy + 1, CELL_SZ - 2, CELL_SZ - 2, fc);
                }

                /* Final shortest/found path subtle cell glow */
                if (sol.on_path[idx]) {
                    ag_rect_a(cx + 1, cy + 1, CELL_SZ - 2, CELL_SZ - 2, 0x06b6d4u, 110 + pulse * 4);
                }
            }
        }
    }

    /* Draw continuous glowing cyan path spine over path cells */
    if (sol.state == SOLVE_FOUND && sol.path_len > 0) {
        int count = sol.path_len + 1;
        /* Soft cyan outer glow */
        for (int i = 0; i + 1 < count; ++i) {
            int c0 = sol.path_cells[i], c1 = sol.path_cells[i + 1];
            int x0 = VP_X + idx_x(c0) * CELL_SZ + (CELL_SZ >> 1);
            int y0 = VP_Y + idx_y(c0) * CELL_SZ + (CELL_SZ >> 1);
            int x1 = VP_X + idx_x(c1) * CELL_SZ + (CELL_SZ >> 1);
            int y1 = VP_Y + idx_y(c1) * CELL_SZ + (CELL_SZ >> 1);
            ag_thick_line(x0, y0, x1, y1, 3, 0x0891b2u);
        }
        /* Bright electric cyan core */
        for (int i = 0; i + 1 < count; ++i) {
            int c0 = sol.path_cells[i], c1 = sol.path_cells[i + 1];
            int x0 = VP_X + idx_x(c0) * CELL_SZ + (CELL_SZ >> 1);
            int y0 = VP_Y + idx_y(c0) * CELL_SZ + (CELL_SZ >> 1);
            int x1 = VP_X + idx_x(c1) * CELL_SZ + (CELL_SZ >> 1);
            int y1 = VP_Y + idx_y(c1) * CELL_SZ + (CELL_SZ >> 1);
            ag_thick_line(x0, y0, x1, y1, 1, 0x67e8f9u);
            ag_line(x0, y0, x1, y1, 0xe0faffu);
        }
    }

    /* Draw Start beacon (radiant emerald green) */
    {
        int sx = VP_X + start_x * CELL_SZ;
        int sy = VP_Y + start_y * CELL_SZ;
        ag_rect(sx + 1, sy + 1, CELL_SZ - 2, CELL_SZ - 2, 0x15803du);
        ag_rect(sx + 3, sy + 3, CELL_SZ - 6, CELL_SZ - 6, 0x22c55eu);
        ag_frame(sx + 1, sy + 1, CELL_SZ - 2, CELL_SZ - 2, 0x86efacu);
        ag_char(sx + 5, sy + 4, 'S', 0x052e16u, 1);
    }

    /* Draw Goal beacon (radiant gold) */
    {
        int gx = VP_X + goal_x * CELL_SZ;
        int gy = VP_Y + goal_y * CELL_SZ;
        unsigned gcol = ag_blend(0xd97706u, 0xfef08au, 90 + pulse * 8);
        ag_rect(gx + 1, gy + 1, CELL_SZ - 2, CELL_SZ - 2, 0x92400eu);
        ag_rect(gx + 3, gy + 3, CELL_SZ - 6, CELL_SZ - 6, gcol);
        ag_frame(gx + 1, gy + 1, CELL_SZ - 2, CELL_SZ - 2, 0xfde047u);
        ag_char(gx + 5, gy + 4, 'G', 0x451a03u, 1);
    }

    /* Subtle 3D explorer position indicator (only when walker has moved from Start) */
    if ((p_x >> FP_SHIFT) != start_x || (p_y >> FP_SHIFT) != start_y) {
        int pmx = VP_X + (int)(((long long)p_x * CELL_SZ) >> FP_SHIFT);
        int pmy = VP_Y + (int)(((long long)p_y * CELL_SZ) >> FP_SHIFT);
        int fx = pmx + ((fp_cos(p_ang) * 7) >> FP_SHIFT);
        int fy = pmy + ((fp_sin(p_ang) * 7) >> FP_SHIFT);
        ag_line(pmx, pmy, fx, fy, 0xffffffu);
        ag_fill_circle(pmx, pmy, 3, 0x38bdf8u);
        ag_px(pmx, pmy, 0xffffffu);
    }
}

/* --- 3D First-Person DDA Raycaster Renderer --- */
static void render_3d_sprite_beacon(int dirX, int dirY, int pulse) {
    long long sx = (long long)((goal_x << FP_SHIFT) + FP_HALF) - p_x;
    long long sy = (long long)((goal_y << FP_SHIFT) + FP_HALF) - p_y;

    long long t_depth = (sx * dirX + sy * dirY) >> FP_SHIFT;
    if (t_depth <= 8192) return; /* behind camera or clipped */

    long long t_side = (dirX * sy - dirY * sx) / PLANE_SCALE;
    int screen_x = (VP_W >> 1) + (int)(((long long)(VP_W >> 1) * t_side) / t_depth);

    int spr_h = (int)(((long long)VP_H * FP_ONE) / t_depth);
    if (spr_h > VP_H * 4) spr_h = VP_H * 4;
    if (spr_h < 4) return;
    int half_w = ag_max((spr_h * 5) / 16, 2);

    int x0 = ag_max(screen_x - half_w, 0);
    int x1 = ag_min(screen_x + half_w, VP_W - 1);
    if (x0 > x1) return;

    int half_h = VP_H >> 1;
    int y_top = ag_max(half_h - (spr_h >> 1), 0);
    int y_bot = ag_min(half_h + (spr_h >> 1), VP_H - 1);

    int fog = ag_clamp((int)(t_depth >> 12), 0, 175);
    int bob = ((pulse - 8) * spr_h) / 96;
    int cy_gem = half_h + bob;
    int gem_r = ag_max(spr_h / 6, 3);

    for (int col = x0; col <= x1; ++col) {
        if ((int)t_depth >= zbuf[col]) continue;
        int dist_c = ag_abs(col - screen_x);
        int u = (dist_c * 255) / ag_max(half_w, 1); /* 0 at center .. 255 at edge */
        int beam_a = ((255 - u) * (215 - fog)) >> 8;
        if (beam_a <= 6) continue;

        unsigned beam_col;
        if (u < 52) beam_col = 0xfff8d6u;
        else if (u < 125) beam_col = 0xfbbf24u;
        else beam_col = 0xd97706u;

        /* Vertical glowing golden energy pillar */
        for (int y = y_top; y <= y_bot; ++y) {
            int vy_edge = ag_min(y - y_top, y_bot - y);
            int ea = beam_a;
            if (vy_edge < 6) ea = (ea * (vy_edge + 1)) / 7;
            ag_px_a(VP_X + col, VP_Y + y, beam_col, ea);
        }

        /* Floating faceted golden diamond crystal in center of pillar */
        if (dist_c <= gem_r) {
            int vspan = gem_r - dist_c;
            int gy0 = ag_max(cy_gem - vspan, 0);
            int gy1 = ag_min(cy_gem + vspan, VP_H - 1);
            for (int y = gy0; y <= gy1; ++y) {
                unsigned gc;
                if (dist_c <= 1) gc = 0xffffffu;
                else if (col < screen_x) gc = (y < cy_gem) ? 0xfffbebu : 0xfde047u;
                else gc = (y < cy_gem) ? 0xfbbf24u : 0xd97706u;
                ag_px_a(VP_X + col, VP_Y + y, gc, 240 - (fog >> 1));
            }
        }
    }
}

static void render_3d_hint_orbs(int dirX, int dirY, int pulse) {
    if (!hint_3d_on || hint_len <= 1) return;

    /* Render breadcrumbs from far-to-near (skip index 0 = player cell, skip goal cell) */
    int max_idx = ag_min(hint_len - 1, 24);
    int half_h = VP_H >> 1;

    for (int i = max_idx; i >= 1; --i) {
        int c = hint_path[i];
        int cx = idx_x(c), cy = idx_y(c);
        long long sx = (long long)((cx << FP_SHIFT) + FP_HALF) - p_x;
        long long sy = (long long)((cy << FP_SHIFT) + FP_HALF) - p_y;

        long long t_depth = (sx * dirX + sy * dirY) >> FP_SHIFT;
        if (t_depth <= 12288 || t_depth > (12LL << FP_SHIFT)) continue;

        long long t_side = (dirX * sy - dirY * sx) / PLANE_SCALE;
        int screen_x = (VP_W >> 1) + (int)(((long long)(VP_W >> 1) * t_side) / t_depth);

        int spr_h = (int)(((long long)VP_H * FP_ONE) / t_depth);
        int r = ag_clamp(spr_h / 13, 2, 22);
        int bob = ((pulse - 8) * r) / 14;
        /* Float slightly below eye level (leading along corridor floor) */
        int cy_orb = half_h + (spr_h / 4) + bob;

        int x0 = ag_max(screen_x - r, 0);
        int x1 = ag_min(screen_x + r, VP_W - 1);
        if (x0 > x1) continue;

        int r2 = r * r;
        int fog = ag_clamp((int)(t_depth >> 12), 0, 185);
        for (int col = x0; col <= x1; ++col) {
            if ((int)t_depth >= zbuf[col]) continue;
            int dx = col - screen_x;
            int rem = r2 - dx * dx;
            if (rem < 0) continue;
            int dy_max = (int)ag_isqrt((unsigned)rem);
            int y0 = ag_max(cy_orb - dy_max, 0);
            int y1 = ag_min(cy_orb + dy_max, VP_H - 1);
            for (int y = y0; y <= y1; ++y) {
                int dy = y - cy_orb;
                int d2 = dx * dx + dy * dy;
                if (d2 * 4 <= r2) {
                    ag_px_a(VP_X + col, VP_Y + y, 0xe0faffu, 235 - (fog >> 1));
                } else {
                    int a = ((r2 - d2) * (200 - fog)) / ag_max(r2, 1);
                    ag_px_a(VP_X + col, VP_Y + y, 0x22d3eeu, a);
                }
            }
        }
    }
}

static void render_3d_minimap(int pulse) {
    if (!minimap_3d_on) return;

    const int cs = 4;
    const int mw = MAZE_W * cs; /* 100 */
    const int mh = MAZE_H * cs; /* 76 */
    const int mx = VP_X + VP_W - mw - 6;
    const int my = VP_Y + 6;

    /* Translucent dark glass backing */
    ag_rect_a(mx - 2, my - 2, mw + 4, mh + 4, 0x070b14u, 205);
    ag_frame(mx - 2, my - 2, mw + 4, mh + 4, AG_BORDER2);

    for (int y = 0; y < MAZE_H; ++y) {
        for (int x = 0; x < MAZE_W; ++x) {
            int cx = mx + x * cs;
            int cy = my + y * cs;
            if (maze[y][x] != 0) {
                ag_rect(cx, cy, cs, cs, 0x334663u);
            } else {
                ag_rect_a(cx, cy, cs, cs, 0x0f1726u, 150);
                if (hint_3d_on && hint_mark[cell_idx(x, y)]) {
                    ag_rect(cx + 1, cy + 1, 2, 2, 0x22d3eeu);
                }
            }
        }
    }

    /* Start (green) & Goal (pulsing gold) */
    ag_rect(mx + start_x * cs, my + start_y * cs, cs, cs, 0x22c55eu);
    unsigned gc = ag_blend(0xd97706u, 0xfef08au, 90 + pulse * 10);
    ag_rect(mx + goal_x * cs, my + goal_y * cs, cs, cs, gc);

    /* Player dot + FOV cone rays */
    int px_m = mx + (int)(((long long)p_x * cs) >> FP_SHIFT);
    int py_m = my + (int)(((long long)p_y * cs) >> FP_SHIFT);

    /* Cast 9 FOV cone rays inside minimap in warm amber/gold for crisp contrast over cyan hint */
    for (int r = -4; r <= 4; ++r) {
        int ray_ang = (p_ang + r * 96) & ANG_MASK; /* ~+/-34 deg FOV */
        int rx = fp_cos(ray_ang);
        int ry = fp_sin(ray_ang);
        int wx = p_x, wy = p_y;
        for (int s = 0; s < 22; ++s) {
            wx += rx >> 2;
            wy += ry >> 2;
            int gx = wx >> FP_SHIFT, gy = wy >> FP_SHIFT;
            if (gx < 0 || gx >= MAZE_W || gy < 0 || gy >= MAZE_H || maze[gy][gx] != 0)
                break;
            int sx = mx + (int)(((long long)wx * cs) >> FP_SHIFT);
            int sy = my + (int)(((long long)wy * cs) >> FP_SHIFT);
            if (sx >= mx && sx < mx + mw && sy >= my && sy < my + mh) {
                int edge = (r == -4 || r == 4);
                unsigned rc = edge ? 0xfef08au : 0xfbbf24u;
                ag_px_a(sx, sy, rc, edge ? 215 : 115);
            }
        }
    }

    ag_rect(px_m - 1, py_m - 1, 3, 3, 0xffffffu);
    ag_px(px_m, py_m, 0x22c55eu);
}

static void render_3d_victory_overlay(long now_ms) {
    long elapsed = now_ms - victory_start_ms;
    int pulse = (int)((elapsed / 40) & 31);
    if (pulse > 15) pulse = 31 - pulse;

    /* Celebratory animated gold/cyan confetti motes */
    for (int i = 0; i < 36; ++i) {
        unsigned h = (unsigned)(i * 2654435761u + 0x517cc1b7u);
        int bx = (int)(h % (unsigned)(VP_W - 20)) + 10;
        int spd = 25 + (int)((h >> 8) % 55u);
        int by = (int)(((long)(h >> 16) + (elapsed * spd) / 220) % (long)(VP_H - 12)) + 6;
        unsigned col = (i & 3) == 0 ? 0xfde047u :
                       (i & 3) == 1 ? 0x38bdf8u :
                       (i & 3) == 2 ? 0x22c55eu : 0xf472b6u;
        ag_rect(VP_X + bx, VP_Y + by, 3, 3, col);
    }

    /* Central victory banner */
    int bw = 248, bh = 98;
    int bx = VP_X + (VP_W - bw) / 2;
    int by = VP_Y + (VP_H - bh) / 2;
    ag_rect_a(bx, by, bw, bh, 0x0b1120u, 225);
    unsigned bdr = ag_blend(0xf59e0bu, 0xfef08au, pulse * 14);
    ag_frame(bx, by, bw, bh, bdr);
    ag_frame(bx + 1, by + 1, bw - 2, bh - 2, 0x92400eu);

    const char *title = "MAZE ESCAPED!";
    ag_text_s(bx + (bw - ag_slen(title) * 12) / 2, by + 12, title, 0xfde047u, 2);

    char line[48];
    line[0] = 0;
    str_append(line, (int)sizeof(line), "LEVEL ");
    str_append_int(line, (int)sizeof(line), level_num);
    str_append(line, (int)sizeof(line), " CLEARED  STEPS: ");
    str_append_int(line, (int)sizeof(line), victory_steps);
    ag_text(bx + (bw - ag_slen(line) * 6) / 2, by + 40, line, AG_TEXT);

    line[0] = 0;
    str_append(line, (int)sizeof(line), "TIME: ");
    str_append_int(line, (int)sizeof(line), victory_time_ms / 1000);
    str_append(line, (int)sizeof(line), ".");
    str_append_int(line, (int)sizeof(line), (victory_time_ms % 1000) / 100);
    str_append(line, (int)sizeof(line), "s   NEXT LEVEL...");
    ag_text(bx + (bw - ag_slen(line) * 6) / 2, by + 56, line, AG_ACCENT);

    /* Countdown bar */
    int prog = ag_clamp((int)((elapsed * (bw - 32)) / 2200), 0, bw - 32);
    ag_panel(bx + 16, by + 74, bw - 32, 10, AG_WELL, AG_BORDER);
    if (prog > 0) ag_rect(bx + 18, by + 76, prog - 2 > 0 ? prog - 2 : 1, 6, 0x22c55eu);
}

static void render_3d_view(long now_ms) {
    ensure_3d_hint();

    int dirX = fp_cos(p_ang);
    int dirY = fp_sin(p_ang);
    int planeX = (int)(((long long)(-dirY) * PLANE_SCALE) >> FP_SHIFT);
    int planeY = (int)(((long long)(dirX) * PLANE_SCALE) >> FP_SHIFT);

    int half_h = VP_H >> 1;
    const unsigned FOG_RGB = 0x0c1424u;
    int pulse = (int)(anim_tick & 31u);
    if (pulse > 15) pulse = 31 - pulse;

    /* 1. Ceiling gradient (deep midnight -> atmospheric indigo horizon) */
    for (int y = 0; y < half_h; ++y) {
        int t = (y * 255) / half_h;
        unsigned c = ag_blend(0x070c17u, 0x16223au, t);
        unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        for (int x = 0; x < VP_W; ++x) row[x] = c;
    }

    /* 2. Perspective-cast tiled floor with gold Goal pad & cyan A* floor guide */
    int rayDirX0 = dirX - planeX;
    int rayDirY0 = dirY - planeY;
    int rayDirX1 = dirX + planeX;
    int rayDirY1 = dirY + planeY;

    for (int y = half_h; y < VP_H; ++y) {
        int dy = y - half_h;
        unsigned *row = ag_fb + (VP_Y + y) * AG_W + VP_X;
        if (dy <= 3) {
            for (int x = 0; x < VP_W; ++x) row[x] = FOG_RGB;
            continue;
        }
        long long rowDist = floor_row_dist[dy];
        long long stepX = (rowDist * (long long)(rayDirX1 - rayDirX0)) / ((long long)VP_W << FP_SHIFT);
        long long stepY = (rowDist * (long long)(rayDirY1 - rayDirY0)) / ((long long)VP_W << FP_SHIFT);
        long long fx = (long long)p_x + ((rowDist * (long long)rayDirX0) >> FP_SHIFT);
        long long fy = (long long)p_y + ((rowDist * (long long)rayDirY0) >> FP_SHIFT);

        int fog = ag_clamp((int)(rowDist >> 11), 0, 235);
        int inv_fog = 255 - fog;

        for (int x = 0; x < VP_W; ++x) {
            int cx = (int)(fx >> FP_SHIFT);
            int cy = (int)(fy >> FP_SHIFT);
            int subx = (int)((fx >> 14) & 3);
            int suby = (int)((fy >> 14) & 3);
            int checker = (subx ^ suby) & 1;

            int fr = checker ? 36 : 27;
            int fg = checker ? 48 : 37;
            int fb = checker ? 68 : 54;

            /* Subtle tile grout lines */
            if (((fx & 0x3fff) < 900) || ((fy & 0x3fff) < 900)) {
                fr -= 8; fg -= 10; fb -= 12;
            }

            if (cx == goal_x && cy == goal_y) {
                /* Radiant golden exit chamber floor pad */
                fr = 215 + (pulse * 2);
                fg = 155 + (pulse * 2);
                fb = 28;
            } else if (hint_3d_on && cx > 0 && cx < MAZE_W - 1 && cy > 0 && cy < MAZE_H - 1 &&
                       hint_mark[cell_idx(cx, cy)]) {
                int in_center = (subx == 1 || subx == 2) && (suby == 1 || suby == 2);
                if (in_center) {
                    fr = 22; fg = 175; fb = 215;
                } else {
                    fr += 6; fg += 28; fb += 40;
                }
            }

            /* Distance fog blend toward FOG_RGB (12, 20, 36) */
            int r = (fr * inv_fog + 12 * fog) >> 8;
            int g = (fg * inv_fog + 20 * fog) >> 8;
            int b = (fb * inv_fog + 36 * fog) >> 8;
            row[x] = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;

            fx += stepX;
            fy += stepY;
        }
    }

    /* 3. Wolfenstein-style integer DDA wall raycasting (1 ray per pixel column) */
    for (int x = 0; x < VP_W; ++x) {
        long long camX = (((long long)x * 2LL * FP_ONE) / VP_W) - FP_ONE;
        int rayDirX = dirX + (int)(((long long)planeX * camX) >> FP_SHIFT);
        int rayDirY = dirY + (int)(((long long)planeY * camX) >> FP_SHIFT);

        int mapX = p_x >> FP_SHIFT;
        int mapY = p_y >> FP_SHIFT;

        long long deltaDistX = (rayDirX == 0) ? INF_DIST64
            : (((long long)FP_ONE << FP_SHIFT) / ag_abs(rayDirX));
        long long deltaDistY = (rayDirY == 0) ? INF_DIST64
            : (((long long)FP_ONE << FP_SHIFT) / ag_abs(rayDirY));
        if (deltaDistX > INF_DIST64) deltaDistX = INF_DIST64;
        if (deltaDistY > INF_DIST64) deltaDistY = INF_DIST64;

        int stepX, stepY;
        long long sideDistX, sideDistY;
        long long fracX = p_x & 0xffff;
        long long fracY = p_y & 0xffff;

        if (rayDirX < 0) {
            stepX = -1;
            sideDistX = (fracX * deltaDistX) >> FP_SHIFT;
        } else {
            stepX = 1;
            sideDistX = ((FP_ONE - fracX) * deltaDistX) >> FP_SHIFT;
        }
        if (rayDirY < 0) {
            stepY = -1;
            sideDistY = (fracY * deltaDistY) >> FP_SHIFT;
        } else {
            stepY = 1;
            sideDistY = ((FP_ONE - fracY) * deltaDistY) >> FP_SHIFT;
        }

        int side = 0;
        for (int iter = 0; iter < 64; ++iter) {
            if (sideDistX < sideDistY) {
                sideDistX += deltaDistX;
                mapX += stepX;
                side = 0;
            } else {
                sideDistY += deltaDistY;
                mapY += stepY;
                side = 1;
            }
            if (mapX < 0 || mapX >= MAZE_W || mapY < 0 || mapY >= MAZE_H ||
                maze[mapY][mapX] != 0) {
                break;
            }
        }

        long long perpDist = (side == 0) ? (sideDistX - deltaDistX) : (sideDistY - deltaDistY);
        if (perpDist < 2048) perpDist = 2048;
        zbuf[x] = (perpDist > 0x7fffffffLL) ? 0x7fffffff : (int)perpDist;

        int lineH = (int)(((long long)VP_H * FP_ONE) / perpDist);
        if (lineH < 1) lineH = 1;

        int drawStart = half_h - (lineH >> 1);
        int drawEnd = drawStart + lineH;
        int y0 = ag_max(drawStart, 0);
        int y1 = ag_min(drawEnd, VP_H);

        /* Texture horizontal coordinate */
        long long wallX;
        if (side == 0) wallX = (long long)p_y + ((perpDist * (long long)rayDirY) >> FP_SHIFT);
        else           wallX = (long long)p_x + ((perpDist * (long long)rayDirX) >> FP_SHIFT);
        wallX &= 0xffff;
        int texX = (int)((wallX * 32) >> FP_SHIFT);
        if (side == 0 && rayDirX > 0) texX = 31 - texX;
        if (side == 1 && rayDirY < 0) texX = 31 - texX;
        texX &= 31;

        /* Gold-trimmed stone if wall borders the Goal chamber */
        int near_goal = (ag_abs(mapX - goal_x) + ag_abs(mapY - goal_y) == 1);
        int fog = ag_clamp((int)(perpDist >> 11), 0, 232);
        int inv_fog = 255 - fog;
        int shade = (side == 1) ? 186 : 255; /* N/S vs E/W directional contrast */

        long long texStep = ((long long)32 << FP_SHIFT) / lineH;
        long long texPos = (long long)(y0 - drawStart) * texStep;

        unsigned *col_ptr = ag_fb + (VP_Y + y0) * AG_W + (VP_X + x);
        for (int y = y0; y < y1; ++y) {
            int texY = (int)(texPos >> FP_SHIFT) & 31;
            texPos += texStep;

            unsigned tc = near_goal ? tex_gold[texY][texX] : tex_stone[texY][texX];
            int tr = (((int)(tc >> 16) & 255) * shade) >> 8;
            int tg = (((int)(tc >> 8) & 255) * shade) >> 8;
            int tb = (((int)tc & 255) * shade) >> 8;

            int r = (tr * inv_fog + 12 * fog) >> 8;
            int g = (tg * inv_fog + 20 * fog) >> 8;
            int b = (tb * inv_fog + 36 * fog) >> 8;
            *col_ptr = ((unsigned)r << 16) | ((unsigned)g << 8) | (unsigned)b;
            col_ptr += AG_W;
        }
    }

    /* 4. Depth-tested 3D sprites: A* breadcrumb orbs & glowing Goal beacon column */
    render_3d_hint_orbs(dirX, dirY, pulse);
    render_3d_sprite_beacon(dirX, dirY, pulse);

    /* Subtle center crosshair */
    int cx = VP_X + (VP_W >> 1), cy = VP_Y + (VP_H >> 1);
    ag_px_a(cx - 3, cy, 0xffffffu, 110);
    ag_px_a(cx + 3, cy, 0xffffffu, 110);
    ag_px_a(cx, cy - 3, 0xffffffu, 110);
    ag_px_a(cx, cy + 3, 0xffffffu, 110);

    /* 5. Top-right corner translucent HUD minimap */
    render_3d_minimap(pulse);

    /* 6. Victory celebration overlay when player reaches Goal */
    if (victory_active) {
        render_3d_victory_overlay(now_ms);
    }
}

/* --- 3D Movement & Wall Collision Sliding --- */
static int player_can_stand(int wx, int wy) {
    const int rad = 14336; /* ~0.22 cells collision margin */
    int xs[2] = { (wx - rad) >> FP_SHIFT, (wx + rad) >> FP_SHIFT };
    int ys[2] = { (wy - rad) >> FP_SHIFT, (wy + rad) >> FP_SHIFT };
    for (int iy = 0; iy < 2; ++iy) {
        for (int ix = 0; ix < 2; ++ix) {
            int cx = xs[ix], cy = ys[iy];
            if (cx < 0 || cx >= MAZE_W || cy < 0 || cy >= MAZE_H) return 0;
            if (maze[cy][cx] != 0) return 0;
        }
    }
    return 1;
}

static void move_player_slide(int dx, int dy, long now_ms) {
    /* Separate X and Y axis tests give buttery-smooth wall collision sliding */
    if (dx != 0 && player_can_stand(p_x + dx, p_y)) p_x += dx;
    if (dy != 0 && player_can_stand(p_x, p_y + dy)) p_y += dy;

    int cx = p_x >> FP_SHIFT;
    int cy = p_y >> FP_SHIFT;
    int cidx = cell_idx(cx, cy);
    if (cidx != p_last_cell) {
        p_last_cell = cidx;
        ++p_steps;
    }

    /* Check Goal reach -> trigger victory celebration */
    if (!victory_active) {
        int gx = (goal_x << FP_SHIFT) + FP_HALF;
        int gy = (goal_y << FP_SHIFT) + FP_HALF;
        if ((cx == goal_x && cy == goal_y) ||
            (ag_abs(p_x - gx) < 28000 && ag_abs(p_y - gy) < 28000)) {
            victory_active = 1;
            victory_start_ms = now_ms;
            victory_steps = p_steps;
            victory_time_ms = (now_ms > level_start_ms) ? (now_ms - level_start_ms) : 0;
            p_vel_fwd = 0;
            p_vel_turn = 0;
        }
    }
}

static void advance_next_level(void) {
    ++level_num;
    maze_seed = (maze_seed * 1103515245u + 12345u) % 8999u + 1000u;
    generate_maze(gen_kind, maze_seed);
    victory_active = 0;
}

static void update_3d_physics(long now_ms) {
    if (victory_active) {
        if (now_ms - victory_start_ms >= 2200) {
            advance_next_level();
        }
        return;
    }

    if (p_vel_turn != 0) {
        int step_a = p_vel_turn / 3;
        if (step_a == 0) step_a = (p_vel_turn > 0) ? 1 : -1;
        p_ang = (p_ang + step_a) & ANG_MASK;
        p_vel_turn -= step_a;
    }

    if (p_vel_fwd != 0) {
        int step_f = p_vel_fwd / 3;
        if (step_f == 0) step_f = (p_vel_fwd > 0) ? 1 : -1;
        /* Sub-step if large to never tunnel through corners */
        int dx = (int)(((long long)fp_cos(p_ang) * step_f) >> FP_SHIFT);
        int dy = (int)(((long long)fp_sin(p_ang) * step_f) >> FP_SHIFT);
        move_player_slide(dx, dy, now_ms);
        p_vel_fwd -= step_f;
    }
}

/* --- BMP Export Helper --- */
static long export_view_bmp(const char *exact_path, char *saved_name, int cap) {
    if (exact_path) {
        long rc = ag_save_bmp_region(exact_path, VP_X, VP_Y, VP_W, VP_H);
        if (rc >= 54 && saved_name) ag_scpy(saved_name, exact_path, cap);
        return rc;
    }

    /* Interactive export: try /home/user/vibemaze.bmp then -1..-99 */
    const char *base = "/home/user/vibemaze.bmp";
    long rc = ag_save_bmp_region(base, VP_X, VP_Y, VP_W, VP_H);
    if (rc >= 54) {
        if (saved_name) ag_scpy(saved_name, "vibemaze.bmp", cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int idx = 1; idx <= 99; ++idx) {
        char path[48];
        path[0] = 0;
        str_append(path, (int)sizeof(path), "/home/user/vibemaze-");
        str_append_int(path, (int)sizeof(path), idx);
        str_append(path, (int)sizeof(path), ".bmp");
        rc = ag_save_bmp_region(path, VP_X, VP_Y, VP_W, VP_H);
        if (rc >= 54) {
            if (saved_name) {
                saved_name[0] = 0;
                str_append(saved_name, cap, "vibemaze-");
                str_append_int(saved_name, cap, idx);
                str_append(saved_name, cap, ".bmp");
            }
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void trigger_interactive_bmp(long now_ms) {
    char fname[32];
    fname[0] = 0;
    long rc = export_view_bmp((const char *)0, fname, (int)sizeof(fname));
    if (rc >= 54) {
        char msg[48];
        msg[0] = 0;
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), fname);
        set_toast(msg, now_ms);
    } else {
        set_toast("BMP SAVE FAILED", now_ms);
    }
}

/* --- Compass label helper for 3D HUD --- */
static const char *compass_dir_name(int ang) {
    static const char *const dirs[8] = { "E", "SE", "S", "SW", "W", "NW", "N", "NE" };
    int idx = (((ang & ANG_MASK) + 256) >> 9) & 7;
    return dirs[idx];
}

/* --- Main Studio Frame & Immediate-Mode UI --- */
static void render_frame_and_ui(int clicked, int mx, int my, long now_ms, int *want_bmp) {
    ag_clear(AG_BG);

    int show_toast = (toast_msg[0] != 0 && now_ms < toast_until);
    char pill[32];
    if (show_toast) {
        ag_scpy(pill, toast_msg, (int)sizeof(pill));
    } else {
        pill[0] = 0;
        str_append(pill, (int)sizeof(pill), "LV");
        str_append_int(pill, (int)sizeof(pill), level_num);
        str_append(pill, (int)sizeof(pill), " #");
        str_append_int(pill, (int)sizeof(pill), (long)maze_seed);
    }

    ag_topbar("VIBEMAZE",
              app_mode == MODE_2D ? "2D Algorithm Lab" : "3D Raycaster Walk",
              pill);

    /* Viewport frame */
    ag_frame(VP_X - 2, VP_Y - 2, VP_W + 4, VP_H + 4, AG_BORDER2);

    /* Handle 2D maze cell click editing */
    if (app_mode == MODE_2D && clicked && ag_hit(mx, my, VP_X, VP_Y, VP_W, VP_H)) {
        int gx = (mx - VP_X) / CELL_SZ;
        int gy = (my - VP_Y) / CELL_SZ;
        if (gx > 0 && gx < MAZE_W - 1 && gy > 0 && gy < MAZE_H - 1) {
            if (click_tool == TOOL_WALL) {
                if ((gx == start_x && gy == start_y) || (gx == goal_x && gy == goal_y)) {
                    set_toast("CANNOT BLOCK S/G", now_ms);
                } else {
                    maze[gy][gx] ^= 1;
                    if (!player_can_stand(p_x, p_y)) reset_player_to_start();
                    refresh_maze_metrics();
                    solver_reset();
                }
            } else if (click_tool == TOOL_GOAL) {
                if (gx != start_x || gy != start_y) {
                    maze[gy][gx] = 0;
                    goal_x = gx;
                    goal_y = gy;
                    refresh_maze_metrics();
                    solver_reset();
                    set_toast("GOAL MOVED", now_ms);
                }
            } else { /* TOOL_START */
                if (gx != goal_x || gy != goal_y) {
                    maze[gy][gx] = 0;
                    start_x = gx;
                    start_y = gy;
                    refresh_maze_metrics();
                    solver_reset();
                    reset_player_to_start();
                    set_toast("START MOVED", now_ms);
                }
            }
        }
    }

    /* Right Studio Sidebar */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 200 */

    /* Mode Switch Tabs (shared between both modes) */
    if (ag_button(ix, 35, 98, 22, "2D LAB", app_mode == MODE_2D, AG_ACCENT,
                  clicked, mx, my)) {
        app_mode = MODE_2D;
    }
    if (ag_button(ix + 102, 35, 98, 22, "WALK 3D", app_mode == MODE_3D, AG_ACCENT2,
                  clicked, mx, my)) {
        app_mode = MODE_3D;
        if (!player_can_stand(p_x, p_y)) reset_player_to_start();
        ensure_3d_hint();
    }

    if (app_mode == MODE_2D) {
        /* Section 1: Maze Generator */
        ag_text(ix, 63, "MAZE GENERATOR (25x19)", AG_MUTED);
        for (int g = 0; g < GEN_COUNT; ++g) {
            int bx = ix + g * 68;
            int bw = (g == 2) ? 64 : 64;
            if (ag_button(bx, 73, bw, 18, gen_names[g], gen_kind == g, AG_ACCENT,
                          clicked, mx, my)) {
                generate_maze(g, maze_seed);
            }
        }

        /* Section 2: Pathfinding Algorithm */
        ag_text(ix, 97, "PATHFINDING SOLVER", AG_MUTED);
        if (ag_button(ix,       107, 64, 18, alg_names[ALG_BFS],   cur_alg == ALG_BFS,   AG_ACCENT,  clicked, mx, my)) solver_start(ALG_BFS);
        if (ag_button(ix + 68,  107, 64, 18, alg_names[ALG_ASTAR], cur_alg == ALG_ASTAR, AG_ACCENT,  clicked, mx, my)) solver_start(ALG_ASTAR);
        if (ag_button(ix + 136, 107, 64, 18, alg_names[ALG_BIBFS], cur_alg == ALG_BIBFS, AG_ACCENT2, clicked, mx, my)) solver_start(ALG_BIBFS);
        if (ag_button(ix,       128, 98, 18, "DIJKSTRA",           cur_alg == ALG_DIJK,  AG_OK,      clicked, mx, my)) solver_start(ALG_DIJK);
        if (ag_button(ix + 102, 128, 98, 18, "DFS SEARCH",         cur_alg == ALG_DFS,   AG_WARN,    clicked, mx, my)) solver_start(ALG_DFS);

        /* Section 3: Playback, Speed & Edit Tool */
        const char *solve_lbl = (sol.state == SOLVE_RUN) ? "PAUSE" :
                                (sol.state == SOLVE_PAUSED) ? "RESUME" : "SOLVE";
        if (ag_button(ix, 152, 64, 20, solve_lbl, sol.state == SOLVE_RUN, AG_OK,
                      clicked, mx, my)) {
            if (sol.state == SOLVE_RUN) sol.state = SOLVE_PAUSED;
            else if (sol.state == SOLVE_PAUSED) sol.state = SOLVE_RUN;
            else solver_start(cur_alg);
        }
        if (ag_button(ix + 68, 152, 64, 20, "STEP", 0, AG_ACCENT, clicked, mx, my)) {
            if (sol.state == SOLVE_IDLE || sol.state == SOLVE_FOUND || sol.state == SOLVE_NONE) {
                solver_start(cur_alg);
                sol.state = SOLVE_PAUSED;
                solver_step();
            } else {
                sol.state = SOLVE_PAUSED;
                solver_step();
            }
        }
        if (ag_button(ix + 136, 152, 64, 20, "SEED", 0, AG_WARN, clicked, mx, my)) {
            maze_seed = (maze_seed * 1103515245u + 12345u) % 8999u + 1000u;
            generate_maze(gen_kind, maze_seed);
        }

        ag_slider(ix, 176, iw, 18, "SPEED", &anim_speed, 1, 10, clicked, mx, my);

        /* Click Edit Tool */
        ag_text(ix, 198, "CLICK CELL TOOL", AG_MUTED);
        if (ag_button(ix,       208, 64, 17, "WALL",  click_tool == TOOL_WALL,  AG_ACCENT, clicked, mx, my)) click_tool = TOOL_WALL;
        if (ag_button(ix + 68,  208, 64, 17, "GOAL",  click_tool == TOOL_GOAL,  AG_WARN,   clicked, mx, my)) click_tool = TOOL_GOAL;
        if (ag_button(ix + 136, 208, 64, 17, "START", click_tool == TOOL_START, AG_OK,     clicked, mx, my)) click_tool = TOOL_START;

        /* Section 4: Live Telemetry Well */
        ag_panel(ix, 230, iw, 68, AG_WELL, AG_BORDER);
        ag_text(ix + 6, 235, alg_full[cur_alg], AG_ACCENT);

        const char *st_txt = "IDLE";
        unsigned st_col = AG_MUTED;
        if (sol.state == SOLVE_RUN) { st_txt = "RUN"; st_col = AG_WARN; }
        else if (sol.state == SOLVE_PAUSED) { st_txt = "PAUSE"; st_col = AG_WARN; }
        else if (sol.state == SOLVE_FOUND) { st_txt = "FOUND"; st_col = AG_OK; }
        else if (sol.state == SOLVE_NONE) { st_txt = "BLOCK"; st_col = AG_DANGER; }
        ag_text(ix + iw - ag_slen(st_txt) * 6 - 6, 235, st_txt, st_col);
        ag_rect(ix + 4, 245, iw - 8, 1, AG_BORDER);

        char row_s[36];
        /* Visited + percentage */
        int vis_pct = (open_cell_count > 0) ? (sol.visited_cnt * 100) / open_cell_count : 0;
        row_s[0] = 0;
        str_append(row_s, (int)sizeof(row_s), "VISITED : ");
        str_append_int(row_s, (int)sizeof(row_s), sol.visited_cnt);
        str_append(row_s, (int)sizeof(row_s), " (");
        str_append_int(row_s, (int)sizeof(row_s), vis_pct);
        str_append(row_s, (int)sizeof(row_s), "%)");
        ag_text(ix + 6, 250, row_s, AG_TEXT);

        /* Path Len (+ optimal diff indicator!) */
        row_s[0] = 0;
        str_append(row_s, (int)sizeof(row_s), "PATH LEN: ");
        if (sol.state == SOLVE_FOUND) {
            str_append_int(row_s, (int)sizeof(row_s), sol.path_len);
            if (ref_shortest_len >= 0) {
                if (sol.path_len == ref_shortest_len) {
                    str_append(row_s, (int)sizeof(row_s), " OPT");
                } else {
                    str_append(row_s, (int)sizeof(row_s), " (+");
                    str_append_int(row_s, (int)sizeof(row_s), sol.path_len - ref_shortest_len);
                    str_append(row_s, (int)sizeof(row_s), ")");
                }
            }
        } else if (sol.state == SOLVE_NONE) {
            str_append(row_s, (int)sizeof(row_s), "NONE");
        } else {
            str_append(row_s, (int)sizeof(row_s), "--");
        }
        unsigned pcol = (sol.state == SOLVE_FOUND)
            ? ((ref_shortest_len >= 0 && sol.path_len > ref_shortest_len) ? AG_WARN : 0x67e8f9u)
            : AG_MUTED;
        ag_text(ix + 6, 262, row_s, pcol);

        /* Time & Frontier */
        row_s[0] = 0;
        str_append(row_s, (int)sizeof(row_s), "TIME: ");
        str_append_int(row_s, (int)sizeof(row_s), sol.elapsed_ms);
        str_append(row_s, (int)sizeof(row_s), "ms  FRT: ");
        str_append_int(row_s, (int)sizeof(row_s), sol.frontier_cnt);
        ag_text(ix + 6, 274, row_s, AG_TEXT);

        /* Progress bar of explored space */
        int bar_w = (open_cell_count > 0) ? (sol.visited_cnt * (iw - 12)) / open_cell_count : 0;
        bar_w = ag_clamp(bar_w, 0, iw - 12);
        ag_rect(ix + 6, 287, iw - 12, 5, 0x162033u);
        if (bar_w > 0) ag_rect(ix + 6, 287, bar_w, 5, sol.state == SOLVE_FOUND ? AG_OK : AG_ACCENT);

        /* Section 5: Action buttons & compact color legend */
        if (ag_button(ix, 303, 64, 19, "CLEAR", 0, AG_BORDER2, clicked, mx, my)) {
            solver_reset();
        }
        if (ag_button(ix + 68, 303, 64, 19, "BMP", 0, AG_ACCENT, clicked, mx, my)) {
            *want_bmp = 1;
        }
        if (ag_button(ix + 136, 303, 64, 19, "3D ->", 0, AG_ACCENT2, clicked, mx, my)) {
            app_mode = MODE_3D;
            if (!player_can_stand(p_x, p_y)) reset_player_to_start();
            ensure_3d_hint();
        }

        /* Legend dots */
        ag_rect(ix + 2,   327, 6, 6, 0x22c55eu); ag_text(ix + 10,  327, "S",   AG_MUTED);
        ag_rect(ix + 22,  327, 6, 6, 0xfbbf24u); ag_text(ix + 30,  327, "G",   AG_MUTED);
        ag_rect(ix + 44,  327, 6, 6, 0x2563ebu); ag_text(ix + 52,  327, "Vis", AG_MUTED);
        ag_rect(ix + 78,  327, 6, 6, 0xf59e0bu); ag_text(ix + 86,  327, "Frt", AG_MUTED);
        ag_rect(ix + 114, 327, 6, 6, 0x22d3eeu); ag_text(ix + 122, 327, "Path", AG_MUTED);
        ag_rect(ix + 154, 327, 6, 6, 0xc026d3u); ag_text(ix + 162, 327, "Bi-B", AG_MUTED);

        /* Render 2D maze viewport */
        render_2d_maze();

        /* Status bar */
        char right_s[32];
        right_s[0] = 0;
        str_append(right_s, (int)sizeof(right_s), gen_full[gen_kind]);
        const char *left_s = show_toast
            ? toast_msg
            : "Space:Solve R:Seed S:BMP 3:Walk3D G:Gen P:Algo T:Tool Q:Quit";
        ag_statusbar(left_s, right_s);
    } else {
        /* 3D Raycaster Sidebar HUD */
        ensure_3d_hint();
        ag_panel(ix, 63, iw, 74, AG_WELL, AG_BORDER);

        char line[36];
        line[0] = 0;
        str_append(line, (int)sizeof(line), "LEVEL ");
        str_append_int(line, (int)sizeof(line), level_num);
        str_append(line, (int)sizeof(line), " - ");
        str_append(line, (int)sizeof(line), gen_names[gen_kind]);
        ag_text(ix + 6, 69, line, AG_ACCENT);

        int deg = ((p_ang * 360) / ANG_FULL) % 360;
        line[0] = 0;
        str_append(line, (int)sizeof(line), "HEADING : ");
        str_append(line, (int)sizeof(line), compass_dir_name(p_ang));
        str_append(line, (int)sizeof(line), " (");
        str_append_int(line, (int)sizeof(line), deg);
        str_append(line, (int)sizeof(line), " deg)");
        ag_text(ix + 6, 83, line, AG_TEXT);

        line[0] = 0;
        str_append(line, (int)sizeof(line), "TO GOAL : ");
        if (hint_len >= 0) {
            str_append_int(line, (int)sizeof(line), hint_len);
            str_append(line, (int)sizeof(line), " cells");
        } else {
            str_append(line, (int)sizeof(line), "BLOCKED");
        }
        ag_text(ix + 6, 97, line, hint_len >= 0 ? 0xfbbf24u : AG_DANGER);

        long lv_sec = (now_ms > level_start_ms) ? ((now_ms - level_start_ms) / 1000) : 0;
        line[0] = 0;
        str_append(line, (int)sizeof(line), "STEPS: ");
        str_append_int(line, (int)sizeof(line), p_steps);
        str_append(line, (int)sizeof(line), "  T: ");
        str_append_int(line, (int)sizeof(line), lv_sec);
        str_append(line, (int)sizeof(line), "s");
        ag_text(ix + 6, 111, line, AG_MUTED);

        /* Visual proximity bar to Goal */
        int prox = 0;
        if (ref_shortest_len > 0 && hint_len >= 0) {
            prox = ((ref_shortest_len - hint_len) * (iw - 12)) / ref_shortest_len;
            prox = ag_clamp(prox, 0, iw - 12);
        }
        ag_rect(ix + 6, 125, iw - 12, 6, 0x162033u);
        if (prox > 0) ag_rect(ix + 6, 125, prox, 6, 0xfbbf24u);

        /* 3D HUD Toggles */
        ag_text(ix, 144, "3D AIDS & MAZE", AG_MUTED);
        if (ag_button(ix, 154, 98, 20, hint_3d_on ? "HINT: ON" : "HINT: OFF",
                      hint_3d_on, AG_ACCENT, clicked, mx, my)) {
            hint_3d_on = !hint_3d_on;
        }
        if (ag_button(ix + 102, 154, 98, 20, minimap_3d_on ? "MAP: ON" : "MAP: OFF",
                      minimap_3d_on, AG_ACCENT, clicked, mx, my)) {
            minimap_3d_on = !minimap_3d_on;
        }

        if (ag_button(ix, 178, 98, 20, "NEW MAZE", 0, AG_WARN, clicked, mx, my)) {
            maze_seed = (maze_seed * 1103515245u + 12345u) % 8999u + 1000u;
            generate_maze(gen_kind, maze_seed);
        }
        if (ag_button(ix + 102, 178, 98, 20, "RESET POS", 0, AG_BORDER2, clicked, mx, my)) {
            reset_player_to_start();
        }

        /* On-screen clickable navigation D-pad */
        ag_text(ix, 205, "WALK CONTROLS (WASD)", AG_MUTED);
        if (ag_button(ix + 68, 216, 64, 22, "FWD (W)", 0, AG_OK, clicked, mx, my)) {
            p_vel_fwd = ag_clamp(p_vel_fwd + 20000, -32000, 32000);
        }
        if (ag_button(ix, 241, 64, 22, "<- (A)", 0, AG_ACCENT, clicked, mx, my)) {
            p_vel_turn = ag_clamp(p_vel_turn - 150, -340, 340);
        }
        if (ag_button(ix + 68, 241, 64, 22, "BCK (S)", 0, AG_OK, clicked, mx, my)) {
            p_vel_fwd = ag_clamp(p_vel_fwd - 18000, -32000, 32000);
        }
        if (ag_button(ix + 136, 241, 64, 22, "(D) ->", 0, AG_ACCENT, clicked, mx, my)) {
            p_vel_turn = ag_clamp(p_vel_turn + 150, -340, 340);
        }

        /* Generator quick switch & BMP export */
        for (int g = 0; g < GEN_COUNT; ++g) {
            if (ag_button(ix + g * 68, 270, 64, 18, gen_names[g], gen_kind == g, AG_ACCENT2,
                          clicked, mx, my)) {
                generate_maze(g, maze_seed);
            }
        }

        if (ag_button(ix, 294, 98, 20, "EXPORT BMP", 0, AG_ACCENT, clicked, mx, my)) {
            *want_bmp = 1;
        }
        if (ag_button(ix + 102, 294, 98, 20, "<- 2D LAB", 0, AG_BORDER2, clicked, mx, my)) {
            app_mode = MODE_2D;
        }

        ag_text(ix + 6, 322, "FIND THE GOLD BEACON!", 0xfbbf24u);

        /* Render 3D Raycast Viewport */
        render_3d_view(now_ms);

        /* Status bar */
        char right_s[32];
        right_s[0] = 0;
        str_append(right_s, (int)sizeof(right_s), "POS(");
        str_append_int(right_s, (int)sizeof(right_s), p_x >> FP_SHIFT);
        str_append(right_s, (int)sizeof(right_s), ",");
        str_append_int(right_s, (int)sizeof(right_s), p_y >> FP_SHIFT);
        str_append(right_s, (int)sizeof(right_s), ") ");
        str_append(right_s, (int)sizeof(right_s), compass_dir_name(p_ang));

        const char *left_s = show_toast
            ? toast_msg
            : "W/S:Move A/D:Turn H:A*Hint M:Map B:BMP R:New 3:2DLab Q:Quit";
        ag_statusbar(left_s, right_s);
    }
}

/* --- Allocation, CLI & Self-Test --- */
static int init_buffers(int open_canvas) {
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
    init_textures_and_luts();
    return 0;
}

static void print_usage(void) {
    vibe_print(
        "VibeMaze - 25x19 Maze Generator, Pathfinding Lab & 3D Raycaster (640x360)\n"
        "Usage: vibemaze [--help | --self-test]\n"
        "  --help       Print usage and keyboard controls\n"
        "  --self-test  Generate mazes, verify BFS & A* match exact shortest path,\n"
        "               render 3D raycast view to /home/user/vibemaze-test.bmp,\n"
        "               print 'vibemaze: OK', and exit 0\n"
        "\n"
        "2D Algorithm Lab Controls:\n"
        "  Click cell   Edit walls / move Goal / move Start (selectable tool)\n"
        "  Space        Start / Pause / Replay animated solver\n"
        "  g / p / t    Cycle Maze Generator / Pathfinding Algorithm / Click Tool\n"
        "  . / [ / ]    Single-step solver / Decrease or Increase animation speed\n"
        "  c / r        Clear search overlay / Generate new maze seed\n"
        "  s / b        Export current view to /home/user/vibemaze.bmp\n"
        "  3 / Tab      Enter 3D First-Person Raycaster Mode\n"
        "\n"
        "3D First-Person Raycaster Controls:\n"
        "  w / s        Move forward / backward with wall collision sliding\n"
        "  a / d        Turn left / right smoothly\n"
        "  h / m        Toggle A* breadcrumb hint trail / Corner HUD minimap\n"
        "  b / r        Export 3D view as BMP / New maze\n"
        "  3 / Tab      Return to 2D Algorithm Lab\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int verify_path_valid(void) {
    if (sol.state != SOLVE_FOUND || sol.path_len <= 0 || sol.path_len >= MAZE_CELLS) return 0;
    if (sol.path_cells[0] != (short)cell_idx(start_x, start_y)) return 0;
    if (sol.path_cells[sol.path_len] != (short)cell_idx(goal_x, goal_y)) return 0;
    for (int i = 0; i <= sol.path_len; ++i) {
        int c = sol.path_cells[i];
        int cx = idx_x(c), cy = idx_y(c);
        if (cx <= 0 || cx >= MAZE_W - 1 || cy <= 0 || cy >= MAZE_H - 1) return 0;
        if (maze[cy][cx] != 0) return 0;
        if (i > 0) {
            int p = sol.path_cells[i - 1];
            int dist = ag_abs(cx - idx_x(p)) + ag_abs(cy - idx_y(p));
            if (dist != 1) return 0;
        }
    }
    return 1;
}

static int run_self_test(void) {
    if (init_buffers(0) < 0) {
        vibe_print("vibemaze: FAIL alloc\n");
        return 1;
    }

    /* Verify all 3 maze generators + exact shortest-path agreement across optimal solvers */
    for (int g = 0; g < GEN_COUNT; ++g) {
        generate_maze(g, 2026u + (unsigned)g * 137u);

        solver_run_instant(ALG_BFS);
        if (!verify_path_valid()) {
            vibe_print("vibemaze: FAIL bfs path\n");
            return 1;
        }
        int bfs_len = sol.path_len;

        solver_run_instant(ALG_ASTAR);
        if (!verify_path_valid() || sol.path_len != bfs_len) {
            vibe_print("vibemaze: FAIL astar mismatch\n");
            return 1;
        }

        solver_run_instant(ALG_BIBFS);
        if (!verify_path_valid() || sol.path_len != bfs_len) {
            vibe_print("vibemaze: FAIL bibfs mismatch\n");
            return 1;
        }

        solver_run_instant(ALG_DIJK);
        if (!verify_path_valid() || sol.path_len != bfs_len) {
            vibe_print("vibemaze: FAIL dijkstra mismatch\n");
            return 1;
        }

        solver_run_instant(ALG_DFS);
        if (!verify_path_valid() || sol.path_len < bfs_len) {
            vibe_print("vibemaze: FAIL dfs path\n");
            return 1;
        }
    }

    /* Switch to 3D raycast view on Braided Loops maze with A* hint & minimap */
    generate_maze(GEN_BRAID, 4242u);
    app_mode = MODE_3D;
    hint_3d_on = 1;
    minimap_3d_on = 1;
    anim_tick = 10;
    int dummy_bmp = 0;
    render_frame_and_ui(0, 0, 0, 1000, &dummy_bmp);

    /* Confirm 3D raycast output has genuine lit & shaded contrast */
    int bright = 0, dark = 0;
    for (int y = 0; y < VP_H; y += 2) {
        for (int x = 0; x < VP_W; x += 2) {
            unsigned px = ag_getpx(VP_X + x, VP_Y + y);
            int lum = (int)((px >> 16) & 255u) + (int)((px >> 8) & 255u) + (int)(px & 255u);
            if (lum >= 220) ++bright;
            if (lum <= 90) ++dark;
        }
    }
    if (bright < 100 || dark < 100) {
        vibe_print("vibemaze: FAIL 3d render contrast\n");
        return 1;
    }

    /* Export 3D raycast view to /home/user/vibemaze-test.bmp */
    const char *out_path = "/home/user/vibemaze-test.bmp";
    long rc = export_view_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2];
        hdr[0] = 0; hdr[1] = 0;
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibemaze: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibemaze: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibemaze: OK\n");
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
        vibe_print("vibemaze: unknown option\n");
        print_usage();
        return 1;
    }

    if (init_buffers(1) < 0) {
        vibe_print("vibemaze: unable to open 640x360 canvas\n");
        return 1;
    }

    generate_maze(GEN_BRAID, 1042u);
    app_mode = MODE_2D;
    cur_alg = ALG_ASTAR;

    int running = 1;
    int speed_div = 0;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;
        int want_bmp = 0;

        long now_ms = vibe_clock_ms();
        if (now_ms < 0) now_ms = 0;

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k == '3' || k == '\t') {
                app_mode = (app_mode == MODE_2D) ? MODE_3D : MODE_2D;
                if (app_mode == MODE_3D) {
                    if (!player_can_stand(p_x, p_y)) reset_player_to_start();
                    ensure_3d_hint();
                }
                continue;
            }
            if (k == 'r' || k == 'R') {
                maze_seed = (maze_seed * 1103515245u + 12345u) % 8999u + 1000u;
                generate_maze(gen_kind, maze_seed);
                continue;
            }
            if (k == 'b' || k == 'B') {
                want_bmp = 1;
                continue;
            }

            if (app_mode == MODE_2D) {
                if (k == ' ') {
                    if (sol.state == SOLVE_RUN) sol.state = SOLVE_PAUSED;
                    else if (sol.state == SOLVE_PAUSED) sol.state = SOLVE_RUN;
                    else solver_start(cur_alg);
                } else if (k == 's' || k == 'S') {
                    want_bmp = 1;
                } else if (k == 'g' || k == 'G') {
                    generate_maze((gen_kind + 1) % GEN_COUNT, maze_seed);
                } else if (k == 'p' || k == 'P') {
                    solver_start((cur_alg + 1) % ALG_COUNT);
                } else if (k == 't' || k == 'T') {
                    click_tool = (click_tool + 1) % 3;
                } else if (k == 'c' || k == 'C') {
                    solver_reset();
                } else if (k == '.' || k == 'n' || k == 'N') {
                    if (sol.state == SOLVE_IDLE || sol.state == SOLVE_FOUND || sol.state == SOLVE_NONE) {
                        solver_start(cur_alg);
                        sol.state = SOLVE_PAUSED;
                        solver_step();
                    } else {
                        sol.state = SOLVE_PAUSED;
                        solver_step();
                    }
                } else if (k == '[' || k == '-') {
                    anim_speed = ag_clamp(anim_speed - 1, 1, 10);
                } else if (k == ']' || k == '=' || k == '+') {
                    anim_speed = ag_clamp(anim_speed + 1, 1, 10);
                } else if (k == 'h' || k == 'H') {
                    solver_start(ALG_ASTAR);
                }
            } else {
                /* 3D First-Person Raycaster Controls */
                if (victory_active && (k == ' ' || k == '\n')) {
                    advance_next_level();
                    continue;
                }
                if (k == 'w' || k == 'W' || k == 'i' || k == 'I') {
                    p_vel_fwd = ag_clamp(p_vel_fwd + 20000, -34000, 34000);
                } else if (k == 's' || k == 'S' || k == 'k' || k == 'K') {
                    p_vel_fwd = ag_clamp(p_vel_fwd - 18000, -34000, 34000);
                } else if (k == 'a' || k == 'A' || k == 'j' || k == 'J') {
                    p_vel_turn = ag_clamp(p_vel_turn - 150, -360, 360);
                } else if (k == 'd' || k == 'D' || k == 'l' || k == 'L') {
                    p_vel_turn = ag_clamp(p_vel_turn + 150, -360, 360);
                } else if (k == 'h' || k == 'H') {
                    hint_3d_on = !hint_3d_on;
                } else if (k == 'm' || k == 'M') {
                    minimap_3d_on = !minimap_3d_on;
                }
            }
        }
        if (!running) break;

        /* Poll mouse clicks */
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long x = vibe_mouse_x();
            long y = vibe_mouse_y();
            if (x < 0 || y < 0) break;
            mx = (int)x;
            my = (int)y;
            clicked = 1;
        }

        /* Advance animated 2D pathfinding or 3D physics */
        if (app_mode == MODE_2D && sol.state == SOLVE_RUN) {
            static const int steps_lut[11] = { 0, 1, 1, 1, 2, 4, 7, 12, 20, 40, 2000 };
            int do_steps = steps_lut[ag_clamp(anim_speed, 1, 10)];
            if (anim_speed == 1) {
                if ((++speed_div % 4) != 0) do_steps = 0;
            } else if (anim_speed == 2) {
                if ((++speed_div % 2) != 0) do_steps = 0;
            }
            for (int s = 0; s < do_steps && sol.state == SOLVE_RUN; ++s) {
                solver_step();
            }
        } else if (app_mode == MODE_3D) {
            update_3d_physics(now_ms);
        }

        ++anim_tick;
        render_frame_and_ui(clicked, mx, my, now_ms, &want_bmp);

        /* Handle BMP export after rendering so exported image matches current frame */
        if (want_bmp) {
            trigger_interactive_bmp(now_ms);
            int dummy = 0;
            render_frame_and_ui(0, 0, 0, now_ms, &dummy);
        }

        if (ag_present() < 0) break;

        int fast_frame = (app_mode == MODE_3D) || (sol.state == SOLVE_RUN);
        vibe_sleep(fast_frame ? 20u : 30u);
    }

    return 0;
}
