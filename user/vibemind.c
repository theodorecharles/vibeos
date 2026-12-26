/* VibeMind — Computer Science & AI Visual Laboratory (640x360)
 * Three interactive labs in pure integer fixed-point math (zero libc):
 *   1. Sorting Algorithm Lab (Quick, Merge, Heap, Shell, Comb, Insertion)
 *   2. Neural Net Playground (2-6-1 Q10 MLP Backprop, Heatmap, Sparkline)
 *   3. Graph Algorithms Lab (12-node Planar Dijkstra & Kruskal MST)
 * Native x86-64 ELF64 application for VibeOS using art_gfx.h and vibe_util.h. */

#include "art_gfx.h"
#include "vibe_util.h"

/* ============================================================================
 * Layout Constants (640x360 Dark Studio Chrome)
 * ============================================================================ */

#define LAB_SORT  0
#define LAB_MLP   1
#define LAB_GRAPH 2

#define TAB_X     6
#define TAB_Y     27
#define TAB_W     144
#define TAB_GAP   4
#define TAB_H     20

#define VP_X      6
#define VP_Y      50
#define VP_W      440
#define VP_H      288

#define PANEL_X   452
#define PANEL_Y   27
#define PANEL_W   182
#define PANEL_H   311

/* Neural Net viewport sub-regions */
#define HM_GRID   64
#define HM_CELL   4
#define HM_X      16
#define HM_Y      68
#define HM_W      (HM_GRID * HM_CELL) /* 256 */
#define HM_H      (HM_GRID * HM_CELL) /* 256 */

/* Extra Dark Studio accents */
#define VM_GRID_COL   0x141b29u
#define VM_ROSE       0xf43f5eu
#define VM_CYAN_DARK  0x0c4a6eu
#define VM_AMBER_DARK 0x9a3412u
#define VM_SLATE_EDGE 0x334155u
#define VM_REJECT_COL 0x6b2135u

/* ============================================================================
 * Freestanding Helpers: String, PRNG, Custom Glow Drawing
 * ============================================================================ */

static void str_append(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len < cap - 1) {
        dst[len++] = src[i++];
    }
    dst[len] = 0;
}

static void str_append_char(char *dst, int cap, char c) {
    if (!dst || cap <= 0) return;
    int len = ag_slen(dst);
    if (len < cap - 1) {
        dst[len++] = c;
        dst[len] = 0;
    }
}

static void str_append_int(char *dst, int cap, long v) {
    char num[24];
    ag_int_str(num, v);
    str_append(dst, cap, num);
}

/* Format non-negative Q10 value (1024 = 1.000) as "D.DDD" */
static void str_append_q10(char *dst, int cap, int q10) {
    if (q10 < 0) {
        str_append_char(dst, cap, '-');
        q10 = -q10;
    }
    int milli = (int)(((long)q10 * 1000L + 512L) >> 10);
    int whole = milli / 1000;
    int frac = milli % 1000;
    str_append_int(dst, cap, whole);
    str_append_char(dst, cap, '.');
    str_append_char(dst, cap, (char)('0' + (frac / 100) % 10));
    str_append_char(dst, cap, (char)('0' + (frac / 10) % 10));
    str_append_char(dst, cap, (char)('0' + (frac % 10)));
}

/* Deterministic 32-bit LCG */
static unsigned vm_rng_next(unsigned *state) {
    *state = (*state) * 1664525u + 1013904223u;
    return *state;
}

static int vm_rng_range(unsigned *state, int lo, int hi) {
    if (hi <= lo) return lo;
    unsigned span = (unsigned)(hi - lo + 1);
    return lo + (int)((vm_rng_next(state) >> 8) % span);
}

/* Soft alpha circle (for glowing graph nodes and halos) */
static void vm_fill_circle_a(int cx, int cy, int r, unsigned rgb, int a) {
    if (r <= 0 || a <= 0) return;
    int r2 = r * r;
    for (int dy = -r; dy <= r; ++dy) {
        int y = cy + dy;
        if ((unsigned)y >= (unsigned)AG_H) continue;
        int dx = (int)ag_isqrt((unsigned)(r2 - dy * dy));
        int x0 = ag_max(cx - dx, 0);
        int x1 = ag_min(cx + dx, AG_W - 1);
        for (int x = x0; x <= x1; ++x) {
            ag_px_a(x, y, rgb, a);
        }
    }
}

/* Luminous glowing edge: translucent outer halo + solid core */
static void vm_glow_line(int x0, int y0, int x1, int y1,
                         unsigned glow_rgb, unsigned core_rgb,
                         int halo_r, int halo_a, int thick_core) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    int px = x0, py = y0;
    if (halo_r > 0 && halo_a > 0) {
        for (;;) {
            for (int oy = -halo_r; oy <= halo_r; ++oy) {
                for (int ox = -halo_r; ox <= halo_r; ++ox) {
                    if (ox * ox + oy * oy <= halo_r * halo_r) {
                        ag_px_a(px + ox, py + oy, glow_rgb, halo_a);
                    }
                }
            }
            if (px == x1 && py == y1) break;
            int e2 = err << 1;
            if (e2 >= dy) { err += dy; px += sx; }
            if (e2 <= dx) { err += dx; py += sy; }
        }
    }
    if (thick_core > 0) {
        ag_thick_line(x0, y0, x1, y1, thick_core, core_rgb);
    } else {
        ag_line(x0, y0, x1, y1, core_rgb);
    }
}

static void vm_line_a(int x0, int y0, int x1, int y1, unsigned rgb, int a) {
    int dx = ag_abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
    int dy = -ag_abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (;;) {
        ag_px_a(x0, y0, rgb, a);
        if (x0 == x1 && y0 == y1) break;
        int e2 = err << 1;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

/* ============================================================================
 * Toast Notification & Shared App State
 * ============================================================================ */

static int cur_lab = LAB_SORT;
static char toast_msg[64];
static unsigned toast_until = 0;

static void set_toast(const char *msg, unsigned duration_ms) {
    ag_scpy(toast_msg, msg, (int)sizeof(toast_msg));
    long now = vibe_clock_ms();
    if (now < 0) now = 0;
    toast_until = (unsigned)now + duration_ms;
}

static int toast_active(void) {
    if (toast_msg[0] == 0) return 0;
    long now = vibe_clock_ms();
    if (now < 0) return 0;
    return ((int)((unsigned)now - toast_until) < 0);
}

/* ============================================================================
 * LAB 1: SORTING ALGORITHM VISUALIZER (64 Bars, 6 True Step-by-Step Engines)
 * ============================================================================ */

#define SORT_N 64

enum {
    SORT_QUICK  = 0,
    SORT_MERGE  = 1,
    SORT_HEAP   = 2,
    SORT_SHELL  = 3,
    SORT_COMB   = 4,
    SORT_INSERT = 5,
    SORT_ALGO_COUNT = 6
};

static const char *const sort_names[SORT_ALGO_COUNT] = {
    "QUICK", "MERGE", "HEAP", "SHELL", "COMB", "INSERT"
};

static const char *const sort_full_names[SORT_ALGO_COUNT] = {
    "QuickSort", "MergeSort", "HeapSort",
    "ShellSort", "CombSort", "InsertionSort"
};

static const int shell_gaps[5] = { 57, 23, 10, 4, 1 };

typedef struct {
    int arr[SORT_N];
    int algo;
    int playing;
    int speed;        /* 1..24 */
    int frame_acc;
    int done;
    int verify_sweep; /* 0..SORT_N green verification wave after done */
    int comparisons;
    int swaps;
    int cmp_a, cmp_b;
    int swap_a, swap_b;
    int pivot_idx;
    unsigned rng;

    /* QuickSort iterative stack state */
    int qs_lo[SORT_N];
    int qs_hi[SORT_N];
    int qs_sp;
    int qs_active;
    int qs_cur_lo, qs_cur_hi;
    int qs_i, qs_j;

    /* MergeSort bottom-up state */
    int ms_tmp[SORT_N];
    int ms_width;
    int ms_left, ms_mid, ms_right;
    int ms_i, ms_j, ms_k;
    int ms_phase;

    /* HeapSort iterative state */
    int hs_phase;
    int hs_build_i;
    int hs_end;
    int hs_sifting;
    int hs_root, hs_limit;

    /* ShellSort state */
    int sh_gap_idx;
    int sh_i, sh_j;

    /* CombSort state */
    int cb_gap;
    int cb_i;
    int cb_swapped;
    int cb_need_gap;

    /* InsertionSort state */
    int in_i, in_j;
} SortState;

static SortState ss;

static int sort_is_sorted(const int *a, int n) {
    for (int i = 0; i + 1 < n; ++i) {
        if (a[i] > a[i + 1]) return 0;
    }
    return 1;
}

static void sort_swap_elems(SortState *s, int i, int j) {
    int t = s->arr[i];
    s->arr[i] = s->arr[j];
    s->arr[j] = t;
    s->swaps++;
    s->swap_a = i;
    s->swap_b = j;
}

static void sort_reset_algo_state(SortState *s) {
    s->done = 0;
    s->verify_sweep = 0;
    s->comparisons = 0;
    s->swaps = 0;
    s->cmp_a = -1;
    s->cmp_b = -1;
    s->swap_a = -1;
    s->swap_b = -1;
    s->pivot_idx = -1;
    s->frame_acc = 0;

    /* QuickSort init */
    s->qs_sp = 0;
    s->qs_lo[0] = 0;
    s->qs_hi[0] = SORT_N - 1;
    s->qs_sp = 1;
    s->qs_active = 0;
    s->qs_cur_lo = 0;
    s->qs_cur_hi = SORT_N - 1;
    s->qs_i = 0;
    s->qs_j = 0;

    /* MergeSort init */
    s->ms_width = 1;
    s->ms_left = 0;
    s->ms_mid = 0;
    s->ms_right = 0;
    s->ms_i = 0;
    s->ms_j = 0;
    s->ms_k = 0;
    s->ms_phase = 0;

    /* HeapSort init */
    s->hs_phase = 0;
    s->hs_build_i = (SORT_N / 2) - 1;
    s->hs_end = SORT_N - 1;
    s->hs_sifting = 0;
    s->hs_root = 0;
    s->hs_limit = SORT_N - 1;

    /* ShellSort init */
    s->sh_gap_idx = 0;
    s->sh_i = shell_gaps[0];
    s->sh_j = shell_gaps[0];

    /* CombSort init */
    s->cb_gap = SORT_N;
    s->cb_i = 0;
    s->cb_swapped = 1;
    s->cb_need_gap = 1;

    /* InsertionSort init */
    s->in_i = 1;
    s->in_j = 1;
}

static void sort_shuffle(SortState *s) {
    for (int i = 0; i < SORT_N; ++i) s->arr[i] = i + 1;
    for (int i = SORT_N - 1; i > 0; --i) {
        int j = vm_rng_range(&s->rng, 0, i);
        int t = s->arr[i];
        s->arr[i] = s->arr[j];
        s->arr[j] = t;
    }
    sort_reset_algo_state(s);
}

static void sort_reverse(SortState *s) {
    for (int i = 0; i < SORT_N; ++i) s->arr[i] = SORT_N - i;
    sort_reset_algo_state(s);
}

static void sort_init(SortState *s, unsigned seed) {
    vu_memset(s, 0, sizeof(*s));
    s->algo = SORT_QUICK;
    s->playing = 1;
    s->speed = 5;
    s->rng = seed ? seed : 0x50471234u;
    sort_shuffle(s);
}

static void sort_step_quick(SortState *s) {
    for (;;) {
        if (!s->qs_active) {
            if (s->qs_sp <= 0) {
                s->done = 1;
                return;
            }
            s->qs_sp--;
            int lo = s->qs_lo[s->qs_sp];
            int hi = s->qs_hi[s->qs_sp];
            if (lo >= hi) continue;

            /* Move middle element to hi as pivot to avoid sorted worst-case */
            int mid = (lo + hi) >> 1;
            if (mid != hi) sort_swap_elems(s, mid, hi);
            s->qs_cur_lo = lo;
            s->qs_cur_hi = hi;
            s->qs_i = lo;
            s->qs_j = lo;
            s->qs_active = 1;
            s->pivot_idx = hi;
            /* Proceed immediately into first comparison if no swap occurred */
            if (mid != hi) return;
        }

        s->pivot_idx = s->qs_cur_hi;
        if (s->qs_j < s->qs_cur_hi) {
            s->comparisons++;
            s->cmp_a = s->qs_j;
            s->cmp_b = s->qs_cur_hi;
            if (s->arr[s->qs_j] <= s->arr[s->qs_cur_hi]) {
                if (s->qs_i != s->qs_j) {
                    sort_swap_elems(s, s->qs_i, s->qs_j);
                }
                s->qs_i++;
            }
            s->qs_j++;
            return;
        }

        /* Place pivot into final position p = qs_i */
        int p = s->qs_i;
        if (p != s->qs_cur_hi) {
            sort_swap_elems(s, p, s->qs_cur_hi);
        }
        s->pivot_idx = p;

        int l_lo = s->qs_cur_lo, l_hi = p - 1;
        int r_lo = p + 1, r_hi = s->qs_cur_hi;
        /* Push larger subrange first so stack depth <= O(log N) */
        if ((l_hi - l_lo) > (r_hi - r_lo)) {
            if (l_lo < l_hi && s->qs_sp < SORT_N) {
                s->qs_lo[s->qs_sp] = l_lo;
                s->qs_hi[s->qs_sp] = l_hi;
                s->qs_sp++;
            }
            if (r_lo < r_hi && s->qs_sp < SORT_N) {
                s->qs_lo[s->qs_sp] = r_lo;
                s->qs_hi[s->qs_sp] = r_hi;
                s->qs_sp++;
            }
        } else {
            if (r_lo < r_hi && s->qs_sp < SORT_N) {
                s->qs_lo[s->qs_sp] = r_lo;
                s->qs_hi[s->qs_sp] = r_hi;
                s->qs_sp++;
            }
            if (l_lo < l_hi && s->qs_sp < SORT_N) {
                s->qs_lo[s->qs_sp] = l_lo;
                s->qs_hi[s->qs_sp] = l_hi;
                s->qs_sp++;
            }
        }
        s->qs_active = 0;
        if (s->qs_sp == 0) s->done = 1;
        return;
    }
}

static void sort_step_merge(SortState *s) {
    if (s->ms_phase == 0) {
        while (s->ms_width < SORT_N) {
            int mid = ag_min(s->ms_left + s->ms_width, SORT_N);
            int right = ag_min(s->ms_left + 2 * s->ms_width, SORT_N);
            if (mid < right) {
                for (int t = s->ms_left; t < right; ++t) {
                    s->ms_tmp[t] = s->arr[t];
                }
                s->ms_mid = mid;
                s->ms_right = right;
                s->ms_i = s->ms_left;
                s->ms_j = mid;
                s->ms_k = s->ms_left;
                s->ms_phase = 1;
                break;
            }
            s->ms_left += 2 * s->ms_width;
            if (s->ms_left >= SORT_N) {
                s->ms_width *= 2;
                s->ms_left = 0;
            }
        }
        if (s->ms_phase == 0) {
            s->done = 1;
            return;
        }
    }

    s->pivot_idx = s->ms_mid;
    if (s->ms_i < s->ms_mid && s->ms_j < s->ms_right) {
        s->comparisons++;
        s->cmp_a = s->ms_i;
        s->cmp_b = s->ms_j;
        if (s->ms_tmp[s->ms_i] <= s->ms_tmp[s->ms_j]) {
            s->arr[s->ms_k] = s->ms_tmp[s->ms_i++];
        } else {
            s->arr[s->ms_k] = s->ms_tmp[s->ms_j++];
        }
    } else if (s->ms_i < s->ms_mid) {
        s->arr[s->ms_k] = s->ms_tmp[s->ms_i++];
    } else if (s->ms_j < s->ms_right) {
        s->arr[s->ms_k] = s->ms_tmp[s->ms_j++];
    }
    s->swaps++;
    s->swap_a = s->ms_k;
    s->ms_k++;

    if (s->ms_k >= s->ms_right) {
        s->ms_left += 2 * s->ms_width;
        if (s->ms_left >= SORT_N) {
            s->ms_width *= 2;
            s->ms_left = 0;
        }
        s->ms_phase = 0;
        if (s->ms_width >= SORT_N) s->done = 1;
    }
}

static void sort_step_heap(SortState *s) {
    for (;;) {
        if (s->hs_sifting) {
            int child = 2 * s->hs_root + 1;
            if (child <= s->hs_limit) {
                int best = s->hs_root;
                s->comparisons++;
                s->cmp_a = best;
                s->cmp_b = child;
                if (s->arr[child] > s->arr[best]) best = child;
                if (child + 1 <= s->hs_limit) {
                    s->comparisons++;
                    s->cmp_b = child + 1;
                    if (s->arr[child + 1] > s->arr[best]) best = child + 1;
                }
                s->pivot_idx = s->hs_limit;
                if (best != s->hs_root) {
                    sort_swap_elems(s, s->hs_root, best);
                    s->hs_root = best;
                } else {
                    s->hs_sifting = 0;
                }
                return;
            }
            s->hs_sifting = 0;
        } else if (s->hs_phase == 0) {
            if (s->hs_build_i >= 0) {
                s->hs_root = s->hs_build_i--;
                s->hs_limit = SORT_N - 1;
                s->hs_sifting = 1;
            } else {
                s->hs_phase = 1;
                s->hs_end = SORT_N - 1;
            }
        } else {
            if (s->hs_end <= 0) {
                s->done = 1;
                return;
            }
            sort_swap_elems(s, 0, s->hs_end);
            s->hs_end--;
            s->pivot_idx = s->hs_end;
            if (s->hs_end > 0) {
                s->hs_root = 0;
                s->hs_limit = s->hs_end;
                s->hs_sifting = 1;
            } else {
                s->done = 1;
            }
            return;
        }
    }
}

static void sort_step_shell(SortState *s) {
    while (s->sh_gap_idx < 5 && s->sh_i >= SORT_N) {
        s->sh_gap_idx++;
        if (s->sh_gap_idx < 5) {
            s->sh_i = shell_gaps[s->sh_gap_idx];
            s->sh_j = s->sh_i;
        }
    }
    if (s->sh_gap_idx >= 5) {
        s->done = 1;
        return;
    }
    int gap = shell_gaps[s->sh_gap_idx];
    s->comparisons++;
    s->cmp_a = s->sh_j - gap;
    s->cmp_b = s->sh_j;
    if (s->arr[s->sh_j - gap] > s->arr[s->sh_j]) {
        sort_swap_elems(s, s->sh_j - gap, s->sh_j);
        s->sh_j -= gap;
        if (s->sh_j < gap) {
            s->sh_i++;
            s->sh_j = s->sh_i;
        }
    } else {
        s->sh_i++;
        s->sh_j = s->sh_i;
    }
    if (s->sh_gap_idx == 4 && s->sh_i >= SORT_N) {
        s->done = 1;
    }
}

static void sort_step_comb(SortState *s) {
    if (s->cb_need_gap) {
        s->cb_gap = (s->cb_gap * 10) / 13;
        if (s->cb_gap < 1) s->cb_gap = 1;
        s->cb_i = 0;
        s->cb_swapped = 0;
        s->cb_need_gap = 0;
    }
    s->comparisons++;
    s->cmp_a = s->cb_i;
    s->cmp_b = s->cb_i + s->cb_gap;
    if (s->arr[s->cb_i] > s->arr[s->cb_i + s->cb_gap]) {
        sort_swap_elems(s, s->cb_i, s->cb_i + s->cb_gap);
        s->cb_swapped = 1;
    }
    s->cb_i++;
    if (s->cb_i + s->cb_gap >= SORT_N) {
        if (s->cb_gap == 1 && !s->cb_swapped) {
            s->done = 1;
        } else {
            s->cb_need_gap = 1;
        }
    }
}

static void sort_step_insert(SortState *s) {
    if (s->in_i >= SORT_N) {
        s->done = 1;
        return;
    }
    s->comparisons++;
    s->cmp_a = s->in_j - 1;
    s->cmp_b = s->in_j;
    if (s->arr[s->in_j - 1] > s->arr[s->in_j]) {
        sort_swap_elems(s, s->in_j - 1, s->in_j);
        s->in_j--;
        if (s->in_j <= 0) {
            s->in_i++;
            s->in_j = s->in_i;
        }
    } else {
        s->in_i++;
        s->in_j = s->in_i;
    }
    if (s->in_i >= SORT_N) {
        s->done = 1;
    }
}

static void sort_step(SortState *s) {
    if (s->done) return;
    s->cmp_a = -1;
    s->cmp_b = -1;
    s->swap_a = -1;
    s->swap_b = -1;
    s->pivot_idx = -1;

    switch (s->algo) {
    case SORT_QUICK:  sort_step_quick(s);  break;
    case SORT_MERGE:  sort_step_merge(s);  break;
    case SORT_HEAP:   sort_step_heap(s);   break;
    case SORT_SHELL:  sort_step_shell(s);  break;
    case SORT_COMB:   sort_step_comb(s);   break;
    case SORT_INSERT: sort_step_insert(s); break;
    default:          s->done = 1;         break;
    }
    if (s->done) {
        s->cmp_a = -1;
        s->cmp_b = -1;
        s->swap_a = -1;
        s->swap_b = -1;
        s->pivot_idx = -1;
    }
}

static void sort_tick_frame(SortState *s) {
    if (s->done) {
        if (s->verify_sweep < SORT_N) s->verify_sweep += 3;
        if (s->verify_sweep > SORT_N) s->verify_sweep = SORT_N;
        return;
    }
    if (!s->playing) return;
    int steps = 0;
    if (s->speed == 1) {
        s->frame_acc++;
        if (s->frame_acc >= 3) { s->frame_acc = 0; steps = 1; }
    } else if (s->speed == 2) {
        s->frame_acc++;
        if (s->frame_acc >= 2) { s->frame_acc = 0; steps = 1; }
    } else {
        steps = s->speed - 2;
    }
    for (int i = 0; i < steps && !s->done; ++i) {
        sort_step(s);
    }
}

static void render_sort_viewport(void) {
    ag_panel(VP_X, VP_Y, VP_W, VP_H, AG_WELL, AG_BORDER2);

    /* Top telemetry banner inside viewport */
    int sorted_now = sort_is_sorted(ss.arr, SORT_N);
    ag_rect(VP_X + 1, VP_Y + 1, VP_W - 2, 20, 0x101724u);
    ag_rect(VP_X + 1, VP_Y + 21, VP_W - 2, 1, AG_BORDER);

    char hdr[64];
    hdr[0] = 0;
    str_append(hdr, (int)sizeof(hdr), sort_full_names[ss.algo]);
    str_append(hdr, (int)sizeof(hdr), "  CMP:");
    str_append_int(hdr, (int)sizeof(hdr), ss.comparisons);
    str_append(hdr, (int)sizeof(hdr), "  SWP:");
    str_append_int(hdr, (int)sizeof(hdr), ss.swaps);
    ag_text(VP_X + 8, VP_Y + 7, hdr, AG_TEXT);

    const char *chk = sorted_now ? "SORTED: OK" : (ss.playing ? "RUNNING" : "PAUSED");
    unsigned chk_col = sorted_now ? AG_OK : (ss.playing ? AG_ACCENT : AG_WARN);
    int cw = ag_slen(chk) * 6;
    ag_panel(VP_X + VP_W - cw - 14, VP_Y + 4, cw + 8, 14, AG_WELL, chk_col);
    ag_text(VP_X + VP_W - cw - 10, VP_Y + 7, chk, chk_col);

    /* Chart region with Y-axis reference grid */
    int base_y = VP_Y + VP_H - 22; /* 316 */
    int max_h = 224;               /* bar heights 4..224 */
    int bar_x0 = VP_X + 34;        /* 40; 64*6 = 384 -> ends 424 */

    for (int tick = 16; tick <= 64; tick += 16) {
        int ty = base_y - (tick * max_h) / SORT_N;
        ag_rect(bar_x0 - 3, ty, SORT_N * 6 + 6, 1, VM_GRID_COL);
        char lbl[8];
        ag_int_str(lbl, tick);
        int lw = ag_slen(lbl) * 6;
        ag_text(bar_x0 - lw - 6, ty - 3, lbl, AG_MUTED);
    }
    ag_rect(bar_x0 - 3, base_y, SORT_N * 6 + 6, 1, AG_BORDER);

    /* QuickSort pivot horizontal reference guide */
    if (!ss.done && ss.algo == SORT_QUICK && ss.pivot_idx >= 0 && ss.pivot_idx < SORT_N) {
        int ph = (ss.arr[ss.pivot_idx] * max_h) / SORT_N;
        int py = base_y - ph;
        for (int gx = bar_x0; gx < bar_x0 + SORT_N * 6; gx += 4) {
            ag_rect(gx, py, 2, 1, ag_blend(AG_WELL, AG_ACCENT2, 150));
        }
    }

    /* Draw 64 colored vertical bars */
    for (int i = 0; i < SORT_N; ++i) {
        int v = ss.arr[i];
        int bh = (v * max_h) / SORT_N;
        if (bh < 3) bh = 3;
        int bx = bar_x0 + i * 6;
        int by = base_y - bh;

        int hue = ((v - 1) * 270) / (SORT_N - 1);
        unsigned col = ag_hsv(hue, 210, 232);
        unsigned cap_col = ag_blend(col, 0xffffffu, 75);

        int is_swap = (i == ss.swap_a || i == ss.swap_b);
        int is_cmp  = (i == ss.cmp_a  || i == ss.cmp_b);
        int is_piv  = (i == ss.pivot_idx);

        if (is_swap) {
            col = VM_ROSE;
            cap_col = 0xffffffu;
        } else if (is_cmp) {
            col = AG_WARN;
            cap_col = 0xffffffu;
        } else if (is_piv) {
            col = AG_ACCENT2;
            cap_col = 0xffffffu;
        } else if (ss.done && sorted_now && i < ss.verify_sweep) {
            if (i >= ss.verify_sweep - 4 && ss.verify_sweep < SORT_N) {
                col = AG_OK;
                cap_col = 0xffffffu;
            } else {
                cap_col = AG_OK;
            }
        }

        /* Bar body with subtle vertical shading */
        unsigned bot_col = ag_blend(col, 0x050810u, 90);
        ag_grad_v(bx, by, 5, bh, col, bot_col);
        ag_rect(bx, by, 5, 2, cap_col);

        /* Active pointer indicators below baseline */
        if (is_swap) {
            ag_rect(bx + 1, base_y + 3, 3, 4, VM_ROSE);
        } else if (is_cmp) {
            ag_rect(bx + 1, base_y + 3, 3, 4, AG_WARN);
        } else if (is_piv) {
            ag_rect(bx + 1, base_y + 3, 3, 4, AG_ACCENT2);
        }
    }

    /* Bottom legend strip */
    int ly = VP_Y + VP_H - 12;
    ag_rect(VP_X + 10, ly + 1, 6, 5, AG_WARN);
    ag_text(VP_X + 19, ly, "COMPARE", AG_MUTED);
    ag_rect(VP_X + 74, ly + 1, 6, 5, VM_ROSE);
    ag_text(VP_X + 83, ly, "SWAP/WRITE", AG_MUTED);
    ag_rect(VP_X + 156, ly + 1, 6, 5, AG_ACCENT2);
    ag_text(VP_X + 165, ly, "PIVOT/BOUND", AG_MUTED);
    ag_rect(VP_X + 244, ly + 1, 6, 5, AG_OK);
    ag_text(VP_X + 253, ly, "VERIFIED", AG_MUTED);
}

static int render_sort_panel(int clicked, int mx, int my) {
    int changed = 0;
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12; /* 170 */

    ag_text(ix, 34, "SORT ALGORITHM", AG_MUTED);
    for (int a = 0; a < SORT_ALGO_COUNT; ++a) {
        int bx = ix + (a & 1) * 87;
        int by = 45 + (a >> 1) * 23;
        if (ag_button(bx, by, 83, 20, sort_names[a],
                      ss.algo == a, AG_ACCENT, clicked, mx, my)) {
            ss.algo = a;
            if (sort_is_sorted(ss.arr, SORT_N)) {
                sort_shuffle(&ss);
            } else {
                sort_reset_algo_state(&ss);
            }
            ss.playing = 1;
            changed = 1;
        }
    }

    ag_rect(ix, 116, iw, 1, AG_BORDER);
    ag_text(ix, 122, "CONTROLS", AG_MUTED);

    if (ag_button(ix, 133, 83, 20, ss.playing ? "PAUSE" : "PLAY",
                  ss.playing, AG_OK, clicked, mx, my)) {
        if (ss.done) sort_shuffle(&ss);
        ss.playing = !ss.playing;
        changed = 1;
    }
    if (ag_button(ix + 87, 133, 83, 20, "STEP", 0, AG_ACCENT, clicked, mx, my)) {
        ss.playing = 0;
        sort_step(&ss);
        changed = 1;
    }
    if (ag_button(ix, 156, 83, 20, "SHUFFLE", 0, AG_WARN, clicked, mx, my)) {
        sort_shuffle(&ss);
        ss.playing = 1;
        changed = 1;
    }
    if (ag_button(ix + 87, 156, 83, 20, "REVERSE", 0, AG_ACCENT2, clicked, mx, my)) {
        sort_reverse(&ss);
        ss.playing = 1;
        changed = 1;
    }
    if (ag_slider(ix, 180, iw, 18, "SPEED", &ss.speed, 1, 24, clicked, mx, my)) {
        changed = 1;
    }

    ag_rect(ix, 203, iw, 1, AG_BORDER);
    ag_text(ix, 209, "LIVE TELEMETRY", AG_MUTED);
    ag_panel(ix, 220, iw, 78, AG_WELL, AG_BORDER);

    int sorted_now = sort_is_sorted(ss.arr, SORT_N);
    ag_text(ix + 6, 227, "ALGO:", AG_MUTED);
    ag_text(ix + 44, 227, sort_full_names[ss.algo], AG_ACCENT);

    ag_text(ix + 6, 241, "BARS:", AG_MUTED);
    ag_text_int(ix + 44, 241, SORT_N, AG_TEXT);

    ag_text(ix + 6, 255, "CMPS:", AG_MUTED);
    ag_text_int(ix + 44, 255, ss.comparisons, AG_WARN);

    ag_text(ix + 6, 269, "SWPS:", AG_MUTED);
    ag_text_int(ix + 44, 269, ss.swaps, VM_ROSE);

    ag_text(ix + 6, 283, "CHECK:", AG_MUTED);
    ag_text(ix + 48, 283, sorted_now ? "SORTED OK" : "UNSORTED",
            sorted_now ? AG_OK : AG_MUTED);

    return changed;
}

/* ============================================================================
 * LAB 2: NEURAL NET PLAYGROUND (2-6-1 Q10 Fixed-Point MLP Backpropagation)
 * ============================================================================ */

#define MLP_HIDDEN   6
#define MLP_MAX_PTS  96
#define MLP_HIST_MAX 128

enum {
    MLP_PRESET_LINEAR = 0,
    MLP_PRESET_XOR    = 1,
    MLP_PRESET_CIRCLE = 2,
    MLP_PRESET_MOONS  = 3,
    MLP_PRESET_COUNT  = 4
};

static const char *const mlp_preset_names[MLP_PRESET_COUNT] = {
    "LINEAR", "XOR", "CIRCLE", "MOONS"
};

/* Exact Q10 tanh(x) LUT for x in [0.0, 4.0] step 0.0625 (64 Q10 units) */
static const short tanh_q10_lut[65] = {
       0,   64,  127,  190,  251,  310,  367,  421,  473,  522,
     568,  611,  650,  687,  721,  752,  780,  805,  829,  850,
     869,  886,  901,  915,  927,  938,  948,  956,  964,  971,
     977,  982,  987,  991,  995,  999, 1001, 1004, 1006, 1008,
    1010, 1012, 1013, 1015, 1016, 1017, 1018, 1018, 1019, 1020,
    1020, 1021, 1021, 1021, 1022, 1022, 1022, 1022, 1023, 1023,
    1023, 1023, 1023, 1023, 1023
};

static inline int q10_mul(long a, long b) {
    long p = a * b;
    if (p >= 0) return (int)((p + 512L) >> 10);
    return -(int)(((-p) + 512L) >> 10);
}

static inline int div_round(long num, int den) {
    if (den <= 0) return 0;
    if (num >= 0) return (int)((num + (long)(den >> 1)) / (long)den);
    return -(int)(((-num) + (long)(den >> 1)) / (long)den);
}

static int tanh_q10(int z) {
    int neg = 0;
    if (z < 0) { neg = 1; z = -z; }
    int v;
    if (z >= 4096) {
        v = 1023;
    } else {
        int idx = z >> 6;
        int frac = z & 63;
        int a = tanh_q10_lut[idx];
        int b = tanh_q10_lut[idx + 1];
        v = a + (((b - a) * frac + 32) >> 6);
    }
    return neg ? -v : v;
}

/* Sigmoid via identity: sig(z) = 0.5 * (1 + tanh(z / 2)), returns [0..1023] */
static inline int sig_q10(int z) {
    return (1024 + tanh_q10(z >> 1)) >> 1;
}

typedef struct {
    short x0;  /* Q10 in [-1024, +1024] */
    short x1;  /* Q10 in [-1024, +1024] */
    unsigned char cls; /* 0 = Class A, 1 = Class B */
} MlpPoint;

typedef struct {
    /* 2-6-1 Q10 weights & biases */
    int w1[MLP_HIDDEN][2];
    int b1[MLP_HIDDEN];
    int w2[MLP_HIDDEN];
    int b2;

    /* Momentum velocities (Q10) */
    int vw1[MLP_HIDDEN][2];
    int vb1[MLP_HIDDEN];
    int vw2[MLP_HIDDEN];
    int vb2;

    /* Training data */
    MlpPoint pts[MLP_MAX_PTS];
    int n_pts;
    int preset;
    int add_class; /* 0 = Class A, 1 = Class B */

    /* Training controls & metrics */
    int training;
    int lr_pct;       /* 5..50 -> Q10 lr = (lr_pct * 1024) / 100 */
    int ep_per_frame; /* 1..12 */
    int epoch;
    int loss_q10;     /* MSE in Q10 (0..1024) */
    int acc_pct;      /* 0..100 */
    unsigned rng;

    /* Loss sparkline ring/history */
    unsigned short loss_hist[MLP_HIST_MAX];
    int loss_count;

    /* Cached 64x64 decision-boundary probabilities (Q10: 0..1023) */
    unsigned short heatmap[HM_GRID * HM_GRID];
    int heatmap_dirty;

    /* Last hidden activations (averaged across dataset for visualization) */
    int mean_act[MLP_HIDDEN];
} MlpState;

static MlpState mlp;

static int mlp_forward(const MlpState *m, int x0, int x1, int a1_out[MLP_HIDDEN]) {
    long z2 = (long)m->b2;
    for (int h = 0; h < MLP_HIDDEN; ++h) {
        int z1 = q10_mul(m->w1[h][0], x0) + q10_mul(m->w1[h][1], x1) + m->b1[h];
        int a1 = tanh_q10(z1);
        if (a1_out) a1_out[h] = a1;
        z2 += (long)q10_mul(m->w2[h], a1);
    }
    return sig_q10(ag_clamp((int)z2, -16384, 16384));
}

static void mlp_eval_metrics(MlpState *m) {
    if (m->n_pts <= 0) {
        m->loss_q10 = 0;
        m->acc_pct = 0;
        return;
    }
    long mse_sum = 0;
    int correct = 0;
    long act_sum[MLP_HIDDEN];
    for (int h = 0; h < MLP_HIDDEN; ++h) act_sum[h] = 0;

    for (int i = 0; i < m->n_pts; ++i) {
        int a1[MLP_HIDDEN];
        int p = mlp_forward(m, m->pts[i].x0, m->pts[i].x1, a1);
        for (int h = 0; h < MLP_HIDDEN; ++h) act_sum[h] += a1[h];
        int target = m->pts[i].cls ? 1024 : 0;
        int err = p - target;
        mse_sum += (long)q10_mul(err, err);
        int pred = (p >= 512) ? 1 : 0;
        if (pred == (int)m->pts[i].cls) correct++;
    }

    m->loss_q10 = div_round(mse_sum, m->n_pts);
    m->acc_pct = (correct * 100) / m->n_pts;
    for (int h = 0; h < MLP_HIDDEN; ++h) {
        m->mean_act[h] = div_round(act_sum[h], m->n_pts);
    }
}

static void mlp_push_loss(MlpState *m, int loss_q10) {
    unsigned short v = (unsigned short)ag_clamp(loss_q10, 0, 1024);
    if (m->loss_count < MLP_HIST_MAX) {
        m->loss_hist[m->loss_count++] = v;
    } else {
        for (int i = 0; i < MLP_HIST_MAX - 1; ++i) {
            m->loss_hist[i] = m->loss_hist[i + 1];
        }
        m->loss_hist[MLP_HIST_MAX - 1] = v;
    }
}

static void mlp_reset_weights(MlpState *m, unsigned seed) {
    unsigned r = seed ? seed : (vm_rng_next(&m->rng) ^ 0xC0FFEE01u);
    for (int h = 0; h < MLP_HIDDEN; ++h) {
        m->w1[h][0] = vm_rng_range(&r, -1400, 1400);
        m->w1[h][1] = vm_rng_range(&r, -1400, 1400);
        m->b1[h]    = vm_rng_range(&r, -500, 500);
        m->w2[h]    = vm_rng_range(&r, -1200, 1200);
        m->vw1[h][0] = 0;
        m->vw1[h][1] = 0;
        m->vb1[h] = 0;
        m->vw2[h] = 0;
    }
    m->b2 = vm_rng_range(&r, -300, 300);
    m->vb2 = 0;
    m->epoch = 0;
    m->loss_count = 0;
    m->heatmap_dirty = 1;
    mlp_eval_metrics(m);
    mlp_push_loss(m, m->loss_q10);
}

static void mlp_load_preset(MlpState *m, int preset, unsigned w_seed) {
    m->preset = preset % MLP_PRESET_COUNT;
    m->n_pts = 0;
    unsigned r = 0x5A170001u + (unsigned)m->preset * 7919u;

    if (m->preset == MLP_PRESET_LINEAR) {
        for (int i = 0; i < 36; ++i) {
            unsigned char cls = (unsigned char)(i & 1);
            int x0 = 0, x1 = 0;
            for (int tries = 0; tries < 24; ++tries) {
                x0 = vm_rng_range(&r, -900, 900);
                x1 = vm_rng_range(&r, -900, 900);
                if ((cls == 1 && x0 + x1 > 180) || (cls == 0 && x0 + x1 < -180)) {
                    break;
                }
            }
            m->pts[m->n_pts].x0 = (short)x0;
            m->pts[m->n_pts].x1 = (short)x1;
            m->pts[m->n_pts].cls = cls;
            m->n_pts++;
        }
    } else if (m->preset == MLP_PRESET_XOR) {
        static const short qx[4] = { -560, 560, -560, 560 };
        static const short qy[4] = { -560, 560,  560, -560 };
        static const unsigned char qc[4] = { 0, 0, 1, 1 };
        for (int i = 0; i < 36; ++i) {
            int q = i & 3;
            int x0 = ag_clamp(qx[q] + vm_rng_range(&r, -230, 230), -950, 950);
            int x1 = ag_clamp(qy[q] + vm_rng_range(&r, -230, 230), -950, 950);
            m->pts[m->n_pts].x0 = (short)x0;
            m->pts[m->n_pts].x1 = (short)x1;
            m->pts[m->n_pts].cls = qc[q];
            m->n_pts++;
        }
    } else if (m->preset == MLP_PRESET_CIRCLE) {
        for (int i = 0; i < 40; ++i) {
            int deg = (i * 360) / 20 + vm_rng_range(&r, -6, 6);
            int rad = (i < 20) ? vm_rng_range(&r, 80, 420)
                               : vm_rng_range(&r, 700, 920);
            int x0 = (rad * ag_cos256(deg)) >> 8;
            int x1 = (rad * ag_sin256(deg)) >> 8;
            m->pts[m->n_pts].x0 = (short)ag_clamp(x0, -950, 950);
            m->pts[m->n_pts].x1 = (short)ag_clamp(x1, -950, 950);
            m->pts[m->n_pts].cls = (i < 20) ? 1u : 0u;
            m->n_pts++;
        }
    } else { /* MLP_PRESET_MOONS */
        for (int i = 0; i < 20; ++i) {
            int deg = (i * 180) / 19;
            int x0 = -240 + ((520 * ag_cos256(deg)) >> 8) + vm_rng_range(&r, -55, 55);
            int x1 = -120 + ((520 * ag_sin256(deg)) >> 8) + vm_rng_range(&r, -55, 55);
            m->pts[m->n_pts].x0 = (short)ag_clamp(x0, -950, 950);
            m->pts[m->n_pts].x1 = (short)ag_clamp(x1, -950, 950);
            m->pts[m->n_pts].cls = 0u;
            m->n_pts++;
        }
        for (int i = 0; i < 20; ++i) {
            int deg = (i * 180) / 19;
            int x0 = 240 + ((520 * ag_cos256(deg)) >> 8) + vm_rng_range(&r, -55, 55);
            int x1 = 120 - ((520 * ag_sin256(deg)) >> 8) + vm_rng_range(&r, -55, 55);
            m->pts[m->n_pts].x0 = (short)ag_clamp(x0, -950, 950);
            m->pts[m->n_pts].x1 = (short)ag_clamp(x1, -950, 950);
            m->pts[m->n_pts].cls = 1u;
            m->n_pts++;
        }
    }

    mlp_reset_weights(m, w_seed ? w_seed : (0xC0FFEE01u + (unsigned)m->preset * 997u));
}

static void mlp_train_epoch(MlpState *m) {
    if (m->n_pts <= 0) return;

    long gw1[MLP_HIDDEN][2];
    long gb1[MLP_HIDDEN];
    long gw2[MLP_HIDDEN];
    long gb2 = 0;

    for (int h = 0; h < MLP_HIDDEN; ++h) {
        gw1[h][0] = 0;
        gw1[h][1] = 0;
        gb1[h] = 0;
        gw2[h] = 0;
    }

    int n = m->n_pts;
    for (int i = 0; i < n; ++i) {
        int x0 = m->pts[i].x0;
        int x1 = m->pts[i].x1;
        int a1[MLP_HIDDEN];
        int p = mlp_forward(m, x0, x1, a1);

        /* Binary cross-entropy sigmoid gradient: dL/dz2 = p - target (exact Q10) */
        int d2 = p - (m->pts[i].cls ? 1024 : 0);
        gb2 += d2;

        for (int h = 0; h < MLP_HIDDEN; ++h) {
            gw2[h] += q10_mul(d2, a1[h]);
            int dt = 1024 - q10_mul(a1[h], a1[h]);
            if (dt < 8) dt = 8; /* Prevent total vanishing gradient */
            int d1 = q10_mul(q10_mul(d2, m->w2[h]), dt);
            gb1[h] += d1;
            gw1[h][0] += q10_mul(d1, x0);
            gw1[h][1] += q10_mul(d1, x1);
        }
    }

    int lr_q10 = (m->lr_pct * 1024) / 100;
    const int mom_q10 = 768; /* 0.75 momentum */

    m->vb2 = q10_mul(mom_q10, m->vb2) + q10_mul(lr_q10, div_round(gb2, n));
    m->b2 = ag_clamp(m->b2 - m->vb2, -12288, 12288);

    for (int h = 0; h < MLP_HIDDEN; ++h) {
        m->vw2[h] = q10_mul(mom_q10, m->vw2[h]) + q10_mul(lr_q10, div_round(gw2[h], n));
        m->w2[h] = ag_clamp(m->w2[h] - m->vw2[h], -12288, 12288);

        m->vb1[h] = q10_mul(mom_q10, m->vb1[h]) + q10_mul(lr_q10, div_round(gb1[h], n));
        m->b1[h] = ag_clamp(m->b1[h] - m->vb1[h], -12288, 12288);

        for (int k = 0; k < 2; ++k) {
            m->vw1[h][k] = q10_mul(mom_q10, m->vw1[h][k]) +
                           q10_mul(lr_q10, div_round(gw1[h][k], n));
            m->w1[h][k] = ag_clamp(m->w1[h][k] - m->vw1[h][k], -12288, 12288);
        }
    }

    m->epoch++;
    m->heatmap_dirty = 1;
    mlp_eval_metrics(m);
    mlp_push_loss(m, m->loss_q10);
}

static void mlp_rebuild_heatmap(MlpState *m) {
    for (int gy = 0; gy < HM_GRID; ++gy) {
        /* Map gy=0..63 -> x1=+1008..-1008 (Y up) */
        int x1 = 1024 - ((gy * 2048 + 1024) / HM_GRID);
        unsigned short *row = &m->heatmap[gy * HM_GRID];
        for (int gx = 0; gx < HM_GRID; ++gx) {
            int x0 = ((gx * 2048 + 1024) / HM_GRID) - 1024;
            row[gx] = (unsigned short)mlp_forward(m, x0, x1, (int *)0);
        }
    }
    m->heatmap_dirty = 0;
}

static unsigned mlp_prob_color(int p_q10) {
    /* Decision boundary contour glow around p = 0.50 (512) */
    int d = ag_abs(p_q10 - 512);
    unsigned base;
    if (p_q10 < 512) {
        int t = ((512 - p_q10) * 255) / 512;
        base = ag_blend(0x161d2du, 0x0e6b9eu, t);
    } else {
        int t = ((p_q10 - 512) * 255) / 512;
        base = ag_blend(0x161d2du, 0xb45309u, t);
    }
    if (d < 44) {
        int glow = ((44 - d) * 85) / 44;
        base = ag_blend(base, 0xe2e8f0u, glow);
    }
    return base;
}

static void mlp_init(MlpState *m) {
    vu_memset(m, 0, sizeof(*m));
    m->rng = 0xA1B2C3D4u;
    m->lr_pct = 27;
    m->ep_per_frame = 3;
    m->training = 1;
    m->add_class = 0;
    mlp_load_preset(m, MLP_PRESET_XOR, 0);
}

static void render_mlp_topology(int x, int y, int w, int h) {
    ag_panel(x, y, w, h, 0x101624u, AG_BORDER);
    ag_text(x + 6, y + 5, "2-6-1 MLP WEIGHTS", AG_MUTED);

    int in_x = x + 22;
    int in_y[2] = { y + 48, y + 96 };
    int hid_x = x + (w / 2);
    int hid_y[MLP_HIDDEN];
    for (int i = 0; i < MLP_HIDDEN; ++i) {
        hid_y[i] = y + 24 + i * 19;
    }
    int out_x = x + w - 22;
    int out_y = y + 72;

    /* Input -> Hidden weighted edges */
    for (int h_idx = 0; h_idx < MLP_HIDDEN; ++h_idx) {
        for (int k = 0; k < 2; ++k) {
            int wt = mlp.w1[h_idx][k];
            int mag = ag_clamp((ag_abs(wt) * 255) / 3600, 28, 255);
            unsigned col = (wt >= 0) ? AG_ACCENT : VM_ROSE;
            vm_line_a(in_x, in_y[k], hid_x, hid_y[h_idx], col, mag);
        }
    }

    /* Hidden -> Output weighted edges */
    for (int h_idx = 0; h_idx < MLP_HIDDEN; ++h_idx) {
        int wt = mlp.w2[h_idx];
        int mag = ag_clamp((ag_abs(wt) * 255) / 3600, 28, 255);
        unsigned col = (wt >= 0) ? AG_ACCENT : VM_ROSE;
        vm_line_a(hid_x, hid_y[h_idx], out_x, out_y, col, mag);
        if (ag_abs(wt) > 1800) {
            vm_line_a(hid_x, hid_y[h_idx] + 1, out_x, out_y + 1, col, mag >> 1);
        }
    }

    /* Input nodes */
    const char *in_lbl[2] = { "X1", "X2" };
    for (int k = 0; k < 2; ++k) {
        ag_fill_circle(in_x, in_y[k], 8, AG_PANEL2);
        ag_circle(in_x, in_y[k], 8, AG_ACCENT);
        ag_text(in_x - 5, in_y[k] - 3, in_lbl[k], AG_TEXT);
    }

    /* Hidden nodes */
    for (int h_idx = 0; h_idx < MLP_HIDDEN; ++h_idx) {
        int act = mlp.mean_act[h_idx]; /* -1024..+1024 */
        unsigned fill = (act >= 0)
            ? ag_blend(AG_WELL, AG_ACCENT, ag_clamp((act * 220) >> 10, 0, 220))
            : ag_blend(AG_WELL, AG_WARN, ag_clamp(((-act) * 220) >> 10, 0, 220));
        ag_fill_circle(hid_x, hid_y[h_idx], 6, fill);
        ag_circle(hid_x, hid_y[h_idx], 6, AG_BORDER2);
    }

    /* Output node */
    ag_fill_circle(out_x, out_y, 9, AG_PANEL2);
    ag_circle(out_x, out_y, 9, AG_ACCENT2);
    ag_text(out_x - 2, out_y - 3, "Y", 0xffffffu);

    ag_text(x + 6, y + h - 10, "+CYAN  -ROSE", AG_MUTED);
}

static void render_mlp_sparkline(int x, int y, int w, int h) {
    ag_panel(x, y, w, h, 0x101624u, AG_BORDER);
    ag_text(x + 6, y + 5, "LOSS", AG_MUTED);

    char lbuf[20];
    lbuf[0] = 0;
    str_append_q10(lbuf, (int)sizeof(lbuf), mlp.loss_q10);
    int lw = ag_slen(lbuf) * 6;
    ag_text(x + w - lw - 6, y + 5, lbuf, AG_ACCENT);

    int px = x + 6;
    int py = y + 17;
    int pw = w - 12;
    int ph = h - 23;
    ag_panel(px, py, pw, ph, AG_WELL, AG_BORDER);

    /* Horizontal reference lines */
    ag_rect(px + 1, py + ph / 2, pw - 2, 1, VM_GRID_COL);
    ag_rect(px + 1, py + ph / 4, pw - 2, 1, VM_GRID_COL);
    ag_rect(px + 1, py + (ph * 3) / 4, pw - 2, 1, VM_GRID_COL);

    if (mlp.loss_count < 2) return;

    int max_l = 128;
    for (int i = 0; i < mlp.loss_count; ++i) {
        if ((int)mlp.loss_hist[i] > max_l) max_l = (int)mlp.loss_hist[i];
    }

    int prev_x = px + 2;
    int prev_y = py + ph - 2 - (((int)mlp.loss_hist[0] * (ph - 4)) / max_l);

    for (int i = 1; i < mlp.loss_count; ++i) {
        int sx = px + 2 + (i * (pw - 5)) / (mlp.loss_count - 1);
        int sy = py + ph - 2 - (((int)mlp.loss_hist[i] * (ph - 4)) / max_l);
        sy = ag_clamp(sy, py + 2, py + ph - 2);

        /* Soft shaded fill beneath sparkline */
        int fill_h = (py + ph - 2) - sy;
        if (fill_h > 0) {
            ag_rect_a(sx, sy, 2, fill_h, AG_ACCENT2, 42);
        }
        ag_line(prev_x, prev_y, sx, sy, AG_ACCENT);
        prev_x = sx;
        prev_y = sy;
    }
    ag_fill_circle(prev_x, prev_y, 2, 0xffffffu);
}

static void render_mlp_viewport(int clicked, int mx, int my, int *changed) {
    ag_panel(VP_X, VP_Y, VP_W, VP_H, AG_WELL, AG_BORDER2);

    /* Handle viewport click to add training point */
    if (clicked && ag_hit(mx, my, HM_X, HM_Y, HM_W, HM_H)) {
        int x0 = ((mx - HM_X) * 2048) / HM_W - 1024;
        int x1 = 1024 - ((my - HM_Y) * 2048) / HM_H;
        x0 = ag_clamp(x0, -980, 980);
        x1 = ag_clamp(x1, -980, 980);
        int idx = (mlp.n_pts < MLP_MAX_PTS) ? mlp.n_pts++ : (MLP_MAX_PTS - 1);
        mlp.pts[idx].x0 = (short)x0;
        mlp.pts[idx].x1 = (short)x1;
        mlp.pts[idx].cls = (unsigned char)mlp.add_class;
        mlp_eval_metrics(&mlp);
        set_toast(mlp.add_class ? "ADDED CLASS B POINT" : "ADDED CLASS A POINT", 1500);
        *changed = 1;
    }

    if (mlp.heatmap_dirty) {
        mlp_rebuild_heatmap(&mlp);
    }

    /* Heatmap header */
    ag_text(HM_X, VP_Y + 6, "2D DECISION BOUNDARY", AG_TEXT);
    const char *add_lbl = mlp.add_class ? "CLICK:+B" : "CLICK:+A";
    unsigned add_col = mlp.add_class ? AG_WARN : AG_ACCENT;
    ag_text(HM_X + HM_W - 48, VP_Y + 6, add_lbl, add_col);

    /* Render 64x64 probability heatmap scaled 4x4 into 256x256 */
    ag_frame(HM_X - 1, HM_Y - 1, HM_W + 2, HM_H + 2, AG_BORDER2);
    for (int gy = 0; gy < HM_GRID; ++gy) {
        int sy = HM_Y + gy * HM_CELL;
        const unsigned short *hrow = &mlp.heatmap[gy * HM_GRID];
        for (int gx = 0; gx < HM_GRID; ++gx) {
            unsigned c = mlp_prob_color((int)hrow[gx]);
            int sx = HM_X + gx * HM_CELL;
            for (int dy = 0; dy < HM_CELL; ++dy) {
                unsigned *dst = ag_fb + (sy + dy) * AG_W + sx;
                dst[0] = c;
                dst[1] = c;
                dst[2] = c;
                dst[3] = c;
            }
        }
    }

    /* Faint coordinate axes X1=0, X2=0 */
    ag_rect_a(HM_X + HM_W / 2, HM_Y, 1, HM_H, 0xffffffu, 44);
    ag_rect_a(HM_X, HM_Y + HM_H / 2, HM_W, 1, 0xffffffu, 44);

    /* Draw dataset points */
    for (int i = 0; i < mlp.n_pts; ++i) {
        int px = HM_X + ((mlp.pts[i].x0 + 1024) * HM_W) / 2048;
        int py = HM_Y + ((1024 - mlp.pts[i].x1) * HM_H) / 2048;
        px = ag_clamp(px, HM_X + 4, HM_X + HM_W - 5);
        py = ag_clamp(py, HM_Y + 4, HM_Y + HM_H - 5);

        int p = mlp_forward(&mlp, mlp.pts[i].x0, mlp.pts[i].x1, (int *)0);
        int pred = (p >= 512) ? 1 : 0;
        int wrong = (pred != (int)mlp.pts[i].cls);

        if (wrong) {
            ag_circle(px, py, 6, AG_DANGER);
        }
        unsigned pcol = mlp.pts[i].cls ? AG_WARN : AG_ACCENT;
        ag_fill_circle(px, py, 4, 0x060a12u);
        ag_fill_circle(px, py, 3, pcol);
    }

    /* Probability scale bar under heatmap */
    int leg_y = HM_Y + HM_H + 5;
    ag_text(HM_X, leg_y, "A 0.0", AG_ACCENT);
    ag_grad_h(HM_X + 36, leg_y + 1, 86, 5, 0x0e6b9eu, 0x161d2du);
    ag_grad_h(HM_X + 122, leg_y + 1, 86, 5, 0x161d2du, 0xb45309u);
    ag_rect(HM_X + 121, leg_y, 2, 7, 0xe2e8f0u);
    ag_text(HM_X + 214, leg_y, "1.0 B", AG_WARN);

    /* Right sub-column inside viewport: Topology + Sparkline + Metrics */
    int rx = 282;
    int rw = 156;
    render_mlp_topology(rx, 54, rw, 140);
    render_mlp_sparkline(rx, 200, rw, 98);

    /* Epoch / Accuracy readout card */
    ag_panel(rx, 303, rw, 30, 0x101624u, AG_BORDER);
    ag_text(rx + 6, 308, "EP:", AG_MUTED);
    ag_text_int(rx + 25, 308, mlp.epoch, AG_TEXT);

    ag_text(rx + 80, 308, "PTS:", AG_MUTED);
    ag_text_int(rx + 106, 308, mlp.n_pts, AG_TEXT);

    ag_text(rx + 6, 320, "ACC:", AG_MUTED);
    char acc_s[12];
    acc_s[0] = 0;
    str_append_int(acc_s, (int)sizeof(acc_s), mlp.acc_pct);
    str_append_char(acc_s, (int)sizeof(acc_s), '%');
    unsigned acc_col = (mlp.acc_pct >= 90) ? AG_OK
                     : (mlp.acc_pct >= 75 ? AG_WARN : AG_DANGER);
    ag_text(rx + 34, 320, acc_s, acc_col);

    ag_text(rx + 80, 320, mlp.training ? "TRAIN" : "HOLD",
            mlp.training ? AG_OK : AG_MUTED);
}

static int render_mlp_panel(int clicked, int mx, int my) {
    int changed = 0;
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    ag_text(ix, 34, "DATASET PRESET", AG_MUTED);
    for (int p = 0; p < MLP_PRESET_COUNT; ++p) {
        int bx = ix + (p & 1) * 87;
        int by = 45 + (p >> 1) * 23;
        if (ag_button(bx, by, 83, 20, mlp_preset_names[p],
                      mlp.preset == p, AG_ACCENT2, clicked, mx, my)) {
            mlp_load_preset(&mlp, p, 0);
            mlp.training = 1;
            changed = 1;
        }
    }

    ag_rect(ix, 93, iw, 1, AG_BORDER);
    ag_text(ix, 99, "CLICK PLOT TO ADD PT", AG_MUTED);
    if (ag_button(ix, 110, 83, 20, "CLASS A",
                  mlp.add_class == 0, AG_ACCENT, clicked, mx, my)) {
        mlp.add_class = 0;
        changed = 1;
    }
    if (ag_button(ix + 87, 110, 83, 20, "CLASS B",
                  mlp.add_class == 1, AG_WARN, clicked, mx, my)) {
        mlp.add_class = 1;
        changed = 1;
    }

    ag_rect(ix, 135, iw, 1, AG_BORDER);
    ag_text(ix, 141, "SGD BACKPROP", AG_MUTED);

    if (ag_button(ix, 152, 83, 20, mlp.training ? "PAUSE" : "TRAIN",
                  mlp.training, AG_OK, clicked, mx, my)) {
        mlp.training = !mlp.training;
        changed = 1;
    }
    if (ag_button(ix + 87, 152, 83, 20, "STEP +1", 0, AG_ACCENT, clicked, mx, my)) {
        mlp.training = 0;
        mlp_train_epoch(&mlp);
        changed = 1;
    }
    if (ag_button(ix, 175, 83, 20, "RESET WTS", 0, AG_WARN, clicked, mx, my)) {
        mlp_reset_weights(&mlp, 0);
        changed = 1;
    }
    if (ag_button(ix + 87, 175, 83, 20, "RELOAD", 0, AG_ACCENT2, clicked, mx, my)) {
        mlp_load_preset(&mlp, mlp.preset, 0);
        changed = 1;
    }

    if (ag_slider(ix, 199, iw, 18, "LR %", &mlp.lr_pct, 5, 50, clicked, mx, my)) {
        changed = 1;
    }
    if (ag_slider(ix, 220, iw, 18, "EP/FRM", &mlp.ep_per_frame, 1, 12, clicked, mx, my)) {
        changed = 1;
    }

    ag_rect(ix, 243, iw, 1, AG_BORDER);
    ag_panel(ix, 249, iw, 51, AG_WELL, AG_BORDER);
    ag_text(ix + 6, 255, "2-6-1 Q10 TANH/SIG", AG_ACCENT2);

    char s_ep[32];
    s_ep[0] = 0;
    str_append(s_ep, (int)sizeof(s_ep), "EPOCH: ");
    str_append_int(s_ep, (int)sizeof(s_ep), mlp.epoch);
    ag_text(ix + 6, 268, s_ep, AG_TEXT);

    char s_lo[32];
    s_lo[0] = 0;
    str_append(s_lo, (int)sizeof(s_lo), "MSE: ");
    str_append_q10(s_lo, (int)sizeof(s_lo), mlp.loss_q10);
    str_append(s_lo, (int)sizeof(s_lo), " ACC:");
    str_append_int(s_lo, (int)sizeof(s_lo), mlp.acc_pct);
    str_append_char(s_lo, (int)sizeof(s_lo), '%');
    ag_text(ix + 6, 281, s_lo, mlp.acc_pct >= 90 ? AG_OK : AG_WARN);

    return changed;
}

/* ============================================================================
 * LAB 3: WEIGHTED PLANAR GRAPH (12-Node Dijkstra Shortest Path & Kruskal MST)
 * ============================================================================ */

#define GRAPH_N   12
#define GRAPH_E   24
#define GRAPH_INF 9999

enum {
    GRAPH_DIJKSTRA = 0,
    GRAPH_KRUSKAL  = 1
};

typedef struct {
    short x, y;
    signed char lbl_dx, lbl_dy; /* Distance label offset relative to node */
} GraphNodePos;

typedef struct {
    unsigned char u, v;
    unsigned char base_w;
} GraphEdgeDef;

/* 12-node zero-crossing planar mesh inside VP (6..445, 50..337) */
static const GraphNodePos graph_nodes[GRAPH_N] = {
    {  46, 192, -14,  16 }, /* 0: A (Left hub) */
    { 112, 102, -10, -24 }, /* 1: B */
    { 112, 282, -10,  16 }, /* 2: C */
    { 184, 152, -28, -14 }, /* 3: D */
    { 184, 234,  15,   1 }, /* 4: E */
    { 226,  98,  -9, -23 }, /* 5: F */
    { 264, 190,  -9, -24 }, /* 6: G (Center hub) */
    { 230, 288,  -9,  16 }, /* 7: H */
    { 332, 108,  -9, -23 }, /* 8: I */
    { 332, 272,  -9,  16 }, /* 9: J */
    { 352, 190,  14, -18 }, /* 10: K */
    { 410, 192, -10,  16 }  /* 11: L (Right hub) */
};

/* 24 planar edges (verified zero crossings, min midpoint sep 29px) */
static const GraphEdgeDef graph_base_edges[GRAPH_E] = {
    {  0,  1,  7 }, {  0,  3,  9 }, {  0,  4, 11 }, {  0,  2,  6 },
    {  1,  5,  8 }, {  1,  3,  4 }, {  2,  4,  3 }, {  2,  7,  9 },
    {  3,  5,  5 }, {  3,  4,  6 }, {  3,  6,  5 }, {  4,  6,  4 },
    {  4,  7,  5 }, {  5,  8,  6 }, {  6,  8,  5 }, {  6, 10,  8 },
    {  6,  9,  6 }, {  6,  7,  7 }, {  7,  9,  4 }, {  8, 10,  4 },
    {  9, 10,  5 }, {  8, 11,  9 }, { 10, 11,  3 }, {  9, 11,  8 }
};

typedef struct {
    int mode;       /* GRAPH_DIJKSTRA or GRAPH_KRUSKAL */
    int playing;
    int speed;      /* 1..10 */
    int click_mode; /* 0 = set src, 1 = set dst */
    int src;
    int dst;
    int done;
    int steps;
    int step_accum_ms;
    unsigned rng;

    int w[GRAPH_E]; /* Current edge weights */

    /* Active highlight */
    int active_edge;
    int active_node;
    int active_ok; /* 1 = relaxed/accepted, 0 = kept/rejected */
    char note[64];

    /* Dijkstra state */
    int dist[GRAPH_N];
    int prev_node[GRAPH_N];
    int prev_edge[GRAPH_N];
    int settled[GRAPH_N];
    int settled_cnt;
    int dj_phase; /* 0 = pick min unsettled, 1 = scan incident edges */
    int dj_u;
    int dj_scan_e;

    /* Kruskal MST state */
    int k_order[GRAPH_E];
    int dsu[GRAPH_N];
    int k_state[GRAPH_E]; /* 0=unseen, 1=MST, 2=cycle rejected */
    int k_idx;
    int mst_edges;
    int mst_weight;
    int rejected_cnt;
} GraphState;

static GraphState gs;

static int dsu_find(GraphState *g, int x) {
    while (g->dsu[x] != x) {
        g->dsu[x] = g->dsu[g->dsu[x]];
        x = g->dsu[x];
    }
    return x;
}

static void graph_reset_run(GraphState *g) {
    g->done = 0;
    g->steps = 0;
    g->step_accum_ms = 0;
    g->active_edge = -1;
    g->active_node = -1;
    g->active_ok = 1;

    /* Reset Dijkstra */
    for (int i = 0; i < GRAPH_N; ++i) {
        g->dist[i] = GRAPH_INF;
        g->prev_node[i] = -1;
        g->prev_edge[i] = -1;
        g->settled[i] = 0;
        g->dsu[i] = i;
    }
    g->dist[g->src] = 0;
    g->settled_cnt = 0;
    g->dj_phase = 0;
    g->dj_u = -1;
    g->dj_scan_e = 0;

    /* Reset Kruskal: sort edge indices ascending by (weight, u, v) */
    for (int e = 0; e < GRAPH_E; ++e) {
        g->k_order[e] = e;
        g->k_state[e] = 0;
    }
    for (int i = 1; i < GRAPH_E; ++i) {
        int key = g->k_order[i];
        int j = i - 1;
        while (j >= 0) {
            int cur = g->k_order[j];
            int cmp = g->w[cur] - g->w[key];
            if (cmp == 0) cmp = (int)graph_base_edges[cur].u - (int)graph_base_edges[key].u;
            if (cmp == 0) cmp = (int)graph_base_edges[cur].v - (int)graph_base_edges[key].v;
            if (cmp <= 0) break;
            g->k_order[j + 1] = cur;
            j--;
        }
        g->k_order[j + 1] = key;
    }
    g->k_idx = 0;
    g->mst_edges = 0;
    g->mst_weight = 0;
    g->rejected_cnt = 0;

    g->note[0] = 0;
    if (g->mode == GRAPH_DIJKSTRA) {
        str_append(g->note, (int)sizeof(g->note), "DIJKSTRA READY  SRC:");
        str_append_char(g->note, (int)sizeof(g->note), (char)('A' + g->src));
        str_append(g->note, (int)sizeof(g->note), " -> DST:");
        str_append_char(g->note, (int)sizeof(g->note), (char)('A' + g->dst));
    } else {
        str_append(g->note, (int)sizeof(g->note), "KRUSKAL MST READY (24 EDGES SORTED)");
    }
}

static void graph_load_default_weights(GraphState *g) {
    for (int e = 0; e < GRAPH_E; ++e) {
        g->w[e] = (int)graph_base_edges[e].base_w;
    }
    graph_reset_run(g);
}

static void graph_randomize_weights(GraphState *g) {
    for (int e = 0; e < GRAPH_E; ++e) {
        g->w[e] = vm_rng_range(&g->rng, 1, 15);
    }
    graph_reset_run(g);
}

static void graph_init(GraphState *g) {
    vu_memset(g, 0, sizeof(*g));
    g->mode = GRAPH_DIJKSTRA;
    g->playing = 1;
    g->speed = 5;
    g->click_mode = 0;
    g->src = 0;
    g->dst = 11;
    g->rng = 0x67A94012u;
    graph_load_default_weights(g);
}

static int graph_spt_total_weight(const GraphState *g) {
    int total = 0;
    for (int i = 0; i < GRAPH_N; ++i) {
        if (g->prev_edge[i] >= 0 && g->prev_edge[i] < GRAPH_E) {
            total += g->w[g->prev_edge[i]];
        }
    }
    return total;
}

static void graph_step_dijkstra(GraphState *g) {
    for (;;) {
        if (g->dj_phase == 0) {
            int best_u = -1;
            int best_d = GRAPH_INF;
            for (int i = 0; i < GRAPH_N; ++i) {
                if (!g->settled[i] && g->dist[i] < best_d) {
                    best_d = g->dist[i];
                    best_u = i;
                }
            }
            if (best_u < 0) {
                g->done = 1;
                g->active_edge = -1;
                g->active_node = -1;
                g->note[0] = 0;
                str_append(g->note, (int)sizeof(g->note), "DIJKSTRA DONE! ");
                str_append_char(g->note, (int)sizeof(g->note), (char)('A' + g->src));
                str_append(g->note, (int)sizeof(g->note), "->");
                str_append_char(g->note, (int)sizeof(g->note), (char)('A' + g->dst));
                str_append(g->note, (int)sizeof(g->note), " DIST=");
                str_append_int(g->note, (int)sizeof(g->note), g->dist[g->dst]);
                return;
            }
            g->settled[best_u] = 1;
            g->settled_cnt++;
            g->dj_u = best_u;
            g->dj_scan_e = 0;
            g->dj_phase = 1;
            g->active_node = best_u;
            g->active_edge = g->prev_edge[best_u];
            g->active_ok = 1;
            g->steps++;

            g->note[0] = 0;
            str_append(g->note, (int)sizeof(g->note), "SETTLE NODE ");
            str_append_char(g->note, (int)sizeof(g->note), (char)('A' + best_u));
            str_append(g->note, (int)sizeof(g->note), "  DIST=");
            str_append_int(g->note, (int)sizeof(g->note), best_d);
            return;
        }

        /* Phase 1: relax next incident unsettled neighbor of dj_u */
        int found = 0;
        while (g->dj_scan_e < GRAPH_E) {
            int ei = g->dj_scan_e++;
            int eu = (int)graph_base_edges[ei].u;
            int ev = (int)graph_base_edges[ei].v;
            int nb = -1;
            if (eu == g->dj_u) nb = ev;
            else if (ev == g->dj_u) nb = eu;
            if (nb < 0 || g->settled[nb]) continue;

            int old_d = g->dist[nb];
            int new_d = g->dist[g->dj_u] + g->w[ei];
            g->active_edge = ei;
            g->active_node = g->dj_u;
            g->steps++;

            g->note[0] = 0;
            if (new_d < old_d) {
                g->dist[nb] = new_d;
                g->prev_node[nb] = g->dj_u;
                g->prev_edge[nb] = ei;
                g->active_ok = 1;
                str_append(g->note, (int)sizeof(g->note), "RELAX ");
                str_append_char(g->note, (int)sizeof(g->note), (char)('A' + g->dj_u));
                str_append_char(g->note, (int)sizeof(g->note), '-');
                str_append_char(g->note, (int)sizeof(g->note), (char)('A' + nb));
                str_append(g->note, (int)sizeof(g->note), ": ");
                if (old_d >= GRAPH_INF) str_append(g->note, (int)sizeof(g->note), "INF");
                else str_append_int(g->note, (int)sizeof(g->note), old_d);
                str_append(g->note, (int)sizeof(g->note), "->");
                str_append_int(g->note, (int)sizeof(g->note), new_d);
            } else {
                g->active_ok = 0;
                str_append(g->note, (int)sizeof(g->note), "CHECK ");
                str_append_char(g->note, (int)sizeof(g->note), (char)('A' + g->dj_u));
                str_append_char(g->note, (int)sizeof(g->note), '-');
                str_append_char(g->note, (int)sizeof(g->note), (char)('A' + nb));
                str_append(g->note, (int)sizeof(g->note), ": KEEP ");
                str_append_int(g->note, (int)sizeof(g->note), old_d);
            }
            found = 1;
            break;
        }
        if (found) return;
        g->dj_phase = 0;
    }
}

static void graph_step_kruskal(GraphState *g) {
    if (g->mst_edges >= GRAPH_N - 1 || g->k_idx >= GRAPH_E) {
        g->done = 1;
        g->active_edge = -1;
        g->active_node = -1;
        g->note[0] = 0;
        str_append(g->note, (int)sizeof(g->note), "KRUSKAL MST DONE! TOTAL WEIGHT=");
        str_append_int(g->note, (int)sizeof(g->note), g->mst_weight);
        return;
    }

    int ei = g->k_order[g->k_idx++];
    int u = (int)graph_base_edges[ei].u;
    int v = (int)graph_base_edges[ei].v;
    int w = g->w[ei];
    int ru = dsu_find(g, u);
    int rv = dsu_find(g, v);

    g->active_edge = ei;
    g->active_node = -1;
    g->steps++;

    g->note[0] = 0;
    if (ru != rv) {
        g->dsu[ru] = rv;
        g->k_state[ei] = 1;
        g->mst_edges++;
        g->mst_weight += w;
        g->active_ok = 1;

        str_append(g->note, (int)sizeof(g->note), "MST ACCEPT ");
        str_append_char(g->note, (int)sizeof(g->note), (char)('A' + u));
        str_append_char(g->note, (int)sizeof(g->note), '-');
        str_append_char(g->note, (int)sizeof(g->note), (char)('A' + v));
        str_append(g->note, (int)sizeof(g->note), " (W=");
        str_append_int(g->note, (int)sizeof(g->note), w);
        str_append(g->note, (int)sizeof(g->note), ") TOT=");
        str_append_int(g->note, (int)sizeof(g->note), g->mst_weight);

        if (g->mst_edges >= GRAPH_N - 1) {
            g->done = 1;
        }
    } else {
        g->k_state[ei] = 2;
        g->rejected_cnt++;
        g->active_ok = 0;

        str_append(g->note, (int)sizeof(g->note), "REJECT ");
        str_append_char(g->note, (int)sizeof(g->note), (char)('A' + u));
        str_append_char(g->note, (int)sizeof(g->note), '-');
        str_append_char(g->note, (int)sizeof(g->note), (char)('A' + v));
        str_append(g->note, (int)sizeof(g->note), " (W=");
        str_append_int(g->note, (int)sizeof(g->note), w);
        str_append(g->note, (int)sizeof(g->note), ") CYCLE");

        if (g->k_idx >= GRAPH_E) {
            g->done = 1;
        }
    }
}

static void graph_step(GraphState *g) {
    if (g->done) return;
    if (g->mode == GRAPH_DIJKSTRA) {
        graph_step_dijkstra(g);
    } else {
        graph_step_kruskal(g);
    }
}

static void render_graph_viewport(int clicked, int mx, int my, int *changed) {
    ag_panel(VP_X, VP_Y, VP_W, VP_H, AG_WELL, AG_BORDER2);

    /* Subtle dot grid inside graph canvas */
    for (int gy = VP_Y + 26; gy < VP_Y + VP_H - 18; gy += 16) {
        for (int gx = VP_X + 12; gx < VP_X + VP_W - 8; gx += 16) {
            ag_px(gx, gy, 0x1b2436u);
        }
    }

    /* Click on any graph node to set Source or Destination (Dijkstra) */
    if (clicked && ag_hit(mx, my, VP_X, VP_Y + 20, VP_W, VP_H - 36)) {
        for (int i = 0; i < GRAPH_N; ++i) {
            int dx = mx - graph_nodes[i].x;
            int dy = my - graph_nodes[i].y;
            if (dx * dx + dy * dy <= 18 * 18) {
                if (gs.mode == GRAPH_DIJKSTRA) {
                    if (gs.click_mode == 0) {
                        if (i == gs.dst) gs.dst = gs.src;
                        gs.src = i;
                        graph_reset_run(&gs);
                        gs.playing = 1;
                    } else {
                        if (i == gs.src) gs.src = gs.dst;
                        gs.dst = i;
                        if (!gs.done) {
                            graph_reset_run(&gs);
                            gs.playing = 1;
                        }
                    }
                    *changed = 1;
                }
                break;
            }
        }
    }

    /* Step narration header banner */
    ag_rect(VP_X + 1, VP_Y + 1, VP_W - 2, 19, 0x101724u);
    ag_rect(VP_X + 1, VP_Y + 20, VP_W - 2, 1, AG_BORDER);
    unsigned note_col = gs.done ? AG_OK : (gs.active_ok ? AG_ACCENT : VM_ROSE);
    ag_text_clip(VP_X + 8, VP_Y + 7, VP_W - 92, gs.note, note_col);

    char wt_pill[24];
    wt_pill[0] = 0;
    if (gs.mode == GRAPH_DIJKSTRA) {
        str_append(wt_pill, (int)sizeof(wt_pill), "TOT:");
        if (gs.dist[gs.dst] >= GRAPH_INF) {
            str_append(wt_pill, (int)sizeof(wt_pill), "INF");
        } else {
            str_append_int(wt_pill, (int)sizeof(wt_pill), gs.dist[gs.dst]);
        }
    } else {
        str_append(wt_pill, (int)sizeof(wt_pill), "MST:");
        str_append_int(wt_pill, (int)sizeof(wt_pill), gs.mst_weight);
    }
    int ww = ag_slen(wt_pill) * 6;
    ag_panel(VP_X + VP_W - ww - 14, VP_Y + 3, ww + 8, 14, AG_WELL, AG_WARN);
    ag_text(VP_X + VP_W - ww - 10, VP_Y + 6, wt_pill, AG_WARN);

    /* Compute edge flags for Dijkstra SPT and shortest src->dst path */
    unsigned char edge_spt[GRAPH_E];
    unsigned char edge_path[GRAPH_E];
    unsigned char node_on_path[GRAPH_N];
    unsigned char node_in_mst[GRAPH_N];
    for (int e = 0; e < GRAPH_E; ++e) { edge_spt[e] = 0; edge_path[e] = 0; }
    for (int i = 0; i < GRAPH_N; ++i) { node_on_path[i] = 0; node_in_mst[i] = 0; }

    if (gs.mode == GRAPH_DIJKSTRA) {
        for (int i = 0; i < GRAPH_N; ++i) {
            if (gs.prev_edge[i] >= 0 && gs.prev_edge[i] < GRAPH_E) {
                edge_spt[gs.prev_edge[i]] = 1;
            }
        }
        if (gs.dist[gs.dst] < GRAPH_INF) {
            int cur = gs.dst;
            int guard = 0;
            while (cur >= 0 && cur < GRAPH_N && guard++ < GRAPH_N) {
                node_on_path[cur] = 1;
                int pe = gs.prev_edge[cur];
                if (pe >= 0 && pe < GRAPH_E) edge_path[pe] = 1;
                if (cur == gs.src) break;
                cur = gs.prev_node[cur];
            }
        }
    } else {
        for (int e = 0; e < GRAPH_E; ++e) {
            if (gs.k_state[e] == 1) {
                node_in_mst[graph_base_edges[e].u] = 1;
                node_in_mst[graph_base_edges[e].v] = 1;
            }
        }
    }

    /* Layer 1: Base and rejected edges */
    for (int e = 0; e < GRAPH_E; ++e) {
        int u = (int)graph_base_edges[e].u;
        int v = (int)graph_base_edges[e].v;
        if (e == gs.active_edge) continue;
        if (gs.mode == GRAPH_DIJKSTRA && (edge_spt[e] || edge_path[e])) continue;
        if (gs.mode == GRAPH_KRUSKAL && gs.k_state[e] == 1) continue;

        unsigned col = VM_SLATE_EDGE;
        if (gs.mode == GRAPH_KRUSKAL && gs.k_state[e] == 2) col = VM_REJECT_COL;
        ag_line(graph_nodes[u].x, graph_nodes[u].y,
                graph_nodes[v].x, graph_nodes[v].y, col);
    }

    /* Layer 2: Tree edges (SPT in Dijkstra, MST in Kruskal) */
    for (int e = 0; e < GRAPH_E; ++e) {
        int u = (int)graph_base_edges[e].u;
        int v = (int)graph_base_edges[e].v;
        if (e == gs.active_edge) continue;
        if (gs.mode == GRAPH_DIJKSTRA && edge_spt[e] && !edge_path[e]) {
            vm_glow_line(graph_nodes[u].x, graph_nodes[u].y,
                         graph_nodes[v].x, graph_nodes[v].y,
                         AG_OK, AG_OK, 2, 48, 1);
        } else if (gs.mode == GRAPH_KRUSKAL && gs.k_state[e] == 1) {
            vm_glow_line(graph_nodes[u].x, graph_nodes[u].y,
                         graph_nodes[v].x, graph_nodes[v].y,
                         AG_OK, 0x4ade80u, 3, 64, 1);
        }
    }

    /* Layer 3: Shortest path src -> dst (Dijkstra) */
    if (gs.mode == GRAPH_DIJKSTRA) {
        for (int e = 0; e < GRAPH_E; ++e) {
            if (!edge_path[e] || e == gs.active_edge) continue;
            int u = (int)graph_base_edges[e].u;
            int v = (int)graph_base_edges[e].v;
            vm_glow_line(graph_nodes[u].x, graph_nodes[u].y,
                         graph_nodes[v].x, graph_nodes[v].y,
                         AG_WARN, 0xfde047u, 4, 80, 1);
        }
    }

    /* Layer 4: Glowing Active Edge */
    if (gs.active_edge >= 0 && gs.active_edge < GRAPH_E) {
        int e = gs.active_edge;
        int u = (int)graph_base_edges[e].u;
        int v = (int)graph_base_edges[e].v;
        unsigned glow = gs.active_ok ? AG_ACCENT : VM_ROSE;
        unsigned core = gs.active_ok ? 0xffffffu : 0xfda4afu;
        vm_glow_line(graph_nodes[u].x, graph_nodes[u].y,
                     graph_nodes[v].x, graph_nodes[v].y,
                     glow, core, 5, 92, 2);
    }

    /* Layer 5: Edge weight pill badges at edge midpoints */
    for (int e = 0; e < GRAPH_E; ++e) {
        int u = (int)graph_base_edges[e].u;
        int v = (int)graph_base_edges[e].v;
        int ex = (graph_nodes[u].x + graph_nodes[v].x) >> 1;
        int ey = (graph_nodes[u].y + graph_nodes[v].y) >> 1;

        char wtxt[8];
        ag_int_str(wtxt, gs.w[e]);
        int tw = ag_slen(wtxt) * 6;
        int bw = tw + 6;
        int bh = 11;

        unsigned bg = 0x0e1422u;
        unsigned bd = AG_BORDER;
        unsigned fg = AG_MUTED;
        if (e == gs.active_edge) {
            bg = gs.active_ok ? 0x0c3454u : 0x4c1122u;
            bd = gs.active_ok ? AG_ACCENT : VM_ROSE;
            fg = 0xffffffu;
        } else if (gs.mode == GRAPH_DIJKSTRA && edge_path[e]) {
            bg = 0x3b2608u;
            bd = AG_WARN;
            fg = 0xfef08au;
        } else if ((gs.mode == GRAPH_DIJKSTRA && edge_spt[e]) ||
                   (gs.mode == GRAPH_KRUSKAL && gs.k_state[e] == 1)) {
            bg = 0x0c2d1du;
            bd = AG_OK;
            fg = 0x86efacu;
        } else if (gs.mode == GRAPH_KRUSKAL && gs.k_state[e] == 2) {
            bd = VM_REJECT_COL;
            fg = 0x9f4a62u;
        }

        ag_panel(ex - bw / 2, ey - bh / 2, bw, bh, bg, bd);
        ag_text(ex - tw / 2, ey - 3, wtxt, fg);
    }

    /* Layer 6: 12 Nodes + Distance Labels */
    for (int i = 0; i < GRAPH_N; ++i) {
        int nx = graph_nodes[i].x;
        int ny = graph_nodes[i].y;

        unsigned fill = AG_PANEL2;
        unsigned ring = AG_BORDER2;
        unsigned fg   = AG_TEXT;

        if (i == gs.active_node) {
            vm_fill_circle_a(nx, ny, 16, AG_ACCENT, 85);
        }

        if (gs.mode == GRAPH_DIJKSTRA) {
            if (i == gs.src) {
                vm_fill_circle_a(nx, ny, 15, AG_ACCENT, 70);
                fill = 0x0e3b5cu;
                ring = AG_ACCENT;
                fg = 0xffffffu;
            } else if (i == gs.dst) {
                vm_fill_circle_a(nx, ny, 15, AG_WARN, 70);
                fill = 0x4a2c08u;
                ring = AG_WARN;
                fg = 0xffffffu;
            } else if (node_on_path[i]) {
                fill = 0x33240au;
                ring = AG_WARN;
                fg = 0xfef08au;
            } else if (gs.settled[i]) {
                fill = 0x0f3126u;
                ring = AG_OK;
                fg = 0xbbf7d0u;
            } else if (gs.dist[i] < GRAPH_INF) {
                fill = 0x1a2742u;
                ring = AG_ACCENT;
                fg = AG_TEXT;
            }
        } else {
            if (node_in_mst[i]) {
                fill = 0x0f3126u;
                ring = AG_OK;
                fg = 0xbbf7d0u;
            }
        }

        ag_fill_circle(nx, ny, 11, fill);
        ag_circle(nx, ny, 11, ring);
        ag_circle(nx, ny, 10, ring);

        char nch[2] = { (char)('A' + i), 0 };
        ag_text(nx - 2, ny - 3, nch, fg);

        /* Distance label badge for Dijkstra */
        if (gs.mode == GRAPH_DIJKSTRA) {
            char dtxt[8];
            if (gs.dist[i] >= GRAPH_INF) {
                ag_scpy(dtxt, "INF", (int)sizeof(dtxt));
            } else {
                ag_int_str(dtxt, gs.dist[i]);
            }
            int dw = ag_slen(dtxt) * 6;
            int lx = ag_clamp(nx + graph_nodes[i].lbl_dx, VP_X + 4, VP_X + VP_W - dw - 8);
            int ly = ag_clamp(ny + graph_nodes[i].lbl_dy, VP_Y + 23, VP_Y + VP_H - 28);
            unsigned dbg = (gs.dist[i] < GRAPH_INF) ? 0x0e182bu : 0x0b0f17u;
            unsigned dbd = node_on_path[i] ? AG_WARN : (gs.settled[i] ? AG_OK : AG_BORDER);
            unsigned dfg = (gs.dist[i] < GRAPH_INF) ? 0xffffffu : AG_MUTED;
            ag_panel(lx, ly, dw + 4, 10, dbg, dbd);
            ag_text(lx + 2, ly + 2, dtxt, dfg);
        }
    }

    /* Bottom legend strip */
    int ly = VP_Y + VP_H - 12;
    if (gs.mode == GRAPH_DIJKSTRA) {
        ag_rect(VP_X + 10, ly + 1, 6, 5, AG_ACCENT);
        ag_text(VP_X + 19, ly, "SRC/ACT", AG_MUTED);
        ag_rect(VP_X + 74, ly + 1, 6, 5, AG_OK);
        ag_text(VP_X + 83, ly, "SPT TREE", AG_MUTED);
        ag_rect(VP_X + 144, ly + 1, 6, 5, AG_WARN);
        ag_text(VP_X + 153, ly, "SHORTEST PATH", AG_MUTED);
        ag_text(VP_X + 252, ly, "CLICK NODE=SET SRC/DST", AG_MUTED);
    } else {
        ag_rect(VP_X + 10, ly + 1, 6, 5, AG_ACCENT);
        ag_text(VP_X + 19, ly, "EVALUATING", AG_MUTED);
        ag_rect(VP_X + 94, ly + 1, 6, 5, AG_OK);
        ag_text(VP_X + 103, ly, "MST ACCEPTED", AG_MUTED);
        ag_rect(VP_X + 190, ly + 1, 6, 5, VM_ROSE);
        ag_text(VP_X + 199, ly, "CYCLE REJECTED", AG_MUTED);
    }
}

static int render_graph_panel(int clicked, int mx, int my) {
    int changed = 0;
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;

    ag_text(ix, 34, "GRAPH ALGORITHM", AG_MUTED);
    if (ag_button(ix, 45, 83, 22, "DIJKSTRA",
                  gs.mode == GRAPH_DIJKSTRA, AG_ACCENT, clicked, mx, my)) {
        gs.mode = GRAPH_DIJKSTRA;
        graph_reset_run(&gs);
        gs.playing = 1;
        changed = 1;
    }
    if (ag_button(ix + 87, 45, 83, 22, "KRUSKAL",
                  gs.mode == GRAPH_KRUSKAL, AG_OK, clicked, mx, my)) {
        gs.mode = GRAPH_KRUSKAL;
        graph_reset_run(&gs);
        gs.playing = 1;
        changed = 1;
    }

    ag_rect(ix, 72, iw, 1, AG_BORDER);
    ag_text(ix, 78, "CONTROLS", AG_MUTED);

    if (ag_button(ix, 89, 83, 20, gs.playing ? "PAUSE" : "PLAY",
                  gs.playing, AG_OK, clicked, mx, my)) {
        if (gs.done) graph_reset_run(&gs);
        gs.playing = !gs.playing;
        changed = 1;
    }
    if (ag_button(ix + 87, 89, 83, 20, "STEP", 0, AG_ACCENT, clicked, mx, my)) {
        gs.playing = 0;
        graph_step(&gs);
        changed = 1;
    }
    if (ag_button(ix, 112, 83, 20, "RESET", 0, AG_WARN, clicked, mx, my)) {
        graph_load_default_weights(&gs);
        gs.playing = 1;
        changed = 1;
    }
    if (ag_button(ix + 87, 112, 83, 20, "RAND WTS", 0, AG_ACCENT2, clicked, mx, my)) {
        graph_randomize_weights(&gs);
        gs.playing = 1;
        changed = 1;
    }
    if (ag_slider(ix, 136, iw, 18, "SPEED", &gs.speed, 1, 10, clicked, mx, my)) {
        changed = 1;
    }

    ag_rect(ix, 159, iw, 1, AG_BORDER);
    ag_text(ix, 165, "NODE CLICK TARGET", AG_MUTED);

    char src_lbl[12];
    src_lbl[0] = 0;
    str_append(src_lbl, (int)sizeof(src_lbl), "SRC: ");
    str_append_char(src_lbl, (int)sizeof(src_lbl), (char)('A' + gs.src));

    char dst_lbl[12];
    dst_lbl[0] = 0;
    str_append(dst_lbl, (int)sizeof(dst_lbl), "DST: ");
    str_append_char(dst_lbl, (int)sizeof(dst_lbl), (char)('A' + gs.dst));

    if (ag_button(ix, 176, 83, 20, src_lbl,
                  gs.click_mode == 0, AG_ACCENT, clicked, mx, my)) {
        gs.click_mode = 0;
        changed = 1;
    }
    if (ag_button(ix + 87, 176, 83, 20, dst_lbl,
                  gs.click_mode == 1, AG_WARN, clicked, mx, my)) {
        gs.click_mode = 1;
        changed = 1;
    }

    ag_rect(ix, 201, iw, 1, AG_BORDER);
    ag_text(ix, 207, "GRAPH METRICS", AG_MUTED);
    ag_panel(ix, 218, iw, 82, AG_WELL, AG_BORDER);

    ag_text(ix + 6, 224, "PLANAR V=12 E=24", AG_MUTED);
    if (gs.mode == GRAPH_DIJKSTRA) {
        char pl[28];
        pl[0] = 0;
        str_append(pl, (int)sizeof(pl), "PATH ");
        str_append_char(pl, (int)sizeof(pl), (char)('A' + gs.src));
        str_append(pl, (int)sizeof(pl), "->");
        str_append_char(pl, (int)sizeof(pl), (char)('A' + gs.dst));
        str_append(pl, (int)sizeof(pl), ": ");
        if (gs.dist[gs.dst] >= GRAPH_INF) str_append(pl, (int)sizeof(pl), "INF");
        else str_append_int(pl, (int)sizeof(pl), gs.dist[gs.dst]);
        ag_text(ix + 6, 239, pl, AG_WARN);

        char spt[28];
        spt[0] = 0;
        str_append(spt, (int)sizeof(spt), "SPT WEIGHT: ");
        str_append_int(spt, (int)sizeof(spt), graph_spt_total_weight(&gs));
        ag_text(ix + 6, 254, spt, AG_OK);

        char st[28];
        st[0] = 0;
        str_append(st, (int)sizeof(st), "SETTLED: ");
        str_append_int(st, (int)sizeof(st), gs.settled_cnt);
        str_append(st, (int)sizeof(st), "/12");
        ag_text(ix + 6, 269, st, AG_ACCENT);

        ag_text(ix + 6, 284, gs.done ? "STATE: COMPLETE" : "STATE: RELAXING",
                gs.done ? AG_OK : AG_TEXT);
    } else {
        char mw[28];
        mw[0] = 0;
        str_append(mw, (int)sizeof(mw), "MST WEIGHT: ");
        str_append_int(mw, (int)sizeof(mw), gs.mst_weight);
        ag_text(ix + 6, 239, mw, AG_OK);

        char me[28];
        me[0] = 0;
        str_append(me, (int)sizeof(me), "TREE EDGES: ");
        str_append_int(me, (int)sizeof(me), gs.mst_edges);
        str_append(me, (int)sizeof(me), "/11");
        ag_text(ix + 6, 254, me, AG_ACCENT);

        char rej[28];
        rej[0] = 0;
        str_append(rej, (int)sizeof(rej), "CYCLES SKIP: ");
        str_append_int(rej, (int)sizeof(rej), gs.rejected_cnt);
        ag_text(ix + 6, 269, rej, VM_ROSE);

        ag_text(ix + 6, 284, gs.done ? "STATE: COMPLETE" : "STATE: MERGING",
                gs.done ? AG_OK : AG_TEXT);
    }

    return changed;
}

/* ============================================================================
 * BMP Export & Master Studio Frame Renderer
 * ============================================================================ */

static long export_view_bmp(const char *fixed_path, char *saved_out, int saved_cap) {
    if (fixed_path) {
        long rc = ag_save_bmp_region(fixed_path, VP_X, VP_Y, VP_W, VP_H);
        if (saved_out) ag_scpy(saved_out, fixed_path, saved_cap);
        return rc;
    }

    const char *base = "/home/user/vibemind.bmp";
    long rc = ag_save_bmp_region(base, VP_X, VP_Y, VP_W, VP_H);
    if (rc >= 0) {
        if (saved_out) ag_scpy(saved_out, base, saved_cap);
        return rc;
    }
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            char alt[48];
            alt[0] = 0;
            str_append(alt, (int)sizeof(alt), "/home/user/vibemind-");
            str_append_int(alt, (int)sizeof(alt), n);
            str_append(alt, (int)sizeof(alt), ".bmp");
            rc = ag_save_bmp_region(alt, VP_X, VP_Y, VP_W, VP_H);
            if (rc >= 0) {
                if (saved_out) ag_scpy(saved_out, alt, saved_cap);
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
    long rc = export_view_bmp((const char *)0, saved, (int)sizeof(saved));
    char msg[64];
    msg[0] = 0;
    if (rc >= 0) {
        str_append(msg, (int)sizeof(msg), "SAVED ");
        str_append(msg, (int)sizeof(msg), saved);
    } else {
        str_append(msg, (int)sizeof(msg), "EXPORT ERR ");
        str_append_int(msg, (int)sizeof(msg), rc);
    }
    set_toast(msg, 3000);
}

static int render_frame(int clicked, int mx, int my) {
    int changed = 0;
    ag_clear(AG_BG);

    /* Topbar with active lab or toast badge */
    char pill[40];
    pill[0] = 0;
    if (toast_active()) {
        ag_scpy(pill, toast_msg, (int)sizeof(pill));
    } else if (cur_lab == LAB_SORT) {
        str_append(pill, (int)sizeof(pill), sort_names[ss.algo]);
        str_append(pill, (int)sizeof(pill), " CMP:");
        str_append_int(pill, (int)sizeof(pill), ss.comparisons);
    } else if (cur_lab == LAB_MLP) {
        str_append(pill, (int)sizeof(pill), mlp_preset_names[mlp.preset]);
        str_append(pill, (int)sizeof(pill), " ACC:");
        str_append_int(pill, (int)sizeof(pill), mlp.acc_pct);
        str_append_char(pill, (int)sizeof(pill), '%');
    } else {
        str_append(pill, (int)sizeof(pill),
                   gs.mode == GRAPH_DIJKSTRA ? "DIJKSTRA" : "KRUSKAL MST");
        str_append(pill, (int)sizeof(pill), " WT:");
        if (gs.mode == GRAPH_DIJKSTRA) {
            if (gs.dist[gs.dst] >= GRAPH_INF) str_append(pill, (int)sizeof(pill), "INF");
            else str_append_int(pill, (int)sizeof(pill), gs.dist[gs.dst]);
        } else {
            str_append_int(pill, (int)sizeof(pill), gs.mst_weight);
        }
    }
    ag_topbar("VIBEMIND", "CS & AI Visual Lab", pill);

    /* 3 Lab Tabs */
    static const char *const tab_lbl[3] = {
        "[1] SORTING LAB", "[2] NEURAL NET", "[3] GRAPH LAB"
    };
    static const unsigned tab_col[3] = { AG_ACCENT, AG_ACCENT2, AG_OK };
    for (int t = 0; t < 3; ++t) {
        int tx = TAB_X + t * (TAB_W + TAB_GAP);
        if (ag_button(tx, TAB_Y, TAB_W, TAB_H, tab_lbl[t],
                      cur_lab == t, tab_col[t], clicked, mx, my)) {
            cur_lab = t;
            changed = 1;
        }
    }

    /* Right Control Panel */
    ag_panel(PANEL_X, PANEL_Y, PANEL_W, PANEL_H, AG_PANEL, AG_BORDER);
    if (cur_lab == LAB_SORT) {
        changed |= render_sort_panel(clicked, mx, my);
    } else if (cur_lab == LAB_MLP) {
        changed |= render_mlp_panel(clicked, mx, my);
    } else {
        changed |= render_graph_panel(clicked, mx, my);
    }

    /* Shared Export BMP button at bottom of Right Control Panel */
    int ix = PANEL_X + 6;
    int iw = PANEL_W - 12;
    ag_rect(ix, 305, iw, 1, AG_BORDER);
    int do_export = ag_button(ix, 311, iw, 20, "EXPORT BMP [S]",
                              0, AG_OK, clicked, mx, my);

    /* Active Lab Viewport */
    if (cur_lab == LAB_SORT) {
        render_sort_viewport();
    } else if (cur_lab == LAB_MLP) {
        render_mlp_viewport(clicked, mx, my, &changed);
    } else {
        render_graph_viewport(clicked, mx, my, &changed);
    }

    if (do_export) {
        trigger_interactive_export();
        ag_topbar("VIBEMIND", "CS & AI Visual Lab", toast_msg);
        changed = 1;
    }

    /* Statusbar */
    const char *left_hint = toast_active() ? toast_msg :
        (cur_lab == LAB_SORT
            ? "1-3:Lab Space:Play/Pause A:Algo R:Shuffle N:Step [/]:Speed S:BMP Q:Quit"
            : (cur_lab == LAB_MLP
                ? "1-3:Lab Click:AddPt C:Class Space:Train A:Preset R:Reset S:BMP Q:Quit"
                : "1-3:Lab Click:Node C:Src/Dst Space:Play A:Algo W:Rand R:Reset S:BMP Q:Quit"));

    const char *right_mode = (cur_lab == LAB_SORT) ? "LAB 1/3 SORT"
                           : (cur_lab == LAB_MLP ? "LAB 2/3 MLP" : "LAB 3/3 GRAPH");
    ag_statusbar(left_hint, right_mode);

    return changed;
}

/* ============================================================================
 * CLI (--help, --self-test) & Main Event Loop
 * ============================================================================ */

static int init_offscreen_buffers(void) {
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

static void print_usage(void) {
    vibe_print(
        "VibeMind - Interactive Computer Science & AI Visual Lab (640x360)\n"
        "Usage: vibemind [--help | --self-test]\n"
        "  --help       Print usage and keyboard shortcuts\n"
        "  --self-test  Verify all 6 sorting algorithms, train 2-6-1 Q10 MLP\n"
        "               on XOR, verify Dijkstra shortest path & Kruskal MST,\n"
        "               save /home/user/vibemind-test.bmp, and exit 0\n"
        "\n"
        "Interactive Controls:\n"
        "  1 / 2 / 3    Switch Lab (1: Sorting, 2: Neural Net, 3: Graph Lab)\n"
        "  Space        Play / Pause active animation or training\n"
        "  a / Tab      Cycle algorithm or dataset preset\n"
        "  n / .        Single-step active algorithm or +1 MLP epoch\n"
        "  r            Shuffle bars / Reset MLP weights / Reset graph\n"
        "  c            Toggle Class A/B (MLP) or Set Src/Dst (Graph)\n"
        "  w            Randomize graph edge weights (Graph Lab)\n"
        "  [ / ]        Adjust animation or training speed\n"
        "  s            Export current lab view to /home/user/vibemind.bmp\n"
        "  q / Esc      Quit cleanly\n"
    );
}

static int run_self_test(void) {
    if (init_offscreen_buffers() < 0) {
        vibe_print("vibemind: FAIL alloc\n");
        return 1;
    }

    /* 1. Verify all 6 sorting algorithms strictly sort 64-element permutation */
    for (int a = 0; a < SORT_ALGO_COUNT; ++a) {
        sort_init(&ss, 0x13572468u + (unsigned)a * 1013u);
        ss.algo = a;
        if (sort_is_sorted(ss.arr, SORT_N)) {
            vibe_print("vibemind: FAIL sort initial shuffle\n");
            return 1;
        }
        int guard = 0;
        while (!ss.done && guard < 25000) {
            sort_step(&ss);
            guard++;
        }
        if (!ss.done || ss.comparisons <= 0 || ss.swaps <= 0) {
            vibe_print("vibemind: FAIL sort did not finish\n");
            return 1;
        }
        for (int i = 0; i < SORT_N; ++i) {
            if (ss.arr[i] != i + 1) {
                vibe_print("vibemind: FAIL sort order/permutation\n");
                return 1;
            }
        }
    }

    /* 2. Train 2-6-1 Q10 MLP on XOR and verify loss drops & accuracy >= 75% */
    mlp_init(&mlp);
    mlp_load_preset(&mlp, MLP_PRESET_XOR, 0xC0FFEE99u);
    int loss_init = mlp.loss_q10;
    for (int ep = 0; ep < 200; ++ep) {
        mlp_train_epoch(&mlp);
    }
    if (mlp.loss_q10 >= loss_init || mlp.acc_pct < 75) {
        vibe_print("vibemind: FAIL mlp xor convergence\n");
        return 1;
    }

    /* 3. Verify Dijkstra shortest path (A->L = 24) and Kruskal MST (= 48) */
    graph_init(&gs);
    gs.mode = GRAPH_DIJKSTRA;
    gs.src = 0;
    gs.dst = 11;
    graph_load_default_weights(&gs);
    int g_guard = 0;
    while (!gs.done && g_guard < 500) {
        graph_step(&gs);
        g_guard++;
    }
    static const int expect_dist[GRAPH_N] = {
        0, 7, 6, 9, 9, 14, 13, 14, 18, 18, 21, 24
    };
    if (!gs.done || gs.dist[11] != 24) {
        vibe_print("vibemind: FAIL dijkstra shortest path\n");
        return 1;
    }
    for (int i = 0; i < GRAPH_N; ++i) {
        if (gs.dist[i] != expect_dist[i]) {
            vibe_print("vibemind: FAIL dijkstra dist table\n");
            return 1;
        }
    }

    gs.mode = GRAPH_KRUSKAL;
    graph_reset_run(&gs);
    g_guard = 0;
    while (!gs.done && g_guard < 500) {
        graph_step(&gs);
        g_guard++;
    }
    if (!gs.done || gs.mst_edges != GRAPH_N - 1 || gs.mst_weight != 48) {
        vibe_print("vibemind: FAIL kruskal mst\n");
        return 1;
    }

    /* Exercise all 3 lab renderers offscreen, ending on trained XOR MLP */
    cur_lab = LAB_SORT;
    render_frame(0, 0, 0);
    cur_lab = LAB_GRAPH;
    render_frame(0, 0, 0);
    cur_lab = LAB_MLP;
    render_frame(0, 0, 0);

    /* 4. Save /home/user/vibemind-test.bmp */
    const char *out_path = "/home/user/vibemind-test.bmp";
    long rc = export_view_bmp(out_path, (char *)0, 0);
    if (rc == -VIBE_EEXIST) {
        long sz = vibe_file_size(out_path);
        unsigned char hdr[2] = { 0, 0 };
        long rd = vibe_pread_file(out_path, hdr, 2u, 0u);
        if (sz < 54 || rd < 2 || hdr[0] != 'B' || hdr[1] != 'M') {
            vibe_print("vibemind: FAIL existing bmp invalid\n");
            return 1;
        }
    } else if (rc < 54) {
        vibe_print("vibemind: FAIL save bmp\n");
        return 1;
    }

    vibe_print("vibemind: OK\n");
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
        vibe_print("vibemind: unknown option\n");
        print_usage();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibemind: unable to open 640x360 canvas\n");
        return 1;
    }

    sort_init(&ss, 0x50471234u);
    mlp_init(&mlp);
    graph_init(&gs);
    cur_lab = LAB_SORT;

    long last_ms = vibe_clock_ms();
    if (last_ms < 0) last_ms = 0;

    int running = 1;
    int dirty = 1;

    while (running) {
        int clicked = 0;
        int mx = 0, my = 0;

        /* Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;

            if (k == 'q' || k == 'Q' || k == 27) {
                running = 0;
                break;
            }
            if (k == '1') { cur_lab = LAB_SORT;  dirty = 1; }
            else if (k == '2') { cur_lab = LAB_MLP;   dirty = 1; }
            else if (k == '3') { cur_lab = LAB_GRAPH; dirty = 1; }
            else if (k == ' ') {
                if (cur_lab == LAB_SORT) {
                    if (ss.done) sort_shuffle(&ss);
                    ss.playing = !ss.playing;
                } else if (cur_lab == LAB_MLP) {
                    mlp.training = !mlp.training;
                } else {
                    if (gs.done) graph_reset_run(&gs);
                    gs.playing = !gs.playing;
                }
                dirty = 1;
            } else if (k == 'r' || k == 'R') {
                if (cur_lab == LAB_SORT) {
                    sort_shuffle(&ss);
                    ss.playing = 1;
                } else if (cur_lab == LAB_MLP) {
                    mlp_reset_weights(&mlp, 0);
                } else {
                    graph_load_default_weights(&gs);
                    gs.playing = 1;
                }
                dirty = 1;
            } else if (k == 'a' || k == 'A' || k == '\t') {
                if (cur_lab == LAB_SORT) {
                    ss.algo = (ss.algo + 1) % SORT_ALGO_COUNT;
                    if (sort_is_sorted(ss.arr, SORT_N)) sort_shuffle(&ss);
                    else sort_reset_algo_state(&ss);
                    ss.playing = 1;
                } else if (cur_lab == LAB_MLP) {
                    mlp_load_preset(&mlp, (mlp.preset + 1) % MLP_PRESET_COUNT, 0);
                    mlp.training = 1;
                } else {
                    gs.mode = (gs.mode == GRAPH_DIJKSTRA) ? GRAPH_KRUSKAL : GRAPH_DIJKSTRA;
                    graph_reset_run(&gs);
                    gs.playing = 1;
                }
                dirty = 1;
            } else if (k == 'n' || k == 'N' || k == '.') {
                if (cur_lab == LAB_SORT) {
                    ss.playing = 0;
                    sort_step(&ss);
                } else if (cur_lab == LAB_MLP) {
                    mlp.training = 0;
                    mlp_train_epoch(&mlp);
                } else {
                    gs.playing = 0;
                    graph_step(&gs);
                }
                dirty = 1;
            } else if (k == 'c' || k == 'C') {
                if (cur_lab == LAB_MLP) {
                    mlp.add_class = !mlp.add_class;
                    dirty = 1;
                } else if (cur_lab == LAB_GRAPH) {
                    gs.click_mode = !gs.click_mode;
                    dirty = 1;
                }
            } else if (k == 'w' || k == 'W') {
                if (cur_lab == LAB_GRAPH) {
                    graph_randomize_weights(&gs);
                    gs.playing = 1;
                    dirty = 1;
                }
            } else if (k == '[') {
                if (cur_lab == LAB_SORT) ss.speed = ag_clamp(ss.speed - 1, 1, 24);
                else if (cur_lab == LAB_MLP) mlp.ep_per_frame = ag_clamp(mlp.ep_per_frame - 1, 1, 12);
                else gs.speed = ag_clamp(gs.speed - 1, 1, 10);
                dirty = 1;
            } else if (k == ']') {
                if (cur_lab == LAB_SORT) ss.speed = ag_clamp(ss.speed + 1, 1, 24);
                else if (cur_lab == LAB_MLP) mlp.ep_per_frame = ag_clamp(mlp.ep_per_frame + 1, 1, 12);
                else gs.speed = ag_clamp(gs.speed + 1, 1, 10);
                dirty = 1;
            } else if (k == 's' || k == 'S') {
                /* Render fresh current frame before saving BMP */
                render_frame(0, 0, 0);
                trigger_interactive_export();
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

        /* Compute frame delta */
        long now = vibe_clock_ms();
        if (now < 0) now = last_ms + 24;
        int dt = (int)(now - last_ms);
        last_ms = now;
        if (dt < 0 || dt > 120) dt = 24;

        /* Advance active lab simulation */
        int active_anim = 0;
        if (cur_lab == LAB_SORT) {
            if ((ss.playing && !ss.done) || (ss.done && ss.verify_sweep < SORT_N)) {
                sort_tick_frame(&ss);
                active_anim = 1;
                dirty = 1;
            }
        } else if (cur_lab == LAB_MLP) {
            if (mlp.training) {
                for (int e = 0; e < mlp.ep_per_frame; ++e) {
                    mlp_train_epoch(&mlp);
                }
                active_anim = 1;
                dirty = 1;
            }
        } else if (cur_lab == LAB_GRAPH) {
            if (gs.playing && !gs.done) {
                int interval_ms = 650 - gs.speed * 55;
                if (interval_ms < 80) interval_ms = 80;
                gs.step_accum_ms += dt;
                if (gs.step_accum_ms >= interval_ms) {
                    gs.step_accum_ms -= interval_ms;
                    graph_step(&gs);
                    dirty = 1;
                }
                active_anim = 1;
            }
        }

        /* Expire toast cleanly */
        if (toast_msg[0] != 0 && !toast_active()) {
            toast_msg[0] = 0;
            dirty = 1;
        }

        if (dirty) {
            render_frame(clicked, mx, my);
            if (ag_present() < 0) break;
            dirty = 0;
        }

        vibe_sleep(active_anim ? 18u : 28u);
    }

    return 0;
}
