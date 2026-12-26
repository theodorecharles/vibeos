/* VibeDNA - Real-Time 3D Double-Helix Visualizer, 64-Codon Genetic Translator
 * & Needleman-Wunsch Sequence Alignment Studio for VibeOS (640x360).
 *
 * Freestanding x86-64 C99/GNU11 using user/art_gfx.h and user/vibe_util.h.
 * Zero libc, pure integer math, full 64-codon table, 5 biological presets,
 * real DP global sequence alignment, FASTA report & 24-bit BMP export.
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* =========================================================================
 * Constants, Palette & Layout Geometry (640 x 360)
 * ========================================================================= */

#define MAX_SEQ         48
#define MAX_EDIT_SEQ    42
#define MAX_ALN         (MAX_SEQ * 2 + 2)
#define PRESET_COUNT    5

#define TAB_GENETICS    0
#define TAB_ALIGNMENT   1

/* Base & strand semantic colors */
#define COL_BASE_A      0x22c55eu  /* Adenine  - Emerald */
#define COL_BASE_T      0xf59e0bu  /* Thymine  - Amber */
#define COL_BASE_G      0x38bdf8u  /* Guanine  - Sky */
#define COL_BASE_C      0xf43f5eu  /* Cytosine - Rose */
#define COL_BASE_U      0xfb923cu  /* Uracil   - Warm Orange */

#define COL_STRAND_1    0x22d3eeu  /* 5'->3' Sugar-Phosphate Backbone - Cyan */
#define COL_STRAND_2    0xa855f7u  /* 3'->5' Sugar-Phosphate Backbone - Violet */

/* Amino acid biochemical classes */
enum {
    AA_NONPOLAR = 0,
    AA_POLAR,
    AA_POS,
    AA_NEG,
    AA_START,
    AA_STOP
};

/* Needleman-Wunsch traceback directions */
enum {
    TB_NONE = 0,
    TB_DIAG = 1,
    TB_UP   = 2,
    TB_LEFT = 3
};

/* Panel geometry */
#define LEFT_X          4
#define LEFT_Y          26
#define LEFT_W          228
#define LEFT_H          314

#define HVIEW_X         10
#define HVIEW_Y         44
#define HVIEW_W         216
#define HVIEW_H         250

#define RIGHT_X         236
#define RIGHT_Y         26
#define RIGHT_W         400
#define RIGHT_H         314

#define HELIX_PRIM_MAX  700

/* =========================================================================
 * Pure-Integer String & Formatting Helpers
 * ========================================================================= */

static void str_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int len = ag_slen(dst);
    int i = 0;
    while (src[i] && len + i < cap - 1) {
        dst[len + i] = src[i];
        ++i;
    }
    dst[len + i] = 0;
}

static void str_cat_ch(char *dst, int cap, char c) {
    if (!dst || cap <= 0) return;
    int len = ag_slen(dst);
    if (len < cap - 1) {
        dst[len] = c;
        dst[len + 1] = 0;
    }
}

static void str_cat_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    str_cat(dst, cap, tmp);
}

static void str_cat_signed(char *dst, int cap, int v) {
    if (v > 0) str_cat_ch(dst, cap, '+');
    str_cat_int(dst, cap, (long)v);
}

static void str_cat_fixed1(char *dst, int cap, int val_x10) {
    if (val_x10 < 0) {
        str_cat_ch(dst, cap, '-');
        val_x10 = -val_x10;
    }
    str_cat_int(dst, cap, (long)(val_x10 / 10));
    str_cat_ch(dst, cap, '.');
    str_cat_int(dst, cap, (long)(val_x10 % 10));
}

/* =========================================================================
 * Genetics Engine: Bases & Complete 64-Codon Standard Genetic Code
 * ========================================================================= */

typedef struct {
    const char *aa3;
    char aa1;
    unsigned char cls;
    const char *full_name;
} CodonEntry;

/* Indexed by (b0 * 16 + b1 * 4 + b2) where 0=U/T, 1=C, 2=A, 3=G (NCBI Table 1) */
static const CodonEntry codon_table[64] = {
    /* UUU..UGG (0..15) */
    {"Phe", 'F', AA_NONPOLAR, "Phenylalanine"}, /* 00 UUU */
    {"Phe", 'F', AA_NONPOLAR, "Phenylalanine"}, /* 01 UUC */
    {"Leu", 'L', AA_NONPOLAR, "Leucine"},       /* 02 UUA */
    {"Leu", 'L', AA_NONPOLAR, "Leucine"},       /* 03 UUG */
    {"Ser", 'S', AA_POLAR,    "Serine"},        /* 04 UCU */
    {"Ser", 'S', AA_POLAR,    "Serine"},        /* 05 UCC */
    {"Ser", 'S', AA_POLAR,    "Serine"},        /* 06 UCA */
    {"Ser", 'S', AA_POLAR,    "Serine"},        /* 07 UCG */
    {"Tyr", 'Y', AA_POLAR,    "Tyrosine"},      /* 08 UAU */
    {"Tyr", 'Y', AA_POLAR,    "Tyrosine"},      /* 09 UAC */
    {"STOP",'*', AA_STOP,     "Stop (Ochre)"},  /* 10 UAA */
    {"STOP",'*', AA_STOP,     "Stop (Amber)"},  /* 11 UAG */
    {"Cys", 'C', AA_POLAR,    "Cysteine"},      /* 12 UGU */
    {"Cys", 'C', AA_POLAR,    "Cysteine"},      /* 13 UGC */
    {"STOP",'*', AA_STOP,     "Stop (Opal)"},   /* 14 UGA */
    {"Trp", 'W', AA_NONPOLAR, "Tryptophan"},    /* 15 UGG */

    /* CUU..CGG (16..31) */
    {"Leu", 'L', AA_NONPOLAR, "Leucine"},       /* 16 CUU */
    {"Leu", 'L', AA_NONPOLAR, "Leucine"},       /* 17 CUC */
    {"Leu", 'L', AA_NONPOLAR, "Leucine"},       /* 18 CUA */
    {"Leu", 'L', AA_NONPOLAR, "Leucine"},       /* 19 CUG */
    {"Pro", 'P', AA_NONPOLAR, "Proline"},       /* 20 CCU */
    {"Pro", 'P', AA_NONPOLAR, "Proline"},       /* 21 CCC */
    {"Pro", 'P', AA_NONPOLAR, "Proline"},       /* 22 CCA */
    {"Pro", 'P', AA_NONPOLAR, "Proline"},       /* 23 CCG */
    {"His", 'H', AA_POS,      "Histidine"},     /* 24 CAU */
    {"His", 'H', AA_POS,      "Histidine"},     /* 25 CAC */
    {"Gln", 'Q', AA_POLAR,    "Glutamine"},     /* 26 CAA */
    {"Gln", 'Q', AA_POLAR,    "Glutamine"},     /* 27 CAG */
    {"Arg", 'R', AA_POS,      "Arginine"},      /* 28 CGU */
    {"Arg", 'R', AA_POS,      "Arginine"},      /* 29 CGC */
    {"Arg", 'R', AA_POS,      "Arginine"},      /* 30 CGA */
    {"Arg", 'R', AA_POS,      "Arginine"},      /* 31 CGG */

    /* AUU..AGG (32..47) */
    {"Ile", 'I', AA_NONPOLAR, "Isoleucine"},    /* 32 AUU */
    {"Ile", 'I', AA_NONPOLAR, "Isoleucine"},    /* 33 AUC */
    {"Ile", 'I', AA_NONPOLAR, "Isoleucine"},    /* 34 AUA */
    {"Met", 'M', AA_START,    "Methionine"},    /* 35 AUG (Start) */
    {"Thr", 'T', AA_POLAR,    "Threonine"},     /* 36 ACU */
    {"Thr", 'T', AA_POLAR,    "Threonine"},     /* 37 ACC */
    {"Thr", 'T', AA_POLAR,    "Threonine"},     /* 38 ACA */
    {"Thr", 'T', AA_POLAR,    "Threonine"},     /* 39 ACG */
    {"Asn", 'N', AA_POLAR,    "Asparagine"},    /* 40 AAU */
    {"Asn", 'N', AA_POLAR,    "Asparagine"},    /* 41 AAC */
    {"Lys", 'K', AA_POS,      "Lysine"},        /* 42 AAA */
    {"Lys", 'K', AA_POS,      "Lysine"},        /* 43 AAG */
    {"Ser", 'S', AA_POLAR,    "Serine"},        /* 44 AGU */
    {"Ser", 'S', AA_POLAR,    "Serine"},        /* 45 AGC */
    {"Arg", 'R', AA_POS,      "Arginine"},      /* 46 AGA */
    {"Arg", 'R', AA_POS,      "Arginine"},      /* 47 AGG */

    /* GUU..GGG (48..63) */
    {"Val", 'V', AA_NONPOLAR, "Valine"},        /* 48 GUU */
    {"Val", 'V', AA_NONPOLAR, "Valine"},        /* 49 GUC */
    {"Val", 'V', AA_NONPOLAR, "Valine"},        /* 50 GUA */
    {"Val", 'V', AA_NONPOLAR, "Valine"},        /* 51 GUG */
    {"Ala", 'A', AA_NONPOLAR, "Alanine"},       /* 52 GCU */
    {"Ala", 'A', AA_NONPOLAR, "Alanine"},       /* 53 GCC */
    {"Ala", 'A', AA_NONPOLAR, "Alanine"},       /* 54 GCA */
    {"Ala", 'A', AA_NONPOLAR, "Alanine"},       /* 55 GCG */
    {"Asp", 'D', AA_NEG,      "Aspartate"},     /* 56 GAU */
    {"Asp", 'D', AA_NEG,      "Aspartate"},     /* 57 GAC */
    {"Glu", 'E', AA_NEG,      "Glutamate"},     /* 58 GAA */
    {"Glu", 'E', AA_NEG,      "Glutamate"},     /* 59 GAG */
    {"Gly", 'G', AA_POLAR,    "Glycine"},       /* 60 GGU */
    {"Gly", 'G', AA_POLAR,    "Glycine"},       /* 61 GGC */
    {"Gly", 'G', AA_POLAR,    "Glycine"},       /* 62 GGA */
    {"Gly", 'G', AA_POLAR,    "Glycine"}        /* 63 GGG */
};

static int base_codon_idx(char c) {
    switch (vu_toupper(c)) {
    case 'T': case 'U': return 0;
    case 'C': return 1;
    case 'A': return 2;
    case 'G': return 3;
    default:  return -1;
    }
}

static char dna_complement_base(char b) {
    switch (vu_toupper(b)) {
    case 'A': return 'T';
    case 'T': return 'A';
    case 'G': return 'C';
    case 'C': return 'G';
    default:  return 'N';
    }
}

static char dna_to_rna_base(char b) {
    char u = vu_toupper(b);
    return (u == 'T') ? 'U' : u;
}

static unsigned base_color(char b) {
    switch (vu_toupper(b)) {
    case 'A': return COL_BASE_A;
    case 'T': return COL_BASE_T;
    case 'U': return COL_BASE_U;
    case 'G': return COL_BASE_G;
    case 'C': return COL_BASE_C;
    default:  return AG_MUTED;
    }
}

static unsigned aa_class_color(unsigned char cls) {
    switch (cls) {
    case AA_START:    return 0x22c55eu; /* Emerald */
    case AA_STOP:     return 0xef4444u; /* Crimson */
    case AA_NONPOLAR: return 0xf59e0bu; /* Amber */
    case AA_POLAR:    return 0x38bdf8u; /* Sky */
    case AA_POS:      return 0xa855f7u; /* Violet */
    case AA_NEG:      return 0xf43f5eu; /* Rose */
    default:          return AG_MUTED;
    }
}

static const char *aa_class_label(unsigned char cls) {
    switch (cls) {
    case AA_START:    return "Start/Nonpolar";
    case AA_STOP:     return "Termination";
    case AA_NONPOLAR: return "Hydrophobic";
    case AA_POLAR:    return "Polar Uncharged";
    case AA_POS:      return "Basic (+)";
    case AA_NEG:      return "Acidic (-)";
    default:          return "Unknown";
    }
}

static const CodonEntry *translate_codon(char b0, char b1, char b2) {
    int i0 = base_codon_idx(b0);
    int i1 = base_codon_idx(b1);
    int i2 = base_codon_idx(b2);
    if (i0 < 0 || i1 < 0 || i2 < 0) return (const CodonEntry *)0;
    return &codon_table[i0 * 16 + i1 * 4 + i2];
}

static void dna_complement_str(const char *dna, char *out, int cap) {
    int i = 0;
    while (dna[i] && i < cap - 1) {
        out[i] = dna_complement_base(dna[i]);
        ++i;
    }
    out[i] = 0;
}

static void dna_to_mrna_str(const char *dna, char *out, int cap) {
    int i = 0;
    while (dna[i] && i < cap - 1) {
        out[i] = dna_to_rna_base(dna[i]);
        ++i;
    }
    out[i] = 0;
}

typedef struct {
    int len;
    int cnt_a;
    int cnt_t;
    int cnt_g;
    int cnt_c;
    int gc_x10;      /* GC% * 10 (0..1000) */
    int tm_x10;      /* Melting temp C * 10 */
    int tm_marmur;   /* 1 if Marmur-Doty (>=14bp), 0 if Wallace (<14bp) */
    int mw_da;       /* Approximate ssDNA molecular weight in Daltons */
} SeqStats;

static void compute_seq_stats(const char *seq, SeqStats *st) {
    vu_memset(st, 0, sizeof(*st));
    for (int i = 0; seq[i]; ++i) {
        char b = vu_toupper(seq[i]);
        if (b == 'A') { ++st->cnt_a; st->mw_da += 313; }
        else if (b == 'T') { ++st->cnt_t; st->mw_da += 304; }
        else if (b == 'G') { ++st->cnt_g; st->mw_da += 329; }
        else if (b == 'C') { ++st->cnt_c; st->mw_da += 289; }
        ++st->len;
    }
    if (st->len == 0) return;
    if (st->mw_da > 62) st->mw_da -= 62;

    int gc = st->cnt_g + st->cnt_c;
    int at = st->cnt_a + st->cnt_t;
    st->gc_x10 = (gc * 1000 + st->len / 2) / st->len;

    if (st->len < 14) {
        /* Wallace rule: Tm = 2(A+T) + 4(G+C) deg C */
        st->tm_marmur = 0;
        st->tm_x10 = (2 * at + 4 * gc) * 10;
    } else {
        /* Standard Marmur-Doty basic oligo Tm = 64.9 + 41*(G+C - 16.4)/N */
        st->tm_marmur = 1;
        int num = 41 * (gc * 10 - 164);
        int delta = (num >= 0) ? ((num + st->len / 2) / st->len)
                               : ((num - st->len / 2) / st->len);
        st->tm_x10 = 649 + delta;
        if (st->tm_x10 < 0) st->tm_x10 = 0;
    }
}

/* =========================================================================
 * 5 Biological Presets (Authentic Gene Motifs + Mutated Homologs)
 * ========================================================================= */

typedef struct {
    const char *btn_label;
    const char *name;
    const char *bio_tag;
    const char *mut_note;
    const char *seq_a;
    const char *seq_b;
} DnaPreset;

static const DnaPreset presets[PRESET_COUNT] = {
    {
        "Insulin",
        "Human Insulin (INS)",
        "INS N-term (GC-rich)",
        "INS variant: 1 del + 1 SNP",
        "ATGGCCCTGTGGATGCGCCTCCTGCCC",
        "ATGGCCCTGTGGATGCGCTCCTGACC"
    },
    {
        "GFP Chr",
        "GFP Chromophore (avGFP)",
        "Ser65-Tyr66-Gly67 + STOP",
        "EGFP F64L/S65T + 1bp Ins",
        "ATGACTTTCTCTTATGGTGTTCAATAA",
        "ATGACTCTGACCTATGGTGTTCCAATAA"
    },
    {
        "HBB Glob",
        "Hemoglobin Beta (HBB)",
        "HBB Exon 1 (Glu6 site)",
        "Sickle-Cell HbS Glu6Val+Ins",
        "ATGGTGCATCTGACTCCTGAGGAGAAG",
        "ATGGTGCATCTGACTCCTGTGGAGAAAG"
    },
    {
        "CRISPR",
        "CRISPR Spacer (EMX1)",
        "SpCas9 20nt + GGG PAM",
        "Cas9 NHEJ 2bp del + SNP",
        "GAGTCCGAGCAGAAGAAGAAGGGT",
        "GAGTCCGAGCAGAAGAAATGGGT"
    },
    {
        "Custom",
        "Custom Editable DNA",
        "Click +A/+T/+G/+C to edit",
        "Custom mutated homolog B",
        "ATGGGCTACGAGAAATGCTGA",
        "ATGGGCTACAAGAAATTGCTGA"
    }
};

/* =========================================================================
 * Application State
 * ========================================================================= */

static int cur_tab = TAB_GENETICS;
static int cur_preset = 0;
static int reading_frame = 0;      /* 0..2 (+1, +2, +3) */
static int sel_codon = 0;

static char seq_a[MAX_SEQ + 1];
static char seq_b[MAX_SEQ + 1];
static char custom_seq_a[MAX_SEQ + 1];
static char custom_seq_b[MAX_SEQ + 1];

/* 3D Double-Helix camera & geometry parameters */
static int helix_yaw = 24;
static int helix_tilt = 10;
static int helix_twist = 36;       /* deg per base pair (B-DNA = 36) */
static int helix_zoom = 340;       /* perspective scale */
static int helix_spin = 1;         /* auto-spin on */
static int helix_bases = 1;        /* show base letters on front rungs */
static int helix_groove = 1;       /* 1 = B-DNA 150deg major/minor groove, 0 = 180deg */

/* Needleman-Wunsch DP state */
typedef struct {
    const char *label;
    int match;
    int mismatch;
    int gap;
} AlignScheme;

static const AlignScheme align_schemes[3] = {
    {"M+2 X-1 G-2", 2, -1, -2},
    {"M+1 X-1 G-2", 1, -1, -2},
    {"M+3 X-2 G-4", 3, -2, -4}
};

static int cur_scheme = 0;
static int nw_dp[MAX_SEQ + 1][MAX_SEQ + 1];
static unsigned char nw_tb[MAX_SEQ + 1][MAX_SEQ + 1];
static unsigned char nw_on_path[MAX_SEQ + 1][MAX_SEQ + 1];
static char nw_aln_a[MAX_ALN];
static char nw_aln_m[MAX_ALN];
static char nw_aln_b[MAX_ALN];
static int nw_aln_len = 0;
static int nw_score = 0;
static int nw_matches = 0;
static int nw_subs = 0;
static int nw_indels = 0;
static int nw_id_x10 = 0;
static int nw_min_cell = 0;
static int nw_max_cell = 1;

static unsigned prng_state = 0x51a7c0deu;
static char status_msg[96] = "VibeDNA ready | Press 1-2 for tabs, Space to spin, e:FASTA, s:BMP";
static int want_quit = 0;
static int pending_bmp_export = 0;
static int pending_fasta_export = 0;

static void set_status(const char *msg) {
    ag_scpy(status_msg, msg, (int)sizeof(status_msg));
}

static unsigned next_rand(void) {
    unsigned x = prng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    prng_state = x ? x : 0x2468ace1u;
    return prng_state;
}

/* =========================================================================
 * Needleman-Wunsch Optimal Global Alignment (Dynamic Programming)
 * ========================================================================= */

static void run_needleman_wunsch(const char *a, const char *b,
                                 int match_sc, int mis_sc, int gap_pen) {
    int na = ag_min(ag_slen(a), MAX_SEQ);
    int nb = ag_min(ag_slen(b), MAX_SEQ);

    nw_dp[0][0] = 0;
    nw_tb[0][0] = TB_NONE;
    for (int i = 1; i <= na; ++i) {
        nw_dp[i][0] = i * gap_pen;
        nw_tb[i][0] = TB_UP;
    }
    for (int j = 1; j <= nb; ++j) {
        nw_dp[0][j] = j * gap_pen;
        nw_tb[0][j] = TB_LEFT;
    }

    int min_v = 0, max_v = 0;
    for (int i = 0; i <= na; ++i) {
        if (nw_dp[i][0] < min_v) min_v = nw_dp[i][0];
        if (nw_dp[i][0] > max_v) max_v = nw_dp[i][0];
    }
    for (int j = 0; j <= nb; ++j) {
        if (nw_dp[0][j] < min_v) min_v = nw_dp[0][j];
        if (nw_dp[0][j] > max_v) max_v = nw_dp[0][j];
    }

    for (int i = 1; i <= na; ++i) {
        char ca = vu_toupper(a[i - 1]);
        for (int j = 1; j <= nb; ++j) {
            char cb = vu_toupper(b[j - 1]);
            int s_diag = nw_dp[i - 1][j - 1] + (ca == cb ? match_sc : mis_sc);
            int s_up   = nw_dp[i - 1][j] + gap_pen;
            int s_left = nw_dp[i][j - 1] + gap_pen;

            int best = s_diag;
            unsigned char dir = TB_DIAG;
            if (s_up > best) { best = s_up; dir = TB_UP; }
            if (s_left > best) { best = s_left; dir = TB_LEFT; }

            nw_dp[i][j] = best;
            nw_tb[i][j] = dir;
            if (best < min_v) min_v = best;
            if (best > max_v) max_v = best;
        }
    }

    nw_min_cell = min_v;
    nw_max_cell = (max_v > min_v) ? max_v : (min_v + 1);
    nw_score = nw_dp[na][nb];

    for (int i = 0; i <= na; ++i)
        for (int j = 0; j <= nb; ++j)
            nw_on_path[i][j] = 0;

    char ra[MAX_ALN], rm[MAX_ALN], rb[MAX_ALN];
    int k = 0;
    int i = na, j = nb;
    nw_on_path[i][j] = 1;

    while ((i > 0 || j > 0) && k < MAX_ALN - 1) {
        unsigned char dir = nw_tb[i][j];
        if (dir == TB_DIAG && i > 0 && j > 0) {
            char ca = vu_toupper(a[i - 1]);
            char cb = vu_toupper(b[j - 1]);
            ra[k] = ca;
            rb[k] = cb;
            rm[k] = (ca == cb) ? '|' : ':';
            --i; --j;
        } else if (dir == TB_UP && i > 0) {
            ra[k] = vu_toupper(a[i - 1]);
            rb[k] = '-';
            rm[k] = '-';
            --i;
        } else if (j > 0) {
            ra[k] = '-';
            rb[k] = vu_toupper(b[j - 1]);
            rm[k] = '-';
            --j;
        } else {
            break;
        }
        ++k;
        nw_on_path[i][j] = 1;
    }

    nw_aln_len = k;
    nw_matches = 0;
    nw_subs = 0;
    nw_indels = 0;
    for (int p = 0; p < k; ++p) {
        int rev = k - 1 - p;
        nw_aln_a[p] = ra[rev];
        nw_aln_m[p] = rm[rev];
        nw_aln_b[p] = rb[rev];
        if (rm[rev] == '|') ++nw_matches;
        else if (rm[rev] == ':') ++nw_subs;
        else ++nw_indels;
    }
    nw_aln_a[k] = 0;
    nw_aln_m[k] = 0;
    nw_aln_b[k] = 0;

    nw_id_x10 = (k > 0) ? ((nw_matches * 1000 + k / 2) / k) : 0;
}

static void recompute_alignment(void) {
    const AlignScheme *sc = &align_schemes[cur_scheme];
    run_needleman_wunsch(seq_a, seq_b, sc->match, sc->mismatch, sc->gap);
}

static void clamp_sel_codon(void) {
    int len = ag_slen(seq_a);
    int ncod = (len > reading_frame) ? ((len - reading_frame) / 3) : 0;
    if (ncod <= 0) sel_codon = 0;
    else if (sel_codon >= ncod) sel_codon = ncod - 1;
    else if (sel_codon < 0) sel_codon = 0;
}

static void select_preset(int idx) {
    if (idx < 0 || idx >= PRESET_COUNT) return;
    cur_preset = idx;
    reading_frame = 0;
    sel_codon = 0;
    if (idx == PRESET_COUNT - 1) {
        ag_scpy(seq_a, custom_seq_a, (int)sizeof(seq_a));
        ag_scpy(seq_b, custom_seq_b, (int)sizeof(seq_b));
    } else {
        ag_scpy(seq_a, presets[idx].seq_a, (int)sizeof(seq_a));
        ag_scpy(seq_b, presets[idx].seq_b, (int)sizeof(seq_b));
    }
    recompute_alignment();
    clamp_sel_codon();

    SeqStats st;
    compute_seq_stats(seq_a, &st);
    char msg[96];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), presets[idx].name);
    str_cat(msg, (int)sizeof(msg), " (");
    str_cat_int(msg, (int)sizeof(msg), (long)st.len);
    str_cat(msg, (int)sizeof(msg), "bp, GC ");
    str_cat_fixed1(msg, (int)sizeof(msg), st.gc_x10);
    str_cat(msg, (int)sizeof(msg), "%, Tm ");
    str_cat_fixed1(msg, (int)sizeof(msg), st.tm_x10);
    str_cat(msg, (int)sizeof(msg), "C)");
    set_status(msg);
}

static void init_sequences(void) {
    ag_scpy(custom_seq_a, presets[PRESET_COUNT - 1].seq_a, (int)sizeof(custom_seq_a));
    ag_scpy(custom_seq_b, presets[PRESET_COUNT - 1].seq_b, (int)sizeof(custom_seq_b));
    select_preset(0);
}

/* Interactive Sequence A editing (automatically promotes edits into Custom slot) */
static void sync_custom_if_needed(void) {
    if (cur_preset != PRESET_COUNT - 1) {
        ag_scpy(custom_seq_a, seq_a, (int)sizeof(custom_seq_a));
        ag_scpy(custom_seq_b, seq_b, (int)sizeof(custom_seq_b));
        cur_preset = PRESET_COUNT - 1;
    }
}

static void edit_append_base(char b) {
    sync_custom_if_needed();
    int len = ag_slen(seq_a);
    if (len >= MAX_EDIT_SEQ) {
        set_status("Custom DNA reached 42 bp limit (click Del or Clr)");
        return;
    }
    b = vu_toupper(b);
    seq_a[len] = b;
    seq_a[len + 1] = 0;
    ag_scpy(custom_seq_a, seq_a, (int)sizeof(custom_seq_a));
    recompute_alignment();
    clamp_sel_codon();

    char msg[80];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Appended base ");
    str_cat_ch(msg, (int)sizeof(msg), b);
    str_cat(msg, (int)sizeof(msg), " -> Custom DNA now ");
    str_cat_int(msg, (int)sizeof(msg), (long)(len + 1));
    str_cat(msg, (int)sizeof(msg), " bp");
    set_status(msg);
}

static void edit_delete_base(void) {
    sync_custom_if_needed();
    int len = ag_slen(seq_a);
    if (len <= 0) {
        set_status("Custom DNA sequence is empty");
        return;
    }
    seq_a[len - 1] = 0;
    ag_scpy(custom_seq_a, seq_a, (int)sizeof(custom_seq_a));
    recompute_alignment();
    clamp_sel_codon();
    set_status("Deleted last base from Custom DNA");
}

static void edit_clear_seq(void) {
    sync_custom_if_needed();
    seq_a[0] = 0;
    custom_seq_a[0] = 0;
    recompute_alignment();
    clamp_sel_codon();
    set_status("Cleared Custom DNA (click +A/+T/+G/+C to build sequence)");
}

static void edit_reverse_complement(void) {
    sync_custom_if_needed();
    int len = ag_slen(seq_a);
    char tmp[MAX_SEQ + 1];
    for (int i = 0; i < len; ++i)
        tmp[i] = dna_complement_base(seq_a[len - 1 - i]);
    tmp[len] = 0;
    ag_scpy(seq_a, tmp, (int)sizeof(seq_a));
    ag_scpy(custom_seq_a, seq_a, (int)sizeof(custom_seq_a));
    recompute_alignment();
    clamp_sel_codon();
    set_status("Converted DNA to 5'->3' Reverse Complement");
}

/* Interactive Sequence B Mutation Operators (for Needleman-Wunsch Lab) */
static void mutate_b_snp(void) {
    static const char bases[4] = {'A', 'T', 'G', 'C'};
    int len = ag_slen(seq_b);
    if (len <= 0) return;
    int pos = (int)(next_rand() % (unsigned)len);
    char orig = seq_b[pos];
    char repl = bases[(next_rand() % 4u)];
    if (repl == orig) repl = bases[(base_codon_idx(orig) + 1) & 3];
    seq_b[pos] = repl;
    if (cur_preset == PRESET_COUNT - 1)
        ag_scpy(custom_seq_b, seq_b, (int)sizeof(custom_seq_b));
    recompute_alignment();

    char msg[80];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Mutated Seq B: SNP at pos ");
    str_cat_int(msg, (int)sizeof(msg), (long)(pos + 1));
    str_cat(msg, (int)sizeof(msg), " (");
    str_cat_ch(msg, (int)sizeof(msg), orig);
    str_cat(msg, (int)sizeof(msg), "->");
    str_cat_ch(msg, (int)sizeof(msg), repl);
    str_cat(msg, (int)sizeof(msg), ")");
    set_status(msg);
}

static void mutate_b_ins(void) {
    static const char bases[4] = {'A', 'T', 'G', 'C'};
    int len = ag_slen(seq_b);
    if (len >= MAX_EDIT_SEQ) {
        set_status("Seq B at max 42 bp length");
        return;
    }
    int pos = (len > 0) ? (int)(next_rand() % (unsigned)(len + 1)) : 0;
    char ins = bases[next_rand() & 3u];
    for (int i = len; i >= pos; --i) seq_b[i + 1] = seq_b[i];
    seq_b[pos] = ins;
    if (cur_preset == PRESET_COUNT - 1)
        ag_scpy(custom_seq_b, seq_b, (int)sizeof(custom_seq_b));
    recompute_alignment();

    char msg[80];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Mutated Seq B: Inserted ");
    str_cat_ch(msg, (int)sizeof(msg), ins);
    str_cat(msg, (int)sizeof(msg), " at pos ");
    str_cat_int(msg, (int)sizeof(msg), (long)(pos + 1));
    set_status(msg);
}

static void mutate_b_del(void) {
    int len = ag_slen(seq_b);
    if (len <= 3) {
        set_status("Seq B too short to delete further");
        return;
    }
    int pos = (int)(next_rand() % (unsigned)len);
    char delc = seq_b[pos];
    for (int i = pos; i < len; ++i) seq_b[i] = seq_b[i + 1];
    if (cur_preset == PRESET_COUNT - 1)
        ag_scpy(custom_seq_b, seq_b, (int)sizeof(custom_seq_b));
    recompute_alignment();

    char msg[80];
    msg[0] = 0;
    str_cat(msg, (int)sizeof(msg), "Mutated Seq B: Deleted ");
    str_cat_ch(msg, (int)sizeof(msg), delc);
    str_cat(msg, (int)sizeof(msg), " at pos ");
    str_cat_int(msg, (int)sizeof(msg), (long)(pos + 1));
    set_status(msg);
}

/* =========================================================================
 * 3D Shaded Graphics Primitives & Real-Time Rotating Double-Helix
 * ========================================================================= */

static void draw_shaded_sphere(int cx, int cy, int r, unsigned base_rgb,
                               int depth_shade, int x0, int y0, int x1, int y1) {
    if (r < 1) return;
    int br = (int)((base_rgb >> 16) & 255u);
    int bg = (int)((base_rgb >> 8) & 255u);
    int bb = (int)(base_rgb & 255u);

    const int lx = -112, ly = -132, lz = 188;
    const int hx = -60,  hy = -72,  hz = 238;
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
            int diff = 62 + (ndotl > 0 ? ((ndotl * 190) >> 8) : 0);
            int lit = (diff * depth_shade) >> 8;

            /* Subtle bio-luminescent cyan rim light */
            int rdot = (dx * 128 + dy * 140 + dz * 48) / r;
            int rim = (rdot > 34) ? (((rdot - 34) * 42) >> 8) : 0;

            /* Blinn-Phong specular highlight */
            int ndoth = (dx * hx + dy * hy + dz * hz) / r;
            int spec = 0;
            if (ndoth > 0) {
                int s2 = (ndoth * ndoth) >> 8;
                int s4 = (s2 * s2) >> 8;
                int s8 = (s4 * s4) >> 8;
                int s16 = (s8 * s8) >> 8;
                spec = ((((s8 * 72) + (s16 * 175)) >> 8) * depth_shade) >> 8;
            }

            int cr = ((br * lit) >> 8) + spec + (rim >> 2);
            int cg = ((bg * lit) >> 8) + spec + (rim >> 1);
            int cb = ((bb * lit) >> 8) + spec + rim;
            unsigned col = ag_rgb(cr, cg, cb);

            if (rem < r) row[px] = ag_blend(row[px], col, 155);
            else row[px] = col;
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

static void draw_clipped_ring(int cx, int cy, int r, unsigned col,
                              int x0, int y0, int x1, int y1) {
    if (r <= 0) return;
    int x = r, y = 0, err = 1 - r;
    while (x >= y) {
        int pts[8][2] = {
            {cx + x, cy + y}, {cx + y, cy + x}, {cx - y, cy + x}, {cx - x, cy + y},
            {cx - x, cy - y}, {cx - y, cy - x}, {cx + y, cy - x}, {cx + x, cy - y}
        };
        for (int k = 0; k < 8; ++k) {
            int px = pts[k][0], py = pts[k][1];
            if (px >= x0 && px < x1 && py >= y0 && py < y1) ag_px(px, py, col);
        }
        ++y;
        if (err < 0) err += 2 * y + 1;
        else { --x; err += 2 * (y - x) + 1; }
    }
}

enum {
    PRIM_BACKBONE = 0,
    PRIM_RUNG     = 1,
    PRIM_SPHERE   = 2
};

typedef struct {
    unsigned char type;
    unsigned char radius;
    unsigned char highlight;
    unsigned char hbonds;   /* 2 for A-T, 3 for G-C */
    char base_ch;
    int z_sort;
    int ax, ay, bx, by;
    int shade;
    unsigned color;
} HelixPrim;

static HelixPrim helix_prims[HELIX_PRIM_MAX];

static void render_3d_helix(void) {
    int vx0 = HVIEW_X, vy0 = HVIEW_Y;
    int vx1 = HVIEW_X + HVIEW_W, vy1 = HVIEW_Y + HVIEW_H;
    int vcx = vx0 + HVIEW_W / 2;
    int vcy = vy0 + HVIEW_H / 2 + 4;

    /* Deep laboratory gradient backdrop */
    ag_grad_v(vx0, vy0, HVIEW_W, HVIEW_H, 0x060b14u, 0x10192bu);
    ag_frame(vx0, vy0, HVIEW_W, HVIEW_H, AG_BORDER);

    /* Subtle radial glow and central helical axis guide */
    for (int y = vy0 + 18; y < vy1 - 14; y += 22) {
        ag_rect_a(vx0 + 6, y, HVIEW_W - 12, 1, 0x1e2c48u, 90);
    }
    for (int y = vy0 + 18; y < vy1 - 14; y += 4) {
        ag_px_a(vcx, y, 0x38bdf8u, 75);
    }

    int len = ag_slen(seq_a);
    if (len <= 0) {
        ag_text(vcx - 54, vcy - 4, "No bases in DNA", AG_MUTED);
        ag_text(vcx - 66, vcy + 10, "Click +A/+T/+G/+C", AG_ACCENT);
        return;
    }

    int st = ag_sin256(helix_tilt), ct = ag_cos256(helix_tilt);
    int groove_offset = helix_groove ? 150 : 180;
    const int radius_3d = 84;

    /* Adaptive vertical spacing so entire sequence stays nicely framed */
    int y_step_x4 = (len <= 1) ? 84 : ag_clamp(1340 / ag_max(len - 1, 1), 34, 96);

    int sx1[MAX_SEQ], sy1[MAX_SEQ], sz1[MAX_SEQ], sr1[MAX_SEQ];
    int sx2[MAX_SEQ], sy2[MAX_SEQ], sz2[MAX_SEQ], sr2[MAX_SEQ];

    for (int i = 0; i < len; ++i) {
        int y0 = ((i * 2 - (len - 1)) * y_step_x4) / 8;
        int th1 = helix_yaw + i * helix_twist;
        int th2 = th1 + groove_offset;

        int x1 = (radius_3d * ag_cos256(th1)) >> 8;
        int z1 = (radius_3d * ag_sin256(th1)) >> 8;
        int x2 = (radius_3d * ag_cos256(th2)) >> 8;
        int z2 = (radius_3d * ag_sin256(th2)) >> 8;

        int y1p = (y0 * ct - z1 * st) >> 8;
        int z1p = (y0 * st + z1 * ct) >> 8;
        int y2p = (y0 * ct - z2 * st) >> 8;
        int z2p = (y0 * st + z2 * ct) >> 8;

        int d1 = ag_max(540 - z1p, 160);
        int d2 = ag_max(540 - z2p, 160);

        sx1[i] = vcx + (x1 * helix_zoom) / d1;
        sy1[i] = vcy + (y1p * helix_zoom) / d1;
        sz1[i] = z1p;
        sr1[i] = ag_clamp((10 * helix_zoom) / d1, 4, 10);

        sx2[i] = vcx + (x2 * helix_zoom) / d2;
        sy2[i] = vcy + (y2p * helix_zoom) / d2;
        sz2[i] = z2p;
        sr2[i] = ag_clamp((10 * helix_zoom) / d2, 4, 10);
    }

    int sel_b0 = reading_frame + sel_codon * 3;
    int sel_b1 = sel_b0 + 2;
    int pcount = 0;

    /* 1. Backbone phosphate-to-phosphate ribbon segments (2 sub-segments each) */
    for (int i = 0; i < len - 1; ++i) {
        int mx1 = (sx1[i] + sx1[i + 1]) / 2;
        int my1 = (sy1[i] + sy1[i + 1]) / 2;
        int mz1 = (sz1[i] + sz1[i + 1]) / 2;

        if (pcount + 2 <= HELIX_PRIM_MAX) {
            HelixPrim *p = &helix_prims[pcount++];
            p->type = PRIM_BACKBONE; p->radius = 2; p->highlight = 0; p->hbonds = 0; p->base_ch = 0;
            p->ax = sx1[i]; p->ay = sy1[i]; p->bx = mx1; p->by = my1;
            p->z_sort = (sz1[i] * 3 + sz1[i + 1]) / 4 - 2;
            p->shade = ag_clamp(192 + (p->z_sort * 64) / 100, 105, 255);
            p->color = COL_STRAND_1;

            p = &helix_prims[pcount++];
            p->type = PRIM_BACKBONE; p->radius = 2; p->highlight = 0; p->hbonds = 0; p->base_ch = 0;
            p->ax = mx1; p->ay = my1; p->bx = sx1[i + 1]; p->by = sy1[i + 1];
            p->z_sort = (sz1[i] + sz1[i + 1] * 3) / 4 - 2;
            p->shade = ag_clamp(192 + (p->z_sort * 64) / 100, 105, 255);
            p->color = COL_STRAND_1;
            (void)mz1;
        }

        int mx2 = (sx2[i] + sx2[i + 1]) / 2;
        int my2 = (sy2[i] + sy2[i + 1]) / 2;
        if (pcount + 2 <= HELIX_PRIM_MAX) {
            HelixPrim *p = &helix_prims[pcount++];
            p->type = PRIM_BACKBONE; p->radius = 2; p->highlight = 0; p->hbonds = 0; p->base_ch = 0;
            p->ax = sx2[i]; p->ay = sy2[i]; p->bx = mx2; p->by = my2;
            p->z_sort = (sz2[i] * 3 + sz2[i + 1]) / 4 - 2;
            p->shade = ag_clamp(192 + (p->z_sort * 64) / 100, 105, 255);
            p->color = COL_STRAND_2;

            p = &helix_prims[pcount++];
            p->type = PRIM_BACKBONE; p->radius = 2; p->highlight = 0; p->hbonds = 0; p->base_ch = 0;
            p->ax = mx2; p->ay = my2; p->bx = sx2[i + 1]; p->by = sy2[i + 1];
            p->z_sort = (sz2[i] + sz2[i + 1] * 3) / 4 - 2;
            p->shade = ag_clamp(192 + (p->z_sort * 64) / 100, 105, 255);
            p->color = COL_STRAND_2;
        }
    }

    /* 2. Color-coded hydrogen-bond rungs (A-T emerald/amber 2 H-bonds; G-C sky/rose 3 H-bonds) */
    for (int i = 0; i < len; ++i) {
        char b1 = vu_toupper(seq_a[i]);
        char b2 = dna_complement_base(b1);
        unsigned c1 = base_color(b1);
        unsigned c2 = base_color(b2);
        unsigned char hb = (b1 == 'G' || b1 == 'C') ? 3 : 2;
        unsigned char hi = (cur_tab == TAB_GENETICS && i >= sel_b0 && i <= sel_b1) ? 1 : 0;

        int mx = (sx1[i] + sx2[i]) / 2;
        int my = (sy1[i] + sy2[i]) / 2;
        int mz = (sz1[i] + sz2[i]) / 2;
        int rspan = ag_abs(sx2[i] - sx1[i]);
        int gx1 = mx, gy1 = my, gx2 = mx, gy2 = my;
        if (rspan >= 18) {
            int sgn = (sx2[i] >= sx1[i]) ? 1 : -1;
            int dy_off = ((sy2[i] - sy1[i]) * 3) / rspan;
            gx1 = mx - sgn * 3;
            gy1 = my - dy_off;
            gx2 = mx + sgn * 3;
            gy2 = my + dy_off;
        }

        if (pcount + 2 <= HELIX_PRIM_MAX) {
            HelixPrim *p = &helix_prims[pcount++];
            p->type = PRIM_RUNG;
            p->radius = hi ? 3 : 2;
            p->highlight = hi;
            p->hbonds = hb;
            p->base_ch = b1;
            p->ax = sx1[i]; p->ay = sy1[i];
            p->bx = gx1;    p->by = gy1;
            p->z_sort = (sz1[i] + mz) / 2 - 1;
            p->shade = ag_clamp(196 + (p->z_sort * 60) / 96, 112, 255);
            p->color = c1;

            p = &helix_prims[pcount++];
            p->type = PRIM_RUNG;
            p->radius = hi ? 3 : 2;
            p->highlight = hi;
            p->hbonds = 0; /* Only draw H-bond center ticks once per pair */
            p->base_ch = b2;
            p->ax = gx2;    p->ay = gy2;
            p->bx = sx2[i]; p->by = sy2[i];
            p->z_sort = (sz2[i] + mz) / 2 - 1;
            p->shade = ag_clamp(196 + (p->z_sort * 60) / 96, 112, 255);
            p->color = c2;
        }
    }

    /* 3. Shaded Sugar-Phosphate Backbone Spheres */
    for (int i = 0; i < len; ++i) {
        unsigned char hi = (cur_tab == TAB_GENETICS && i >= sel_b0 && i <= sel_b1) ? 1 : 0;
        if (pcount + 2 <= HELIX_PRIM_MAX) {
            HelixPrim *p = &helix_prims[pcount++];
            p->type = PRIM_SPHERE;
            p->radius = (unsigned char)sr1[i];
            p->highlight = hi;
            p->hbonds = 0;
            p->base_ch = 0;
            p->ax = sx1[i]; p->ay = sy1[i];
            p->bx = 0; p->by = 0;
            p->z_sort = sz1[i];
            p->shade = ag_clamp(200 + (sz1[i] * 56) / 96, 120, 255);
            p->color = COL_STRAND_1;

            p = &helix_prims[pcount++];
            p->type = PRIM_SPHERE;
            p->radius = (unsigned char)sr2[i];
            p->highlight = hi;
            p->hbonds = 0;
            p->base_ch = 0;
            p->ax = sx2[i]; p->ay = sy2[i];
            p->bx = 0; p->by = 0;
            p->z_sort = sz2[i];
            p->shade = ag_clamp(200 + (sz2[i] * 56) / 96, 120, 255);
            p->color = COL_STRAND_2;
        }
    }

    /* Painter's algorithm insertion sort (back-to-front by z_sort) */
    for (int i = 1; i < pcount; ++i) {
        HelixPrim key = helix_prims[i];
        int j = i - 1;
        while (j >= 0 && helix_prims[j].z_sort > key.z_sort) {
            helix_prims[j + 1] = helix_prims[j];
            --j;
        }
        helix_prims[j + 1] = key;
    }

    /* Rasterize sorted 3D primitives inside clipped viewport */
    int cx0 = vx0 + 1, cy0 = vy0 + 15, cx1 = vx1 - 1, cy1 = vy1 - 12;
    for (int i = 0; i < pcount; ++i) {
        const HelixPrim *p = &helix_prims[i];
        if (p->type == PRIM_BACKBONE) {
            unsigned dark = ag_blend(0x070c16u, p->color, (p->shade * 140) >> 8);
            unsigned lit  = ag_blend(0x0c1424u, p->color, p->shade);
            draw_clipped_thick_line(p->ax, p->ay, p->bx, p->by, (int)p->radius, dark,
                                    cx0, cy0, cx1, cy1);
            draw_clipped_thick_line(p->ax, p->ay, p->bx, p->by, ag_max((int)p->radius - 1, 0), lit,
                                    cx0, cy0, cx1, cy1);
        } else if (p->type == PRIM_RUNG) {
            unsigned base = p->highlight ? ag_blend(p->color, 0xffffffu, 70) : p->color;
            unsigned dark = ag_blend(0x080d18u, base, (p->shade * 145) >> 8);
            unsigned mid  = ag_blend(0x0f172au, base, p->shade);
            unsigned hi   = ag_blend(mid, 0xffffffu, 115);

            draw_clipped_thick_line(p->ax, p->ay, p->bx, p->by, (int)p->radius, dark,
                                    cx0, cy0, cx1, cy1);
            draw_clipped_thick_line(p->ax, p->ay, p->bx, p->by, ag_max((int)p->radius - 1, 0), mid,
                                    cx0, cy0, cx1, cy1);
            draw_clipped_thick_line(p->ax, p->ay - 1, p->bx, p->by - 1, 0, hi,
                                    cx0, cy0, cx1, cy1);

            /* Hydrogen-bond ticks centered inside the base-pair gap (2 for A=T, 3 for G=C) */
            if (p->hbonds > 0 && p->z_sort > -55 && ag_abs(p->bx - p->ax) >= 6) {
                int hx = p->bx + (p->bx >= p->ax ? 3 : -3);
                int hy = p->by;
                unsigned hcol = ag_blend(0x94a3b8u, 0xffffffu, ag_clamp(p->shade, 140, 255));
                if (p->hbonds == 2) {
                    if (hx - 1 >= cx0 && hx + 1 < cx1 && hy - 2 >= cy0 && hy + 2 < cy1) {
                        ag_rect(hx - 1, hy - 2, 3, 1, hcol);
                        ag_rect(hx - 1, hy + 2, 3, 1, hcol);
                    }
                } else {
                    if (hx - 1 >= cx0 && hx + 1 < cx1 && hy - 3 >= cy0 && hy + 3 < cy1) {
                        ag_rect(hx - 1, hy - 3, 3, 1, hcol);
                        ag_rect(hx - 1, hy,     3, 1, hcol);
                        ag_rect(hx - 1, hy + 3, 3, 1, hcol);
                    }
                }
            }

            /* Front-facing base letter badges when rung is wide enough */
            if (helix_bases && p->base_ch && p->z_sort > -15) {
                int span = ag_abs(p->bx - p->ax);
                if (span >= 14) {
                    int lx = (p->ax + p->bx) / 2 - 2;
                    int ly = (p->ay + p->by) / 2 - 3;
                    if (lx > cx0 + 1 && lx + 5 < cx1 - 1 && ly > cy0 + 1 && ly + 7 < cy1 - 1) {
                        ag_char(lx + 1, ly + 1, p->base_ch, 0x050810u, 1);
                        ag_char(lx, ly, p->base_ch, 0xffffffu, 1);
                    }
                }
            }
        } else {
            draw_shaded_sphere(p->ax, p->ay, (int)p->radius, p->color, p->shade,
                               cx0, cy0, cx1, cy1);
            if (p->highlight && p->radius >= 4) {
                draw_clipped_ring(p->ax, p->ay, (int)p->radius + 2, 0xfacc15u,
                                  cx0, cy0, cx1, cy1);
            }
        }
    }

    /* Antiparallel polarity tags near top (5'/3') and bottom (3'/5') of helix */
    if (len >= 2) {
        int ty1 = ag_clamp(sy1[0] - 11, cy0 + 2, cy1 - 10);
        int tx1 = ag_clamp(sx1[0] - 6, cx0 + 2, cx1 - 14);
        ag_text(tx1, ty1, "5'", COL_STRAND_1);

        int ty2 = ag_clamp(sy2[0] - 11, cy0 + 2, cy1 - 10);
        int tx2 = ag_clamp(sx2[0] - 6, cx0 + 2, cx1 - 14);
        if (ag_abs(tx2 - tx1) < 16 && ag_abs(ty2 - ty1) < 10)
            tx2 = ag_clamp(tx1 + 16, cx0 + 2, cx1 - 14);
        ag_text(tx2, ty2, "3'", COL_STRAND_2);

        int last = len - 1;
        int by1 = ag_clamp(sy1[last] + 5, cy0 + 2, cy1 - 9);
        int bx1 = ag_clamp(sx1[last] - 6, cx0 + 2, cx1 - 14);
        ag_text(bx1, by1, "3'", COL_STRAND_1);

        int by2 = ag_clamp(sy2[last] + 5, cy0 + 2, cy1 - 9);
        int bx2 = ag_clamp(sx2[last] - 6, cx0 + 2, cx1 - 14);
        if (ag_abs(bx2 - bx1) < 16 && ag_abs(by2 - by1) < 10)
            bx2 = ag_clamp(bx1 + 16, cx0 + 2, cx1 - 14);
        ag_text(bx2, by2, "5'", COL_STRAND_2);
    }

    /* Top Viewport Overlay: Base Color Key + Angle/Twist Readout */
    ag_rect_a(vx0 + 1, vy0 + 1, HVIEW_W - 2, 13, 0x090e18u, 210);
    ag_fill_circle(vx0 + 8,  vy0 + 7, 3, COL_BASE_A); ag_text(vx0 + 13, vy0 + 4, "A", AG_TEXT);
    ag_fill_circle(vx0 + 26, vy0 + 7, 3, COL_BASE_T); ag_text(vx0 + 31, vy0 + 4, "T", AG_TEXT);
    ag_fill_circle(vx0 + 44, vy0 + 7, 3, COL_BASE_G); ag_text(vx0 + 49, vy0 + 4, "G", AG_TEXT);
    ag_fill_circle(vx0 + 62, vy0 + 7, 3, COL_BASE_C); ag_text(vx0 + 67, vy0 + 4, "C", AG_TEXT);

    char hinfo[32];
    hinfo[0] = 0;
    str_cat(hinfo, (int)sizeof(hinfo), "Y:");
    str_cat_int(hinfo, (int)sizeof(hinfo), (long)((helix_yaw % 360 + 360) % 360));
    str_cat(hinfo, (int)sizeof(hinfo), " T:");
    str_cat_int(hinfo, (int)sizeof(hinfo), (long)helix_twist);
    str_cat(hinfo, (int)sizeof(hinfo), " Z:");
    str_cat_int(hinfo, (int)sizeof(hinfo), (long)((helix_zoom * 100) / 340));
    int hw = ag_slen(hinfo) * 6;
    ag_text(vx1 - hw - 5, vy0 + 4, hinfo, AG_MUTED);

    /* Bottom Viewport Caption */
    ag_rect_a(vx0 + 1, vy1 - 12, HVIEW_W - 2, 11, 0x090e18u, 200);
    ag_text(vx0 + 6, vy1 - 10, "A=T(2H) G=C(3H) | Click L/R rot", AG_MUTED);
}

static int draw_left_helix_panel(int clicked, int mx, int my) {
    int changed = 0;
    ag_panel(LEFT_X, LEFT_Y, LEFT_W, LEFT_H, AG_PANEL, AG_BORDER);

    ag_text(LEFT_X + 8, LEFT_Y + 6, "3D DOUBLE HELIX", 0xffffffu);

    /* Live spin indicator badge */
    ag_panel(LEFT_X + LEFT_W - 44, LEFT_Y + 4, 38, 12,
             helix_spin ? ag_blend(AG_WELL, AG_OK, 70) : AG_WELL,
             helix_spin ? AG_OK : AG_BORDER);
    ag_text(LEFT_X + LEFT_W - 39, LEFT_Y + 7, helix_spin ? "SPIN" : "HOLD",
            helix_spin ? AG_OK : AG_MUTED);

    render_3d_helix();

    /* Clicking inside 3D viewport nudges manual rotation / tilt */
    if (clicked && ag_hit(mx, my, HVIEW_X, HVIEW_Y, HVIEW_W, HVIEW_H)) {
        int dx = mx - (HVIEW_X + HVIEW_W / 2);
        int dy = my - (HVIEW_Y + HVIEW_H / 2);
        helix_spin = 0;
        helix_yaw = (helix_yaw + (dx >= 0 ? 18 : -18)) % 360;
        helix_tilt = ag_clamp(helix_tilt + dy / 24, -40, 40);
        set_status("Manual 3D helix rotation (Space to resume auto-spin)");
        changed = 1;
    }

    /* Controls Row 1 (y = 298, h = 17) */
    int r1 = 298;
    if (ag_button(10,  r1, 22, 17, "<",    0, AG_ACCENT, clicked, mx, my)) {
        helix_spin = 0; helix_yaw -= 15; changed = 1;
    }
    if (ag_button(34,  r1, 44, 17, helix_spin ? "Spin" : "Play", helix_spin, AG_OK, clicked, mx, my)) {
        helix_spin = !helix_spin;
        set_status(helix_spin ? "3D Double-Helix auto-spin ON" : "3D Double-Helix paused");
        changed = 1;
    }
    if (ag_button(80,  r1, 22, 17, ">",    0, AG_ACCENT, clicked, mx, my)) {
        helix_spin = 0; helix_yaw += 15; changed = 1;
    }
    if (ag_button(106, r1, 28, 17, "Tw-",  0, AG_ACCENT2, clicked, mx, my)) {
        helix_twist = ag_clamp(helix_twist - 4, 16, 60); changed = 1;
    }
    if (ag_button(136, r1, 28, 17, "Tw+",  0, AG_ACCENT2, clicked, mx, my)) {
        helix_twist = ag_clamp(helix_twist + 4, 16, 60); changed = 1;
    }
    if (ag_button(168, r1, 26, 17, "Z-",   0, AG_BORDER2, clicked, mx, my)) {
        helix_zoom = ag_clamp(helix_zoom - 28, 180, 520); changed = 1;
    }
    if (ag_button(196, r1, 28, 17, "Z+",   0, AG_BORDER2, clicked, mx, my)) {
        helix_zoom = ag_clamp(helix_zoom + 28, 180, 520); changed = 1;
    }

    /* Controls Row 2 (y = 318, h = 17) */
    int r2 = 318;
    if (ag_button(10,  r2, 40, 17, "Tlt-", 0, AG_ACCENT, clicked, mx, my)) {
        helix_tilt = ag_clamp(helix_tilt - 8, -40, 40); changed = 1;
    }
    if (ag_button(52,  r2, 40, 17, "Tlt+", 0, AG_ACCENT, clicked, mx, my)) {
        helix_tilt = ag_clamp(helix_tilt + 8, -40, 40); changed = 1;
    }
    if (ag_button(96,  r2, 46, 17, "Bases", helix_bases, AG_OK, clicked, mx, my)) {
        helix_bases = !helix_bases; changed = 1;
    }
    if (ag_button(145, r2, 38, 17, helix_groove ? "B-DNA" : "Sym", helix_groove, AG_ACCENT2, clicked, mx, my)) {
        helix_groove = !helix_groove; changed = 1;
    }
    if (ag_button(186, r2, 38, 17, "Rst", 0, AG_WARN, clicked, mx, my)) {
        helix_yaw = 24; helix_tilt = 10; helix_twist = 36;
        helix_zoom = 340; helix_spin = 1; helix_groove = 1;
        set_status("Reset 3D Helix view to canonical B-DNA (36 deg/bp)");
        changed = 1;
    }

    return changed;
}

/* =========================================================================
 * Shared Preset Bar (Top of Right Panel on Both Tabs)
 * ========================================================================= */

static int draw_preset_row(int y, int clicked, int mx, int my) {
    static const int bx[PRESET_COUNT] = {242, 317, 392, 471, 546};
    static const int bw[PRESET_COUNT] = { 72,  72,  76,  72,  84};
    int changed = 0;
    for (int i = 0; i < PRESET_COUNT; ++i) {
        unsigned ac = (i == PRESET_COUNT - 1) ? AG_ACCENT2 : AG_ACCENT;
        if (ag_button(bx[i], y, bw[i], 19, presets[i].btn_label,
                      cur_preset == i, ac, clicked, mx, my)) {
            select_preset(i);
            changed = 1;
        }
    }
    return changed;
}

/* =========================================================================
 * Tab 1: Transcription, 64-Codon Translation, GC% & Melting Temp Tm
 * ========================================================================= */

static int draw_genetics_tab(int clicked, int mx, int my) {
    int changed = 0;
    SeqStats st;
    compute_seq_stats(seq_a, &st);

    /* 1. Preset Selector & Custom Sequence Editor (y = 26..79, h = 54) */
    ag_panel(RIGHT_X, 26, RIGHT_W, 54, AG_PANEL, AG_BORDER);
    changed |= draw_preset_row(31, clicked, mx, my);

    int ey = 55;
    ag_text(242, ey + 6, "EDIT:", AG_MUTED);
    if (ag_button(276, ey, 30, 19, "+A", 1, COL_BASE_A, clicked, mx, my)) { edit_append_base('A'); changed = 1; }
    if (ag_button(309, ey, 30, 19, "+T", 1, COL_BASE_T, clicked, mx, my)) { edit_append_base('T'); changed = 1; }
    if (ag_button(342, ey, 30, 19, "+G", 1, COL_BASE_G, clicked, mx, my)) { edit_append_base('G'); changed = 1; }
    if (ag_button(375, ey, 30, 19, "+C", 1, COL_BASE_C, clicked, mx, my)) { edit_append_base('C'); changed = 1; }
    if (ag_button(411, ey, 34, 19, "Del", 0, AG_WARN,   clicked, mx, my)) { edit_delete_base(); changed = 1; }
    if (ag_button(448, ey, 34, 19, "Clr", 0, AG_DANGER, clicked, mx, my)) { edit_clear_seq(); changed = 1; }
    if (ag_button(485, ey, 48, 19, "RevCmp", 0, AG_ACCENT2, clicked, mx, my)) { edit_reverse_complement(); changed = 1; }
    if (ag_button(536, ey, 48, 19, "Align>", 0, AG_ACCENT,  clicked, mx, my)) {
        cur_tab = TAB_ALIGNMENT;
        set_status("Switched to Tab 2: Needleman-Wunsch Sequence Alignment Lab");
        changed = 1;
    }

    char lbuf[16];
    lbuf[0] = 0;
    str_cat_int(lbuf, (int)sizeof(lbuf), (long)st.len);
    str_cat(lbuf, (int)sizeof(lbuf), "/42");
    ag_text(590, ey + 6, lbuf, AG_MUTED);

    /* 2. Live Strands Panel: 5'->3' DNA, 3'->5' Complement, 5'->3' mRNA (y = 84..165, h = 82) */
    ag_panel(RIGHT_X, 84, RIGHT_W, 82, AG_PANEL, AG_BORDER);
    ag_text(244, 90, "TRANSCRIPTION: 5'DNA / 3'COMP / mRNA", 0xffffffu);
    int btw = ag_slen(presets[cur_preset].bio_tag) * 6;
    ag_text(RIGHT_X + RIGHT_W - btw - 8, 90, presets[cur_preset].bio_tag, AG_ACCENT);

    ag_panel(242, 102, 388, 58, AG_WELL, AG_BORDER);
    ag_text(247, 109, "5'DNA", COL_STRAND_1);
    ag_text(247, 126, "3'CMP", COL_STRAND_2);
    ag_text(247, 143, "mRNA ", COL_BASE_U);

    char comp[MAX_SEQ + 1], mrna[MAX_SEQ + 1];
    dna_complement_str(seq_a, comp, (int)sizeof(comp));
    dna_to_mrna_str(seq_a, mrna, (int)sizeof(mrna));

    int base_x0 = 285;
    int sel_b0 = reading_frame + sel_codon * 3;
    int sel_b1 = sel_b0 + 2;

    if (st.len == 0) {
        ag_text(290, 126, "(empty sequence - click +A/+T/+G/+C or choose preset)", AG_MUTED);
    } else {
        for (int i = 0; i < st.len; ++i) {
            int trip_rel = i - reading_frame;
            int extra_gap = (trip_rel >= 0) ? ((trip_rel / 3) * 2) : 0;
            int bx = base_x0 + i * 7 + extra_gap;
            if (bx > 622) break;

            /* Highlight selected codon column across all 3 tracks */
            if (i >= sel_b0 && i <= sel_b1) {
                ag_rect_a(bx - 1, 104, 7, 54, 0xfacc15u, 38);
            }
            /* Subtle triplet boundary divider */
            if ((trip_rel > 0 && (trip_rel % 3) == 0) || (trip_rel == 0 && reading_frame > 0)) {
                ag_rect_a(bx - 2, 106, 1, 50, AG_BORDER2, 120);
            }

            ag_char(bx, 109, seq_a[i], base_color(seq_a[i]), 1);
            ag_char(bx, 126, comp[i],  base_color(comp[i]),  1);
            ag_char(bx, 143, mrna[i],  base_color(mrna[i]),  1);

            /* Click on any base column selects its codon */
            if (clicked && ag_hit(mx, my, bx - 1, 103, 7, 56) && trip_rel >= 0) {
                sel_codon = trip_rel / 3;
                clamp_sel_codon();
                changed = 1;
            }
        }
    }

    /* 3. 64-Codon Translation & Amino Acid Chain Badges (y = 170..267, h = 98) */
    ag_panel(RIGHT_X, 170, RIGHT_W, 98, AG_PANEL, AG_BORDER);
    ag_text(244, 176, "TRANSLATION (64-CODON TABLE)", 0xffffffu);

    /* Reading frame toggle buttons (+1 / +2 / +3) */
    ag_text(496, 176, "Frame:", AG_MUTED);
    for (int f = 0; f < 3; ++f) {
        char fl[4] = {'+', (char)('1' + f), 0, 0};
        if (ag_button(536 + f * 31, 173, 28, 13, fl, reading_frame == f, AG_ACCENT, clicked, mx, my)) {
            reading_frame = f;
            clamp_sel_codon();
            changed = 1;
        }
    }

    int ncod = (st.len > reading_frame) ? ((st.len - reading_frame) / 3) : 0;
    if (ncod > 14) ncod = 14;
    clamp_sel_codon();

    if (ncod == 0) {
        ag_text(250, 206, "Add at least 3 bases to translate codons -> amino acids", AG_MUTED);
    } else {
        for (int c = 0; c < ncod; ++c) {
            int bi = reading_frame + c * 3;
            const CodonEntry *ce = translate_codon(seq_a[bi], seq_a[bi + 1], seq_a[bi + 2]);
            if (!ce) continue;

            int row = c / 7;
            int col = c % 7;
            int px = 244 + col * 55;
            int py = 190 + row * 28;
            int active = (c == sel_codon);
            unsigned ac = aa_class_color(ce->cls);
            unsigned bg = active ? ag_blend(AG_PANEL2, ac, 110) : ag_blend(AG_WELL, ac, 42);
            unsigned bd = active ? 0xfacc15u : ac;

            ag_panel(px, py, 52, 25, bg, bd);
            ag_rect(px + 1, py + 1, 50, 2, ac);

            char rna_trip[4] = {mrna[bi], mrna[bi + 1], mrna[bi + 2], 0};
            ag_text(px + 4, py + 5, rna_trip, active ? 0xffffffu : AG_MUTED);

            /* 1-letter symbol on top-right */
            ag_char(px + 42, py + 5, ce->aa1, ac, 1);

            /* 3-letter amino acid badge on bottom row */
            ag_text(px + 4, py + 15, ce->aa3, 0xffffffu);

            if (clicked && ag_hit(mx, my, px, py, 52, 25)) {
                sel_codon = c;
                changed = 1;
            }
        }
    }

    /* Codon Inspector Footer Strip (y = 249..263) */
    ag_panel(242, 248, 388, 16, AG_WELL, AG_BORDER);
    if (ncod > 0 && sel_codon < ncod) {
        int bi = reading_frame + sel_codon * 3;
        const CodonEntry *ce = translate_codon(seq_a[bi], seq_a[bi + 1], seq_a[bi + 2]);
        if (ce) {
            char insp[96];
            insp[0] = 0;
            str_cat(insp, (int)sizeof(insp), "Codon #");
            str_cat_int(insp, (int)sizeof(insp), (long)(sel_codon + 1));
            str_cat(insp, (int)sizeof(insp), ": ");
            str_cat_ch(insp, (int)sizeof(insp), seq_a[bi]);
            str_cat_ch(insp, (int)sizeof(insp), seq_a[bi + 1]);
            str_cat_ch(insp, (int)sizeof(insp), seq_a[bi + 2]);
            str_cat(insp, (int)sizeof(insp), " -> ");
            str_cat_ch(insp, (int)sizeof(insp), mrna[bi]);
            str_cat_ch(insp, (int)sizeof(insp), mrna[bi + 1]);
            str_cat_ch(insp, (int)sizeof(insp), mrna[bi + 2]);
            str_cat(insp, (int)sizeof(insp), " -> ");
            str_cat(insp, (int)sizeof(insp), ce->aa3);
            str_cat(insp, (int)sizeof(insp), " (");
            str_cat(insp, (int)sizeof(insp), ce->full_name);
            str_cat(insp, (int)sizeof(insp), ", ");
            str_cat(insp, (int)sizeof(insp), aa_class_label(ce->cls));
            str_cat(insp, (int)sizeof(insp), ")");
            ag_text_clip(247, 252, 378, insp, aa_class_color(ce->cls));
        }
    } else {
        ag_text(247, 252, "Click any codon badge to highlight its triplet on the 3D helix", AG_MUTED);
    }

    /* 4. GC-Content %, Base Composition & Molecular Melting Temp Tm (y = 272..339, h = 68) */
    ag_panel(RIGHT_X, 272, RIGHT_W, 68, AG_PANEL, AG_BORDER);

    /* Left sub-card: GC% Bar + ATGC Breakdown */
    ag_text(244, 278, "GC-CONTENT & BASE RATIO", 0xffffffu);

    ag_panel(244, 290, 152, 13, AG_WELL, AG_BORDER);
    int gcw = (st.gc_x10 * 148) / 1000;
    if (gcw > 0) ag_grad_h(246, 292, gcw, 9, COL_BASE_A, COL_BASE_G);

    char gcs[16];
    gcs[0] = 0;
    str_cat_fixed1(gcs, (int)sizeof(gcs), st.gc_x10);
    str_cat(gcs, (int)sizeof(gcs), "%");
    ag_text(401, 293, gcs, AG_ACCENT);

    /* Proportional stacked A/T/G/C composition bar */
    ag_panel(244, 307, 194, 9, AG_WELL, AG_BORDER);
    if (st.len > 0) {
        int bar_w = 190;
        int wa = (st.cnt_a * bar_w) / st.len;
        int wt = (st.cnt_t * bar_w) / st.len;
        int wg = (st.cnt_g * bar_w) / st.len;
        int wc = bar_w - wa - wt - wg;
        int bx = 246;
        if (wa > 0) { ag_rect(bx, 309, wa, 5, COL_BASE_A); bx += wa; }
        if (wt > 0) { ag_rect(bx, 309, wt, 5, COL_BASE_T); bx += wt; }
        if (wg > 0) { ag_rect(bx, 309, wg, 5, COL_BASE_G); bx += wg; }
        if (wc > 0) { ag_rect(bx, 309, wc, 5, COL_BASE_C); }
    }

    /* Base counts line */
    char cb[16];
    ag_text(244, 323, "A:", COL_BASE_A); cb[0]=0; str_cat_int(cb, 16, st.cnt_a); ag_text(256, 323, cb, AG_TEXT);
    ag_text(292, 323, "T:", COL_BASE_T); cb[0]=0; str_cat_int(cb, 16, st.cnt_t); ag_text(304, 323, cb, AG_TEXT);
    ag_text(340, 323, "G:", COL_BASE_G); cb[0]=0; str_cat_int(cb, 16, st.cnt_g); ag_text(352, 323, cb, AG_TEXT);
    ag_text(388, 323, "C:", COL_BASE_C); cb[0]=0; str_cat_int(cb, 16, st.cnt_c); ag_text(400, 323, cb, AG_TEXT);

    /* Divider */
    ag_rect(448, 278, 1, 56, AG_BORDER);

    /* Right sub-card: Melting Temp Tm & Molecular Mass */
    ag_text(456, 278, "MELTING TEMP & MASS", 0xffffffu);

    ag_text(456, 293, "Tm:", AG_MUTED);
    char tms[28];
    tms[0] = 0;
    str_cat_fixed1(tms, (int)sizeof(tms), st.tm_x10);
    str_cat(tms, (int)sizeof(tms), " C");
    ag_text(478, 293, tms, AG_WARN);
    ag_text(534, 293, st.tm_marmur ? "(Marmur)" : "(Wallace)", AG_MUTED);

    ag_text(456, 308, "ssMW:", AG_MUTED);
    char mws[28];
    mws[0] = 0;
    str_cat_fixed1(mws, (int)sizeof(mws), (st.mw_da + 50) / 100);
    str_cat(mws, (int)sizeof(mws), " kDa (");
    str_cat_int(mws, (int)sizeof(mws), (long)st.len);
    str_cat(mws, (int)sizeof(mws), "nt)");
    ag_text(490, 308, mws, AG_TEXT);

    ag_text(456, 323, "H-Bnd:", AG_MUTED);
    int hb_total = (st.cnt_a + st.cnt_t) * 2 + (st.cnt_g + st.cnt_c) * 3;
    char hbs[24];
    hbs[0] = 0;
    str_cat_int(hbs, (int)sizeof(hbs), (long)hb_total);
    str_cat(hbs, (int)sizeof(hbs), " bonds");
    ag_text(496, 323, hbs, COL_STRAND_1);

    return changed;
}

/* =========================================================================
 * Tab 2: Sequence Alignment (Needleman-Wunsch Dynamic Programming)
 * ========================================================================= */

static unsigned dp_heat_color(int val, int vmin, int vmax) {
    int span = ag_max(vmax - vmin, 1);
    int t = ag_clamp(((val - vmin) * 255) / span, 0, 255);
    if (t < 128) {
        return ag_blend(0x0b1224u, 0x1d4ed8u, t * 2);
    }
    return ag_blend(0x1d4ed8u, 0x10b981u, (t - 128) * 2);
}

static int draw_alignment_tab(int clicked, int mx, int my) {
    int changed = 0;

    /* 1. Preset Selector & Seq B Mutation / Scoring Bar (y = 26..79, h = 54) */
    ag_panel(RIGHT_X, 26, RIGHT_W, 54, AG_PANEL, AG_BORDER);
    changed |= draw_preset_row(31, clicked, mx, my);

    int my_r = 55;
    ag_text(242, my_r + 6, "MUT B:", AG_MUTED);
    if (ag_button(280, my_r, 36, 19, "+SNP", 0, AG_WARN,   clicked, mx, my)) { mutate_b_snp(); changed = 1; }
    if (ag_button(319, my_r, 36, 19, "+Ins", 0, AG_ACCENT, clicked, mx, my)) { mutate_b_ins(); changed = 1; }
    if (ag_button(358, my_r, 36, 19, "+Del", 0, AG_DANGER, clicked, mx, my)) { mutate_b_del(); changed = 1; }
    if (ag_button(397, my_r, 38, 19, "RstB", 0, AG_ACCENT2, clicked, mx, my)) {
        ag_scpy(seq_b, presets[cur_preset].seq_b, (int)sizeof(seq_b));
        if (cur_preset == PRESET_COUNT - 1) ag_scpy(custom_seq_b, seq_b, (int)sizeof(custom_seq_b));
        recompute_alignment();
        set_status("Restored canonical mutated homolog Sequence B");
        changed = 1;
    }
    if (ag_button(438, my_r, 42, 19, "=SeqA", 0, AG_OK, clicked, mx, my)) {
        ag_scpy(seq_b, seq_a, (int)sizeof(seq_b));
        if (cur_preset == PRESET_COUNT - 1) ag_scpy(custom_seq_b, seq_b, (int)sizeof(custom_seq_b));
        recompute_alignment();
        set_status("Copied Seq A -> Seq B (exact 100% identity baseline)");
        changed = 1;
    }
    if (ag_button(484, my_r, 146, 19, align_schemes[cur_scheme].label, 1, AG_ACCENT, clicked, mx, my)) {
        cur_scheme = (cur_scheme + 1) % 3;
        recompute_alignment();
        char msg[80];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Needleman-Wunsch scoring scheme: ");
        str_cat(msg, (int)sizeof(msg), align_schemes[cur_scheme].label);
        set_status(msg);
        changed = 1;
    }

    /* 2. Optimal Global Alignment Display & KPI Cards (y = 84..189, h = 106) */
    ag_panel(RIGHT_X, 84, RIGHT_W, 106, AG_PANEL, AG_BORDER);
    ag_text(244, 90, "NEEDLEMAN-WUNSCH OPTIMAL GLOBAL ALIGNMENT", 0xffffffu);

    /* 4 KPI Mini-Cards (y = 102..126) */
    ag_panel(242, 102, 86, 24, AG_WELL, AG_BORDER);
    ag_text(247, 105, "SCORE", AG_MUTED);
    char sbuf[24];
    sbuf[0] = 0; str_cat_signed(sbuf, (int)sizeof(sbuf), nw_score);
    ag_text(247, 115, sbuf, AG_ACCENT);

    ag_panel(332, 102, 92, 24, AG_WELL, AG_BORDER);
    ag_text(337, 105, "IDENTITY", AG_MUTED);
    sbuf[0] = 0; str_cat_fixed1(sbuf, (int)sizeof(sbuf), nw_id_x10); str_cat(sbuf, (int)sizeof(sbuf), "%");
    ag_text(337, 115, sbuf, AG_OK);

    ag_panel(428, 102, 108, 24, AG_WELL, AG_BORDER);
    ag_text(433, 105, "MATCH | / SUB :", AG_MUTED);
    sbuf[0] = 0;
    str_cat_int(sbuf, (int)sizeof(sbuf), (long)nw_matches);
    str_cat(sbuf, (int)sizeof(sbuf), " |");
    ag_text(433, 115, sbuf, AG_OK);
    sbuf[0] = 0;
    str_cat_int(sbuf, (int)sizeof(sbuf), (long)nw_subs);
    str_cat(sbuf, (int)sizeof(sbuf), " :");
    ag_text(485, 115, sbuf, AG_WARN);

    ag_panel(540, 102, 90, 24, AG_WELL, AG_BORDER);
    ag_text(545, 105, "INDELS -", AG_MUTED);
    sbuf[0] = 0;
    str_cat_int(sbuf, (int)sizeof(sbuf), (long)nw_indels);
    str_cat(sbuf, (int)sizeof(sbuf), " gaps");
    ag_text(545, 115, sbuf, COL_BASE_C);

    /* Aligned Sequence Tracks (y = 131..183) */
    ag_panel(242, 131, 388, 53, AG_WELL, AG_BORDER);
    ag_text(247, 138, "SeqA", COL_STRAND_1);
    ag_text(247, 154, "Aln ", AG_MUTED);
    ag_text(247, 170, "SeqB", COL_STRAND_2);

    int max_cols = 57;
    int show_cols = ag_min(nw_aln_len, max_cols);
    int ax0 = 278;
    for (int i = 0; i < show_cols; ++i) {
        int cx = ax0 + i * 6;
        char ca = nw_aln_a[i];
        char cm = nw_aln_m[i];
        char cb = nw_aln_b[i];

        unsigned col_m = AG_OK;
        if (cm == ':') {
            col_m = AG_WARN;
            ag_rect_a(cx - 1, 134, 6, 47, AG_WARN, 34);
        } else if (cm == '-') {
            col_m = COL_BASE_C;
            ag_rect_a(cx - 1, 134, 6, 47, COL_BASE_C, 42);
        }

        unsigned col_a = (ca == '-') ? COL_BASE_C : (cm == '|' ? AG_TEXT : AG_WARN);
        unsigned col_b = (cb == '-') ? COL_BASE_C : (cm == '|' ? AG_TEXT : AG_WARN);

        ag_char(cx, 138, ca, col_a, 1);
        ag_char(cx, 154, cm, col_m, 1);
        ag_char(cx, 170, cb, col_b, 1);
    }
    if (nw_aln_len == 0) {
        ag_text(286, 154, "(empty alignment)", AG_MUTED);
    }

    /* 3. DP Score Matrix Heatmap + Traceback Path & Mutation Report (y = 194..339, h = 146) */
    ag_panel(RIGHT_X, 194, RIGHT_W, 146, AG_PANEL, AG_BORDER);

    /* Left: DP Matrix Heatmap (x = 242..452) */
    ag_text(244, 200, "DP MATRIX & OPTIMAL TRACEBACK", 0xffffffu);
    int mx0 = 244, my0 = 213, mw = 208, mh = 114;
    ag_panel(mx0, my0, mw, mh, AG_WELL, AG_BORDER);

    int na = ag_min(ag_slen(seq_a), MAX_SEQ);
    int nb = ag_min(ag_slen(seq_b), MAX_SEQ);
    int rows = na + 1;
    int cols = nb + 1;
    int inner_w = mw - 4;
    int inner_h = mh - 4;

    if (rows > 0 && cols > 0) {
        for (int i = 0; i < rows; ++i) {
            int y0 = my0 + 2 + (i * inner_h) / rows;
            int y1 = my0 + 2 + ((i + 1) * inner_h) / rows;
            if (y1 <= y0) y1 = y0 + 1;
            for (int j = 0; j < cols; ++j) {
                int x0 = mx0 + 2 + (j * inner_w) / cols;
                int x1 = mx0 + 2 + ((j + 1) * inner_w) / cols;
                if (x1 <= x0) x1 = x0 + 1;

                unsigned col = dp_heat_color(nw_dp[i][j], nw_min_cell, nw_max_cell);
                if (nw_on_path[i][j]) {
                    col = (i == na && j == nb) ? 0xfacc15u : 0xffffffu;
                }
                ag_rect(x0, y0, x1 - x0, y1 - y0, col);
            }
        }
    }
    ag_text(244, 329, "Rows:SeqA  Cols:SeqB  White:Path", AG_MUTED);

    /* Right: Mutation Summary & Legend (x = 460..630) */
    ag_rect(456, 200, 1, 134, AG_BORDER);
    ag_text(464, 200, "ALIGNMENT DIAGNOSTICS", 0xffffffu);

    int rx = 464, vx = 542;
    ag_text(rx, 215, "Seq A Len:", AG_MUTED);
    sbuf[0]=0; str_cat_int(sbuf, 24, (long)na); str_cat(sbuf, 24, " bp");
    ag_text(vx, 215, sbuf, COL_STRAND_1);

    ag_text(rx, 228, "Seq B Len:", AG_MUTED);
    sbuf[0]=0; str_cat_int(sbuf, 24, (long)nb); str_cat(sbuf, 24, " bp");
    ag_text(vx, 228, sbuf, COL_STRAND_2);

    ag_text(rx, 241, "Aln Cols:", AG_MUTED);
    sbuf[0]=0; str_cat_int(sbuf, 24, (long)nw_aln_len);
    ag_text(vx, 241, sbuf, AG_TEXT);

    ag_text(rx, 254, "Exact | :", AG_MUTED);
    sbuf[0]=0; str_cat_int(sbuf, 24, (long)nw_matches);
    str_cat(sbuf, 24, " ("); str_cat_fixed1(sbuf, 24, nw_id_x10); str_cat(sbuf, 24, "%)");
    ag_text(vx, 254, sbuf, AG_OK);

    ag_text(rx, 267, "Subst : :", AG_MUTED);
    sbuf[0]=0; str_cat_int(sbuf, 24, (long)nw_subs);
    ag_text(vx, 267, sbuf, AG_WARN);

    ag_text(rx, 280, "Indel - :", AG_MUTED);
    sbuf[0]=0; str_cat_int(sbuf, 24, (long)nw_indels);
    ag_text(vx, 280, sbuf, COL_BASE_C);

    /* Legend & biological mutation annotation card */
    ag_panel(462, 294, 168, 40, AG_WELL, AG_BORDER);
    ag_text_clip(467, 299, 158, presets[cur_preset].mut_note, AG_ACCENT);
    ag_text(467, 311, "| Match", AG_OK);
    ag_text(518, 311, ": Sub", AG_WARN);
    ag_text(558, 311, "- Indel", COL_BASE_C);
    ag_text_clip(467, 323, 158, "Global DP O(N*M) exact", AG_MUTED);

    return changed;
}

/* =========================================================================
 * File Export: FASTA & Genomics Report (/home/user/dna.txt) + 24-bit BMP
 * ========================================================================= */

static long save_with_fallback(const char *base, const char *ext,
                               const void *data, unsigned len,
                               char *saved_path, int path_cap) {
    char path[96];
    path[0] = 0;
    str_cat(path, (int)sizeof(path), base);
    str_cat(path, (int)sizeof(path), ext);
    long rc = vibe_save_file(path, data, len);
    if (rc >= 0) {
        ag_scpy(saved_path, path, path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        path[0] = 0;
        str_cat(path, (int)sizeof(path), base);
        str_cat_ch(path, (int)sizeof(path), '-');
        str_cat_int(path, (int)sizeof(path), (long)n);
        str_cat(path, (int)sizeof(path), ext);
        rc = vibe_save_file(path, data, len);
        if (rc >= 0) {
            ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static long save_bmp_with_fallback(const char *base, const char *ext,
                                   char *saved_path, int path_cap) {
    char path[96];
    path[0] = 0;
    str_cat(path, (int)sizeof(path), base);
    str_cat(path, (int)sizeof(path), ext);
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc >= 0) {
        ag_scpy(saved_path, path, path_cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    for (int n = 2; n <= 99; ++n) {
        path[0] = 0;
        str_cat(path, (int)sizeof(path), base);
        str_cat_ch(path, (int)sizeof(path), '-');
        str_cat_int(path, (int)sizeof(path), (long)n);
        str_cat(path, (int)sizeof(path), ext);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc >= 0) {
            ag_scpy(saved_path, path, path_cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void export_fasta_report(void) {
    char rep[2048];
    rep[0] = 0;
    int cap = (int)sizeof(rep);

    SeqStats st;
    compute_seq_stats(seq_a, &st);
    char comp[MAX_SEQ + 1], mrna[MAX_SEQ + 1];
    dna_complement_str(seq_a, comp, (int)sizeof(comp));
    dna_to_mrna_str(seq_a, mrna, (int)sizeof(mrna));

    str_cat(rep, cap, ">VibeDNA|");
    str_cat(rep, cap, presets[cur_preset].name);
    str_cat(rep, cap, "|len=");
    str_cat_int(rep, cap, (long)st.len);
    str_cat(rep, cap, "|GC=");
    str_cat_fixed1(rep, cap, st.gc_x10);
    str_cat(rep, cap, "%|Tm=");
    str_cat_fixed1(rep, cap, st.tm_x10);
    str_cat(rep, cap, "C\n");
    str_cat(rep, cap, seq_a);
    str_cat(rep, cap, "\n\n>Complement_3to5\n");
    str_cat(rep, cap, comp);
    str_cat(rep, cap, "\n\n>mRNA_5to3\n");
    str_cat(rep, cap, mrna);
    str_cat(rep, cap, "\n\n>Protein_Translation_Frame+");
    str_cat_int(rep, cap, (long)(reading_frame + 1));
    str_cat(rep, cap, "\n");

    int ncod = (st.len > reading_frame) ? ((st.len - reading_frame) / 3) : 0;
    for (int c = 0; c < ncod; ++c) {
        int bi = reading_frame + c * 3;
        const CodonEntry *ce = translate_codon(seq_a[bi], seq_a[bi + 1], seq_a[bi + 2]);
        if (!ce) continue;
        if (c > 0) str_cat_ch(rep, cap, '-');
        str_cat(rep, cap, ce->aa3);
    }
    str_cat(rep, cap, "\n; 1-Letter: ");
    for (int c = 0; c < ncod; ++c) {
        int bi = reading_frame + c * 3;
        const CodonEntry *ce = translate_codon(seq_a[bi], seq_a[bi + 1], seq_a[bi + 2]);
        if (ce) str_cat_ch(rep, cap, ce->aa1);
    }

    str_cat(rep, cap, "\n\n; Needleman-Wunsch Global Alignment (");
    str_cat(rep, cap, align_schemes[cur_scheme].label);
    str_cat(rep, cap, ")\n; Score=");
    str_cat_signed(rep, cap, nw_score);
    str_cat(rep, cap, " Identity=");
    str_cat_fixed1(rep, cap, nw_id_x10);
    str_cat(rep, cap, "% Matches=");
    str_cat_int(rep, cap, (long)nw_matches);
    str_cat(rep, cap, " Subs=");
    str_cat_int(rep, cap, (long)nw_subs);
    str_cat(rep, cap, " Indels=");
    str_cat_int(rep, cap, (long)nw_indels);
    str_cat(rep, cap, "\nSeqA: ");
    str_cat(rep, cap, nw_aln_a);
    str_cat(rep, cap, "\nAln : ");
    str_cat(rep, cap, nw_aln_m);
    str_cat(rep, cap, "\nSeqB: ");
    str_cat(rep, cap, nw_aln_b);
    str_cat(rep, cap, "\n");

    char saved[96];
    long rc = save_with_fallback("/home/user/dna", ".txt", rep,
                                 (unsigned)ag_slen(rep), saved, (int)sizeof(saved));
    if (rc >= 0) {
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Exported FASTA report -> ");
        str_cat(msg, (int)sizeof(msg), saved);
        set_status(msg);
    } else {
        set_status("FASTA export failed (VibeFS write error)");
    }
}

static void export_view_bmp(void) {
    char saved[96];
    long rc = save_bmp_with_fallback("/home/user/vibedna", ".bmp",
                                     saved, (int)sizeof(saved));
    if (rc >= 0) {
        char msg[96];
        msg[0] = 0;
        str_cat(msg, (int)sizeof(msg), "Exported 24-bit BMP -> ");
        str_cat(msg, (int)sizeof(msg), saved);
        set_status(msg);
    } else {
        set_status("BMP export failed (VibeFS write error)");
    }
}

/* =========================================================================
 * Full Studio Frame Renderer
 * ========================================================================= */

static int render_studio(int clicked, int mx, int my) {
    int changed = 0;

    ag_clear(AG_BG);

    /* Top Chrome Bar (y = 0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x131b2bu, 0x1d2742u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, COL_STRAND_1);
    ag_text(14, 8, "VibeDNA", 0xffffffu);
    ag_text(64, 8, "3D Helix & Genomics Studio", AG_MUTED);

    /* Switchable Genomics Tabs (1..2) */
    if (ag_button(236, 3, 98, 18, "1:Codon Lab", cur_tab == TAB_GENETICS, AG_ACCENT, clicked, mx, my)) {
        cur_tab = TAB_GENETICS;
        set_status("Tab 1: Transcription & 64-Codon Translation Lab");
        changed = 1;
    }
    if (ag_button(338, 3, 94, 18, "2:Align DP", cur_tab == TAB_ALIGNMENT, AG_ACCENT2, clicked, mx, my)) {
        cur_tab = TAB_ALIGNMENT;
        set_status("Tab 2: Needleman-Wunsch Sequence Alignment Lab");
        changed = 1;
    }

    /* Export & Quit Buttons */
    if (ag_button(438, 3, 50, 18, "FASTA", 0, AG_OK, clicked, mx, my)) {
        pending_fasta_export = 1;
        changed = 1;
    }
    if (ag_button(492, 3, 44, 18, "BMP", 0, AG_WARN, clicked, mx, my)) {
        pending_bmp_export = 1;
        changed = 1;
    }

    char bp_badge[16];
    bp_badge[0] = 0;
    str_cat_int(bp_badge, (int)sizeof(bp_badge), (long)ag_slen(seq_a));
    str_cat(bp_badge, (int)sizeof(bp_badge), " bp");
    ag_panel(540, 4, 50, 16, AG_WELL, AG_BORDER);
    ag_text_clip(546, 8, 40, bp_badge, COL_STRAND_1);

    if (ag_button(594, 3, 42, 18, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
        changed = 1;
    }

    /* Left: Real-Time 3D Double Helix */
    changed |= draw_left_helix_panel(clicked, mx, my);

    /* Right: Active Genomics Tab */
    if (cur_tab == TAB_GENETICS) changed |= draw_genetics_tab(clicked, mx, my);
    else changed |= draw_alignment_tab(clicked, mx, my);

    /* Bottom Status Bar (non-overlapping clipped layout) */
    {
        const char *right_hint = "1-2:Tab Spc:Spin a/d:Rot e:TXT s:BMP q:Quit";
        int rw = ag_slen(right_hint) * 6;
        ag_rect(0, AG_H - 18, AG_W, 18, 0x0d121bu);
        ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);
        ag_text_clip(8, AG_H - 12, AG_W - rw - 20, status_msg, AG_MUTED);
        ag_text(AG_W - rw - 8, AG_H - 12, right_hint, AG_TEXT);
    }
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
    case '1':
        cur_tab = TAB_GENETICS;
        set_status("Tab 1: Transcription & 64-Codon Translation Lab");
        return 1;
    case '2':
        cur_tab = TAB_ALIGNMENT;
        set_status("Tab 2: Needleman-Wunsch Sequence Alignment Lab");
        return 1;
    case '\t':
        cur_tab = (cur_tab == TAB_GENETICS) ? TAB_ALIGNMENT : TAB_GENETICS;
        return 1;
    case ' ':
        helix_spin = !helix_spin;
        set_status(helix_spin ? "3D Double-Helix auto-spin ON" : "3D Double-Helix paused");
        return 1;
    case 'a':
        helix_spin = 0;
        helix_yaw -= 12;
        return 1;
    case 'd':
        helix_spin = 0;
        helix_yaw += 12;
        return 1;
    case 'w': case 'W':
        helix_tilt = ag_clamp(helix_tilt - 6, -40, 40);
        return 1;
    case 'x': case 'X':
        helix_tilt = ag_clamp(helix_tilt + 6, -40, 40);
        return 1;
    case '[': case ',':
        helix_twist = ag_clamp(helix_twist - 3, 16, 60);
        return 1;
    case ']': case '.':
        helix_twist = ag_clamp(helix_twist + 3, 16, 60);
        return 1;
    case '+': case '=':
        helix_zoom = ag_clamp(helix_zoom + 24, 180, 520);
        return 1;
    case '-': case '_':
        helix_zoom = ag_clamp(helix_zoom - 24, 180, 520);
        return 1;
    case 'r': case 'R':
        helix_yaw = 24; helix_tilt = 10; helix_twist = 36;
        helix_zoom = 340; helix_spin = 1; helix_groove = 1;
        set_status("Reset 3D Helix view");
        return 1;
    case 'b': case 'B':
        helix_bases = !helix_bases;
        return 1;
    case 'p': case 'P':
        select_preset((cur_preset + 1) % PRESET_COUNT);
        return 1;
    case 'A':
        edit_append_base('A');
        return 1;
    case 'T':
        edit_append_base('T');
        return 1;
    case 'G':
        edit_append_base('G');
        return 1;
    case 'C':
        edit_append_base('C');
        return 1;
    case '\b':
        edit_delete_base();
        return 1;
    case 'e': case 'E':
        export_fasta_report();
        return 1;
    case 's': case 'S':
        render_studio(0, 0, 0);
        export_view_bmp();
        return 1;
    default:
        return 0;
    }
}

/* =========================================================================
 * CLI Modes: --help & --self-test
 * ========================================================================= */

static void print_help(void) {
    vibe_print("VibeDNA - 3D Double-Helix Visualizer, 64-Codon Translator & Alignment Lab\n");
    vibe_print("Usage: vibedna [--help | --self-test]\n");
    vibe_print("  (no args)    Launch interactive 640x360 Bioinformatics Studio\n");
    vibe_print("  --help       Show this usage help\n");
    vibe_print("  --self-test  Verify 64-codon table, complement/GC%, NW alignment & BMP export\n\n");
    vibe_print("Controls:\n");
    vibe_print("  1 / 2 / Tab  Switch Genomics Tabs (Codon Lab <-> Needleman-Wunsch DP)\n");
    vibe_print("  Space        Toggle 3D Double-Helix auto-spin\n");
    vibe_print("  a / d        Manual 3D helix rotation Left / Right\n");
    vibe_print("  w / x        Tilt 3D helix Up / Down\n");
    vibe_print("  [ / ]        Adjust helical twist angle (16..60 deg/bp)\n");
    vibe_print("  + / -        Zoom 3D helix In / Out\n");
    vibe_print("  A/T/G/C      Append DNA base (uppercase) or click +A/+T/+G/+C buttons\n");
    vibe_print("  Backspace    Delete last base in Custom sequence\n");
    vibe_print("  p            Cycle biological presets (Insulin, GFP, HBB, CRISPR, Custom)\n");
    vibe_print("  e            Export FASTA & alignment report (/home/user/dna.txt)\n");
    vibe_print("  s            Export 24-bit BMP screenshot (/home/user/vibedna.bmp)\n");
    vibe_print("  q / Esc      Quit\n");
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

static int verify_alignment_integrity(const char *a, const char *b,
                                      int match_sc, int mis_sc, int gap_pen) {
    char rec_a[MAX_SEQ + 1], rec_b[MAX_SEQ + 1];
    int ia = 0, ib = 0, sc = 0;
    for (int i = 0; i < nw_aln_len; ++i) {
        char ca = nw_aln_a[i], cm = nw_aln_m[i], cb = nw_aln_b[i];
        if (ca != '-') {
            if (ia >= MAX_SEQ) return 0;
            rec_a[ia++] = ca;
        }
        if (cb != '-') {
            if (ib >= MAX_SEQ) return 0;
            rec_b[ib++] = cb;
        }
        if (ca == '-' || cb == '-') {
            if (cm != '-') return 0;
            sc += gap_pen;
        } else if (ca == cb) {
            if (cm != '|') return 0;
            sc += match_sc;
        } else {
            if (cm != ':') return 0;
            sc += mis_sc;
        }
    }
    rec_a[ia] = 0;
    rec_b[ib] = 0;
    if (!ag_streq(rec_a, a) || !ag_streq(rec_b, b)) return 0;
    if (sc != nw_score) return 0;
    return 1;
}

static int run_self_test(void) {
    if (alloc_offscreen_buffers() < 0) {
        vibe_print("vibedna: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Verify complete 64-codon table, ATG->Met, TAA/TAG/TGA->STOP, 20 AAs */
    for (int i = 0; i < 64; ++i) {
        if (!codon_table[i].aa3 || !codon_table[i].aa3[0] ||
            !codon_table[i].full_name || !codon_table[i].full_name[0] ||
            codon_table[i].aa1 == 0) {
            vibe_print("vibedna: FAIL (codon table)\n");
            return 1;
        }
    }
    const CodonEntry *c_met  = translate_codon('A', 'T', 'G');
    const CodonEntry *c_aug  = translate_codon('A', 'U', 'G');
    const CodonEntry *c_taa  = translate_codon('T', 'A', 'A');
    const CodonEntry *c_tag  = translate_codon('T', 'A', 'G');
    const CodonEntry *c_tga  = translate_codon('T', 'G', 'A');
    const CodonEntry *c_uaa  = translate_codon('U', 'A', 'A');
    const CodonEntry *c_uag  = translate_codon('U', 'A', 'G');
    const CodonEntry *c_uga  = translate_codon('U', 'G', 'A');
    const CodonEntry *c_trp  = translate_codon('T', 'G', 'G');
    const CodonEntry *c_phe  = translate_codon('T', 'T', 'T');
    const CodonEntry *c_gly  = translate_codon('G', 'G', 'G');
    const CodonEntry *c_ala  = translate_codon('G', 'C', 'C');
    const CodonEntry *c_glu  = translate_codon('G', 'A', 'G');
    const CodonEntry *c_val  = translate_codon('G', 'T', 'G');
    if (!c_met || !ag_streq(c_met->aa3, "Met") || c_met->aa1 != 'M' ||
        c_aug != c_met ||
        !c_taa || !ag_streq(c_taa->aa3, "STOP") || c_taa->aa1 != '*' ||
        !c_tag || !ag_streq(c_tag->aa3, "STOP") || c_tag->aa1 != '*' ||
        !c_tga || !ag_streq(c_tga->aa3, "STOP") || c_tga->aa1 != '*' ||
        c_uaa != c_taa || c_uag != c_tag || c_uga != c_tga ||
        !c_trp || !ag_streq(c_trp->aa3, "Trp") ||
        !c_phe || !ag_streq(c_phe->aa3, "Phe") ||
        !c_gly || !ag_streq(c_gly->aa3, "Gly") ||
        !c_ala || !ag_streq(c_ala->aa3, "Ala") ||
        !c_glu || !ag_streq(c_glu->aa3, "Glu") ||
        !c_val || !ag_streq(c_val->aa3, "Val")) {
        vibe_print("vibedna: FAIL (codon translation)\n");
        return 1;
    }

    /* Count distinct 1-letter symbols: must be exactly 20 amino acids + '*' STOP = 21 */
    unsigned seen_aa = 0u;
    int seen_stop = 0;
    for (int i = 0; i < 64; ++i) {
        char a1 = codon_table[i].aa1;
        if (a1 == '*') ++seen_stop;
        else if (a1 >= 'A' && a1 <= 'Z') seen_aa |= (1u << (unsigned)(a1 - 'A'));
    }
    int aa_count = 0;
    for (int b = 0; b < 26; ++b) if (seen_aa & (1u << (unsigned)b)) ++aa_count;
    if (aa_count != 20 || seen_stop != 3) {
        vibe_print("vibedna: FAIL (aa coverage)\n");
        return 1;
    }

    /* 2. Verify exact complementary strand, mRNA, GC%, and Melting Temp */
    const char *sample = "ATGGCTAG";
    char comp[32], mrna[32];
    dna_complement_str(sample, comp, (int)sizeof(comp));
    dna_to_mrna_str(sample, mrna, (int)sizeof(mrna));
    if (!ag_streq(comp, "TACCGATC") || !ag_streq(mrna, "AUGGCUAG")) {
        vibe_print("vibedna: FAIL (complement/mRNA)\n");
        return 1;
    }
    SeqStats st;
    compute_seq_stats(sample, &st);
    /* ATGGCTAG: A=2, T=2, G=3, C=1 -> GC=4/8 = 50.0% (500), Wallace Tm = 2*4 + 4*4 = 24.0C (240) */
    if (st.len != 8 || st.cnt_a != 2 || st.cnt_t != 2 || st.cnt_g != 3 || st.cnt_c != 1 ||
        st.gc_x10 != 500 || st.tm_x10 != 240) {
        vibe_print("vibedna: FAIL (GC/Tm)\n");
        return 1;
    }

    /* 3. Verify Needleman-Wunsch DP optimal alignment scores & traceback integrity */
    run_needleman_wunsch("ATGGCT", "ATGGCT", 2, -1, -2);
    if (nw_score != 12 || nw_matches != 6 || nw_subs != 0 || nw_indels != 0 ||
        nw_id_x10 != 1000 || !verify_alignment_integrity("ATGGCT", "ATGGCT", 2, -1, -2)) {
        vibe_print("vibedna: FAIL (NW exact)\n");
        return 1;
    }

    run_needleman_wunsch("ATGGCT", "ATCGCT", 2, -1, -2);
    if (nw_score != 9 || nw_matches != 5 || nw_subs != 1 || nw_indels != 0 ||
        !ag_streq(nw_aln_m, "||:|||") || !verify_alignment_integrity("ATGGCT", "ATCGCT", 2, -1, -2)) {
        vibe_print("vibedna: FAIL (NW sub)\n");
        return 1;
    }

    run_needleman_wunsch("ATGGCT", "ATGCT", 2, -1, -2);
    if (nw_score != 8 || nw_matches != 5 || nw_subs != 0 || nw_indels != 1 ||
        !verify_alignment_integrity("ATGGCT", "ATGCT", 2, -1, -2)) {
        vibe_print("vibedna: FAIL (NW indel)\n");
        return 1;
    }

    /* Verify all 5 biological presets align cleanly and render offscreen */
    init_sequences();
    for (int p = 0; p < PRESET_COUNT; ++p) {
        select_preset(p);
        if (!verify_alignment_integrity(seq_a, seq_b,
                                        align_schemes[cur_scheme].match,
                                        align_schemes[cur_scheme].mismatch,
                                        align_schemes[cur_scheme].gap)) {
            vibe_print("vibedna: FAIL (preset align)\n");
            return 1;
        }
    }

    /* 4. Render both tabs offscreen and export /home/user/vibedna-test.bmp */
    select_preset(2); /* Hemoglobin Beta */
    cur_tab = TAB_ALIGNMENT;
    render_studio(0, 0, 0);

    select_preset(1); /* GFP Chromophore */
    cur_tab = TAB_GENETICS;
    helix_yaw = 36;
    render_studio(0, 0, 0);

    const char *test_bmp = "/home/user/vibedna-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc < 0 && rc != -VIBE_EEXIST) {
        vibe_print("vibedna: FAIL (bmp save ");
        vu_print_i64((vu_i64)rc);
        vibe_print(")\n");
        return 1;
    }

    long got = vibe_read_file(test_bmp, ag_io_scratch, 65536u);
    if (got < 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M' ||
        ag_rd32(ag_io_scratch + 18) != 160u || ag_rd32(ag_io_scratch + 22) != 90u ||
        ag_rd16(ag_io_scratch + 28) != 24u) {
        vibe_print("vibedna: FAIL (bmp verify)\n");
        return 1;
    }

    vibe_print("vibedna: OK\n");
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
        vibe_print("vibedna: unknown option: ");
        vibe_print(argv[1]);
        vibe_print("\n");
        print_help();
        return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibedna: failed to open 640x360 canvas\n");
        return 1;
    }

    init_sequences();

    unsigned long last_anim_ms = (unsigned long)vibe_clock_ms();
    int dirty = 1;

    while (!want_quit) {
        /* 1. Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) return 0;
            if (k == 0) break;
            if (handle_key((int)k)) dirty = 1;
            if (want_quit) return 0;
        }

        /* 2. Advance real-time 3D Double-Helix auto-spin (~30 FPS) */
        unsigned long now = (unsigned long)vibe_clock_ms();
        if (now - last_anim_ms >= 33ul) {
            last_anim_ms = now;
            if (helix_spin) {
                helix_yaw = (helix_yaw + 3) % 360;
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

            if (pending_fasta_export) {
                pending_fasta_export = 0;
                export_fasta_report();
                state_changed = 1;
            }
            if (pending_bmp_export) {
                pending_bmp_export = 0;
                render_studio(0, 0, 0);
                export_view_bmp();
                state_changed = 1;
            }
            if (state_changed) {
                render_studio(0, 0, 0);
            }
            if (ag_present() < 0) return 0;
            dirty = 0;
        }

        vibe_sleep(16);
    }

    return 0;
}
