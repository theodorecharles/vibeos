/* VibeZip: Interactive Data Compression Algorithm Laboratory
 * Visually comparing Run-Length Encoding (RLE), LZ77 Sliding Window, and
 * Canonical Huffman Coding live on editable text with bit-exact round-trip
 * verification, Visual Canonical Huffman Binary Tree, LZ77 Match-Arc
 * Visualization, Bitstream Inspector, and Exact Shannon Entropy Lower Bound.
 *
 * Target: VibeOS native x86-64 ELF64, 640x360 software framebuffer.
 * Freestanding C99/GNU11, zero host libc, pure integer arithmetic.
 *
 * Exports:
 *   e / Ctrl+E / Txt button : /home/user/compression.txt
 *   s / Ctrl+S / Bmp button : /home/user/vibezip.bmp
 *
 * CLI:
 *   --help, -h   : Print usage and shortcuts
 *   --self-test  : Verify byte-exact encode+decode round-trips across all 3
 *                  algorithms on all 5 corpora + edge cases, verify Huffman
 *                  beats raw on English prose & RLE beats raw on runs,
 *                  export /home/user/vibezip-test.bmp, print "vibezip: OK"
 */

#include "art_gfx.h"
#include "vibe_util.h"

/* -------------------------------------------------------------------------
 * Palette Extensions (ArtCraft Dark Studio + Neon Compression Accents)
 * ------------------------------------------------------------------------- */
#define VZ_WELL      0x090d15u
#define VZ_WELL2     0x0d1320u
#define VZ_CYAN      0x22d3eeu
#define VZ_CYAN_DIM  0x0e3a4cu
#define VZ_GOLD      0xfbbf24u
#define VZ_GOLD_DIM  0x3f2d08u
#define VZ_VIOLET    0xc084fcu
#define VZ_VIOLET_D  0x2b1b47u
#define VZ_EMERALD   0x34d399u
#define VZ_EMERALD_D 0x0b3626u
#define VZ_ROSE      0xf43f5eu
#define VZ_ROSE_DIM  0x3b121du
#define VZ_SLATE     0x94a3b8u

/* -------------------------------------------------------------------------
 * Capacities, Limits & Enumerations
 * ------------------------------------------------------------------------- */
#define INPUT_MAX       512
#define RLE_ENC_MAX     1024
#define RLE_PKT_MAX     512
#define LZ_WINDOW       512
#define LZ_MIN_MATCH    3
#define LZ_MAX_MATCH    34
#define LZ_ENC_MAX      1024
#define LZ_TOK_MAX      512
#define HUFF_MAX_SYMS   256
#define HUFF_MAX_NODES  512
#define HUFF_ENC_MAX    2048
#define HUFF_TRACE_MAX  96
#define REPORT_CAP      12288

enum {
    PRESET_RUNS   = 0,
    PRESET_CODE   = 1,
    PRESET_PROSE  = 2,
    PRESET_JSON   = 3,
    PRESET_RANDOM = 4,
    PRESET_COUNT  = 5
};

enum {
    VIEW_HUFFMAN  = 0,
    VIEW_LZ77     = 1,
    VIEW_RLE_BITS = 2
};

enum {
    BITS_RLE  = 0,
    BITS_LZ77 = 1,
    BITS_HUFF = 2
};

/* -------------------------------------------------------------------------
 * Core Data Structures
 * ------------------------------------------------------------------------- */
typedef struct {
    vu_u8  is_run;    /* 1 = repeat run, 0 = literal packet */
    vu_u8  byte_val;  /* repeated byte or first literal byte */
    vu_u16 src_pos;   /* input offset */
    vu_u16 src_len;   /* number of input bytes covered */
    vu_u16 enc_pos;   /* encoded byte offset */
    vu_u16 enc_len;   /* encoded bytes emitted */
} RlePacket;

typedef struct {
    vu_u16 src_pos;   /* position in input where token starts */
    vu_u16 dist;      /* 0 for literal, 1..512 for match */
    vu_u8  len;       /* 0 for literal, 3..34 for match */
    vu_u8  next;      /* literal byte or trailing byte after match */
    vu_u8  has_next;  /* 1 if next byte emitted, 0 if match ends at EOF */
    vu_u8  bit_len;   /* 9, 16, or 24 */
    vu_u16 bit_off;   /* bit offset in encoded buffer */
} LzToken;

typedef struct {
    int    sym;       /* byte value 0..255 */
    int    freq;      /* occurrence count */
    int    code_len;  /* canonical bit length 1..24 */
    vu_u32 code;      /* canonical MSB-first bit code */
    int    leaf_node; /* node index inside canonical binary tree */
} HuffSym;

typedef struct {
    int    left;       /* child index for bit 0, or -1 */
    int    right;      /* child index for bit 1, or -1 */
    int    parent;     /* parent index, or -1 for root */
    int    sym;        /* 0..255 if leaf, -1 if internal */
    int    weight;     /* exact subtree frequency sum */
    int    depth;      /* depth from true root */
    int    leaf_count; /* count of leaves inside subtree */
    vu_u32 code;       /* bit prefix from root */
} HuffNode;

typedef struct {
    vu_u16 bit_start;  /* payload bit start relative to payload bit 0 */
    vu_u8  bit_len;    /* bit width of symbol codeword */
    vu_u8  sym;        /* original byte */
} HuffBitSpan;

typedef struct {
    /* Editable live input */
    char   input[INPUT_MAX + 1];
    int    input_len;
    int    cursor;
    int    input_scroll;
    int    editing;
    int    active_preset;   /* 0..4, or -1 if customized */
    int    unique_syms;
    vu_u32 input_crc;

    /* Exact Shannon entropy metrics */
    int    shannon_milli;      /* H * 1000 (milli-bits per byte) */
    int    shannon_bits;       /* rounded theoretical min bits */
    int    shannon_bits_floor; /* floor theoretical min bits */
    int    shannon_bytes_x10;  /* theoretical min bytes * 10 */

    /* RLE codec results */
    vu_u8     rle_enc[RLE_ENC_MAX];
    int       rle_enc_len;
    RlePacket rle_pkts[RLE_PKT_MAX];
    int       rle_pkt_count;
    int       rle_run_count;
    int       rle_lit_count;
    int       rle_max_run;
    int       rle_run_bytes;
    int       rle_ok;
    vu_u32    rle_dec_crc;
    int       rle_dec_len;

    /* LZ77 codec results */
    vu_u8   lz_enc[LZ_ENC_MAX];
    int     lz_enc_len;
    int     lz_total_bits;
    LzToken lz_toks[LZ_TOK_MAX];
    int     lz_tok_count;
    int     lz_match_count;
    int     lz_lit_count;
    int     lz_match_bytes;
    int     lz_ok;
    vu_u32  lz_dec_crc;
    int     lz_dec_len;

    /* Canonical Huffman codec results */
    vu_u8       huff_enc[HUFF_ENC_MAX];
    int         huff_enc_len;
    int         huff_hdr_bytes;
    int         huff_payload_bits;
    int         huff_payload_bytes;
    int         huff_avg_milli;    /* avg payload bits/sym * 1000 */
    int         huff_max_depth;
    HuffSym     huff_table[HUFF_MAX_SYMS];
    int         huff_sym_count;
    HuffNode    huff_tree[HUFF_MAX_NODES];
    int         huff_node_count;
    int         huff_root;
    HuffBitSpan huff_spans[HUFF_TRACE_MAX];
    int         huff_span_count;
    int         huff_ok;
    vu_u32      huff_dec_crc;
    int         huff_dec_len;

    /* Dashboard animated ratio bars (pct * 10: 1000 == 100.0%) */
    /* Indices: 0=Orig, 1=RLE, 2=LZ77, 3=Huffman, 4=Shannon */
    int target_pct_x10[5];
    int anim_pct_x10[5];
    int best_algo; /* 1=RLE, 2=LZ77, 3=Huffman */

    /* UI view & navigation state */
    int active_view;       /* VIEW_HUFFMAN, VIEW_LZ77, VIEW_RLE_BITS */
    int huff_sel_row;      /* selected index in huff_table */
    int huff_table_scroll; /* scroll offset in Code Table */
    int huff_view_root;    /* zoomed subtree root in Binary Tree */

    int lz_sel_tok;        /* selected token index in lz_toks */
    int lz_scroll;         /* char scroll offset in Arc Tape */
    int lz_ribbon_scroll;  /* token scroll offset in Token Ribbon */

    int rle_pkt_scroll;    /* packet list scroll offset */
    int bits_codec;        /* BITS_RLE, BITS_LZ77, BITS_HUFF */
    int bits_byte_scroll;  /* hex dump scroll offset */

    /* Toast & redraw tracking */
    char          toast[96];
    unsigned      toast_color;
    unsigned long toast_until_ms;
    int           dirty;
} VzState;

static VzState vz;
static char *vz_report_buf = (char *)0;

/* Scratch arrays kept static to avoid large stack frames */
static vu_u8 vz_decode_scratch[INPUT_MAX + 16];
static int   vz_freq_scratch[256];

typedef struct {
    int weight;
    int left;
    int right;
    int sym;
    int used;
} RawHuffNode;

typedef struct {
    int left;
    int right;
    int sym;
} DecHuffNode;

static RawHuffNode vz_raw_nodes[HUFF_MAX_NODES];
static DecHuffNode vz_dec_nodes[HUFF_MAX_NODES];
static HuffSym     vz_dec_syms[HUFF_MAX_SYMS];

/* -------------------------------------------------------------------------
 * 5 Built-in Benchmark Corpus Presets
 * ------------------------------------------------------------------------- */
static const char *const vz_preset_btn[PRESET_COUNT] = {
    "1:Runs", "2:VibeOS", "3:Prose", "4:JSON", "5:Random"
};

static const char *const vz_preset_title[PRESET_COUNT] = {
    "Repeated Runs",
    "VibeOS Source Code",
    "English Prose",
    "JSON Telemetry",
    "Pseudo-Random (Incompressible)"
};

static const char vz_corpus_runs[] =
    "AAAAAAAAAAAAAAAAAAAAAAAAAAAAABBBBBBBBBBBBBBBBBBBBCCCCCCCCCCCCCCC"
    "00000000000000000000000011111111111111111111--------========++++"
    "################................################................"
    "VVVVVVVVVVVVVVVVVVVVVVIIIIIIIIIIIIIIBBBBBBBBBBBBBBEEEEEEEEEEEEEE"
    "zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz";

static const char vz_corpus_code[] =
    "static int vibe_canvas_rect(int x, int y, int w, int h, int col) {\n"
    "  for (int row = y; row < y + h; ++row) {\n"
    "    for (int col_x = x; col_x < x + w; ++col_x) {\n"
    "      vibe_put_pixel(col_x, row, col);\n"
    "    }\n"
    "  }\n"
    "  return vibe_canvas_sync(x, y, w, h);\n"
    "}\n"
    "static int vibe_canvas_clear(int w, int h, int col) {\n"
    "  return vibe_canvas_rect(0, 0, w, h, col);\n"
    "}";

static const char vz_corpus_prose[] =
    "Information theory states that every message carries a minimum number of "
    "bits determined by the entropy of its symbols. Common letters such as space, "
    "e, t, a, o, and n appear far more often than rare letters, so canonical "
    "Huffman trees assign short codes to frequent symbols and longer codes to "
    "rare ones, achieving lossless compression with exact bit recovery.";

static const char vz_corpus_json[] =
    "[{\"node\":\"vibe-01\",\"cpu\":42,\"mem\":64,\"temp\":51,\"ok\":true},"
    "{\"node\":\"vibe-02\",\"cpu\":44,\"mem\":64,\"temp\":52,\"ok\":true},"
    "{\"node\":\"vibe-03\",\"cpu\":41,\"mem\":65,\"temp\":51,\"ok\":true},"
    "{\"node\":\"vibe-04\",\"cpu\":43,\"mem\":64,\"temp\":52,\"ok\":true},"
    "{\"node\":\"vibe-05\",\"cpu\":42,\"mem\":65,\"temp\":51,\"ok\":true},"
    "{\"node\":\"vibe-06\",\"cpu\":40,\"mem\":64,\"temp\":50,\"ok\":true}]";

static char vz_corpus_random[257];

static void build_random_corpus(void) {
    /* Deterministic xorshift32 over all 94 printable non-space ASCII chars */
    vu_u32 s = 0x5a17c3e9u;
    for (int i = 0; i < 256; ++i) {
        s ^= s << 13;
        s ^= s >> 17;
        s ^= s << 5;
        vz_corpus_random[i] = (char)(33u + (s % 94u));
    }
    vz_corpus_random[256] = 0;
}

static const char *get_preset_text(int idx) {
    switch (idx) {
    case PRESET_RUNS:   return vz_corpus_runs;
    case PRESET_CODE:   return vz_corpus_code;
    case PRESET_PROSE:  return vz_corpus_prose;
    case PRESET_JSON:   return vz_corpus_json;
    case PRESET_RANDOM: return vz_corpus_random;
    default:            return vz_corpus_prose;
    }
}

/* -------------------------------------------------------------------------
 * Freestanding String & Fixed-Point Formatting Helpers
 * ------------------------------------------------------------------------- */
static const char VZ_HEX_HI[16] = {
    '0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'
};

static int sb_ch(char *dst, int pos, int cap, char c) {
    if (pos < cap - 1) {
        dst[pos++] = c;
        dst[pos] = 0;
    }
    return pos;
}

static int sb_str(char *dst, int pos, int cap, const char *s) {
    while (s && *s && pos < cap - 1) {
        dst[pos++] = *s++;
    }
    if (cap > 0) dst[pos] = 0;
    return pos;
}

static int sb_i64(char *dst, int pos, int cap, vu_i64 v) {
    char tmp[24];
    int n = 0;
    vu_u64 u;
    if (v < 0) {
        pos = sb_ch(dst, pos, cap, '-');
        u = (vu_u64)(-(v + 1)) + 1ULL;
    } else {
        u = (vu_u64)v;
    }
    do {
        tmp[n++] = (char)('0' + (u % 10ULL));
        u /= 10ULL;
    } while (u);
    while (n > 0) pos = sb_ch(dst, pos, cap, tmp[--n]);
    return pos;
}

static int sb_u64_fixed(char *dst, int pos, int cap, vu_u64 scaled, int decimals) {
    vu_u64 div = 1ULL;
    for (int i = 0; i < decimals; ++i) div *= 10ULL;
    vu_u64 ip = scaled / div;
    vu_u64 fp = scaled % div;
    pos = sb_i64(dst, pos, cap, (vu_i64)ip);
    if (decimals > 0) {
        pos = sb_ch(dst, pos, cap, '.');
        char fbuf[12];
        for (int i = decimals - 1; i >= 0; --i) {
            fbuf[i] = (char)('0' + (fp % 10ULL));
            fp /= 10ULL;
        }
        for (int i = 0; i < decimals; ++i) {
            pos = sb_ch(dst, pos, cap, fbuf[i]);
        }
    }
    return pos;
}

static int sb_hex8(char *dst, int pos, int cap, vu_u8 b) {
    pos = sb_ch(dst, pos, cap, VZ_HEX_HI[(b >> 4) & 15u]);
    pos = sb_ch(dst, pos, cap, VZ_HEX_HI[b & 15u]);
    return pos;
}

static int sb_hex32(char *dst, int pos, int cap, vu_u32 v) {
    for (int s = 28; s >= 0; s -= 4) {
        pos = sb_ch(dst, pos, cap, VZ_HEX_HI[(v >> s) & 15u]);
    }
    return pos;
}

static void format_sym_short(vu_u8 b, char out[6]) {
    if (b == ' ') {
        out[0] = 'S'; out[1] = 'P'; out[2] = 0;
    } else if (b == '\n') {
        out[0] = 'N'; out[1] = 'L'; out[2] = 0;
    } else if (b == '\t') {
        out[0] = 'T'; out[1] = 'B'; out[2] = 0;
    } else if (b == '\r') {
        out[0] = 'C'; out[1] = 'R'; out[2] = 0;
    } else if (b >= 33 && b <= 126) {
        out[0] = '\''; out[1] = (char)b; out[2] = '\''; out[3] = 0;
    } else {
        out[0] = 'x';
        out[1] = VZ_HEX_HI[(b >> 4) & 15u];
        out[2] = VZ_HEX_HI[b & 15u];
        out[3] = 0;
    }
}

static void format_sym_compact(vu_u8 b, char out[4]) {
    if (b == ' ') {
        out[0] = 'S'; out[1] = 'P'; out[2] = 0;
    } else if (b == '\n') {
        out[0] = 'N'; out[1] = 'L'; out[2] = 0;
    } else if (b == '\t') {
        out[0] = 'T'; out[1] = 'B'; out[2] = 0;
    } else if (b >= 33 && b <= 126) {
        out[0] = (char)b; out[1] = 0;
    } else {
        out[0] = VZ_HEX_HI[(b >> 4) & 15u];
        out[1] = VZ_HEX_HI[b & 15u];
        out[2] = 0;
    }
}

static void vz_toast(const char *msg, unsigned col, unsigned long now_ms) {
    ag_scpy(vz.toast, msg, (int)sizeof(vz.toast));
    vz.toast_color = col;
    vz.toast_until_ms = now_ms + 3200ul;
    vz.dirty = 1;
}

/* -------------------------------------------------------------------------
 * Pure Integer Fixed-Point log2 (Q16.16) for Exact Shannon Entropy
 * ------------------------------------------------------------------------- */
static vu_u32 log2_q16(vu_u32 x) {
    if (x <= 1u) return 0u;
    vu_u32 k = 0;
    vu_u32 t = x;
    while (t > 1u) {
        t >>= 1;
        ++k;
    }
    vu_u64 m;
    if (k <= 30u) m = (vu_u64)x << (30u - k);
    else          m = (vu_u64)x >> (k - 30u);

    vu_u32 frac = 0;
    for (int b = 15; b >= 0; --b) {
        m = (m * m) >> 30;
        if (m >= (2ULL << 30)) {
            m >>= 1;
            frac |= (1u << b);
        }
    }
    return (k << 16) | frac;
}

static void compute_shannon(const vu_u8 *in, int in_len) {
    vu_memset(vz_freq_scratch, 0, sizeof(vz_freq_scratch));
    for (int i = 0; i < in_len; ++i) {
        vz_freq_scratch[in[i]] += 1;
    }
    int uniq = 0;
    for (int s = 0; s < 256; ++s) {
        if (vz_freq_scratch[s] > 0) ++uniq;
    }
    vz.unique_syms = uniq;

    if (in_len <= 0) {
        vz.shannon_milli = 0;
        vz.shannon_bits = 0;
        vz.shannon_bits_floor = 0;
        vz.shannon_bytes_x10 = 0;
        return;
    }

    vu_u64 n_log_n = (vu_u64)in_len * (vu_u64)log2_q16((vu_u32)in_len);
    vu_u64 sum_c_log_c = 0;
    for (int s = 0; s < 256; ++s) {
        int c = vz_freq_scratch[s];
        if (c > 0) {
            sum_c_log_c += (vu_u64)c * (vu_u64)log2_q16((vu_u32)c);
        }
    }
    vu_u64 total_bits_q16 = (n_log_n > sum_c_log_c) ? (n_log_n - sum_c_log_c) : 0ULL;
    vu_u64 denom_bits = (vu_u64)in_len << 16;
    vz.shannon_milli = (int)((total_bits_q16 * 1000ULL + (denom_bits >> 1)) / denom_bits);
    vz.shannon_bits_floor = (int)(total_bits_q16 >> 16);
    vz.shannon_bits = (int)((total_bits_q16 + 32768ULL) >> 16);
    vz.shannon_bytes_x10 = (int)((total_bits_q16 * 10ULL + (8ULL << 15)) / (8ULL << 16));
}

/* -------------------------------------------------------------------------
 * MSB-First Bitstream Writer & Reader (Shared by LZ77 & Canonical Huffman)
 * ------------------------------------------------------------------------- */
typedef struct {
    vu_u8 *buf;
    int    cap_bytes;
    int    bit_pos;
} BitWriter;

typedef struct {
    const vu_u8 *buf;
    int          len_bytes;
    int          bit_pos;
} BitReader;

static void bw_init_at(BitWriter *bw, vu_u8 *buf, int cap_bytes, int start_byte) {
    bw->buf = buf;
    bw->cap_bytes = cap_bytes;
    bw->bit_pos = start_byte * 8;
    if (start_byte < cap_bytes) {
        vu_memset(buf + start_byte, 0, (unsigned long)(cap_bytes - start_byte));
    }
}

static int bw_put_bits(BitWriter *bw, vu_u32 val, int nbits) {
    if (nbits < 0 || nbits > 31) return -1;
    if ((bw->bit_pos + nbits + 7) / 8 > bw->cap_bytes) return -1;
    for (int i = nbits - 1; i >= 0; --i) {
        if ((val >> i) & 1u) {
            bw->buf[bw->bit_pos >> 3] |= (vu_u8)(1u << (7 - (bw->bit_pos & 7)));
        }
        ++bw->bit_pos;
    }
    return 0;
}

static void br_init(BitReader *br, const vu_u8 *buf, int len_bytes, int start_bit) {
    br->buf = buf;
    br->len_bytes = len_bytes;
    br->bit_pos = start_bit;
}

static int br_get_bit(BitReader *br) {
    if ((br->bit_pos >> 3) >= br->len_bytes) return -1;
    int b = (br->buf[br->bit_pos >> 3] >> (7 - (br->bit_pos & 7))) & 1;
    ++br->bit_pos;
    return b;
}

static int br_get_bits(BitReader *br, int nbits, vu_u32 *out) {
    vu_u32 v = 0;
    for (int i = 0; i < nbits; ++i) {
        int b = br_get_bit(br);
        if (b < 0) return -1;
        v = (v << 1) | (vu_u32)b;
    }
    *out = v;
    return 0;
}

/* -------------------------------------------------------------------------
 * ALGORITHM 1: PackBits Run-Length Encoding (Lossless Encode + Decode)
 *   Header byte h in 0..127   : literal packet of (h + 1) raw bytes
 *   Header byte h in 128..255 : repeat packet of ((h - 128) + 2) copies
 * ------------------------------------------------------------------------- */
static int rle_encode(const vu_u8 *in, int in_len, vu_u8 *enc, int enc_cap,
                      RlePacket *pkts, int max_pkts, int *pkt_count_out) {
    int pos = 0;
    int out_p = 0;
    int pkt_n = 0;

    while (pos < in_len) {
        int run = 1;
        while (pos + run < in_len && run < 129 && in[pos + run] == in[pos]) {
            ++run;
        }
        int take_run = 0;
        if (run >= 3) {
            take_run = 1;
        } else if (run == 2) {
            if (pos + 2 == in_len ||
                (pos + 3 < in_len && in[pos + 2] == in[pos + 3])) {
                take_run = 1;
            }
        }

        if (take_run) {
            if (out_p + 2 > enc_cap) return -1;
            if (pkts && pkt_n < max_pkts) {
                pkts[pkt_n].is_run = 1;
                pkts[pkt_n].byte_val = in[pos];
                pkts[pkt_n].src_pos = (vu_u16)pos;
                pkts[pkt_n].src_len = (vu_u16)run;
                pkts[pkt_n].enc_pos = (vu_u16)out_p;
                pkts[pkt_n].enc_len = 2;
            }
            ++pkt_n;
            enc[out_p++] = (vu_u8)(128 + (run - 2));
            enc[out_p++] = in[pos];
            pos += run;
        } else {
            int lit_start = pos;
            int lit_len = 0;
            while (pos < in_len && lit_len < 128) {
                if (pos + 2 < in_len &&
                    in[pos] == in[pos + 1] && in[pos] == in[pos + 2]) {
                    break;
                }
                ++pos;
                ++lit_len;
            }
            if (lit_len == 0) {
                ++pos;
                lit_len = 1;
            }
            if (out_p + 1 + lit_len > enc_cap) return -1;
            if (pkts && pkt_n < max_pkts) {
                pkts[pkt_n].is_run = 0;
                pkts[pkt_n].byte_val = in[lit_start];
                pkts[pkt_n].src_pos = (vu_u16)lit_start;
                pkts[pkt_n].src_len = (vu_u16)lit_len;
                pkts[pkt_n].enc_pos = (vu_u16)out_p;
                pkts[pkt_n].enc_len = (vu_u16)(1 + lit_len);
            }
            ++pkt_n;
            enc[out_p++] = (vu_u8)(lit_len - 1);
            for (int k = 0; k < lit_len; ++k) {
                enc[out_p++] = in[lit_start + k];
            }
        }
    }

    if (pkt_count_out) *pkt_count_out = pkt_n;
    return out_p;
}

static int rle_decode(const vu_u8 *enc, int enc_len, vu_u8 *out, int out_cap) {
    int p = 0;
    int out_p = 0;
    while (p < enc_len) {
        vu_u8 h = enc[p++];
        if (h < 128u) {
            int cnt = (int)h + 1;
            if (p + cnt > enc_len || out_p + cnt > out_cap) return -1;
            for (int i = 0; i < cnt; ++i) {
                out[out_p++] = enc[p++];
            }
        } else {
            int cnt = (int)(h - 128u) + 2;
            if (p >= enc_len || out_p + cnt > out_cap) return -1;
            vu_u8 b = enc[p++];
            for (int i = 0; i < cnt; ++i) {
                out[out_p++] = b;
            }
        }
    }
    return out_p;
}

/* -------------------------------------------------------------------------
 * ALGORITHM 2: LZ77 Sliding Window (distance, length, next) Encode + Decode
 *   Header: 2-byte little-endian orig_len (absent if in_len == 0)
 *   Token stream (MSB-first packed bits):
 *     bit 0 + 8-bit next                               -> literal (0,0,next)
 *     bit 1 + 9-bit (dist-1) + 5-bit (len-3) + 1-bit has_next [+ 8-bit next]
 * ------------------------------------------------------------------------- */
static int lz77_encode(const vu_u8 *in, int in_len, vu_u8 *enc, int enc_cap,
                       LzToken *toks, int max_toks, int *tok_count_out,
                       int *total_bits_out) {
    if (in_len <= 0) {
        if (tok_count_out) *tok_count_out = 0;
        if (total_bits_out) *total_bits_out = 0;
        return 0;
    }
    if (enc_cap < 2) return -1;
    enc[0] = (vu_u8)(in_len & 0xff);
    enc[1] = (vu_u8)((in_len >> 8) & 0xff);

    BitWriter bw;
    bw_init_at(&bw, enc, enc_cap, 2);

    int pos = 0;
    int tok_n = 0;
    while (pos < in_len) {
        int win_start = (pos > LZ_WINDOW) ? (pos - LZ_WINDOW) : 0;
        int best_len = 0;
        int best_dist = 0;

        for (int cand = pos - 1; cand >= win_start; --cand) {
            int ml = 0;
            while (pos + ml < in_len && ml < LZ_MAX_MATCH &&
                   in[cand + ml] == in[pos + ml]) {
                ++ml;
            }
            if (ml > best_len) {
                best_len = ml;
                best_dist = pos - cand;
                if (best_len == LZ_MAX_MATCH) break;
            }
        }

        int bit_start = bw.bit_pos;
        if (best_len >= LZ_MIN_MATCH) {
            int has_next = (pos + best_len < in_len) ? 1 : 0;
            vu_u8 next_ch = has_next ? in[pos + best_len] : 0u;

            if (bw_put_bits(&bw, 1u, 1) < 0) return -1;
            if (bw_put_bits(&bw, (vu_u32)(best_dist - 1), 9) < 0) return -1;
            if (bw_put_bits(&bw, (vu_u32)(best_len - LZ_MIN_MATCH), 5) < 0) return -1;
            if (bw_put_bits(&bw, (vu_u32)has_next, 1) < 0) return -1;
            if (has_next) {
                if (bw_put_bits(&bw, (vu_u32)next_ch, 8) < 0) return -1;
            }

            if (toks && tok_n < max_toks) {
                toks[tok_n].src_pos = (vu_u16)pos;
                toks[tok_n].dist = (vu_u16)best_dist;
                toks[tok_n].len = (vu_u8)best_len;
                toks[tok_n].next = next_ch;
                toks[tok_n].has_next = (vu_u8)has_next;
                toks[tok_n].bit_off = (vu_u16)bit_start;
                toks[tok_n].bit_len = (vu_u8)(bw.bit_pos - bit_start);
            }
            ++tok_n;
            pos += best_len + has_next;
        } else {
            vu_u8 ch = in[pos];
            if (bw_put_bits(&bw, 0u, 1) < 0) return -1;
            if (bw_put_bits(&bw, (vu_u32)ch, 8) < 0) return -1;

            if (toks && tok_n < max_toks) {
                toks[tok_n].src_pos = (vu_u16)pos;
                toks[tok_n].dist = 0;
                toks[tok_n].len = 0;
                toks[tok_n].next = ch;
                toks[tok_n].has_next = 1;
                toks[tok_n].bit_off = (vu_u16)bit_start;
                toks[tok_n].bit_len = (vu_u8)(bw.bit_pos - bit_start);
            }
            ++tok_n;
            ++pos;
        }
    }

    if (tok_count_out) *tok_count_out = tok_n;
    if (total_bits_out) *total_bits_out = bw.bit_pos;
    return (bw.bit_pos + 7) / 8;
}

static int lz77_decode(const vu_u8 *enc, int enc_len, vu_u8 *out, int out_cap) {
    if (enc_len == 0) return 0;
    if (enc_len < 2) return -1;
    int orig_len = (int)enc[0] | ((int)enc[1] << 8);
    if (orig_len < 0 || orig_len > out_cap) return -1;
    if (orig_len == 0) return 0;

    BitReader br;
    br_init(&br, enc, enc_len, 16);
    int out_p = 0;

    while (out_p < orig_len) {
        int tag = br_get_bit(&br);
        if (tag < 0) return -1;
        if (tag == 0) {
            vu_u32 ch = 0;
            if (br_get_bits(&br, 8, &ch) < 0) return -1;
            out[out_p++] = (vu_u8)ch;
        } else {
            vu_u32 dm1 = 0, lm3 = 0, hn = 0;
            if (br_get_bits(&br, 9, &dm1) < 0) return -1;
            if (br_get_bits(&br, 5, &lm3) < 0) return -1;
            if (br_get_bits(&br, 1, &hn) < 0) return -1;
            int dist = (int)dm1 + 1;
            int len = (int)lm3 + LZ_MIN_MATCH;
            if (dist > out_p || out_p + len > orig_len) return -1;
            for (int k = 0; k < len; ++k) {
                out[out_p] = out[out_p - dist];
                ++out_p;
            }
            if (hn) {
                vu_u32 ch = 0;
                if (br_get_bits(&br, 8, &ch) < 0) return -1;
                if (out_p >= orig_len) return -1;
                out[out_p++] = (vu_u8)ch;
            }
        }
    }
    return out_p;
}

/* -------------------------------------------------------------------------
 * ALGORITHM 3: Canonical Huffman Coding + Binary Tree (Encode + Decode)
 *   Header (if in_len > 0):
 *     [0..1] u16 orig_len (LE)
 *     [2]    u8  (num_syms - 1)
 *     [3..]  num_syms pairs of (u8 sym, u8 code_len) sorted canonically
 *   Payload: MSB-first canonical Huffman bit codes
 * ------------------------------------------------------------------------- */
static void sort_huff_canonical(HuffSym *tbl, int n) {
    /* Insertion sort by (code_len ASC, sym ASC) */
    for (int i = 1; i < n; ++i) {
        HuffSym key = tbl[i];
        int j = i - 1;
        while (j >= 0 && (tbl[j].code_len > key.code_len ||
               (tbl[j].code_len == key.code_len && tbl[j].sym > key.sym))) {
            tbl[j + 1] = tbl[j];
            --j;
        }
        tbl[j + 1] = key;
    }
}

static void assign_canonical_codes(HuffSym *tbl, int n) {
    vu_u32 code = 0;
    for (int i = 0; i < n; ++i) {
        if (i > 0) {
            code = (code + 1u) << (tbl[i].code_len - tbl[i - 1].code_len);
        }
        tbl[i].code = code;
    }
}

static int huff_encode_full(const vu_u8 *in, int in_len) {
    vz.huff_enc_len = 0;
    vz.huff_hdr_bytes = 0;
    vz.huff_payload_bits = 0;
    vz.huff_payload_bytes = 0;
    vz.huff_avg_milli = 0;
    vz.huff_max_depth = 0;
    vz.huff_sym_count = 0;
    vz.huff_node_count = 0;
    vz.huff_root = -1;
    vz.huff_span_count = 0;

    if (in_len <= 0) return 0;

    /* 1. Count frequencies and seed raw leaves */
    int freq[256];
    vu_memset(freq, 0, sizeof(freq));
    for (int i = 0; i < in_len; ++i) freq[in[i]] += 1;

    int num_syms = 0;
    for (int s = 0; s < 256; ++s) {
        if (freq[s] > 0) {
            vz_raw_nodes[num_syms].weight = freq[s];
            vz_raw_nodes[num_syms].left = -1;
            vz_raw_nodes[num_syms].right = -1;
            vz_raw_nodes[num_syms].sym = s;
            vz_raw_nodes[num_syms].used = 0;
            ++num_syms;
        }
    }
    if (num_syms <= 0) return 0;

    /* 2. Build optimal Huffman merge tree -> exact optimal bit depths */
    int sym_len[256];
    vu_memset(sym_len, 0, sizeof(sym_len));

    if (num_syms == 1) {
        sym_len[vz_raw_nodes[0].sym] = 1;
    } else {
        int node_n = num_syms;
        for (int step = 0; step < num_syms - 1; ++step) {
            int a = -1, b = -1;
            for (int i = 0; i < node_n; ++i) {
                if (vz_raw_nodes[i].used) continue;
                if (a < 0 || vz_raw_nodes[i].weight < vz_raw_nodes[a].weight) {
                    a = i;
                }
            }
            vz_raw_nodes[a].used = 1;
            for (int i = 0; i < node_n; ++i) {
                if (vz_raw_nodes[i].used) continue;
                if (b < 0 || vz_raw_nodes[i].weight < vz_raw_nodes[b].weight) {
                    b = i;
                }
            }
            vz_raw_nodes[b].used = 1;
            vz_raw_nodes[node_n].weight = vz_raw_nodes[a].weight + vz_raw_nodes[b].weight;
            vz_raw_nodes[node_n].left = a;
            vz_raw_nodes[node_n].right = b;
            vz_raw_nodes[node_n].sym = -1;
            vz_raw_nodes[node_n].used = 0;
            ++node_n;
        }

        /* Iterative DFS to extract leaf depths */
        int stack_n[HUFF_MAX_NODES];
        int stack_d[HUFF_MAX_NODES];
        int sp = 0;
        stack_n[sp] = node_n - 1;
        stack_d[sp] = 0;
        ++sp;
        while (sp > 0) {
            --sp;
            int u = stack_n[sp];
            int d = stack_d[sp];
            if (vz_raw_nodes[u].sym >= 0) {
                sym_len[vz_raw_nodes[u].sym] = (d > 0) ? d : 1;
            } else {
                if (vz_raw_nodes[u].right >= 0) {
                    stack_n[sp] = vz_raw_nodes[u].right;
                    stack_d[sp] = d + 1;
                    ++sp;
                }
                if (vz_raw_nodes[u].left >= 0) {
                    stack_n[sp] = vz_raw_nodes[u].left;
                    stack_d[sp] = d + 1;
                    ++sp;
                }
            }
        }
    }

    /* 3. Build canonical code table sorted by (code_len ASC, sym ASC) */
    int ti = 0;
    for (int s = 0; s < 256; ++s) {
        if (freq[s] > 0) {
            vz.huff_table[ti].sym = s;
            vz.huff_table[ti].freq = freq[s];
            vz.huff_table[ti].code_len = sym_len[s];
            vz.huff_table[ti].code = 0u;
            vz.huff_table[ti].leaf_node = -1;
            ++ti;
        }
    }
    vz.huff_sym_count = num_syms;
    sort_huff_canonical(vz.huff_table, num_syms);
    assign_canonical_codes(vz.huff_table, num_syms);

    vu_u32 sym_code[256];
    vu_memset(sym_code, 0, sizeof(sym_code));
    int max_d = 0;
    for (int i = 0; i < num_syms; ++i) {
        sym_code[vz.huff_table[i].sym] = vz.huff_table[i].code;
        if (vz.huff_table[i].code_len > max_d) max_d = vz.huff_table[i].code_len;
    }
    vz.huff_max_depth = max_d;

    /* 4. Construct exact Canonical Binary Tree (for visual diagram & inspection) */
    vz.huff_root = 0;
    vz.huff_node_count = 1;
    vz.huff_tree[0].left = -1;
    vz.huff_tree[0].right = -1;
    vz.huff_tree[0].parent = -1;
    vz.huff_tree[0].sym = -1;
    vz.huff_tree[0].weight = 0;
    vz.huff_tree[0].depth = 0;
    vz.huff_tree[0].leaf_count = 0;
    vz.huff_tree[0].code = 0u;

    for (int i = 0; i < num_syms; ++i) {
        int cur = 0;
        int clen = vz.huff_table[i].code_len;
        vu_u32 cval = vz.huff_table[i].code;
        int w = vz.huff_table[i].freq;
        for (int b = clen - 1; b >= 0; --b) {
            vz.huff_tree[cur].weight += w;
            vz.huff_tree[cur].leaf_count += 1;
            int bit = (int)((cval >> b) & 1u);
            int next = bit ? vz.huff_tree[cur].right : vz.huff_tree[cur].left;
            if (next < 0) {
                if (vz.huff_node_count >= HUFF_MAX_NODES) return -1;
                next = vz.huff_node_count++;
                vz.huff_tree[next].left = -1;
                vz.huff_tree[next].right = -1;
                vz.huff_tree[next].parent = cur;
                vz.huff_tree[next].sym = -1;
                vz.huff_tree[next].weight = 0;
                vz.huff_tree[next].depth = vz.huff_tree[cur].depth + 1;
                vz.huff_tree[next].leaf_count = 0;
                vz.huff_tree[next].code = (vz.huff_tree[cur].code << 1) | (vu_u32)bit;
                if (bit) vz.huff_tree[cur].right = next;
                else     vz.huff_tree[cur].left = next;
            }
            cur = next;
        }
        vz.huff_tree[cur].sym = vz.huff_table[i].sym;
        vz.huff_tree[cur].weight = w;
        vz.huff_tree[cur].leaf_count = 1;
        vz.huff_table[i].leaf_node = cur;
    }

    /* 5. Write self-contained canonical header + packed bit payload */
    int hdr_bytes = 3 + num_syms * 2;
    if (hdr_bytes > HUFF_ENC_MAX) return -1;

    vz.huff_enc[0] = (vu_u8)(in_len & 0xff);
    vz.huff_enc[1] = (vu_u8)((in_len >> 8) & 0xff);
    vz.huff_enc[2] = (vu_u8)(num_syms - 1);
    for (int i = 0; i < num_syms; ++i) {
        vz.huff_enc[3 + i * 2 + 0] = (vu_u8)vz.huff_table[i].sym;
        vz.huff_enc[3 + i * 2 + 1] = (vu_u8)vz.huff_table[i].code_len;
    }

    BitWriter bw;
    bw_init_at(&bw, vz.huff_enc, HUFF_ENC_MAX, hdr_bytes);

    for (int i = 0; i < in_len; ++i) {
        vu_u8 s = in[i];
        int clen = sym_len[s];
        int rel_bit = bw.bit_pos - hdr_bytes * 8;
        if (i < HUFF_TRACE_MAX) {
            vz.huff_spans[i].bit_start = (vu_u16)rel_bit;
            vz.huff_spans[i].bit_len = (vu_u8)clen;
            vz.huff_spans[i].sym = s;
            vz.huff_span_count = i + 1;
        }
        if (bw_put_bits(&bw, sym_code[s], clen) < 0) return -1;
    }

    vz.huff_hdr_bytes = hdr_bytes;
    vz.huff_payload_bits = bw.bit_pos - hdr_bytes * 8;
    vz.huff_payload_bytes = (vz.huff_payload_bits + 7) / 8;
    vz.huff_enc_len = (bw.bit_pos + 7) / 8;
    vz.huff_avg_milli = (int)(((vu_u64)vz.huff_payload_bits * 1000ULL + (vu_u64)(in_len / 2)) /
                              (vu_u64)in_len);
    return vz.huff_enc_len;
}

/* Completely independent decoder: reads ONLY enc[0..enc_len-1] */
static int huff_decode(const vu_u8 *enc, int enc_len, vu_u8 *out, int out_cap) {
    if (enc_len == 0) return 0;
    if (enc_len < 3) return -1;
    int orig_len = (int)enc[0] | ((int)enc[1] << 8);
    if (orig_len < 0 || orig_len > out_cap) return -1;
    if (orig_len == 0) return 0;

    int num_syms = (int)enc[2] + 1;
    int hdr_bytes = 3 + num_syms * 2;
    if (hdr_bytes > enc_len || num_syms > HUFF_MAX_SYMS) return -1;

    for (int i = 0; i < num_syms; ++i) {
        int sym = (int)enc[3 + i * 2 + 0];
        int clen = (int)enc[3 + i * 2 + 1];
        if (clen < 1 || clen > 24) return -1;
        vz_dec_syms[i].sym = sym;
        vz_dec_syms[i].freq = 0;
        vz_dec_syms[i].code_len = clen;
        vz_dec_syms[i].code = 0u;
        vz_dec_syms[i].leaf_node = -1;
    }
    sort_huff_canonical(vz_dec_syms, num_syms);
    assign_canonical_codes(vz_dec_syms, num_syms);

    /* Rebuild decode binary trie */
    int node_n = 1;
    vz_dec_nodes[0].left = -1;
    vz_dec_nodes[0].right = -1;
    vz_dec_nodes[0].sym = -1;

    for (int i = 0; i < num_syms; ++i) {
        int cur = 0;
        int clen = vz_dec_syms[i].code_len;
        vu_u32 cval = vz_dec_syms[i].code;
        for (int b = clen - 1; b >= 0; --b) {
            int bit = (int)((cval >> b) & 1u);
            int next = bit ? vz_dec_nodes[cur].right : vz_dec_nodes[cur].left;
            if (next < 0) {
                if (node_n >= HUFF_MAX_NODES) return -1;
                next = node_n++;
                vz_dec_nodes[next].left = -1;
                vz_dec_nodes[next].right = -1;
                vz_dec_nodes[next].sym = -1;
                if (bit) vz_dec_nodes[cur].right = next;
                else     vz_dec_nodes[cur].left = next;
            }
            cur = next;
        }
        vz_dec_nodes[cur].sym = vz_dec_syms[i].sym;
    }

    BitReader br;
    br_init(&br, enc, enc_len, hdr_bytes * 8);
    for (int k = 0; k < orig_len; ++k) {
        int cur = 0;
        while (vz_dec_nodes[cur].sym < 0) {
            int bit = br_get_bit(&br);
            if (bit < 0) return -1;
            cur = bit ? vz_dec_nodes[cur].right : vz_dec_nodes[cur].left;
            if (cur < 0) return -1;
        }
        out[k] = (vu_u8)vz_dec_nodes[cur].sym;
    }
    return orig_len;
}

/* -------------------------------------------------------------------------
 * Recompute All 3 Compressors, Round-Trip Verifications & Dashboard Targets
 * ------------------------------------------------------------------------- */
static void clamp_ui_cursors(void) {
    if (vz.cursor < 0) vz.cursor = 0;
    if (vz.cursor > vz.input_len) vz.cursor = vz.input_len;

    const int vis_in = 81;
    if (vz.cursor < vz.input_scroll) vz.input_scroll = vz.cursor;
    if (vz.cursor > vz.input_scroll + vis_in - 1) vz.input_scroll = vz.cursor - (vis_in - 1);
    if (vz.input_scroll < 0) vz.input_scroll = 0;

    if (vz.huff_sym_count <= 0) {
        vz.huff_sel_row = 0;
        vz.huff_table_scroll = 0;
    } else {
        if (vz.huff_sel_row >= vz.huff_sym_count) vz.huff_sel_row = 0;
        if (vz.huff_sel_row < 0) vz.huff_sel_row = 0;
        int max_tscr = ag_max(0, vz.huff_sym_count - 10);
        if (vz.huff_table_scroll > max_tscr) vz.huff_table_scroll = max_tscr;
        if (vz.huff_table_scroll < 0) vz.huff_table_scroll = 0;
    }
    if (vz.huff_view_root < 0 || vz.huff_view_root >= vz.huff_node_count) {
        vz.huff_view_root = (vz.huff_root >= 0) ? vz.huff_root : 0;
    }

    if (vz.lz_tok_count <= 0) {
        vz.lz_sel_tok = 0;
        vz.lz_ribbon_scroll = 0;
    } else {
        if (vz.lz_sel_tok >= vz.lz_tok_count) vz.lz_sel_tok = 0;
        if (vz.lz_sel_tok < 0) vz.lz_sel_tok = 0;
        int max_rscr = ag_max(0, vz.lz_tok_count - 12);
        if (vz.lz_ribbon_scroll > max_rscr) vz.lz_ribbon_scroll = max_rscr;
        if (vz.lz_ribbon_scroll < 0) vz.lz_ribbon_scroll = 0;
    }

    int max_lscr = ag_max(0, vz.input_len - 96);
    if (vz.lz_scroll > max_lscr) vz.lz_scroll = max_lscr;
    if (vz.lz_scroll < 0) vz.lz_scroll = 0;

    int max_pscr = ag_max(0, vz.rle_pkt_count - 10);
    if (vz.rle_pkt_scroll > max_pscr) vz.rle_pkt_scroll = max_pscr;
    if (vz.rle_pkt_scroll < 0) vz.rle_pkt_scroll = 0;

    if (vz.bits_byte_scroll < 0) vz.bits_byte_scroll = 0;
}

static void lz_select_token_and_frame(int tok_idx) {
    if (vz.lz_tok_count <= 0) return;
    tok_idx = ag_clamp(tok_idx, 0, vz.lz_tok_count - 1);
    vz.lz_sel_tok = tok_idx;

    /* Frame token in bottom ribbon (12 slots visible: 2 rows x 6) */
    if (tok_idx < vz.lz_ribbon_scroll || tok_idx >= vz.lz_ribbon_scroll + 12) {
        int max_rs = ag_max(0, vz.lz_tok_count - 12);
        vz.lz_ribbon_scroll = ag_clamp(tok_idx - 2, 0, max_rs);
    }

    /* Frame source & target arc in top character tape (98 visible chars) */
    const LzToken *tk = &vz.lz_toks[tok_idx];
    int center = (int)tk->src_pos;
    if (tk->len >= LZ_MIN_MATCH) {
        int src_start = (int)tk->src_pos - (int)tk->dist;
        int tgt_end = (int)tk->src_pos + (int)tk->len;
        if (tgt_end - src_start <= 88) {
            center = (src_start + tgt_end) / 2;
        } else {
            center = (int)tk->src_pos;
        }
    }
    int max_scr = ag_max(0, vz.input_len - 96);
    vz.lz_scroll = ag_clamp(center - 48, 0, max_scr);
    vz.dirty = 1;
}

static void recompute_all(int snap_bars) {
    const vu_u8 *in = (const vu_u8 *)vz.input;
    int n = vz.input_len;
    vz.input_crc = vu_crc32_update(0u, in, (unsigned long)n);

    /* 1. Shannon Entropy */
    compute_shannon(in, n);

    /* 2. RLE Encode + Independent Decode Verification */
    vz.rle_enc_len = rle_encode(in, n, vz.rle_enc, RLE_ENC_MAX,
                                vz.rle_pkts, RLE_PKT_MAX, &vz.rle_pkt_count);
    vz.rle_run_count = 0;
    vz.rle_lit_count = 0;
    vz.rle_max_run = 0;
    vz.rle_run_bytes = 0;
    for (int i = 0; i < vz.rle_pkt_count; ++i) {
        if (vz.rle_pkts[i].is_run) {
            ++vz.rle_run_count;
            vz.rle_run_bytes += (int)vz.rle_pkts[i].src_len;
            if ((int)vz.rle_pkts[i].src_len > vz.rle_max_run) {
                vz.rle_max_run = (int)vz.rle_pkts[i].src_len;
            }
        } else {
            ++vz.rle_lit_count;
        }
    }
    vz.rle_dec_len = (vz.rle_enc_len >= 0)
                     ? rle_decode(vz.rle_enc, vz.rle_enc_len, vz_decode_scratch, INPUT_MAX)
                     : -1;
    vz.rle_ok = (vz.rle_dec_len == n) &&
                (n == 0 || vu_memcmp(vz_decode_scratch, in, (unsigned long)n) == 0);
    vz.rle_dec_crc = (vz.rle_dec_len >= 0)
                     ? vu_crc32_update(0u, vz_decode_scratch, (unsigned long)vz.rle_dec_len)
                     : 0u;

    /* 3. LZ77 Encode + Independent Decode Verification */
    vz.lz_enc_len = lz77_encode(in, n, vz.lz_enc, LZ_ENC_MAX,
                                vz.lz_toks, LZ_TOK_MAX, &vz.lz_tok_count,
                                &vz.lz_total_bits);
    vz.lz_match_count = 0;
    vz.lz_lit_count = 0;
    vz.lz_match_bytes = 0;
    int first_match_tok = -1;
    for (int i = 0; i < vz.lz_tok_count; ++i) {
        if (vz.lz_toks[i].len >= LZ_MIN_MATCH) {
            ++vz.lz_match_count;
            vz.lz_match_bytes += (int)vz.lz_toks[i].len;
            if (first_match_tok < 0) first_match_tok = i;
        } else {
            ++vz.lz_lit_count;
        }
    }
    vz.lz_dec_len = (vz.lz_enc_len >= 0)
                    ? lz77_decode(vz.lz_enc, vz.lz_enc_len, vz_decode_scratch, INPUT_MAX)
                    : -1;
    vz.lz_ok = (vz.lz_dec_len == n) &&
               (n == 0 || vu_memcmp(vz_decode_scratch, in, (unsigned long)n) == 0);
    vz.lz_dec_crc = (vz.lz_dec_len >= 0)
                    ? vu_crc32_update(0u, vz_decode_scratch, (unsigned long)vz.lz_dec_len)
                    : 0u;

    /* 4. Canonical Huffman Encode + Independent Decode Verification */
    int hrc = huff_encode_full(in, n);
    vz.huff_dec_len = (hrc >= 0)
                      ? huff_decode(vz.huff_enc, vz.huff_enc_len, vz_decode_scratch, INPUT_MAX)
                      : -1;
    vz.huff_ok = (vz.huff_dec_len == n) &&
                 (n == 0 || vu_memcmp(vz_decode_scratch, in, (unsigned long)n) == 0);
    vz.huff_dec_crc = (vz.huff_dec_len >= 0)
                      ? vu_crc32_update(0u, vz_decode_scratch, (unsigned long)vz.huff_dec_len)
                      : 0u;

    /* 5. Update Dashboard Target Ratio Bars (pct * 10) */
    if (n <= 0) {
        for (int i = 0; i < 5; ++i) vz.target_pct_x10[i] = 0;
        vz.best_algo = 1;
    } else {
        vz.target_pct_x10[0] = 1000;
        vz.target_pct_x10[1] = (int)(((vu_u64)vz.rle_enc_len * 1000ULL + (vu_u64)(n / 2)) / (vu_u64)n);
        vz.target_pct_x10[2] = (int)(((vu_u64)vz.lz_enc_len * 1000ULL + (vu_u64)(n / 2)) / (vu_u64)n);
        vz.target_pct_x10[3] = (int)(((vu_u64)vz.huff_enc_len * 1000ULL + (vu_u64)(n / 2)) / (vu_u64)n);
        vz.target_pct_x10[4] = (int)(((vu_u64)vz.shannon_bytes_x10 * 100ULL + (vu_u64)(n / 2)) / (vu_u64)n);

        int best = 1;
        int best_sz = vz.rle_enc_len;
        if (vz.lz_enc_len < best_sz)   { best = 2; best_sz = vz.lz_enc_len; }
        if (vz.huff_enc_len < best_sz) { best = 3; }
        vz.best_algo = best;
    }

    if (snap_bars) {
        for (int i = 0; i < 5; ++i) vz.anim_pct_x10[i] = vz.target_pct_x10[i];
    }

    /* Reset Huffman zoom root if tree rebuilt */
    vz.huff_view_root = (vz.huff_root >= 0) ? vz.huff_root : 0;
    if (vz.lz_sel_tok >= vz.lz_tok_count) {
        vz.lz_sel_tok = (first_match_tok >= 0) ? first_match_tok : 0;
    }
    clamp_ui_cursors();
    vz.dirty = 1;
}

static void load_preset(int idx, int snap_bars) {
    if (idx < 0 || idx >= PRESET_COUNT) idx = PRESET_PROSE;
    const char *src = get_preset_text(idx);
    ag_scpy(vz.input, src, INPUT_MAX + 1);
    vz.input_len = (int)vu_strlen(vz.input);
    vz.cursor = 0;
    vz.input_scroll = 0;
    vz.active_preset = idx;
    vz.editing = 0;
    vz.huff_sel_row = 0;
    vz.huff_table_scroll = 0;
    vz.huff_view_root = 0;
    vz.rle_pkt_scroll = 0;
    vz.bits_byte_scroll = 0;
    vz.lz_sel_tok = 0;
    vz.lz_ribbon_scroll = 0;
    vz.lz_scroll = 0;

    recompute_all(snap_bars);

    /* Auto-select first interesting LZ77 match token for immediate arc view */
    for (int i = 0; i < vz.lz_tok_count; ++i) {
        if (vz.lz_toks[i].len >= LZ_MIN_MATCH) {
            lz_select_token_and_frame(i);
            break;
        }
    }
}

/* -------------------------------------------------------------------------
 * Versioned File Exports (/home/user/compression.txt & /home/user/vibezip.bmp)
 * ------------------------------------------------------------------------- */
static void make_versioned_path(char *out, int cap, const char *base, const char *ext, int n) {
    int p = 0;
    p = sb_str(out, p, cap, base);
    if (n > 1) p = sb_i64(out, p, cap, n);
    sb_str(out, p, cap, ext);
}

static long save_versioned_file(const char *base, const char *ext,
                                const void *data, unsigned len,
                                char *out_path, int out_cap) {
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_versioned_path(out_path, out_cap, base, ext, n);
        rc = vibe_save_file(out_path, data, len);
        if (rc != -VIBE_EEXIST) break;
    }
    return rc;
}

static void export_report_txt(unsigned long now_ms) {
    if (!vz_report_buf) return;
    char *b = vz_report_buf;
    int cap = REPORT_CAP;
    int p = 0;

    p = sb_str(b, p, cap, "==============================================================\n");
    p = sb_str(b, p, cap, "  VibeZip - VibeOS Data Compression Algorithm Laboratory\n");
    p = sb_str(b, p, cap, "==============================================================\n\n");

    p = sb_str(b, p, cap, "[INPUT CORPUS]\n");
    p = sb_str(b, p, cap, "  Preset         : ");
    p = sb_str(b, p, cap, vz.active_preset >= 0 ? vz_preset_title[vz.active_preset] : "Custom Live Input");
    p = sb_str(b, p, cap, "\n  Length (bytes) : ");
    p = sb_i64(b, p, cap, vz.input_len);
    p = sb_str(b, p, cap, "\n  Unique Symbols : ");
    p = sb_i64(b, p, cap, vz.unique_syms);
    p = sb_str(b, p, cap, "\n  CRC-32         : 0x");
    p = sb_hex32(b, p, cap, vz.input_crc);
    p = sb_str(b, p, cap, "\n  Text           :\n");
    p = sb_str(b, p, cap, vz.input);
    p = sb_str(b, p, cap, "\n\n[COMPRESSION BENCHMARK]\n");

    p = sb_str(b, p, cap, "  Original       : ");
    p = sb_i64(b, p, cap, vz.input_len);
    p = sb_str(b, p, cap, " B  (100.0%)  8.000 bits/byte\n");

    p = sb_str(b, p, cap, "  RLE (PackBits) : ");
    p = sb_i64(b, p, cap, vz.rle_enc_len);
    p = sb_str(b, p, cap, " B  (");
    p = sb_u64_fixed(b, p, cap, (vu_u64)vz.target_pct_x10[1], 1);
    p = sb_str(b, p, cap, "%)  pkts=");
    p = sb_i64(b, p, cap, vz.rle_pkt_count);
    p = sb_str(b, p, cap, " runs=");
    p = sb_i64(b, p, cap, vz.rle_run_count);
    p = sb_str(b, p, cap, vz.rle_ok ? "  [DECODE: EXACT MATCH]\n" : "  [DECODE: MISMATCH]\n");

    p = sb_str(b, p, cap, "  LZ77 (W=512)   : ");
    p = sb_i64(b, p, cap, vz.lz_enc_len);
    p = sb_str(b, p, cap, " B  (");
    p = sb_u64_fixed(b, p, cap, (vu_u64)vz.target_pct_x10[2], 1);
    p = sb_str(b, p, cap, "%)  toks=");
    p = sb_i64(b, p, cap, vz.lz_tok_count);
    p = sb_str(b, p, cap, " matches=");
    p = sb_i64(b, p, cap, vz.lz_match_count);
    p = sb_str(b, p, cap, vz.lz_ok ? "  [DECODE: EXACT MATCH]\n" : "  [DECODE: MISMATCH]\n");

    p = sb_str(b, p, cap, "  Huffman (Canon): ");
    p = sb_i64(b, p, cap, vz.huff_enc_len);
    p = sb_str(b, p, cap, " B  (");
    p = sb_u64_fixed(b, p, cap, (vu_u64)vz.target_pct_x10[3], 1);
    p = sb_str(b, p, cap, "%)  hdr=");
    p = sb_i64(b, p, cap, vz.huff_hdr_bytes);
    p = sb_str(b, p, cap, "B payload=");
    p = sb_i64(b, p, cap, vz.huff_payload_bytes);
    p = sb_str(b, p, cap, "B avg=");
    p = sb_u64_fixed(b, p, cap, (vu_u64)vz.huff_avg_milli, 3);
    p = sb_str(b, p, cap, "b/B");
    p = sb_str(b, p, cap, vz.huff_ok ? " [DECODE: EXACT MATCH]\n" : " [DECODE: MISMATCH]\n");

    p = sb_str(b, p, cap, "  Shannon Limit  : ");
    p = sb_u64_fixed(b, p, cap, (vu_u64)vz.shannon_bytes_x10, 1);
    p = sb_str(b, p, cap, " B  (");
    p = sb_u64_fixed(b, p, cap, (vu_u64)vz.target_pct_x10[4], 1);
    p = sb_str(b, p, cap, "%)  H=");
    p = sb_u64_fixed(b, p, cap, (vu_u64)vz.shannon_milli, 3);
    p = sb_str(b, p, cap, " bits/byte (");
    p = sb_i64(b, p, cap, vz.shannon_bits);
    p = sb_str(b, p, cap, " bits)\n\n");

    p = sb_str(b, p, cap, "[CANONICAL HUFFMAN BIT-CODE TABLE]\n");
    p = sb_str(b, p, cap, "  SYM   FREQ  LEN  CODE\n");
    for (int i = 0; i < vz.huff_sym_count; ++i) {
        char sbuf[6];
        format_sym_short((vu_u8)vz.huff_table[i].sym, sbuf);
        p = sb_str(b, p, cap, "  ");
        p = sb_str(b, p, cap, sbuf);
        int sl = ag_slen(sbuf);
        for (int k = sl; k < 6; ++k) p = sb_ch(b, p, cap, ' ');
        p = sb_i64(b, p, cap, vz.huff_table[i].freq);
        p = sb_str(b, p, cap, "    ");
        p = sb_i64(b, p, cap, vz.huff_table[i].code_len);
        p = sb_str(b, p, cap, "    ");
        for (int bit = vz.huff_table[i].code_len - 1; bit >= 0; --bit) {
            p = sb_ch(b, p, cap, ((vz.huff_table[i].code >> bit) & 1u) ? '1' : '0');
        }
        p = sb_ch(b, p, cap, '\n');
    }

    p = sb_str(b, p, cap, "\n[LZ77 TOKENS (first 48): (dist, len, next)]\n  ");
    int lshow = ag_min(vz.lz_tok_count, 48);
    for (int i = 0; i < lshow; ++i) {
        const LzToken *tk = &vz.lz_toks[i];
        p = sb_ch(b, p, cap, '(');
        p = sb_i64(b, p, cap, tk->dist);
        p = sb_ch(b, p, cap, ',');
        p = sb_i64(b, p, cap, tk->len);
        p = sb_ch(b, p, cap, ',');
        if (tk->has_next) {
            char nb[6];
            format_sym_short(tk->next, nb);
            p = sb_str(b, p, cap, nb);
        } else {
            p = sb_str(b, p, cap, "EOF");
        }
        p = sb_str(b, p, cap, ") ");
        if ((i & 3) == 3) p = sb_str(b, p, cap, "\n  ");
    }

    p = sb_str(b, p, cap, "\n\n[RLE PACKETS (first 48)]\n");
    int rshow = ag_min(vz.rle_pkt_count, 48);
    for (int i = 0; i < rshow; ++i) {
        const RlePacket *pk = &vz.rle_pkts[i];
        p = sb_str(b, p, cap, pk->is_run ? "  RUN " : "  LIT ");
        p = sb_i64(b, p, cap, pk->src_len);
        if (pk->is_run) {
            char sb[6];
            format_sym_short(pk->byte_val, sb);
            p = sb_str(b, p, cap, "x ");
            p = sb_str(b, p, cap, sb);
            p = sb_str(b, p, cap, " -> 2B\n");
        } else {
            p = sb_str(b, p, cap, "B -> ");
            p = sb_i64(b, p, cap, pk->enc_len);
            p = sb_str(b, p, cap, "B\n");
        }
    }

    char path[96];
    long rc = save_versioned_file("/home/user/compression", ".txt",
                                  b, (unsigned)p, path, (int)sizeof(path));
    if (rc > 0) {
        char msg[88];
        int mp = 0;
        mp = sb_str(msg, mp, (int)sizeof(msg), "Saved ");
        mp = sb_str(msg, mp, (int)sizeof(msg), path);
        mp = sb_str(msg, mp, (int)sizeof(msg), " (");
        mp = sb_i64(msg, mp, (int)sizeof(msg), rc);
        sb_str(msg, mp, (int)sizeof(msg), "B)");
        vz_toast(msg, AG_OK, now_ms);
    } else {
        vz_toast("Export compression.txt failed (VibeFS)", AG_DANGER, now_ms);
    }
}

/* Forward declaration for BMP screenshot capture */
static int render_frame(int clicked, int mx, int my, unsigned long now_ms);

static void export_screenshot_bmp(unsigned long now_ms) {
    render_frame(0, -1, -1, now_ms);
    char path[96];
    long rc = -VIBE_EEXIST;
    for (int n = 1; n <= 99; ++n) {
        make_versioned_path(path, (int)sizeof(path), "/home/user/vibezip", ".bmp", n);
        rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
        if (rc != -VIBE_EEXIST) break;
    }
    if (rc > 54) {
        char msg[88];
        int mp = 0;
        mp = sb_str(msg, mp, (int)sizeof(msg), "Saved ");
        mp = sb_str(msg, mp, (int)sizeof(msg), path);
        mp = sb_str(msg, mp, (int)sizeof(msg), " (");
        mp = sb_i64(msg, mp, (int)sizeof(msg), rc);
        sb_str(msg, mp, (int)sizeof(msg), "B)");
        vz_toast(msg, AG_OK, now_ms);
    } else {
        vz_toast("Export vibezip.bmp failed (VibeFS)", AG_DANGER, now_ms);
    }
}

/* -------------------------------------------------------------------------
 * UI Primitive Helpers
 * ------------------------------------------------------------------------- */
static void draw_badge(int x, int y, int w, int h, const char *txt, unsigned col) {
    ag_panel(x, y, w, h, ag_blend(VZ_WELL, col, 44), col);
    int tw = ag_slen(txt) * 6;
    int tx = x + (w - tw) / 2;
    if (tx < x + 3) tx = x + 3;
    ag_text_clip(tx, y + (h - 7) / 2, w - 6, txt, col);
}

static void draw_newline_glyph(int x, int y, unsigned col) {
    /* Tiny 5x7 return-arrow glyph for '\n' inside live text tape */
    ag_rect(x + 3, y + 1, 1, 4, col);
    ag_rect(x + 1, y + 4, 3, 1, col);
    ag_px(x + 2, y + 3, col);
    ag_px(x + 2, y + 5, col);
}

/* -------------------------------------------------------------------------
 * SECTION 1: Compression Ratio Benchmark Dashboard (y = 79..163)
 * ------------------------------------------------------------------------- */
static void render_benchmark_dashboard(int clicked, int mx, int my) {
    ag_panel(6, 79, 628, 84, AG_PANEL, AG_BORDER);

    /* Dashboard Header (y = 82..94) */
    ag_text(12, 83, "COMPRESSION BENCHMARK", VZ_CYAN);

    /* Winner Pill */
    char win[36];
    int wp = 0;
    unsigned wcol = VZ_EMERALD;
    if (vz.input_len == 0) {
        ag_scpy(win, "IDLE", (int)sizeof(win));
        wcol = AG_MUTED;
    } else {
        int b_idx = vz.best_algo;
        int b_pct = vz.target_pct_x10[b_idx];
        const char *bname = (b_idx == 1) ? "RLE" : (b_idx == 2 ? "LZ77" : "HUFFMAN");
        if (b_pct >= 1000) {
            wp = sb_str(win, wp, (int)sizeof(win), "INCOMPRESSIBLE (");
            wp = sb_u64_fixed(win, wp, (int)sizeof(win), (vu_u64)b_pct, 1);
            sb_str(win, wp, (int)sizeof(win), "%)");
            wcol = VZ_ROSE;
        } else {
            wp = sb_str(win, wp, (int)sizeof(win), "BEST: ");
            wp = sb_str(win, wp, (int)sizeof(win), bname);
            wp = sb_str(win, wp, (int)sizeof(win), " (");
            wp = sb_u64_fixed(win, wp, (int)sizeof(win), (vu_u64)b_pct, 1);
            sb_str(win, wp, (int)sizeof(win), "%)");
            wcol = (b_idx == 1) ? VZ_CYAN : (b_idx == 2 ? VZ_GOLD : VZ_VIOLET);
        }
    }
    ag_text(148, 83, win, wcol);

    /* Shannon Entropy & Per-Algo Verification Indicators on Right */
    char hinfo[48];
    int hp = 0;
    hp = sb_str(hinfo, hp, (int)sizeof(hinfo), "H=");
    hp = sb_u64_fixed(hinfo, hp, (int)sizeof(hinfo), (vu_u64)vz.shannon_milli, 3);
    sb_str(hinfo, hp, (int)sizeof(hinfo), " b/B");
    ag_text(340, 83, hinfo, VZ_EMERALD);

    ag_text(426, 83, vz.rle_ok  ? "RLE:OK"  : "RLE:ERR",  vz.rle_ok  ? AG_OK : AG_DANGER);
    ag_text(476, 83, vz.lz_ok   ? "LZ77:OK" : "LZ77:ERR", vz.lz_ok   ? AG_OK : AG_DANGER);
    ag_text(532, 83, vz.huff_ok ? "HUFF:OK" : "HUFF:ERR", vz.huff_ok ? AG_OK : AG_DANGER);

    /* 5 Animated Ratio Bars: Original, RLE, LZ77, Huffman, Shannon Limit */
    const char *labels[5] = { "Original", "RLE", "LZ77", "Huffman", "Shannon" };
    const unsigned base_cols[5] = { VZ_SLATE, VZ_CYAN, VZ_GOLD, VZ_VIOLET, VZ_EMERALD };
    const int track_x = 68;
    const int track_w = 370; /* 300px == 100.0%, 370px == 123.3% */
    const int ref100_x = track_x + 300;

    for (int r = 0; r < 5; ++r) {
        int ry = 95 + r * 13;
        int is_best = (vz.input_len > 0 && r == vz.best_algo && vz.target_pct_x10[r] < 1000);
        int is_active_view =
            (r == 1 && vz.active_view == VIEW_RLE_BITS) ||
            (r == 2 && vz.active_view == VIEW_LZ77) ||
            (r == 3 && vz.active_view == VIEW_HUFFMAN);

        /* Clickable row jumps to algorithm deep-dive */
        if (clicked && r >= 1 && r <= 3 && ag_hit(mx, my, 10, ry, 620, 12)) {
            if (r == 1) { vz.active_view = VIEW_RLE_BITS; vz.bits_codec = BITS_RLE; }
            else if (r == 2) { vz.active_view = VIEW_LZ77; }
            else if (r == 3) { vz.active_view = VIEW_HUFFMAN; }
            vz.dirty = 1;
        }

        if (is_active_view) {
            ag_rect(9, ry, 58, 11, ag_blend(AG_PANEL, base_cols[r], 42));
        }
        ag_text(12, ry + 2, labels[r],
                is_best ? 0xffffffu : (is_active_view ? base_cols[r] : AG_TEXT));

        /* Track Well */
        ag_panel(track_x, ry, track_w, 11, VZ_WELL, is_active_view ? base_cols[r] : AG_BORDER);

        /* Subtle 25%, 50%, 75% grid ticks */
        ag_rect(track_x + 75,  ry + 1, 1, 9, 0x162033u);
        ag_rect(track_x + 150, ry + 1, 1, 9, 0x162033u);
        ag_rect(track_x + 225, ry + 1, 1, 9, 0x162033u);

        /* Animated Filled Bar */
        int pct10 = vz.anim_pct_x10[r];
        int bar_w = (pct10 * 300) / 1000;
        int overflow = 0;
        if (bar_w > track_w - 2) {
            bar_w = track_w - 2;
            overflow = 1;
        }
        if (pct10 > 0 && bar_w < 2) bar_w = 2;

        unsigned col = base_cols[r];
        if (r >= 1 && r <= 3 && vz.target_pct_x10[r] > 1000) {
            col = ag_blend(col, VZ_ROSE, 130);
        }

        if (bar_w > 0) {
            if (r == 3 && vz.huff_enc_len > 0) {
                /* Split Huffman bar into Payload (bright violet) + Codebook Header (dimmer) */
                int pay_w = (bar_w * vz.huff_payload_bytes) / ag_max(vz.huff_enc_len, 1);
                pay_w = ag_clamp(pay_w, 1, bar_w);
                ag_rect(track_x + 1, ry + 1, pay_w, 9, col);
                if (bar_w > pay_w) {
                    ag_rect(track_x + 1 + pay_w, ry + 1, bar_w - pay_w, 9,
                            ag_blend(VZ_WELL, col, 110));
                    /* Hatch marks on header portion */
                    for (int hx = track_x + 1 + pay_w; hx < track_x + 1 + bar_w; hx += 4) {
                        ag_rect(hx, ry + 1, 1, 9, ag_blend(VZ_WELL, col, 65));
                    }
                }
            } else {
                ag_rect(track_x + 1, ry + 1, bar_w, 9, col);
                if (is_best) {
                    ag_rect(track_x + 1, ry + 1, bar_w, 2, 0xffffffu);
                }
            }
            if (overflow) {
                ag_char(track_x + track_w - 8, ry + 2, '+', 0xffffffu, 1);
            }
        }

        /* Vertical 100% Baseline Marker */
        if ((r & 1) == 0) ag_rect(ref100_x, ry, 1, 11, 0x64748bu);
        else              ag_rect(ref100_x, ry + 2, 1, 7, 0x64748bu);

        /* Right Telemetry: Exact Size, Ratio %, Savings Delta */
        char stat[40];
        int sp = 0;
        if (r == 0) {
            sp = sb_i64(stat, sp, (int)sizeof(stat), vz.input_len);
            sp = sb_str(stat, sp, (int)sizeof(stat), " B");
            ag_text(444, ry + 2, stat, AG_TEXT);
            ag_text(496, ry + 2, vz.input_len > 0 ? "100.0%" : "  0.0%", AG_MUTED);
            ag_text(544, ry + 2, "baseline", AG_MUTED);
        } else if (r == 4) {
            sp = sb_u64_fixed(stat, sp, (int)sizeof(stat), (vu_u64)vz.shannon_bytes_x10, 1);
            sp = sb_str(stat, sp, (int)sizeof(stat), "B");
            ag_text(444, ry + 2, stat, VZ_EMERALD);

            sp = 0;
            sp = sb_u64_fixed(stat, sp, (int)sizeof(stat), (vu_u64)vz.target_pct_x10[4], 1);
            sb_ch(stat, sp, (int)sizeof(stat), '%');
            ag_text(496, ry + 2, stat, VZ_EMERALD);
            ag_text(544, ry + 2, "theory min", AG_MUTED);
        } else {
            int sz = (r == 1) ? vz.rle_enc_len : (r == 2 ? vz.lz_enc_len : vz.huff_enc_len);
            sp = sb_i64(stat, sp, (int)sizeof(stat), sz);
            sp = sb_str(stat, sp, (int)sizeof(stat), " B");
            ag_text(444, ry + 2, stat, is_best ? 0xffffffu : base_cols[r]);

            int tp = vz.target_pct_x10[r];
            sp = 0;
            sp = sb_u64_fixed(stat, sp, (int)sizeof(stat), (vu_u64)tp, 1);
            sb_ch(stat, sp, (int)sizeof(stat), '%');
            ag_text(496, ry + 2, stat, tp > 1000 ? VZ_ROSE : (is_best ? AG_OK : AG_TEXT));

            /* Exact tenth-percent delta vs original */
            int delta_x10 = tp - 1000;
            sp = 0;
            if (vz.input_len == 0) {
                sb_str(stat, sp, (int)sizeof(stat), "--");
            } else if (delta_x10 < 0) {
                sp = sb_ch(stat, sp, (int)sizeof(stat), '-');
                sp = sb_u64_fixed(stat, sp, (int)sizeof(stat), (vu_u64)(-delta_x10), 1);
                sb_str(stat, sp, (int)sizeof(stat), "% save");
            } else if (delta_x10 > 0) {
                sp = sb_ch(stat, sp, (int)sizeof(stat), '+');
                sp = sb_u64_fixed(stat, sp, (int)sizeof(stat), (vu_u64)delta_x10, 1);
                sb_str(stat, sp, (int)sizeof(stat), "% grow");
            } else {
                sb_str(stat, sp, (int)sizeof(stat), " 0.0% same");
            }
            ag_text(544, ry + 2, stat, delta_x10 < 0 ? AG_OK : (delta_x10 > 0 ? VZ_ROSE : AG_MUTED));
        }
    }
}

/* -------------------------------------------------------------------------
 * DEEP-DIVE VIEW 1: Visual Canonical Huffman Binary Tree & Bit-Code Table
 * ------------------------------------------------------------------------- */
static int huff_is_ancestor(int anc, int desc) {
    int cur = desc;
    int guard = 0;
    while (cur >= 0 && guard++ < HUFF_MAX_NODES) {
        if (cur == anc) return 1;
        cur = vz.huff_tree[cur].parent;
    }
    return 0;
}

static void render_view_huffman(int clicked, int mx, int my) {
    /* Left Card: Visual Canonical Huffman Binary Tree (x=10..418, y=169..336) */
    int tx = 10, ty = 169, tw = 408, th = 167;
    ag_panel(tx, ty, tw, th, AG_PANEL, AG_BORDER);
    ag_text(tx + 6, ty + 5, "CANONICAL HUFFMAN TREE", VZ_VIOLET);

    char tmeta[44];
    int mp = 0;
    mp = sb_str(tmeta, mp, (int)sizeof(tmeta), "N=");
    mp = sb_i64(tmeta, mp, (int)sizeof(tmeta), vz.huff_node_count);
    mp = sb_str(tmeta, mp, (int)sizeof(tmeta), " D=");
    mp = sb_i64(tmeta, mp, (int)sizeof(tmeta), vz.huff_max_depth);
    mp = sb_str(tmeta, mp, (int)sizeof(tmeta), " Avg=");
    mp = sb_u64_fixed(tmeta, mp, (int)sizeof(tmeta), (vu_u64)((vz.huff_avg_milli + 5) / 10), 2);
    sb_ch(tmeta, mp, (int)sizeof(tmeta), 'b');
    ag_text(tx + 146, ty + 5, tmeta, AG_MUTED);

    /* Zoom Back / Root controls when zoomed into a subtree */
    if (vz.huff_view_root != vz.huff_root && vz.huff_root >= 0) {
        if (ag_button(tx + tw - 84, ty + 2, 36, 13, "Up", 0, VZ_CYAN, clicked, mx, my)) {
            int par = vz.huff_tree[vz.huff_view_root].parent;
            vz.huff_view_root = (par >= 0) ? par : vz.huff_root;
            vz.dirty = 1;
        }
        if (ag_button(tx + tw - 44, ty + 2, 40, 13, "Root", 0, VZ_VIOLET, clicked, mx, my)) {
            vz.huff_view_root = vz.huff_root;
            vz.dirty = 1;
        }
    } else {
        ag_text(tx + tw - 88, ty + 5, "0=L  1=R", VZ_CYAN);
    }

    /* Tree Canvas Well (x=14..414, y=185..332, w=400, h=147) */
    int cx = tx + 4, cy = ty + 16, cw = tw - 8, ch = th - 20;
    ag_panel(cx, cy, cw, ch, VZ_WELL, AG_BORDER);

    int sel_leaf = -1;
    if (vz.huff_sym_count > 0 && vz.huff_sel_row >= 0 && vz.huff_sel_row < vz.huff_sym_count) {
        sel_leaf = vz.huff_table[vz.huff_sel_row].leaf_node;
    }

    if (vz.huff_root < 0 || vz.huff_node_count <= 0) {
        ag_text(cx + 120, cy + 68, "Type text to build Huffman tree", AG_MUTED);
    } else {
        /* Bounded frontier expansion (up to 15 bottom slots, depth <= 6) */
        const int max_slots = 15;
        const int max_rel_depth = 6;
        vu_u8 expanded[HUFF_MAX_NODES];
        vu_memset(expanded, 0, sizeof(expanded));

        int vroot = vz.huff_view_root;
        if (vroot < 0 || vroot >= vz.huff_node_count) vroot = vz.huff_root;
        int base_depth = vz.huff_tree[vroot].depth;

        int frontier[32];
        int fcount = 1;
        frontier[0] = vroot;

        for (;;) {
            int best_fi = -1;
            int best_score = 1000000;
            for (int fi = 0; fi < fcount; ++fi) {
                int u = frontier[fi];
                const HuffNode *nd = &vz.huff_tree[u];
                if (nd->sym >= 0) continue; /* leaf */
                int rel_d = nd->depth - base_depth;
                if (rel_d >= max_rel_depth) continue;
                int add = ((nd->left >= 0) ? 1 : 0) + ((nd->right >= 0) ? 1 : 0) - 1;
                if (fcount + add > max_slots) continue;

                /* Prioritize selected path first, then shallowest depth, then higher weight */
                int on_sel = (sel_leaf >= 0 && huff_is_ancestor(u, sel_leaf)) ? 1 : 0;
                int score = (on_sel ? 0 : 10000) + rel_d * 500 - ag_min(nd->weight, 400);
                if (score < best_score) {
                    best_score = score;
                    best_fi = fi;
                }
            }
            if (best_fi < 0) break;

            int u = frontier[best_fi];
            expanded[u] = 1;
            const HuffNode *nd = &vz.huff_tree[u];
            /* Replace frontier[best_fi] in-place with left/right children preserving in-order */
            int ins[2];
            int in_n = 0;
            if (nd->left >= 0)  ins[in_n++] = nd->left;
            if (nd->right >= 0) ins[in_n++] = nd->right;
            if (in_n == 0) break;

            int shift = in_n - 1;
            if (shift > 0) {
                for (int k = fcount - 1; k > best_fi; --k) {
                    frontier[k + shift] = frontier[k];
                }
            }
            for (int k = 0; k < in_n; ++k) {
                frontier[best_fi + k] = ins[k];
            }
            fcount += shift;
        }

        /* Collect all visible nodes in BFS order */
        int vis_nodes[64];
        int vis_n = 0;
        vis_nodes[vis_n++] = vroot;
        int max_vis_d = 0;
        for (int q = 0; q < vis_n && vis_n < 62; ++q) {
            int u = vis_nodes[q];
            int rd = vz.huff_tree[u].depth - base_depth;
            if (rd > max_vis_d) max_vis_d = rd;
            if (expanded[u]) {
                if (vz.huff_tree[u].left >= 0 && vis_n < 64) {
                    vis_nodes[vis_n++] = vz.huff_tree[u].left;
                }
                if (vz.huff_tree[u].right >= 0 && vis_n < 64) {
                    vis_nodes[vis_n++] = vz.huff_tree[u].right;
                }
            }
        }

        /* Compute X and Y coordinates */
        int nx[HUFF_MAX_NODES];
        int ny[HUFF_MAX_NODES];
        int usable_w = cw - 36;
        for (int fi = 0; fi < fcount; ++fi) {
            int u = frontier[fi];
            if (fcount <= 1) nx[u] = cx + cw / 2;
            else             nx[u] = cx + 18 + (fi * usable_w) / (fcount - 1);
        }

        int level_h = (max_vis_d > 0) ? ag_min(23, 102 / max_vis_d) : 22;
        for (int q = vis_n - 1; q >= 0; --q) {
            int u = vis_nodes[q];
            int rd = vz.huff_tree[u].depth - base_depth;
            ny[u] = cy + 14 + rd * level_h;
            if (expanded[u]) {
                int l = vz.huff_tree[u].left;
                int r = vz.huff_tree[u].right;
                if (l >= 0 && r >= 0) nx[u] = (nx[l] + nx[r]) / 2;
                else if (l >= 0)      nx[u] = nx[l];
                else if (r >= 0)      nx[u] = nx[r];
            }
        }

        /* Pass 1: Draw tree edges with '0' (left/cyan) and '1' (right/violet) labels */
        for (int q = 0; q < vis_n; ++q) {
            int u = vis_nodes[q];
            if (!expanded[u]) continue;
            int children[2] = { vz.huff_tree[u].left, vz.huff_tree[u].right };
            for (int side = 0; side < 2; ++side) {
                int c = children[side];
                if (c < 0) continue;
                int on_sel = (sel_leaf >= 0 && huff_is_ancestor(c, sel_leaf));
                unsigned ecol = on_sel ? VZ_GOLD : (side == 0 ? 0x2299c9u : 0x8b5cf6u);
                ag_line(nx[u], ny[u], nx[c], ny[c], ecol);
                if (on_sel) {
                    ag_line(nx[u] + 1, ny[u], nx[c] + 1, ny[c], VZ_GOLD);
                }
                /* Tiny edge bit label near midpoint */
                int ex = (nx[u] * 2 + nx[c] * 3) / 5;
                int ey = (ny[u] * 2 + ny[c] * 3) / 5;
                ag_rect(ex - 2, ey - 3, 7, 8, VZ_WELL);
                ag_char(ex - 1, ey - 3, side == 0 ? '0' : '1',
                        on_sel ? VZ_GOLD : (side == 0 ? VZ_CYAN : VZ_VIOLET), 1);
            }
        }

        /* Pass 2: Draw nodes on top of edges + handle interactive click */
        for (int q = 0; q < vis_n; ++q) {
            int u = vis_nodes[q];
            const HuffNode *nd = &vz.huff_tree[u];
            int px = nx[u];
            int py = ny[u];
            int on_sel = (sel_leaf >= 0 && huff_is_ancestor(u, sel_leaf));

            if (nd->sym >= 0) {
                /* Leaf Badge */
                int bw = 22, bh = 18;
                int bx = ag_clamp(px - bw / 2, cx + 2, cx + cw - bw - 2);
                int by = ag_clamp(py - 7, cy + 2, cy + ch - bh - 12);
                int is_sel = (u == sel_leaf);
                unsigned bg = is_sel ? VZ_GOLD_DIM : 0x102235u;
                unsigned bd = is_sel ? VZ_GOLD : VZ_CYAN;
                ag_panel(bx, by, bw, bh, bg, bd);

                char sym_c[4];
                format_sym_compact((vu_u8)nd->sym, sym_c);
                int sw = ag_slen(sym_c) * 6;
                ag_text(bx + (bw - sw) / 2, by + 2, sym_c, is_sel ? VZ_GOLD : 0xffffffu);

                char cnt_s[8];
                ag_int_str(cnt_s, nd->weight);
                int cw_t = ag_slen(cnt_s) * 6;
                ag_text_clip(bx + ag_max(1, (bw - cw_t) / 2), by + 10, bw - 2, cnt_s,
                             is_sel ? 0xfef08au : AG_MUTED);

                if (clicked && ag_hit(mx, my, bx, by, bw, bh)) {
                    for (int ti = 0; ti < vz.huff_sym_count; ++ti) {
                        if (vz.huff_table[ti].leaf_node == u) {
                            vz.huff_sel_row = ti;
                            if (ti < vz.huff_table_scroll) vz.huff_table_scroll = ti;
                            else if (ti >= vz.huff_table_scroll + 10) vz.huff_table_scroll = ti - 9;
                            vz.dirty = 1;
                            break;
                        }
                    }
                }
            } else if (!expanded[u]) {
                /* Collapsed Subtree Pill (clickable to zoom in!) */
                int bw = 24, bh = 18;
                int bx = ag_clamp(px - bw / 2, cx + 2, cx + cw - bw - 2);
                int by = ag_clamp(py - 7, cy + 2, cy + ch - bh - 12);
                unsigned bg = on_sel ? VZ_GOLD_DIM : VZ_VIOLET_D;
                unsigned bd = on_sel ? VZ_GOLD : VZ_VIOLET;
                ag_panel(bx, by, bw, bh, bg, bd);

                char lbl[8];
                int lp = 0;
                lp = sb_ch(lbl, lp, (int)sizeof(lbl), '+');
                sb_i64(lbl, lp, (int)sizeof(lbl), nd->leaf_count);
                int lw = ag_slen(lbl) * 6;
                ag_text_clip(bx + ag_max(1, (bw - lw) / 2), by + 2, bw - 2, lbl,
                             on_sel ? VZ_GOLD : VZ_VIOLET);

                char ws[8];
                ag_int_str(ws, nd->weight);
                int ww = ag_slen(ws) * 6;
                ag_text_clip(bx + ag_max(1, (bw - ww) / 2), by + 10, bw - 2, ws, AG_MUTED);

                if (clicked && ag_hit(mx, my, bx, by, bw, bh)) {
                    vz.huff_view_root = u;
                    vz.dirty = 1;
                }
            } else {
                /* Expanded Internal Node Circle */
                int r = (u == vroot) ? 7 : 5;
                ag_fill_circle(px, py, r, on_sel ? VZ_GOLD_DIM : AG_PANEL2);
                ag_circle(px, py, r, on_sel ? VZ_GOLD : (u == vroot ? VZ_VIOLET : AG_BORDER2));
                if (u == vroot) {
                    char rw[8];
                    ag_int_str(rw, nd->weight);
                    ag_text(px + 10, py - 3, rw, VZ_VIOLET);
                }
            }
        }

        /* Bottom Legend / Selected Path Readout inside Tree Well */
        ag_rect(cx + 1, cy + ch - 12, cw - 2, 11, 0x0c121eu);
        ag_rect(cx + 1, cy + ch - 12, cw - 2, 1, AG_BORDER);
        if (vz.huff_sym_count > 0 && vz.huff_sel_row < vz.huff_sym_count) {
            const HuffSym *hs = &vz.huff_table[vz.huff_sel_row];
            char leg[72];
            int lp = 0;
            char sb[6];
            format_sym_short((vu_u8)hs->sym, sb);
            lp = sb_str(leg, lp, (int)sizeof(leg), "SEL ");
            lp = sb_str(leg, lp, (int)sizeof(leg), sb);
            lp = sb_str(leg, lp, (int)sizeof(leg), " cnt=");
            lp = sb_i64(leg, lp, (int)sizeof(leg), hs->freq);
            lp = sb_str(leg, lp, (int)sizeof(leg), " code=");
            for (int b = hs->code_len - 1; b >= 0; --b) {
                lp = sb_ch(leg, lp, (int)sizeof(leg), ((hs->code >> b) & 1u) ? '1' : '0');
            }
            lp = sb_str(leg, lp, (int)sizeof(leg), " (");
            lp = sb_i64(leg, lp, (int)sizeof(leg), hs->code_len);
            sb_str(leg, lp, (int)sizeof(leg), "b vs 8b)");
            ag_text_clip(cx + 6, cy + ch - 10, cw - 12, leg, VZ_GOLD);
        }
    }

    /* Right Card: Canonical Bit-Code Table (x=422..634, y=169..336, w=212) */
    int rx = 422, ry = 169, rw = 212, rh = 167;
    ag_panel(rx, ry, rw, rh, AG_PANEL, AG_BORDER);
    ag_text(rx + 6, ry + 5, "BIT-CODE TABLE", VZ_CYAN);

    if (ag_button(rx + rw - 52, ry + 2, 22, 13, "^", 0, AG_BORDER2, clicked, mx, my)) {
        if (vz.huff_table_scroll > 0) { --vz.huff_table_scroll; vz.dirty = 1; }
    }
    if (ag_button(rx + rw - 27, ry + 2, 22, 13, "v", 0, AG_BORDER2, clicked, mx, my)) {
        int max_s = ag_max(0, vz.huff_sym_count - 10);
        if (vz.huff_table_scroll < max_s) { ++vz.huff_table_scroll; vz.dirty = 1; }
    }

    /* Column Header */
    ag_rect(rx + 4, ry + 16, rw - 8, 11, 0x131b2bu);
    ag_text(rx + 7,  ry + 18, "SYM", AG_MUTED);
    ag_text(rx + 36, ry + 18, "CNT", AG_MUTED);
    ag_text(rx + 64, ry + 18, "B",   AG_MUTED);
    ag_text(rx + 80, ry + 18, "CANONICAL BITS", AG_MUTED);

    /* Rows Well (10 visible rows x 12px = 120px) */
    int tw_x = rx + 4, tw_y = ry + 28, tw_w = rw - 8, tw_h = 121;
    ag_panel(tw_x, tw_y, tw_w, tw_h, VZ_WELL, AG_BORDER);

    for (int r = 0; r < 10; ++r) {
        int idx = vz.huff_table_scroll + r;
        if (idx >= vz.huff_sym_count) break;
        const HuffSym *hs = &vz.huff_table[idx];
        int row_y = tw_y + 1 + r * 12;
        int is_sel = (idx == vz.huff_sel_row);

        if (clicked && ag_hit(mx, my, tw_x + 1, row_y, tw_w - 2, 12)) {
            vz.huff_sel_row = idx;
            vz.huff_view_root = vz.huff_root; /* return to root so path lights up */
            vz.dirty = 1;
            is_sel = 1;
        }

        if (is_sel) {
            ag_rect(tw_x + 1, row_y, tw_w - 2, 11, VZ_GOLD_DIM);
            ag_rect(tw_x + 1, row_y, 2, 11, VZ_GOLD);
        } else if (r & 1) {
            ag_rect(tw_x + 1, row_y, tw_w - 2, 11, 0x0c111cu);
        }

        char sb[6];
        format_sym_short((vu_u8)hs->sym, sb);
        ag_text(tw_x + 4, row_y + 2, sb, is_sel ? VZ_GOLD : 0xffffffu);

        char num[10];
        ag_int_str(num, hs->freq);
        ag_text(tw_x + 33, row_y + 2, num, AG_TEXT);

        ag_int_str(num, hs->code_len);
        ag_text(tw_x + 60, row_y + 2, num, AG_MUTED);

        /* Color-coded binary code bits (0=cyan, 1=violet) */
        int bx = tw_x + 76;
        int max_bits = ag_min(hs->code_len, 19);
        for (int b = 0; b < max_bits; ++b) {
            int bit = (int)((hs->code >> (hs->code_len - 1 - b)) & 1u);
            ag_char(bx + b * 6, row_y + 2, bit ? '1' : '0',
                    is_sel ? (bit ? 0xfde047u : 0xffffffu)
                           : (bit ? VZ_VIOLET : VZ_CYAN), 1);
        }
    }

    /* Footer: Codebook Header vs Payload Breakdown */
    char hf[40];
    int fp = 0;
    fp = sb_str(hf, fp, (int)sizeof(hf), "Hdr:");
    fp = sb_i64(hf, fp, (int)sizeof(hf), vz.huff_hdr_bytes);
    fp = sb_str(hf, fp, (int)sizeof(hf), "B Pay:");
    fp = sb_i64(hf, fp, (int)sizeof(hf), vz.huff_payload_bytes);
    fp = sb_str(hf, fp, (int)sizeof(hf), "B (");
    fp = sb_i64(hf, fp, (int)sizeof(hf), vz.huff_sym_count);
    sb_str(hf, fp, (int)sizeof(hf), " syms)");
    ag_text_clip(rx + 6, ry + rh - 13, rw - 12, hf, AG_MUTED);
}

/* -------------------------------------------------------------------------
 * DEEP-DIVE VIEW 2: LZ77 Sliding Window Match-Arcs & Token Ribbon
 * ------------------------------------------------------------------------- */
static void draw_match_arc(int x0, int x1, int y_base, int arc_h,
                           int clip_x0, int clip_x1, int clip_y0,
                           unsigned col, int thick) {
    int xm = (x0 + x1) / 2;
    int cy_ctrl = y_base - 2 * arc_h;
    int steps = ag_clamp(ag_abs(x1 - x0) / 4 + 10, 12, 56);
    int denom = steps * steps;

    int px_prev = x0, py_prev = y_base;
    for (int s = 1; s <= steps; ++s) {
        int u = steps - s;
        int w0 = u * u;
        int w1 = 2 * u * s;
        int w2 = s * s;
        int px = (w0 * x0 + w1 * xm + w2 * x1) / denom;
        int py = (w0 * y_base + w1 * cy_ctrl + w2 * y_base) / denom;
        int cpx = ag_clamp(px, clip_x0, clip_x1);
        int cpy = ag_clamp(py, clip_y0, y_base);
        int ppx = ag_clamp(px_prev, clip_x0, clip_x1);
        int ppy = ag_clamp(py_prev, clip_y0, y_base);
        ag_line(ppx, ppy, cpx, cpy, col);
        if (thick) {
            ag_line(ppx, ag_max(clip_y0, ppy - 1), cpx, ag_max(clip_y0, cpy - 1), col);
        }
        px_prev = px;
        py_prev = py;
    }

    /* Arrowhead pointing down onto target */
    int ax = ag_clamp(x1, clip_x0 + 2, clip_x1 - 2);
    ag_px(ax, y_base, col);
    ag_px(ax - 1, y_base - 1, col);
    ag_px(ax + 1, y_base - 1, col);
    if (thick) {
        ag_px(ax - 2, y_base - 2, col);
        ag_px(ax + 2, y_base - 2, col);
        ag_fill_circle(ag_clamp(x0, clip_x0 + 2, clip_x1 - 2), y_base - 1, 2, VZ_CYAN);
    }
}

static void render_view_lz77(int clicked, int mx, int my) {
    /* Top Card: Match-Arc Visualization & Character Tape (x=10..634, y=169..267, h=98) */
    int ax = 10, ay = 169, aw = 624, ah = 98;
    ag_panel(ax, ay, aw, ah, AG_PANEL, AG_BORDER);
    ag_text(ax + 6, ay + 5, "LZ77 SLIDING WINDOW MATCH ARCS", VZ_GOLD);

    char lzmeta[52];
    int mp = 0;
    mp = sb_str(lzmeta, mp, (int)sizeof(lzmeta), "W=512  Matches=");
    mp = sb_i64(lzmeta, mp, (int)sizeof(lzmeta), vz.lz_match_count);
    mp = sb_str(lzmeta, mp, (int)sizeof(lzmeta), "  Cov=");
    int cov = (vz.input_len > 0) ? (vz.lz_match_bytes * 100) / vz.input_len : 0;
    mp = sb_i64(lzmeta, mp, (int)sizeof(lzmeta), cov);
    sb_ch(lzmeta, mp, (int)sizeof(lzmeta), '%');
    ag_text(ax + 198, ay + 5, lzmeta, AG_MUTED);

    /* Navigation controls */
    if (ag_button(ax + aw - 186, ay + 2, 46, 13, "<Match", 0, VZ_GOLD, clicked, mx, my)) {
        for (int i = vz.lz_sel_tok - 1; i >= 0; --i) {
            if (vz.lz_toks[i].len >= LZ_MIN_MATCH) {
                lz_select_token_and_frame(i);
                break;
            }
        }
    }
    if (ag_button(ax + aw - 137, ay + 2, 46, 13, "Match>", 0, VZ_GOLD, clicked, mx, my)) {
        for (int i = vz.lz_sel_tok + 1; i < vz.lz_tok_count; ++i) {
            if (vz.lz_toks[i].len >= LZ_MIN_MATCH) {
                lz_select_token_and_frame(i);
                break;
            }
        }
    }
    if (ag_button(ax + aw - 84, ay + 2, 38, 13, "<<Pan", 0, AG_BORDER2, clicked, mx, my)) {
        vz.lz_scroll = ag_max(0, vz.lz_scroll - 24);
        vz.dirty = 1;
    }
    if (ag_button(ax + aw - 43, ay + 2, 38, 13, "Pan>>", 0, AG_BORDER2, clicked, mx, my)) {
        vz.lz_scroll = ag_min(ag_max(0, vz.input_len - 96), vz.lz_scroll + 24);
        vz.dirty = 1;
    }

    /* Arc Sky & Tape Well */
    int wx = ax + 4, wy = ay + 17, ww = aw - 8, wh = 77;
    ag_panel(wx, wy, ww, wh, VZ_WELL, AG_BORDER);

    const int tape_x = wx + 8;
    const int tape_y = wy + 57;
    const int vis_chars = 99;
    const int y_base = tape_y - 2;

    if (vz.input_len <= 0) {
        ag_text(wx + 210, wy + 34, "No input bytes to visualize", AG_MUTED);
    } else {
        /* 1. Draw all background match arcs overlapping the visible window */
        const unsigned bg_arc_cols[3] = { 0x1e4068u, 0x3b2860u, 0x184b44u };
        for (int i = 0; i < vz.lz_tok_count; ++i) {
            if (i == vz.lz_sel_tok) continue;
            const LzToken *tk = &vz.lz_toks[i];
            if (tk->len < LZ_MIN_MATCH) continue;
            int t_mid = (int)tk->src_pos + (int)tk->len / 2;
            int s_mid = t_mid - (int)tk->dist;
            if (t_mid < vz.lz_scroll - 4 || s_mid > vz.lz_scroll + vis_chars + 4) continue;

            int x0 = tape_x + (s_mid - vz.lz_scroll) * 6 + 3;
            int x1 = tape_x + (t_mid - vz.lz_scroll) * 6 + 3;
            if (x1 < wx + 4 || x1 > wx + ww - 4) continue;
            int draw_x0 = ag_max(x0, wx + 6);
            int span_px = ag_abs(x1 - draw_x0);
            int ah_px = ag_clamp(11 + span_px / 6, 12, 46);
            draw_match_arc(draw_x0, x1, y_base, ah_px,
                           wx + 4, wx + ww - 4, wy + 3, bg_arc_cols[i % 3], 0);
        }

        /* 2. Draw Selected Token's Glowing Arc + Apex Callout Badge */
        const LzToken *sel = (vz.lz_sel_tok >= 0 && vz.lz_sel_tok < vz.lz_tok_count)
                             ? &vz.lz_toks[vz.lz_sel_tok] : (const LzToken *)0;
        if (sel && sel->len >= LZ_MIN_MATCH) {
            int t_mid = (int)sel->src_pos + (int)sel->len / 2;
            int s_mid = t_mid - (int)sel->dist;
            int x0 = tape_x + (s_mid - vz.lz_scroll) * 6 + 3;
            int x1 = tape_x + (t_mid - vz.lz_scroll) * 6 + 3;
            int clipped_left = (x0 < wx + 8);
            int draw_x0 = ag_clamp(x0, wx + 8, wx + ww - 8);
            int draw_x1 = ag_clamp(x1, wx + 8, wx + ww - 8);
            int span_px = ag_abs(draw_x1 - draw_x0);
            int ah_px = ag_clamp(18 + span_px / 5, 20, 50);

            draw_match_arc(draw_x0, draw_x1, y_base, ah_px,
                           wx + 4, wx + ww - 4, wy + 3, VZ_GOLD, 1);

            /* Apex callout badge: (d=.., l=.., 'c') */
            char call[32];
            int cp = 0;
            if (clipped_left) cp = sb_str(call, cp, (int)sizeof(call), "<- ");
            cp = sb_str(call, cp, (int)sizeof(call), "d=");
            cp = sb_i64(call, cp, (int)sizeof(call), sel->dist);
            cp = sb_str(call, cp, (int)sizeof(call), " L=");
            cp = sb_i64(call, cp, (int)sizeof(call), sel->len);
            if (sel->has_next) {
                char nb[6];
                format_sym_short(sel->next, nb);
                cp = sb_ch(call, cp, (int)sizeof(call), ' ');
                sb_str(call, cp, (int)sizeof(call), nb);
            } else {
                sb_str(call, cp, (int)sizeof(call), " EOF");
            }
            int cw_b = ag_slen(call) * 6 + 8;
            int bx = ag_clamp((draw_x0 + draw_x1) / 2 - cw_b / 2, wx + 4, wx + ww - cw_b - 4);
            int by = ag_clamp(y_base - ah_px - 6, wy + 2, y_base - 14);
            ag_panel(bx, by, cw_b, 12, 0x161206u, VZ_GOLD);
            ag_text(bx + 4, by + 3, call, VZ_GOLD);
        } else if (sel) {
            /* Highlight literal token position with emerald pointer */
            int lx = tape_x + ((int)sel->src_pos - vz.lz_scroll) * 6 + 2;
            if (lx >= wx + 6 && lx <= wx + ww - 6) {
                ag_line(lx, y_base - 18, lx, y_base, VZ_EMERALD);
                ag_panel(ag_clamp(lx - 32, wx + 4, wx + ww - 72), y_base - 30, 68, 12,
                         VZ_EMERALD_D, VZ_EMERALD);
                char lb[16];
                char nb[6];
                format_sym_short(sel->next, nb);
                int lp = sb_str(lb, 0, (int)sizeof(lb), "LIT ");
                sb_str(lb, lp, (int)sizeof(lb), nb);
                ag_text(ag_clamp(lx - 28, wx + 8, wx + ww - 68), y_base - 27, lb, VZ_EMERALD);
            }
        }

        /* 3. Character Tape Strip (click any character to select its covering token!) */
        ag_rect(wx + 2, tape_y - 1, ww - 4, 17, 0x0c111bu);
        ag_rect(wx + 2, tape_y - 1, ww - 4, 1, AG_BORDER);

        /* Precompute match mask for visible chars */
        int vis_end = ag_min(vz.input_len, vz.lz_scroll + vis_chars);
        int sel_s0 = -1, sel_s1 = -1, sel_t0 = -1, sel_t1 = -1, sel_nxt = -1;
        if (sel) {
            if (sel->len >= LZ_MIN_MATCH) {
                sel_t0 = (int)sel->src_pos;
                sel_t1 = sel_t0 + (int)sel->len;
                sel_s0 = sel_t0 - (int)sel->dist;
                sel_s1 = sel_s0 + (int)sel->len;
                if (sel->has_next) sel_nxt = sel_t1;
            } else {
                sel_nxt = (int)sel->src_pos;
            }
        }

        for (int i = vz.lz_scroll; i < vis_end; ++i) {
            int cx = tape_x + (i - vz.lz_scroll) * 6;
            int in_src = (i >= sel_s0 && i < sel_s1);
            int in_tgt = (i >= sel_t0 && i < sel_t1);
            int is_nxt = (i == sel_nxt);
            unsigned fg = AG_TEXT;

            if (in_tgt) {
                ag_rect(cx, tape_y, 6, 14, VZ_GOLD_DIM);
                ag_rect(cx, tape_y, 6, 1, VZ_GOLD);
                ag_rect(cx, tape_y + 13, 6, 1, VZ_GOLD);
                fg = 0xfef08au;
            } else if (in_src) {
                ag_rect(cx, tape_y, 6, 14, VZ_CYAN_DIM);
                ag_rect(cx, tape_y, 6, 1, VZ_CYAN);
                ag_rect(cx, tape_y + 13, 6, 1, VZ_CYAN);
                fg = 0xa5f3fcu;
            } else if (is_nxt) {
                ag_rect(cx, tape_y, 6, 14, VZ_EMERALD_D);
                ag_frame(cx, tape_y, 6, 14, VZ_EMERALD);
                fg = 0xa7f3d0u;
            }

            char ch = vz.input[i];
            if (ch == '\n') draw_newline_glyph(cx, tape_y + 3, VZ_CYAN);
            else if (ch >= 32 && ch <= 126) ag_char(cx, tape_y + 3, ch, fg, 1);
            else ag_char(cx, tape_y + 3, '.', AG_MUTED, 1);
        }

        /* Tape click selects covering LZ77 token */
        if (clicked && ag_hit(mx, my, tape_x, tape_y, vis_chars * 6, 15)) {
            int cidx = vz.lz_scroll + (mx - tape_x) / 6;
            if (cidx >= 0 && cidx < vz.input_len) {
                for (int ti = 0; ti < vz.lz_tok_count; ++ti) {
                    const LzToken *tk = &vz.lz_toks[ti];
                    int t_end = (int)tk->src_pos + (int)tk->len + (int)tk->has_next;
                    if (cidx >= (int)tk->src_pos && cidx < t_end) {
                        lz_select_token_and_frame(ti);
                        break;
                    }
                }
            }
        }

        /* Tape Legend in Top-Left of Sky */
        ag_rect(wx + 5, wy + 3, 6, 6, VZ_CYAN);
        ag_text(wx + 13, wy + 3, "Src", VZ_CYAN);
        ag_rect(wx + 37, wy + 3, 6, 6, VZ_GOLD);
        ag_text(wx + 45, wy + 3, "Match", VZ_GOLD);
        ag_rect(wx + 81, wy + 3, 6, 6, VZ_EMERALD);
        ag_text(wx + 89, wy + 3, "Next", VZ_EMERALD);
    }

    /* Bottom Card: LZ77 (distance, length, next) Token Ribbon (x=10..634, y=270..336, h=66) */
    int rx = 10, ry = 270, rw = 624, rh = 66;
    ag_panel(rx, ry, rw, rh, AG_PANEL, AG_BORDER);
    ag_text(rx + 6, ry + 5, "TOKEN RIBBON (dist,len,next)", VZ_CYAN);

    char rstat[56];
    int rp = 0;
    rp = sb_str(rstat, rp, (int)sizeof(rstat), "Toks:");
    rp = sb_i64(rstat, rp, (int)sizeof(rstat), vz.lz_tok_count);
    rp = sb_str(rstat, rp, (int)sizeof(rstat), "  Lit:");
    rp = sb_i64(rstat, rp, (int)sizeof(rstat), vz.lz_lit_count);
    rp = sb_str(rstat, rp, (int)sizeof(rstat), "  Bits:");
    sb_i64(rstat, rp, (int)sizeof(rstat), vz.lz_total_bits);
    ag_text(rx + 186, ry + 5, rstat, AG_MUTED);

    if (ag_button(rx + rw - 84, ry + 2, 38, 13, "<Prev", 0, AG_BORDER2, clicked, mx, my)) {
        vz.lz_ribbon_scroll = ag_max(0, vz.lz_ribbon_scroll - 6);
        vz.dirty = 1;
    }
    if (ag_button(rx + rw - 43, ry + 2, 38, 13, "Next>", 0, AG_BORDER2, clicked, mx, my)) {
        int max_rs = ag_max(0, vz.lz_tok_count - 12);
        vz.lz_ribbon_scroll = ag_min(max_rs, vz.lz_ribbon_scroll + 6);
        vz.dirty = 1;
    }

    /* 2 rows x 6 clickable token cards */
    int gx = rx + 5, gy = ry + 18;
    const int card_w = 100, card_h = 20, gap_x = 3, gap_y = 3;
    for (int slot = 0; slot < 12; ++slot) {
        int ti = vz.lz_ribbon_scroll + slot;
        if (ti >= vz.lz_tok_count) break;
        const LzToken *tk = &vz.lz_toks[ti];
        int row = slot / 6;
        int col = slot % 6;
        int cx = gx + col * (card_w + gap_x);
        int cy = gy + row * (card_h + gap_y);
        int is_match = (tk->len >= LZ_MIN_MATCH);
        int is_sel = (ti == vz.lz_sel_tok);

        unsigned bg = is_sel ? (is_match ? 0x4b3508u : 0x113647u)
                             : (is_match ? 0x1c170au : VZ_WELL);
        unsigned bd = is_sel ? 0xffffffu : (is_match ? VZ_GOLD : AG_BORDER);
        ag_panel(cx, cy, card_w, card_h, bg, bd);

        /* Index tag + (d,l,next) triple */
        char lbl[22];
        int lp = 0;
        lp = sb_ch(lbl, lp, (int)sizeof(lbl), '(');
        lp = sb_i64(lbl, lp, (int)sizeof(lbl), tk->dist);
        lp = sb_ch(lbl, lp, (int)sizeof(lbl), ',');
        lp = sb_i64(lbl, lp, (int)sizeof(lbl), tk->len);
        lp = sb_ch(lbl, lp, (int)sizeof(lbl), ',');
        if (tk->has_next) {
            char nb[6];
            format_sym_short(tk->next, nb);
            lp = sb_str(lbl, lp, (int)sizeof(lbl), nb);
        } else {
            lp = sb_str(lbl, lp, (int)sizeof(lbl), "EOF");
        }
        sb_ch(lbl, lp, (int)sizeof(lbl), ')');
        ag_text_clip(cx + 4, cy + 3, card_w - 8, lbl,
                     is_match ? VZ_GOLD : AG_TEXT);

        /* Sub-line: input offset & bit cost */
        char sub[20];
        int sp = 0;
        sp = sb_ch(sub, sp, (int)sizeof(sub), '#');
        sp = sb_i64(sub, sp, (int)sizeof(sub), ti);
        sp = sb_str(sub, sp, (int)sizeof(sub), " @");
        sp = sb_i64(sub, sp, (int)sizeof(sub), tk->src_pos);
        sp = sb_ch(sub, sp, (int)sizeof(sub), ' ');
        sp = sb_i64(sub, sp, (int)sizeof(sub), tk->bit_len);
        sb_ch(sub, sp, (int)sizeof(sub), 'b');
        ag_text_clip(cx + 4, cy + 12, card_w - 8, sub, AG_MUTED);

        if (clicked && ag_hit(mx, my, cx, cy, card_w, card_h)) {
            lz_select_token_and_frame(ti);
        }
    }
}

/* -------------------------------------------------------------------------
 * DEEP-DIVE VIEW 3: RLE Packet Inspector & Live Bitstream Preview
 * ------------------------------------------------------------------------- */
static void render_view_rle_bits(int clicked, int mx, int my) {
    /* Left Panel: RLE Packet Decomposition (x=10..314, y=169..336, w=304, h=167) */
    int lx = 10, ly = 169, lw = 304, lh = 167;
    ag_panel(lx, ly, lw, lh, AG_PANEL, AG_BORDER);
    ag_text(lx + 6, ly + 5, "RLE PACKETS (PACKBITS)", VZ_CYAN);

    char rmeta[32];
    int mp = 0;
    mp = sb_str(rmeta, mp, (int)sizeof(rmeta), "Run:");
    mp = sb_i64(rmeta, mp, (int)sizeof(rmeta), vz.rle_run_count);
    mp = sb_str(rmeta, mp, (int)sizeof(rmeta), " Lit:");
    sb_i64(rmeta, mp, (int)sizeof(rmeta), vz.rle_lit_count);
    ag_text(lx + 146, ly + 5, rmeta, AG_MUTED);

    if (ag_button(lx + lw - 52, ly + 2, 22, 13, "^", 0, AG_BORDER2, clicked, mx, my)) {
        if (vz.rle_pkt_scroll > 0) { --vz.rle_pkt_scroll; vz.dirty = 1; }
    }
    if (ag_button(lx + lw - 27, ly + 2, 22, 13, "v", 0, AG_BORDER2, clicked, mx, my)) {
        int max_p = ag_max(0, vz.rle_pkt_count - 10);
        if (vz.rle_pkt_scroll < max_p) { ++vz.rle_pkt_scroll; vz.dirty = 1; }
    }

    int pw_x = lx + 4, pw_y = ly + 17, pw_w = lw - 8, pw_h = 123;
    ag_panel(pw_x, pw_y, pw_w, pw_h, VZ_WELL, AG_BORDER);

    if (vz.rle_pkt_count == 0) {
        ag_text(pw_x + 76, pw_y + 54, "No RLE packets (empty)", AG_MUTED);
    } else {
        for (int r = 0; r < 10; ++r) {
            int pi = vz.rle_pkt_scroll + r;
            if (pi >= vz.rle_pkt_count) break;
            const RlePacket *pk = &vz.rle_pkts[pi];
            int row_y = pw_y + 2 + r * 12;

            if (r & 1) ag_rect(pw_x + 1, row_y, pw_w - 2, 11, 0x0c111cu);

            if (pk->is_run) {
                ag_panel(pw_x + 3, row_y + 1, 24, 9, VZ_CYAN_DIM, VZ_CYAN);
                ag_text(pw_x + 6, row_y + 2, "RUN", VZ_CYAN);

                char desc[44];
                int dp = 0;
                char sb[6];
                format_sym_short(pk->byte_val, sb);
                dp = sb_i64(desc, dp, (int)sizeof(desc), pk->src_len);
                dp = sb_str(desc, dp, (int)sizeof(desc), "x ");
                dp = sb_str(desc, dp, (int)sizeof(desc), sb);
                dp = sb_str(desc, dp, (int)sizeof(desc), " [");
                dp = sb_hex8(desc, dp, (int)sizeof(desc), vz.rle_enc[pk->enc_pos]);
                dp = sb_ch(desc, dp, (int)sizeof(desc), ' ');
                dp = sb_hex8(desc, dp, (int)sizeof(desc), vz.rle_enc[pk->enc_pos + 1]);
                sb_ch(desc, dp, (int)sizeof(desc), ']');
                ag_text_clip(pw_x + 31, row_y + 2, 184, desc, AG_TEXT);

                char sav[18];
                int sp = sb_i64(sav, 0, (int)sizeof(sav), pk->src_len);
                sp = sb_str(sav, sp, (int)sizeof(sav), "B->2B");
                ag_text(pw_x + 220, row_y + 2, sav, AG_OK);
            } else {
                ag_panel(pw_x + 3, row_y + 1, 24, 9, VZ_GOLD_DIM, VZ_GOLD);
                ag_text(pw_x + 6, row_y + 2, "LIT", VZ_GOLD);

                char desc[44];
                int dp = 0;
                dp = sb_i64(desc, dp, (int)sizeof(desc), pk->src_len);
                dp = sb_str(desc, dp, (int)sizeof(desc), "B \"");
                int snip = ag_min((int)pk->src_len, 14);
                for (int k = 0; k < snip; ++k) {
                    vu_u8 b = (vu_u8)vz.input[pk->src_pos + k];
                    dp = sb_ch(desc, dp, (int)sizeof(desc), (b >= 32 && b <= 126) ? (char)b : '.');
                }
                if (pk->src_len > 14) dp = sb_str(desc, dp, (int)sizeof(desc), "..");
                sb_ch(desc, dp, (int)sizeof(desc), '"');
                ag_text_clip(pw_x + 31, row_y + 2, 184, desc, AG_MUTED);

                char sav[18];
                int sp = sb_i64(sav, 0, (int)sizeof(sav), pk->src_len);
                sp = sb_str(sav, sp, (int)sizeof(sav), "->");
                sp = sb_i64(sav, sp, (int)sizeof(sav), pk->enc_len);
                sb_ch(sav, sp, (int)sizeof(sav), 'B');
                ag_text(pw_x + 220, row_y + 2, sav, VZ_GOLD);
            }
        }
    }

    /* RLE Run Coverage Mini-Bar at bottom of Left Card */
    int cov_w = lw - 12;
    int run_w = (vz.input_len > 0) ? (vz.rle_run_bytes * cov_w) / vz.input_len : 0;
    ag_panel(lx + 6, ly + lh - 22, cov_w, 8, VZ_WELL, AG_BORDER);
    if (run_w > 0) ag_rect(lx + 7, ly + lh - 21, ag_min(run_w, cov_w - 2), 6, VZ_CYAN);
    if (cov_w - 2 > run_w) {
        ag_rect(lx + 7 + run_w, ly + lh - 21, cov_w - 2 - run_w, 6, VZ_GOLD_DIM);
    }
    char rf[52];
    int rfp = 0;
    rfp = sb_str(rf, rfp, (int)sizeof(rf), "RunBytes:");
    rfp = sb_i64(rf, rfp, (int)sizeof(rf), vz.rle_run_bytes);
    rfp = sb_ch(rf, rfp, (int)sizeof(rf), '/');
    rfp = sb_i64(rf, rfp, (int)sizeof(rf), vz.input_len);
    rfp = sb_str(rf, rfp, (int)sizeof(rf), "  MaxRun:");
    sb_i64(rf, rfp, (int)sizeof(rf), vz.rle_max_run);
    ag_text(lx + 6, ly + lh - 11, rf, AG_MUTED);

    /* Right Panel: Live Encoded Bitstream & Hex Inspector (x=318..634, y=169..336) */
    int rx = 318, ry = 169, rw = 316, rh = 167;
    ag_panel(rx, ry, rw, rh, AG_PANEL, AG_BORDER);
    ag_text(rx + 6, ry + 5, "BITSTREAM", VZ_EMERALD);

    const char *cnames[3] = { "RLE", "LZ77", "HUFF" };
    const unsigned ccols[3] = { VZ_CYAN, VZ_GOLD, VZ_VIOLET };
    for (int c = 0; c < 3; ++c) {
        if (ag_button(rx + 68 + c * 42, ry + 2, 39, 13, cnames[c],
                      vz.bits_codec == c, ccols[c], clicked, mx, my)) {
            vz.bits_codec = c;
            vz.bits_byte_scroll = 0;
            vz.dirty = 1;
        }
    }

    const vu_u8 *enc_ptr = vz.rle_enc;
    int enc_len = vz.rle_enc_len;
    int hdr_bytes = 0;
    int dec_ok = vz.rle_ok;
    vu_u32 dec_crc = vz.rle_dec_crc;
    if (vz.bits_codec == BITS_LZ77) {
        enc_ptr = vz.lz_enc;
        enc_len = vz.lz_enc_len;
        hdr_bytes = (enc_len >= 2) ? 2 : 0;
        dec_ok = vz.lz_ok;
        dec_crc = vz.lz_dec_crc;
    } else if (vz.bits_codec == BITS_HUFF) {
        enc_ptr = vz.huff_enc;
        enc_len = vz.huff_enc_len;
        hdr_bytes = vz.huff_hdr_bytes;
        dec_ok = vz.huff_ok;
        dec_crc = vz.huff_dec_crc;
    }

    if (ag_button(rx + rw - 52, ry + 2, 22, 13, "^", 0, AG_BORDER2, clicked, mx, my)) {
        vz.bits_byte_scroll = ag_max(0, vz.bits_byte_scroll - 8);
        vz.dirty = 1;
    }
    if (ag_button(rx + rw - 27, ry + 2, 22, 13, "v", 0, AG_BORDER2, clicked, mx, my)) {
        int max_bs = ag_max(0, enc_len - 24);
        vz.bits_byte_scroll = ag_min(max_bs, vz.bits_byte_scroll + 8);
        vz.dirty = 1;
    }

    /* Section A: Binary Bitstream Box (first 160 payload/wire bits) */
    int bx = rx + 4, by = ry + 17, bw = rw - 8, bh = 58;
    ag_panel(bx, by, bw, bh, VZ_WELL, AG_BORDER);
    ag_text(bx + 4, by + 3,
            vz.bits_codec == BITS_HUFF ? "HUFFMAN PAYLOAD BITS (COLOR=CODEWORD)"
                                       : "ENCODED BITSTREAM (MSB FIRST)",
            AG_MUTED);

    if (enc_len <= 0) {
        ag_text(bx + 90, by + 26, "(0 bits)", AG_MUTED);
    } else if (vz.bits_codec == BITS_HUFF && vz.huff_payload_bits > 0) {
        /* Render Huffman payload bits colored by alternating codeword! */
        int max_show_bits = ag_min(vz.huff_payload_bits, 192);
        int span_i = 0;
        for (int b = 0; b < max_show_bits; ++b) {
            while (span_i + 1 < vz.huff_span_count &&
                   b >= (int)vz.huff_spans[span_i].bit_start + (int)vz.huff_spans[span_i].bit_len) {
                ++span_i;
            }
            int abs_bit = vz.huff_hdr_bytes * 8 + b;
            int bit = (vz.huff_enc[abs_bit >> 3] >> (7 - (abs_bit & 7))) & 1;
            int row = b / 48;
            int col = b % 48;
            unsigned bcol;
            if (span_i & 1) bcol = bit ? VZ_VIOLET : 0x5b3a8cu;
            else            bcol = bit ? VZ_CYAN   : 0x245d75u;
            ag_char(bx + 5 + col * 6, by + 13 + row * 11, bit ? '1' : '0', bcol, 1);
        }
    } else {
        /* Render RLE or LZ77 raw encoded bits grouped in 8-bit bytes (4 rows x 5 bytes = 160 bits) */
        int max_bytes = ag_min(enc_len, 20);
        for (int bi = 0; bi < max_bytes; ++bi) {
            int row = bi / 5;
            int col = bi % 5;
            int gx = bx + 5 + col * 59;
            int gy = by + 13 + row * 11;
            vu_u8 val = enc_ptr[bi];
            int is_hdr = (bi < hdr_bytes);
            for (int bit = 7; bit >= 0; --bit) {
                int on = (val >> bit) & 1;
                unsigned c = is_hdr ? (on ? VZ_GOLD : 0x624d1cu)
                                    : (on ? ccols[vz.bits_codec] : 0x2d3b52u);
                ag_char(gx + (7 - bit) * 6, gy, on ? '1' : '0', c, 1);
            }
        }
    }

    /* Section B: Encoded Hex Dump (5 rows x 12 bytes = 60 bytes per page) */
    int hx = rx + 4, hy = ry + 78, hw = rw - 8, hh = 64;
    ag_panel(hx, hy, hw, hh, VZ_WELL, AG_BORDER);
    char htitle[40];
    int htp = sb_str(htitle, 0, (int)sizeof(htitle), "HEX WIRE BYTES (");
    htp = sb_i64(htitle, htp, (int)sizeof(htitle), enc_len);
    sb_str(htitle, htp, (int)sizeof(htitle), " B)");
    ag_text(hx + 4, hy + 3, htitle, AG_MUTED);

    for (int row = 0; row < 4; ++row) {
        int off = vz.bits_byte_scroll + row * 12;
        if (off >= enc_len) break;
        int gy = hy + 14 + row * 12;

        /* Offset */
        char ob[6];
        ob[0] = VZ_HEX_HI[(off >> 8) & 15];
        ob[1] = VZ_HEX_HI[(off >> 4) & 15];
        ob[2] = VZ_HEX_HI[off & 15];
        ob[3] = ':';
        ob[4] = 0;
        ag_text(hx + 4, gy, ob, AG_MUTED);

        for (int c = 0; c < 12 && off + c < enc_len; ++c) {
            int bi = off + c;
            vu_u8 v = enc_ptr[bi];
            int gx = hx + 32 + c * 22;
            unsigned col = (bi < hdr_bytes) ? VZ_GOLD
                         : ((c & 1) ? ccols[vz.bits_codec] : AG_TEXT);
            ag_char(gx,     gy, VZ_HEX_HI[v >> 4], col, 1);
            ag_char(gx + 6, gy, VZ_HEX_HI[v & 15], col, 1);
        }
    }

    /* Section C: Round-Trip Verification Proof Footer */
    int vx = rx + 4, vy = ry + 145, vw = rw - 8, vh = 18;
    ag_panel(vx, vy, vw, vh, dec_ok ? VZ_EMERALD_D : VZ_ROSE_DIM,
             dec_ok ? AG_OK : AG_DANGER);
    char proof[56];
    int pp = 0;
    pp = sb_str(proof, pp, (int)sizeof(proof), dec_ok ? "DECODE: EXACT MATCH  CRC=" : "DECODE: MISMATCH  CRC=");
    pp = sb_hex32(proof, pp, (int)sizeof(proof), dec_crc);
    ag_text_clip(vx + 6, vy + 5, vw - 12, proof, dec_ok ? VZ_EMERALD : VZ_ROSE);
}

/* -------------------------------------------------------------------------
 * Master Frame Renderer (640 x 360)
 * ------------------------------------------------------------------------- */
static int render_frame(int clicked, int mx, int my, unsigned long now_ms) {
    int want_quit = 0;
    int blink_on = ((now_ms / 450ul) & 1ul) == 0ul;
    int all_ok = vz.rle_ok && vz.lz_ok && vz.huff_ok;

    ag_clear(AG_BG);

    /* 1. Top Studio Header Bar (y = 0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x0f1726u, 0x1a2640u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, VZ_CYAN);
    ag_text(14, 8, "VibeZip", AG_TEXT);

    /* Live Verification Status Badge */
    draw_badge(62, 4, 126, 16,
               all_ok ? "DECODE: EXACT MATCH" : "DECODE: MISMATCH!",
               all_ok ? AG_OK : AG_DANGER);

    /* 3 Deep-Dive Mode Tabs */
    if (ag_button(196, 3, 84, 18, "H:Huff Tree",
                  vz.active_view == VIEW_HUFFMAN, VZ_VIOLET, clicked, mx, my)) {
        vz.active_view = VIEW_HUFFMAN;
        vz.editing = 0;
        vz.dirty = 1;
    }
    if (ag_button(283, 3, 84, 18, "L:LZ77 Arcs",
                  vz.active_view == VIEW_LZ77, VZ_GOLD, clicked, mx, my)) {
        vz.active_view = VIEW_LZ77;
        vz.editing = 0;
        vz.dirty = 1;
    }
    if (ag_button(370, 3, 84, 18, "B:RLE/Bits",
                  vz.active_view == VIEW_RLE_BITS, VZ_CYAN, clicked, mx, my)) {
        vz.active_view = VIEW_RLE_BITS;
        vz.editing = 0;
        vz.dirty = 1;
    }

    /* Export & Quit Buttons */
    if (ag_button(462, 3, 53, 18, "e:Txt", 0, AG_ACCENT, clicked, mx, my)) {
        vz.editing = 0;
        export_report_txt(now_ms);
    }
    if (ag_button(518, 3, 53, 18, "s:Bmp", 0, AG_OK, clicked, mx, my)) {
        vz.editing = 0;
        export_screenshot_bmp(now_ms);
    }
    if (ag_button(574, 3, 60, 18, "Quit", 0, AG_DANGER, clicked, mx, my)) {
        want_quit = 1;
    }

    /* 2. Row 2: 5 Benchmark Corpus Presets + Live Editable Input Box (y=26..76) */
    ag_panel(6, 26, 628, 50, AG_PANEL, vz.editing ? VZ_CYAN : AG_BORDER);
    ag_text(11, 34, "CORPUS:", AG_MUTED);

    const int px_pos[5] = { 56, 133, 218, 299, 376 };
    const int pw_pos[5] = { 74,  82,  78,  74,  86 };
    const unsigned pcols[5] = { VZ_CYAN, VZ_GOLD, VZ_VIOLET, VZ_EMERALD, VZ_ROSE };
    for (int i = 0; i < PRESET_COUNT; ++i) {
        if (ag_button(px_pos[i], 29, pw_pos[i], 17, vz_preset_btn[i],
                      vz.active_preset == i, pcols[i], clicked, mx, my)) {
            load_preset(i, 0);
            vz_toast(vz_preset_title[i], pcols[i], now_ms);
        }
    }

    if (ag_button(468, 29, 48, 17, "Edit", vz.editing, VZ_CYAN, clicked, mx, my)) {
        vz.editing ^= 1;
        vz.dirty = 1;
    }
    if (ag_button(519, 29, 54, 17, "Reset", 0, AG_ACCENT, clicked, mx, my)) {
        load_preset(vz.active_preset >= 0 ? vz.active_preset : PRESET_PROSE, 0);
        vz_toast("Corpus reset to preset", AG_ACCENT, now_ms);
    }
    if (ag_button(576, 29, 52, 17, "Clear", 0, AG_DANGER, clicked, mx, my)) {
        vz.input[0] = 0;
        vz.input_len = 0;
        vz.cursor = 0;
        vz.input_scroll = 0;
        vz.active_preset = -1;
        vz.editing = 1;
        recompute_all(0);
    }

    /* Live Editable Input Text Well (x=10..514, y=50..72, w=504, h=22) */
    int ix = 10, iy = 50, iw = 504, ih = 22;
    ag_panel(ix, iy, iw, ih, vz.editing ? 0x0c1728u : VZ_WELL,
             vz.editing ? VZ_CYAN : AG_BORDER2);
    if (vz.editing) ag_rect(ix + 1, iy + 1, 2, ih - 2, VZ_CYAN);

    if (clicked && ag_hit(mx, my, ix, iy, iw, ih)) {
        vz.editing = 1;
        int col = (mx - (ix + 6) + 3) / 6;
        if (col < 0) col = 0;
        vz.cursor = ag_clamp(vz.input_scroll + col, 0, vz.input_len);
        clamp_ui_cursors();
        vz.dirty = 1;
    } else if (clicked && my >= 76) {
        vz.editing = 0;
    }

    const int vis_in_chars = 81;
    if (vz.input_len == 0 && !vz.editing) {
        ag_text(ix + 7, iy + 7, "Click here or press Enter to type custom text to compress...", AG_MUTED);
    } else {
        int end_i = ag_min(vz.input_len, vz.input_scroll + vis_in_chars);
        for (int i = vz.input_scroll; i < end_i; ++i) {
            int cx = ix + 6 + (i - vz.input_scroll) * 6;
            char ch = vz.input[i];
            if (ch == '\n') draw_newline_glyph(cx, iy + 7, VZ_CYAN);
            else if (ch >= 32 && ch <= 126) ag_char(cx, iy + 7, ch, AG_TEXT, 1);
            else ag_char(cx, iy + 7, '.', AG_MUTED, 1);
        }
        if (vz.input_scroll > 0) ag_rect(ix + 3, iy + 4, 2, ih - 8, VZ_GOLD);
        if (end_i < vz.input_len) ag_rect(ix + iw - 5, iy + 4, 2, ih - 8, VZ_GOLD);
        if (vz.editing && blink_on) {
            int rel = vz.cursor - vz.input_scroll;
            if (rel >= 0 && rel <= vis_in_chars) {
                ag_rect(ix + 5 + rel * 6, iy + 4, 2, ih - 8, VZ_CYAN);
            }
        }
    }

    /* Compact Input Telemetry Pill (x=518..630, y=50..72) */
    ag_panel(518, 50, 112, 22, VZ_WELL, AG_BORDER);
    char imeta[24];
    int ip = sb_i64(imeta, 0, (int)sizeof(imeta), vz.input_len);
    ip = sb_str(imeta, ip, (int)sizeof(imeta), "B | ");
    ip = sb_i64(imeta, ip, (int)sizeof(imeta), vz.unique_syms);
    sb_str(imeta, ip, (int)sizeof(imeta), " sym");
    int imw = ag_slen(imeta) * 6;
    ag_text_clip(518 + ag_max(4, (112 - imw) / 2), 57, 104, imeta, AG_TEXT);

    /* 3. Live Compression Ratio Comparison Dashboard (y=79..163) */
    render_benchmark_dashboard(clicked, mx, my);

    /* 4. Active Algorithm Deep-Dive Panel (y=166..339) */
    if (vz.active_view == VIEW_HUFFMAN) {
        render_view_huffman(clicked, mx, my);
    } else if (vz.active_view == VIEW_LZ77) {
        render_view_lz77(clicked, mx, my);
    } else {
        render_view_rle_bits(clicked, mx, my);
    }

    /* 5. Bottom Status Bar (y=342..359) */
    ag_rect(0, AG_H - 18, AG_W, 18, 0x0b1019u);
    ag_rect(0, AG_H - 18, AG_W, 1, AG_BORDER);

    int show_toast = (vz.toast[0] != 0 && now_ms < vz.toast_until_ms);
    if (show_toast) {
        ag_text_clip(8, AG_H - 12, 500, vz.toast, vz.toast_color);
    } else if (vz.editing) {
        ag_text_clip(8, AG_H - 12, 500,
                     "EDITING: Type ASCII  Backspace=Del  Ctrl+U=Clear  Enter=Done  Esc=Quit",
                     VZ_CYAN);
    } else {
        const char *hint = "1-5:Presets  H/L/B:Views  Enter/Click:Edit  [/]:Step  e:Txt  s:Bmp  Esc:Quit";
        if (vz.active_view == VIEW_HUFFMAN) {
            hint = "1-5:Presets  H/L/B:Views  Click leaf/[+K]:Zoom  0:Root  [/]:Sym  Esc:Quit";
        } else if (vz.active_view == VIEW_LZ77) {
            hint = "1-5:Presets  H/L/B:Views  Click tape/token  n:NextMatch  [/]:Step  Esc:Quit";
        } else {
            hint = "1-5:Presets  H/L/B:Views  n:Switch Bits(RLE/LZ77/HUFF)  e:Txt  s:Bmp  Esc:Quit";
        }
        ag_text_clip(8, AG_H - 12, 500, hint, AG_MUTED);
    }

    char rbadge[20];
    if (vz.editing) {
        ag_scpy(rbadge, "[EDITING]", (int)sizeof(rbadge));
    } else {
        int rp = sb_str(rbadge, 0, (int)sizeof(rbadge), "CRC:");
        sb_hex32(rbadge, rp, (int)sizeof(rbadge), vz.input_crc);
    }
    int rw = ag_slen(rbadge) * 6;
    ag_text(AG_W - rw - 8, AG_H - 12, rbadge, vz.editing ? VZ_CYAN : AG_TEXT);

    return want_quit;
}

/* -------------------------------------------------------------------------
 * Keyboard & Live Text Input Handling
 * ------------------------------------------------------------------------- */
static void input_insert_char(char ch) {
    if (vz.input_len >= INPUT_MAX) return;
    for (int i = vz.input_len; i > vz.cursor; --i) {
        vz.input[i] = vz.input[i - 1];
    }
    vz.input[vz.cursor] = ch;
    vz.input_len += 1;
    vz.input[vz.input_len] = 0;
    vz.cursor += 1;
    vz.active_preset = -1;
    recompute_all(0);
}

static void input_backspace(void) {
    if (vz.cursor <= 0 || vz.input_len <= 0) return;
    for (int i = vz.cursor - 1; i < vz.input_len - 1; ++i) {
        vz.input[i] = vz.input[i + 1];
    }
    vz.input_len -= 1;
    vz.input[vz.input_len] = 0;
    vz.cursor -= 1;
    vz.active_preset = -1;
    recompute_all(0);
}

/* Returns 1 to quit */
static int handle_key(int k, unsigned long now_ms) {
    if (k == 27) return 1; /* Esc always exits cleanly */

    /* Ctrl+E (5) and Ctrl+S (19) work anytime */
    if (k == 5)  { export_report_txt(now_ms); return 0; }
    if (k == 19) { export_screenshot_bmp(now_ms); return 0; }

    /* Live Text Input Editing Mode */
    if (vz.editing) {
        if (k == '\n' || k == '\r' || k == '\t') {
            vz.editing = 0;
            vz.dirty = 1;
            return 0;
        }
        if (k == '\b' || k == 127) {
            input_backspace();
            return 0;
        }
        if (k == 21) { /* Ctrl+U: clear */
            vz.input[0] = 0;
            vz.input_len = 0;
            vz.cursor = 0;
            vz.input_scroll = 0;
            vz.active_preset = -1;
            recompute_all(0);
            return 0;
        }
        if (k == 1) { /* Ctrl+A: start */
            vz.cursor = 0;
            clamp_ui_cursors();
            vz.dirty = 1;
            return 0;
        }
        if (k >= 32 && k <= 126) {
            input_insert_char((char)k);
        }
        return 0;
    }

    /* Shortcut Mode */
    if (k >= '1' && k <= '5') {
        int idx = k - '1';
        load_preset(idx, 0);
        vz_toast(vz_preset_title[idx], VZ_CYAN, now_ms);
        return 0;
    }
    if (k == 'h' || k == 'H') { vz.active_view = VIEW_HUFFMAN;  vz.dirty = 1; return 0; }
    if (k == 'l' || k == 'L') { vz.active_view = VIEW_LZ77;     vz.dirty = 1; return 0; }
    if (k == 'b' || k == 'B' || k == 'r' || k == 'R') {
        vz.active_view = VIEW_RLE_BITS;
        vz.dirty = 1;
        return 0;
    }
    if (k == '\t') {
        vz.active_view = (vz.active_view + 1) % 3;
        vz.dirty = 1;
        return 0;
    }
    if (k == '\n' || k == '\r' || k == 'i' || k == '/') {
        vz.editing = 1;
        vz.dirty = 1;
        return 0;
    }
    if (k == 'e' || k == 'E') { export_report_txt(now_ms); return 0; }
    if (k == 's' || k == 'S') { export_screenshot_bmp(now_ms); return 0; }
    if (k == 'c' || k == 'C') {
        vz.input[0] = 0;
        vz.input_len = 0;
        vz.cursor = 0;
        vz.input_scroll = 0;
        vz.active_preset = -1;
        vz.editing = 1;
        recompute_all(0);
        return 0;
    }

    /* View-specific navigation */
    if (vz.active_view == VIEW_HUFFMAN) {
        if ((k == '[' || k == ',' || k == '-') && vz.huff_sym_count > 0) {
            vz.huff_sel_row = (vz.huff_sel_row + vz.huff_sym_count - 1) % vz.huff_sym_count;
            if (vz.huff_sel_row < vz.huff_table_scroll) vz.huff_table_scroll = vz.huff_sel_row;
            if (vz.huff_sel_row >= vz.huff_table_scroll + 10) vz.huff_table_scroll = vz.huff_sel_row - 9;
            vz.huff_view_root = vz.huff_root;
            vz.dirty = 1;
        } else if ((k == ']' || k == '.' || k == '+' || k == '=') && vz.huff_sym_count > 0) {
            vz.huff_sel_row = (vz.huff_sel_row + 1) % vz.huff_sym_count;
            if (vz.huff_sel_row < vz.huff_table_scroll) vz.huff_table_scroll = vz.huff_sel_row;
            if (vz.huff_sel_row >= vz.huff_table_scroll + 10) vz.huff_table_scroll = vz.huff_sel_row - 9;
            vz.huff_view_root = vz.huff_root;
            vz.dirty = 1;
        } else if (k == '0' || k == 't' || k == 'T') {
            vz.huff_view_root = vz.huff_root;
            vz.dirty = 1;
        }
    } else if (vz.active_view == VIEW_LZ77) {
        if ((k == '[' || k == ',' || k == '-') && vz.lz_tok_count > 0) {
            lz_select_token_and_frame((vz.lz_sel_tok + vz.lz_tok_count - 1) % vz.lz_tok_count);
        } else if ((k == ']' || k == '.' || k == '+' || k == '=') && vz.lz_tok_count > 0) {
            lz_select_token_and_frame((vz.lz_sel_tok + 1) % vz.lz_tok_count);
        } else if ((k == 'n' || k == 'N' || k == ' ') && vz.lz_tok_count > 0) {
            for (int step = 1; step <= vz.lz_tok_count; ++step) {
                int idx = (vz.lz_sel_tok + step) % vz.lz_tok_count;
                if (vz.lz_toks[idx].len >= LZ_MIN_MATCH) {
                    lz_select_token_and_frame(idx);
                    break;
                }
            }
        }
    } else {
        if (k == 'n' || k == 'N' || k == ' ') {
            vz.bits_codec = (vz.bits_codec + 1) % 3;
            vz.bits_byte_scroll = 0;
            vz.dirty = 1;
        } else if (k == '[' || k == ',' || k == '-') {
            vz.rle_pkt_scroll = ag_max(0, vz.rle_pkt_scroll - 5);
            vz.dirty = 1;
        } else if (k == ']' || k == '.' || k == '+' || k == '=') {
            vz.rle_pkt_scroll = ag_min(ag_max(0, vz.rle_pkt_count - 10), vz.rle_pkt_scroll + 5);
            vz.dirty = 1;
        }
    }
    return 0;
}

/* -------------------------------------------------------------------------
 * Buffer Allocation, CLI --help & --self-test
 * ------------------------------------------------------------------------- */
static int vz_alloc_buffers(void) {
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) return -VIBE_ENOMEM;
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) return -VIBE_ENOMEM;
    }
    if (!vz_report_buf) {
        vz_report_buf = (char *)vibe_alloc(REPORT_CAP);
        if (!vz_report_buf) return -VIBE_ENOMEM;
    }
    return 0;
}

static void init_app(int snap_bars) {
    vu_memset(&vz, 0, sizeof(vz));
    build_random_corpus();
    vz.active_view = VIEW_HUFFMAN;
    vz.bits_codec = BITS_HUFF;
    load_preset(PRESET_PROSE, snap_bars);
}

static void print_usage(void) {
    vibe_print(
        "VibeZip - Interactive Data Compression Algorithm Laboratory (640x360)\n"
        "Usage: vibezip [options]\n"
        "  (no args)     Launch 640x360 interactive compression lab\n"
        "  --self-test   Verify RLE, LZ77 & Canonical Huffman round-trips across\n"
        "                all 5 corpora, export /home/user/vibezip-test.bmp, exit 0\n"
        "  --help, -h    Show this help message\n"
        "\n"
        "Interactive Controls:\n"
        "  1..5          Switch Benchmark Corpus Preset (Runs/VibeOS/Prose/JSON/Random)\n"
        "  H / L / B     Deep-Dive Views: Huffman Tree / LZ77 Match Arcs / RLE & Bits\n"
        "  Enter / Click Edit live input string (recomputes & verifies on every key)\n"
        "  [ / ] / n     Step symbols, LZ77 tokens, or match arcs\n"
        "  e / Ctrl+E    Export report to /home/user/compression.txt\n"
        "  s / Ctrl+S    Export screenshot to /home/user/vibezip.bmp\n"
        "  Esc / Quit    Exit cleanly\n"
    );
}

static int verify_custom_case(const char *txt, const char *label) {
    ag_scpy(vz.input, txt, INPUT_MAX + 1);
    vz.input_len = (int)vu_strlen(vz.input);
    vz.active_preset = -1;
    recompute_all(1);
    if (!vz.rle_ok || !vz.lz_ok || !vz.huff_ok) {
        vibe_print("vibezip: FAIL (round-trip on ");
        vibe_print(label);
        vibe_print(")\n");
        return 0;
    }
    if (vz.rle_dec_crc != vz.input_crc ||
        vz.lz_dec_crc != vz.input_crc ||
        vz.huff_dec_crc != vz.input_crc) {
        vibe_print("vibezip: FAIL (CRC mismatch on ");
        vibe_print(label);
        vibe_print(")\n");
        return 0;
    }
    return 1;
}

static int run_self_test(void) {
    if (vz_alloc_buffers() < 0) {
        vibe_print("vibezip: FAIL (vibe_alloc)\n");
        return 1;
    }

    init_app(1);

    /* 1. Edge-case round-trips (empty, single char, uniform run, short text) */
    if (!verify_custom_case("", "empty")) return 1;
    if (!verify_custom_case("A", "single-char")) return 1;
    if (!verify_custom_case("ZZZZZZZZZZZZ", "single-symbol-run")) return 1;
    if (!verify_custom_case("abracadabra", "abracadabra")) return 1;

    /* 2. All 5 Benchmark Corpora: verify exact round-trip across ALL 3 algorithms */
    for (int p = 0; p < PRESET_COUNT; ++p) {
        load_preset(p, 1);

        if (!vz.rle_ok || vz.rle_dec_len != vz.input_len || vz.rle_dec_crc != vz.input_crc) {
            vibe_print("vibezip: FAIL (RLE round-trip preset)\n");
            return 1;
        }
        if (!vz.lz_ok || vz.lz_dec_len != vz.input_len || vz.lz_dec_crc != vz.input_crc) {
            vibe_print("vibezip: FAIL (LZ77 round-trip preset)\n");
            return 1;
        }
        if (!vz.huff_ok || vz.huff_dec_len != vz.input_len || vz.huff_dec_crc != vz.input_crc) {
            vibe_print("vibezip: FAIL (Huffman round-trip preset)\n");
            return 1;
        }

        /* Shannon Source Coding Theorem lower bound: H*N <= Huffman payload bits */
        if (vz.huff_payload_bits < vz.shannon_bits_floor) {
            vibe_print("vibezip: FAIL (Shannon lower bound invariant)\n");
            return 1;
        }

        /* Specific compression effectiveness guarantees */
        if (p == PRESET_RUNS) {
            if (vz.rle_enc_len >= vz.input_len) {
                vibe_print("vibezip: FAIL (RLE must beat raw on Repeated Runs)\n");
                return 1;
            }
        }
        if (p == PRESET_CODE || p == PRESET_JSON) {
            if (vz.lz_enc_len >= vz.input_len) {
                vibe_print("vibezip: FAIL (LZ77 must beat raw on structured code/JSON)\n");
                return 1;
            }
        }
        if (p == PRESET_PROSE) {
            if (vz.huff_enc_len >= vz.input_len) {
                vibe_print("vibezip: FAIL (Huffman must beat raw on English Prose)\n");
                return 1;
            }
        }
    }

    /* 3. Render all 3 views offscreen to verify zero rendering faults, finish on flagship view */
    load_preset(PRESET_JSON, 1);
    vz.active_view = VIEW_LZ77;
    render_frame(0, -1, -1, 0ul);

    load_preset(PRESET_RUNS, 1);
    vz.active_view = VIEW_RLE_BITS;
    vz.bits_codec = BITS_RLE;
    render_frame(0, -1, -1, 0ul);

    load_preset(PRESET_PROSE, 1);
    vz.active_view = VIEW_HUFFMAN;
    render_frame(0, -1, -1, 0ul);

    /* 4. Export /home/user/vibezip-test.bmp */
    const char *test_bmp = "/home/user/vibezip-test.bmp";
    long saved = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (saved == -VIBE_EEXIST) {
        saved = vibe_file_size(test_bmp);
    }
    if (saved <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
        vibe_print("vibezip: FAIL (save vibezip-test.bmp)\n");
        return 1;
    }

    vibe_print("vibezip: OK\n");
    return 0;
}

/* -------------------------------------------------------------------------
 * Main Entry Point
 * ------------------------------------------------------------------------- */
int main(int argc, char **argv) {
    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_usage();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        vibe_print("vibezip: unknown option: ");
        vibe_print(argv[i]);
        vibe_print("\n");
        print_usage();
        return 1;
    }

    if (vz_alloc_buffers() < 0) {
        vibe_print("vibezip: out of memory\n");
        return 1;
    }
    if (ag_init() < 0) {
        vibe_print("vibezip: failed to open 640x360 canvas\n");
        return 1;
    }

    init_app(1);

    int running = 1;
    unsigned long last_blink = 0;
    int had_toast = 0;

    while (running) {
        unsigned long now_ms = (unsigned long)vibe_clock_ms();

        /* Drain keyboard queue */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { running = 0; break; }
            if (k == 0) break;
            if (handle_key((int)k, now_ms)) { running = 0; break; }
            vz.dirty = 1;
        }
        if (!running) break;

        /* Poll next click */
        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            clicked = 1;
            mx = (int)vibe_mouse_x();
            my = (int)vibe_mouse_y();
            vz.dirty = 1;
        }

        /* Smoothly animate compression ratio bars toward targets */
        for (int i = 0; i < 5; ++i) {
            int diff = vz.target_pct_x10[i] - vz.anim_pct_x10[i];
            if (diff != 0) {
                int step = diff / 3;
                if (step == 0) step = (diff > 0) ? 1 : -1;
                vz.anim_pct_x10[i] += step;
                vz.dirty = 1;
            }
        }

        /* Caret blink & toast expiry */
        if (vz.editing) {
            unsigned long phase = now_ms / 450ul;
            if (phase != last_blink) {
                last_blink = phase;
                vz.dirty = 1;
            }
        }
        int cur_toast = (vz.toast[0] != 0 && now_ms < vz.toast_until_ms);
        if (cur_toast != had_toast) {
            had_toast = cur_toast;
            vz.dirty = 1;
        }

        if (vz.dirty || clicked) {
            int want_quit = render_frame(clicked, mx, my, now_ms);
            if (want_quit) break;
            if (clicked) {
                /* Re-render post-click state cleanly */
                render_frame(0, -1, -1, now_ms);
            }
            vz.dirty = 0;
            if (ag_present() < 0) break;
        }

        vibe_sleep(20);
    }

    return 0;
}
