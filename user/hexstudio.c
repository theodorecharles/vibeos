/* HexStudio — Interactive Hex Viewer/Editor, ELF64 Binary Inspector,
 * 256-Bin Byte-Frequency Histogram & IEEE CRC-32 Analyzer for VibeOS.
 * Native freestanding x86-64 ELF64 graphical application (640x360).
 * Zero host libc, pure integer math, bounded 64 KiB file inspection via
 * vibe_pread_file, live report (.txt) and 24-bit BMP capture export. */

#include "vibe_util.h"
#include "art_gfx.h"

#define HS_MAX_BYTES      65536u
#define HS_HEX_ROWS       20
#define HS_BYTES_PER_ROW  16u
#define HS_MAX_PHDRS      32
#define HS_ELF_VIS_ROWS   5
#define HS_PRESET_COUNT   4

/* Byte-class colors (matching Hex Grid, Data Inspector, and Histogram) */
#define HS_COL_NUL        0x5b6e8cu /* dim slate (legible on dark well) */
#define HS_COL_NUL_DIM    0x475569u /* deeper slate for hex 00 */
#define HS_COL_PRINT      0x38bdf8u /* bright cyan */
#define HS_COL_CTRL       0xf59e0bu /* amber */
#define HS_COL_HIGH       0xc084fcu /* violet */
#define HS_COL_MOD        0x22c55eu /* modified-byte emerald indicator */
#define HS_COL_EXEC       0xf43f5eu /* rose for executable badge */

/* ELF64 constants */
#define ELF_PT_LOAD       1u
#define ELF_PF_X          1u
#define ELF_PF_W          2u
#define ELF_PF_R          4u

enum {
    VIEW_HEX = 0,
    VIEW_ELF = 1,
    VIEW_STATS = 2
};

typedef struct {
    unsigned index;
    vu_u32   p_type;
    vu_u32   p_flags;
    vu_u64   p_offset;
    vu_u64   p_vaddr;
    vu_u64   p_paddr;
    vu_u64   p_filesz;
    vu_u64   p_memsz;
    vu_u64   p_align;
} HsPhdr;

typedef struct {
    int     is_elf;
    int     is_64;
    int     truncated_hdr;
    vu_u8   ei_class;
    vu_u8   ei_data;
    vu_u8   ei_version;
    vu_u8   ei_osabi;
    vu_u16  e_type;
    vu_u16  e_machine;
    vu_u32  e_version;
    vu_u64  e_entry;
    vu_u64  e_phoff;
    vu_u64  e_shoff;
    vu_u32  e_flags;
    vu_u16  e_ehsize;
    vu_u16  e_phentsize;
    vu_u16  e_phnum;
    vu_u16  e_shentsize;
    vu_u16  e_shnum;
    vu_u16  e_shstrndx;
    int     phdr_parsed;
    int     pt_load_count;
    HsPhdr  pt_loads[HS_MAX_PHDRS];
} HsElfInfo;

static const char *const hs_preset_paths[HS_PRESET_COUNT] = {
    "/bin/wc",
    "/bin/cc",
    "/share/help.vhb",
    "/home/user/notes.txt"
};

static const char *const hs_preset_labels[HS_PRESET_COUNT] = {
    "wc",
    "cc",
    "help.vhb",
    "notes.txt"
};

/* Q10 log2 lookup table: round(1024 * log2(1 + i/32)) for i = 0..32 */
static const unsigned short hs_log2_lut[33] = {
       0,   45,   90,  132,  174,  214,  254,  292,
     330,  366,  402,  436,  470,  504,  536,  568,
     599,  629,  659,  689,  717,  745,  773,  800,
     827,  853,  879,  904,  929,  953,  977, 1001,
    1024
};

static const char hs_hex_upper[16] = {
    '0','1','2','3','4','5','6','7','8','9','A','B','C','D','E','F'
};

/* Dynamically allocated buffers (zero static bloat in ELF) */
static vu_u8 *g_buf = (vu_u8 *)0;
static vu_u8 *g_orig = (vu_u8 *)0;

/* Application state */
static char          g_path[VIBE_PATH_MAX];
static char          g_arg_path[VIBE_PATH_MAX];
static char          g_format_name[32];
static unsigned long g_file_size = 0;
static unsigned      g_len = 0;
static int           g_truncated = 0;
static int           g_modified = 0;
static int           g_synthetic = 0;

static int           g_view = VIEW_HEX;
static unsigned      g_cursor = 0;
static unsigned      g_scroll_row = 0;
static int           g_edit_mode = 0;
static int           g_edit_low = 0; /* 0 = high nibble next, 1 = low nibble next */
static int           g_elf_scroll = 0;
static int           g_hist_sel = 0;
static int           g_hist_sqrt = 0; /* 0 = linear scale, 1 = sqrt scale */

/* Derived analytics */
static unsigned      g_hist[256];
static unsigned      g_hist_max = 0;
static int           g_peak_byte = 0;
static int           g_unique_bytes = 0;
static unsigned      g_cnt_nul = 0;
static unsigned      g_cnt_ctrl = 0;
static unsigned      g_cnt_print = 0;
static unsigned      g_cnt_high = 0;
static vu_u32        g_crc32 = 0;
static unsigned      g_entropy_x100 = 0;
static HsElfInfo     g_elf;

/* UI feedback state */
static char          g_status[112];
static char          g_toast[28];
static unsigned      g_toast_until = 0;

/* =========================================================================
 * Freestanding String & Formatting Helpers (zero libc)
 * ========================================================================= */

static void hs_cat(char *dst, int cap, const char *src) {
    if (!dst || !src || cap <= 0) return;
    int n = ag_slen(dst);
    int i = 0;
    while (src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    dst[n] = 0;
}

static void hs_cat_ch(char *dst, int cap, char c) {
    if (!dst || cap <= 1) return;
    int n = ag_slen(dst);
    if (n < cap - 1) {
        dst[n] = c;
        dst[n + 1] = 0;
    }
}

static void hs_cat_u64(char *dst, int cap, vu_u64 v) {
    char tmp[24];
    int n = 0;
    do {
        tmp[n++] = (char)('0' + (v % 10u));
        v /= 10u;
    } while (v && n < 23);
    while (n > 0) hs_cat_ch(dst, cap, tmp[--n]);
}

static void hs_cat_i64(char *dst, int cap, vu_i64 v) {
    if (v < 0) {
        hs_cat_ch(dst, cap, '-');
        hs_cat_u64(dst, cap, (vu_u64)(-(v + 1)) + 1u);
    } else {
        hs_cat_u64(dst, cap, (vu_u64)v);
    }
}

static void hs_cat_hex(char *dst, int cap, vu_u64 v, int width) {
    char tmp[16];
    int n = 0;
    do {
        tmp[n++] = hs_hex_upper[v & 15u];
        v >>= 4;
    } while (v && n < 16);
    while (n < width && n < 16) tmp[n++] = '0';
    while (n > 0) hs_cat_ch(dst, cap, tmp[--n]);
}

static void hs_cat_hex_compact(char *dst, int cap, vu_u64 v, int min_width) {
    hs_cat(dst, cap, "0x");
    hs_cat_hex(dst, cap, v, min_width);
}

static void hs_cat_pct_x10(char *dst, int cap, unsigned part, unsigned total) {
    unsigned tenths = 0;
    if (total > 0) {
        tenths = (unsigned)(((vu_u64)part * 1000u + (vu_u64)(total / 2u)) / (vu_u64)total);
        if (tenths > 1000u) tenths = 1000u;
    }
    hs_cat_u64(dst, cap, tenths / 10u);
    hs_cat_ch(dst, cap, '.');
    hs_cat_u64(dst, cap, tenths % 10u);
    hs_cat_ch(dst, cap, '%');
}

static void hs_set_status(const char *msg) {
    ag_scpy(g_status, msg, (int)sizeof(g_status));
}

static void hs_set_toast(const char *msg, unsigned now_ms) {
    ag_scpy(g_toast, msg, (int)sizeof(g_toast));
    g_toast_until = now_ms + 2500u;
}

static int hs_is_printable(vu_u8 b) {
    return b >= 0x20u && b <= 0x7eu;
}

static unsigned hs_byte_color(vu_u8 b, int bright_nul) {
    if (b == 0x00u) return bright_nul ? HS_COL_NUL : HS_COL_NUL_DIM;
    if (hs_is_printable(b)) return HS_COL_PRINT;
    if (b >= 0x80u) return HS_COL_HIGH;
    return HS_COL_CTRL;
}

static const char *hs_byte_class_name(vu_u8 b) {
    if (b == 0x00u) return "NUL";
    if (hs_is_printable(b)) return "ASCII";
    if (b >= 0x80u) return "HIGH";
    return "CTRL";
}

static void hs_byte_mnemonic(vu_u8 b, char out[8]) {
    if (b == 0x00u) { ag_scpy(out, "NUL", 8); return; }
    if (b == 0x09u) { ag_scpy(out, "TAB", 8); return; }
    if (b == 0x0au) { ag_scpy(out, "LF",  8); return; }
    if (b == 0x0du) { ag_scpy(out, "CR",  8); return; }
    if (b == 0x1bu) { ag_scpy(out, "ESC", 8); return; }
    if (b == 0x7fu) { ag_scpy(out, "DEL", 8); return; }
    if (hs_is_printable(b)) {
        out[0] = '\'';
        out[1] = (char)b;
        out[2] = '\'';
        out[3] = 0;
        return;
    }
    if (b < 0x20u) { ag_scpy(out, "CTL", 8); return; }
    ag_scpy(out, "HI", 8);
}

/* =========================================================================
 * Endian-Aware Unaligned Integer Readers
 * ========================================================================= */

static vu_u16 hs_rd16_le(const vu_u8 *p) {
    return (vu_u16)((vu_u16)p[0] | ((vu_u16)p[1] << 8));
}

static vu_u32 hs_rd32_le(const vu_u8 *p) {
    return (vu_u32)p[0] | ((vu_u32)p[1] << 8) |
           ((vu_u32)p[2] << 16) | ((vu_u32)p[3] << 24);
}

static vu_u64 hs_rd64_le(const vu_u8 *p) {
    return (vu_u64)hs_rd32_le(p) | ((vu_u64)hs_rd32_le(p + 4) << 32);
}

static vu_u16 hs_rd16_e(const vu_u8 *p, int be) {
    if (!be) return hs_rd16_le(p);
    return (vu_u16)(((vu_u16)p[0] << 8) | (vu_u16)p[1]);
}

static vu_u32 hs_rd32_e(const vu_u8 *p, int be) {
    if (!be) return hs_rd32_le(p);
    return ((vu_u32)p[0] << 24) | ((vu_u32)p[1] << 16) |
           ((vu_u32)p[2] << 8)  | (vu_u32)p[3];
}

static vu_u64 hs_rd64_e(const vu_u8 *p, int be) {
    if (!be) return hs_rd64_le(p);
    return ((vu_u64)hs_rd32_e(p, 1) << 32) | (vu_u64)hs_rd32_e(p + 4, 1);
}

static void hs_wr16_le(vu_u8 *p, vu_u16 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
}

static void hs_wr32_le(vu_u8 *p, vu_u32 v) {
    p[0] = (vu_u8)(v & 0xffu);
    p[1] = (vu_u8)((v >> 8) & 0xffu);
    p[2] = (vu_u8)((v >> 16) & 0xffu);
    p[3] = (vu_u8)((v >> 24) & 0xffu);
}

static void hs_wr64_le(vu_u8 *p, vu_u64 v) {
    hs_wr32_le(p, (vu_u32)(v & 0xffffffffu));
    hs_wr32_le(p + 4, (vu_u32)(v >> 32));
}

/* =========================================================================
 * Pure Integer Fixed-Point Log2 & Shannon Entropy
 * ========================================================================= */

static unsigned hs_log2_q10(unsigned x) {
    if (x <= 1u) return 0u;
    unsigned k = 0;
    unsigned tmp = x;
    while (tmp > 1u) { tmp >>= 1; ++k; }
    unsigned m = (k >= 10u) ? (x >> (k - 10u)) : (x << (10u - k));
    unsigned frac_m = m - 1024u; /* 0..1023 */
    unsigned idx = frac_m >> 5;  /* 0..31 */
    unsigned rem = frac_m & 31u;
    unsigned v0 = (unsigned)hs_log2_lut[idx];
    unsigned v1 = (unsigned)hs_log2_lut[idx + 1u];
    unsigned interp = v0 + (((v1 - v0) * rem) >> 5);
    return (k << 10) + interp;
}

/* =========================================================================
 * ELF64 Parser & Magic Classification
 * ========================================================================= */

static const char *hs_elf_type_name(vu_u16 t) {
    switch (t) {
    case 0: return "ET_NONE";
    case 1: return "ET_REL (Reloc)";
    case 2: return "ET_EXEC (Exec)";
    case 3: return "ET_DYN (Shared)";
    case 4: return "ET_CORE (Core)";
    default: return "ET_UNKNOWN";
    }
}

static const char *hs_elf_machine_name(vu_u16 m) {
    switch (m) {
    case 0:    return "None";
    case 3:    return "x86 (EM_386)";
    case 40:   return "ARM (EM_ARM)";
    case 62:   return "x86-64 (EM_X86_64)";
    case 183:  return "AArch64";
    case 243:  return "RISC-V";
    default:   return "Other";
    }
}

static const char *hs_elf_osabi_name(vu_u8 abi) {
    switch (abi) {
    case 0:  return "System V";
    case 3:  return "Linux";
    case 9:  return "FreeBSD";
    default: return "Custom";
    }
}

static void hs_parse_elf(void) {
    vu_memset(&g_elf, 0, sizeof(g_elf));
    if (!g_buf || g_len < 4u) return;
    if (g_buf[0] != 0x7fu || g_buf[1] != 'E' || g_buf[2] != 'L' || g_buf[3] != 'F')
        return;

    g_elf.is_elf = 1;
    if (g_len < 16u) {
        g_elf.truncated_hdr = 1;
        return;
    }

    g_elf.ei_class   = g_buf[4];
    g_elf.ei_data    = g_buf[5];
    g_elf.ei_version = g_buf[6];
    g_elf.ei_osabi   = g_buf[7];

    if (g_elf.ei_class != 2u) {
        /* Valid ELF magic, but ELF32 or unknown class */
        return;
    }

    g_elf.is_64 = 1;
    if (g_len < 64u) {
        g_elf.truncated_hdr = 1;
        return;
    }

    int be = (g_elf.ei_data == 2u) ? 1 : 0;
    g_elf.e_type      = hs_rd16_e(g_buf + 16, be);
    g_elf.e_machine   = hs_rd16_e(g_buf + 18, be);
    g_elf.e_version   = hs_rd32_e(g_buf + 20, be);
    g_elf.e_entry     = hs_rd64_e(g_buf + 24, be);
    g_elf.e_phoff     = hs_rd64_e(g_buf + 32, be);
    g_elf.e_shoff     = hs_rd64_e(g_buf + 40, be);
    g_elf.e_flags     = hs_rd32_e(g_buf + 48, be);
    g_elf.e_ehsize    = hs_rd16_e(g_buf + 52, be);
    g_elf.e_phentsize = hs_rd16_e(g_buf + 54, be);
    g_elf.e_phnum     = hs_rd16_e(g_buf + 56, be);
    g_elf.e_shentsize = hs_rd16_e(g_buf + 58, be);
    g_elf.e_shnum     = hs_rd16_e(g_buf + 60, be);
    g_elf.e_shstrndx  = hs_rd16_e(g_buf + 62, be);

    /* Parse Program Headers cleanly within loaded buffer bounds */
    if (g_elf.e_phoff > 0u && g_elf.e_phentsize >= 56u && g_elf.e_phnum > 0u) {
        unsigned lim = g_elf.e_phnum;
        if (lim > 128u) lim = 128u;
        for (unsigned i = 0; i < lim; ++i) {
            vu_u64 step = (vu_u64)i * (vu_u64)g_elf.e_phentsize;
            if (g_elf.e_phoff > (vu_u64)g_len) break;
            if (step > (vu_u64)g_len - g_elf.e_phoff) break;
            vu_u64 off = g_elf.e_phoff + step;
            if ((vu_u64)g_len - off < 56u) break;

            const vu_u8 *p = g_buf + (unsigned)off;
            vu_u32 p_type  = hs_rd32_e(p + 0,  be);
            vu_u32 p_flags = hs_rd32_e(p + 4,  be);
            vu_u64 p_off   = hs_rd64_e(p + 8,  be);
            vu_u64 p_vaddr = hs_rd64_e(p + 16, be);
            vu_u64 p_paddr = hs_rd64_e(p + 24, be);
            vu_u64 p_fsz   = hs_rd64_e(p + 32, be);
            vu_u64 p_msz   = hs_rd64_e(p + 40, be);
            vu_u64 p_align = hs_rd64_e(p + 48, be);

            g_elf.phdr_parsed++;
            if (p_type == ELF_PT_LOAD && g_elf.pt_load_count < HS_MAX_PHDRS) {
                HsPhdr *dst = &g_elf.pt_loads[g_elf.pt_load_count++];
                dst->index    = i;
                dst->p_type   = p_type;
                dst->p_flags  = p_flags;
                dst->p_offset = p_off;
                dst->p_vaddr  = p_vaddr;
                dst->p_paddr  = p_paddr;
                dst->p_filesz = p_fsz;
                dst->p_memsz  = p_msz;
                dst->p_align  = p_align;
            }
        }
    }

    if (g_elf_scroll > 0 && g_elf_scroll >= g_elf.pt_load_count)
        g_elf_scroll = 0;
}

static void hs_classify_magic(void) {
    if (g_len == 0u) {
        ag_scpy(g_format_name, "Empty File", (int)sizeof(g_format_name));
        return;
    }
    if (g_elf.is_elf) {
        if (g_elf.is_64 && !g_elf.truncated_hdr) {
            if (g_elf.e_machine == 62u)
                ag_scpy(g_format_name, "ELF64 x86-64", (int)sizeof(g_format_name));
            else
                ag_scpy(g_format_name, "ELF64 Binary", (int)sizeof(g_format_name));
        } else if (g_elf.ei_class == 1u) {
            ag_scpy(g_format_name, "ELF32 Binary", (int)sizeof(g_format_name));
        } else {
            ag_scpy(g_format_name, "ELF Header", (int)sizeof(g_format_name));
        }
        return;
    }
    if (g_len >= 8u && g_buf[0] == 0x89u && g_buf[1] == 'P' &&
        g_buf[2] == 'N' && g_buf[3] == 'G') {
        ag_scpy(g_format_name, "PNG Image", (int)sizeof(g_format_name));
        return;
    }
    if (g_len >= 2u && g_buf[0] == 'B' && g_buf[1] == 'M') {
        ag_scpy(g_format_name, "BMP Image", (int)sizeof(g_format_name));
        return;
    }
    if (g_len >= 12u && g_buf[0] == 'R' && g_buf[1] == 'I' &&
        g_buf[2] == 'F' && g_buf[3] == 'F' &&
        g_buf[8] == 'W' && g_buf[9] == 'A' && g_buf[10] == 'V' && g_buf[11] == 'E') {
        ag_scpy(g_format_name, "WAV Audio", (int)sizeof(g_format_name));
        return;
    }
    if (g_len >= 4u && g_buf[0] == 'V' && g_buf[1] == 'H' && g_buf[2] == 'B') {
        ag_scpy(g_format_name, "VHB Help Book", (int)sizeof(g_format_name));
        return;
    }
    /* Check if predominantly ASCII text (printable + whitespace) */
    int non_text = 0;
    unsigned sample = g_len < 512u ? g_len : 512u;
    for (unsigned i = 0; i < sample; ++i) {
        vu_u8 b = g_buf[i];
        if (b < 9u || (b > 13u && b < 32u) || b >= 127u) {
            non_text = 1;
            break;
        }
    }
    if (!non_text) {
        int plen = ag_slen(g_path);
        if (plen >= 4 && ag_streq(g_path + plen - 4, ".vhb"))
            ag_scpy(g_format_name, "VHB Document", (int)sizeof(g_format_name));
        else
            ag_scpy(g_format_name, "ASCII Text", (int)sizeof(g_format_name));
    } else {
        ag_scpy(g_format_name, "Binary Data", (int)sizeof(g_format_name));
    }
}

/* Recompute histogram, class breakdown, exact IEEE CRC-32, entropy, and ELF64 */
static void hs_analyze(void) {
    for (int i = 0; i < 256; ++i) g_hist[i] = 0u;
    g_hist_max = 0u;
    g_peak_byte = 0;
    g_unique_bytes = 0;
    g_cnt_nul = 0u;
    g_cnt_ctrl = 0u;
    g_cnt_print = 0u;
    g_cnt_high = 0u;

    for (unsigned i = 0; i < g_len; ++i) {
        vu_u8 b = g_buf[i];
        g_hist[b]++;
        if (b == 0x00u) g_cnt_nul++;
        else if (hs_is_printable(b)) g_cnt_print++;
        else if (b >= 0x80u) g_cnt_high++;
        else g_cnt_ctrl++;
    }

    vu_u64 entropy_sum = 0u;
    for (int i = 0; i < 256; ++i) {
        unsigned c = g_hist[i];
        if (c > 0u) {
            g_unique_bytes++;
            if (c > g_hist_max) {
                g_hist_max = c;
                g_peak_byte = i;
            }
            entropy_sum += (vu_u64)c * (vu_u64)hs_log2_q10(c);
        }
    }

    if (g_len > 0u) {
        unsigned log_n = hs_log2_q10(g_len);
        unsigned avg = (unsigned)(entropy_sum / (vu_u64)g_len);
        unsigned h_q10 = (log_n > avg) ? (log_n - avg) : 0u;
        if (h_q10 > 8192u) h_q10 = 8192u;
        g_entropy_x100 = (h_q10 * 100u + 512u) >> 10;
    } else {
        g_entropy_x100 = 0u;
    }

    g_crc32 = (g_len > 0u) ? vu_crc32_update(0u, g_buf, g_len) : 0u;

    hs_parse_elf();
    hs_classify_magic();
}

/* =========================================================================
 * File Loading & Synthetic ELF64 Generator
 * ========================================================================= */

static int hs_alloc_buffers(void) {
    if (!g_buf) {
        g_buf = (vu_u8 *)vibe_alloc(HS_MAX_BYTES);
        if (!g_buf) return -VIBE_ENOMEM;
    }
    if (!g_orig) {
        g_orig = (vu_u8 *)vibe_alloc(HS_MAX_BYTES);
        if (!g_orig) return -VIBE_ENOMEM;
    }
    return 0;
}

static unsigned hs_total_rows(void) {
    if (g_len == 0u) return 1u;
    return (g_len + HS_BYTES_PER_ROW - 1u) / HS_BYTES_PER_ROW;
}

static unsigned hs_max_scroll_row(void) {
    unsigned rows = hs_total_rows();
    return (rows > (unsigned)HS_HEX_ROWS) ? (rows - (unsigned)HS_HEX_ROWS) : 0u;
}

static void hs_ensure_cursor_visible(void) {
    if (g_len == 0u) {
        g_cursor = 0u;
        g_scroll_row = 0u;
        return;
    }
    if (g_cursor >= g_len) g_cursor = g_len - 1u;
    unsigned crow = g_cursor / HS_BYTES_PER_ROW;
    if (crow < g_scroll_row) g_scroll_row = crow;
    if (crow >= g_scroll_row + (unsigned)HS_HEX_ROWS)
        g_scroll_row = crow - (unsigned)HS_HEX_ROWS + 1u;
    unsigned max_sr = hs_max_scroll_row();
    if (g_scroll_row > max_sr) g_scroll_row = max_sr;
}

static void hs_jump_to_offset(unsigned off) {
    if (g_len == 0u) return;
    if (off >= g_len) off = g_len - 1u;
    g_cursor = off;
    g_edit_mode = 0;
    g_edit_low = 0;
    g_view = VIEW_HEX;
    hs_ensure_cursor_visible();
}

/* Translate ELF64 entry virtual address to file offset via PT_LOAD segments */
static int hs_elf_entry_file_offset(unsigned *out_off) {
    if (!g_elf.is_elf || !g_elf.is_64 || g_elf.truncated_hdr) return 0;
    vu_u64 va = g_elf.e_entry;
    for (int i = 0; i < g_elf.pt_load_count; ++i) {
        const HsPhdr *ph = &g_elf.pt_loads[i];
        if (va >= ph->p_vaddr && va - ph->p_vaddr < ph->p_filesz) {
            vu_u64 foff = ph->p_offset + (va - ph->p_vaddr);
            if (foff < (vu_u64)g_len) {
                *out_off = (unsigned)foff;
                return 1;
            }
        }
    }
    return 0;
}

static int hs_load_file(const char *path) {
    if (!path || !path[0]) return -VIBE_EINVAL;
    long fsz = vibe_file_size(path);
    if (fsz < 0) return (int)fsz;

    unsigned want_total = (fsz > (long)HS_MAX_BYTES) ? HS_MAX_BYTES : (unsigned)fsz;
    unsigned off = 0u;
    while (off < want_total) {
        unsigned chunk = want_total - off;
        if (chunk > VIBE_IO_MAX) chunk = VIBE_IO_MAX;
        long got = vibe_pread_file(path, g_buf + off, chunk, off);
        if (got < 0) return (int)got;
        if (got == 0) break;
        off += (unsigned)got;
    }

    ag_scpy(g_path, path, (int)sizeof(g_path));
    g_file_size = (unsigned long)fsz;
    g_len = off;
    g_truncated = (g_file_size > (unsigned long)g_len) ? 1 : 0;
    g_modified = 0;
    g_synthetic = 0;
    g_cursor = 0u;
    g_scroll_row = 0u;
    g_edit_mode = 0;
    g_edit_low = 0;
    g_elf_scroll = 0;
    vu_memcpy(g_orig, g_buf, g_len);

    hs_analyze();
    g_hist_sel = g_peak_byte;

    char msg[112];
    msg[0] = 0;
    hs_cat(msg, (int)sizeof(msg), "Loaded ");
    hs_cat(msg, (int)sizeof(msg), path);
    hs_cat(msg, (int)sizeof(msg), " (");
    hs_cat_u64(msg, (int)sizeof(msg), g_len);
    if (g_truncated) {
        hs_cat(msg, (int)sizeof(msg), "/");
        hs_cat_u64(msg, (int)sizeof(msg), g_file_size);
        hs_cat(msg, (int)sizeof(msg), " B, 64K cap)");
    } else {
        hs_cat(msg, (int)sizeof(msg), " B)");
    }
    hs_set_status(msg);
    return 0;
}

/* Build a genuine 256-byte ELF64 x86-64 image with 2 PT_LOAD segments */
static void hs_load_synthetic_elf(void) {
    const unsigned sz = 256u;
    vu_memset(g_buf, 0, sz);

    /* ELF64 Header (bytes 0..63) */
    g_buf[0] = 0x7fu; g_buf[1] = 'E'; g_buf[2] = 'L'; g_buf[3] = 'F';
    g_buf[4] = 2u;    /* ELFCLASS64 */
    g_buf[5] = 1u;    /* ELFDATA2LSB */
    g_buf[6] = 1u;    /* EV_CURRENT */
    g_buf[7] = 0u;    /* ELFOSABI_SYSV */
    hs_wr16_le(g_buf + 16, 2u);                /* ET_EXEC */
    hs_wr16_le(g_buf + 18, 62u);               /* EM_X86_64 */
    hs_wr32_le(g_buf + 20, 1u);                /* EV_CURRENT */
    hs_wr64_le(g_buf + 24, 0x082000b0ull);     /* e_entry */
    hs_wr64_le(g_buf + 32, 64ull);             /* e_phoff */
    hs_wr64_le(g_buf + 40, 0ull);              /* e_shoff */
    hs_wr32_le(g_buf + 48, 0u);                /* e_flags */
    hs_wr16_le(g_buf + 52, 64u);               /* e_ehsize */
    hs_wr16_le(g_buf + 54, 56u);               /* e_phentsize */
    hs_wr16_le(g_buf + 56, 2u);                /* e_phnum */
    hs_wr16_le(g_buf + 58, 64u);               /* e_shentsize */
    hs_wr16_le(g_buf + 60, 0u);                /* e_shnum */
    hs_wr16_le(g_buf + 62, 0u);                /* e_shstrndx */

    /* PT_LOAD #0: Code segment R-X (bytes 64..119) */
    vu_u8 *ph0 = g_buf + 64;
    hs_wr32_le(ph0 + 0,  ELF_PT_LOAD);
    hs_wr32_le(ph0 + 4,  ELF_PF_R | ELF_PF_X);
    hs_wr64_le(ph0 + 8,  0ull);                /* p_offset */
    hs_wr64_le(ph0 + 16, 0x08200000ull);       /* p_vaddr */
    hs_wr64_le(ph0 + 24, 0x08200000ull);       /* p_paddr */
    hs_wr64_le(ph0 + 32, 0xd0ull);             /* p_filesz */
    hs_wr64_le(ph0 + 40, 0xd0ull);             /* p_memsz */
    hs_wr64_le(ph0 + 48, 0x1000ull);           /* p_align */

    /* PT_LOAD #1: Data segment RW- (bytes 120..175) */
    vu_u8 *ph1 = g_buf + 120;
    hs_wr32_le(ph1 + 0,  ELF_PT_LOAD);
    hs_wr32_le(ph1 + 4,  ELF_PF_R | ELF_PF_W);
    hs_wr64_le(ph1 + 8,  0xd0ull);             /* p_offset */
    hs_wr64_le(ph1 + 16, 0x082010d0ull);       /* p_vaddr */
    hs_wr64_le(ph1 + 24, 0x082010d0ull);       /* p_paddr */
    hs_wr64_le(ph1 + 32, 0x30ull);             /* p_filesz */
    hs_wr64_le(ph1 + 40, 0x100ull);            /* p_memsz */
    hs_wr64_le(ph1 + 48, 0x1000ull);           /* p_align */

    /* Entry stub x86-64 machine code at offset 0xB0 (176) */
    static const vu_u8 code_stub[24] = {
        0x48, 0x31, 0xff,                   /* xor rdi, rdi */
        0x48, 0xc7, 0xc0, 0x00, 0x00, 0x00, 0x00, /* mov rax, 0 (VIBE_EXIT) */
        0xcd, 0x80,                         /* int 0x80 */
        0x0f, 0x0b,                         /* ud2 */
        0x90, 0x90, 0x90, 0x90, 0xeb, 0xfe,
        0xc3, 0x90, 0xcc, 0x90
    };
    vu_memcpy(g_buf + 0xb0, code_stub, sizeof(code_stub));

    /* Readable data payload at offset 0xD0 (208..255) */
    static const char msg[] = "VibeOS HexStudio Synthetic ELF64 Sample!\n";
    vu_memcpy(g_buf + 0xd0, msg, sizeof(msg) - 1u);
    g_buf[252] = 0xdeu; g_buf[253] = 0xadu; g_buf[254] = 0xbeu; g_buf[255] = 0xefu;

    ag_scpy(g_path, "<synthetic-elf64>", (int)sizeof(g_path));
    g_file_size = sz;
    g_len = sz;
    g_truncated = 0;
    g_modified = 0;
    g_synthetic = 1;
    g_cursor = 0u;
    g_scroll_row = 0u;
    g_edit_mode = 0;
    g_edit_low = 0;
    g_elf_scroll = 0;
    vu_memcpy(g_orig, g_buf, g_len);

    hs_analyze();
    g_hist_sel = g_peak_byte;
    hs_set_status("Loaded synthetic ELF64 sample (256 B)");
}

static void hs_modify_byte(unsigned pos, vu_u8 val) {
    if (pos >= g_len) return;
    if (g_buf[pos] == val) return;
    g_buf[pos] = val;
    g_modified = (vu_memcmp(g_buf, g_orig, g_len) != 0) ? 1 : 0;
    hs_analyze();
}

static void hs_revert_edits(unsigned now_ms) {
    if (g_len == 0u) return;
    vu_memcpy(g_buf, g_orig, g_len);
    g_modified = 0;
    g_edit_mode = 0;
    g_edit_low = 0;
    hs_analyze();
    hs_set_status("Reverted all in-memory byte edits");
    hs_set_toast("REVERTED", now_ms);
}

/* =========================================================================
 * Text Inspection Report & BMP Export
 * ========================================================================= */

static unsigned hs_build_report(char *out, unsigned cap) {
    int c = (int)cap;
    out[0] = 0;

    hs_cat(out, c, "=== HexStudio Binary Inspection Report ===\n");
    hs_cat(out, c, "File:       "); hs_cat(out, c, g_path); hs_cat(out, c, "\n");
    hs_cat(out, c, "Format:     "); hs_cat(out, c, g_format_name);
    if (g_modified) hs_cat(out, c, " [MODIFIED IN MEMORY]");
    hs_cat(out, c, "\n");
    hs_cat(out, c, "File Size:  "); hs_cat_u64(out, c, g_file_size); hs_cat(out, c, " bytes");
    if (g_truncated) {
        hs_cat(out, c, " (inspected first ");
        hs_cat_u64(out, c, g_len);
        hs_cat(out, c, " bytes)");
    }
    hs_cat(out, c, "\n");
    hs_cat(out, c, "IEEE CRC32: 0x"); hs_cat_hex(out, c, g_crc32, 8); hs_cat(out, c, "\n");
    hs_cat(out, c, "Entropy:    ");
    hs_cat_u64(out, c, g_entropy_x100 / 100u);
    hs_cat(out, c, ".");
    if ((g_entropy_x100 % 100u) < 10u) hs_cat(out, c, "0");
    hs_cat_u64(out, c, g_entropy_x100 % 100u);
    hs_cat(out, c, " bits/byte (");
    hs_cat_u64(out, c, (vu_u64)g_unique_bytes);
    hs_cat(out, c, "/256 unique bytes)\n");

    hs_cat(out, c, "\n--- Byte Class Breakdown ---\n");
    hs_cat(out, c, "NUL   (0x00):       "); hs_cat_u64(out, c, g_cnt_nul);
    hs_cat(out, c, " ("); hs_cat_pct_x10(out, c, g_cnt_nul, g_len); hs_cat(out, c, ")\n");
    hs_cat(out, c, "CTRL  (01-1F, 7F):  "); hs_cat_u64(out, c, g_cnt_ctrl);
    hs_cat(out, c, " ("); hs_cat_pct_x10(out, c, g_cnt_ctrl, g_len); hs_cat(out, c, ")\n");
    hs_cat(out, c, "ASCII (20-7E):      "); hs_cat_u64(out, c, g_cnt_print);
    hs_cat(out, c, " ("); hs_cat_pct_x10(out, c, g_cnt_print, g_len); hs_cat(out, c, ")\n");
    hs_cat(out, c, "HIGH  (80-FF):      "); hs_cat_u64(out, c, g_cnt_high);
    hs_cat(out, c, " ("); hs_cat_pct_x10(out, c, g_cnt_high, g_len); hs_cat(out, c, ")\n");
    hs_cat(out, c, "Peak Byte:          0x"); hs_cat_hex(out, c, (vu_u64)g_peak_byte, 2);
    hs_cat(out, c, " (count "); hs_cat_u64(out, c, g_hist_max); hs_cat(out, c, ")\n");

    if (g_elf.is_elf && g_elf.is_64 && !g_elf.truncated_hdr) {
        hs_cat(out, c, "\n--- ELF64 Header ---\n");
        hs_cat(out, c, "Class:      ELF64\n");
        hs_cat(out, c, "Endian:     ");
        hs_cat(out, c, g_elf.ei_data == 2u ? "Big-Endian (MSB)\n" : "Little-Endian (LSB)\n");
        hs_cat(out, c, "Type:       "); hs_cat(out, c, hs_elf_type_name(g_elf.e_type)); hs_cat(out, c, "\n");
        hs_cat(out, c, "Machine:    "); hs_cat(out, c, hs_elf_machine_name(g_elf.e_machine)); hs_cat(out, c, "\n");
        hs_cat(out, c, "Entry VA:   0x"); hs_cat_hex(out, c, g_elf.e_entry, 16); hs_cat(out, c, "\n");
        hs_cat(out, c, "PH Table:   off 0x"); hs_cat_hex(out, c, g_elf.e_phoff, 4);
        hs_cat(out, c, ", count "); hs_cat_u64(out, c, g_elf.e_phnum);
        hs_cat(out, c, ", entsize "); hs_cat_u64(out, c, g_elf.e_phentsize); hs_cat(out, c, "\n");
        hs_cat(out, c, "SH Table:   off 0x"); hs_cat_hex(out, c, g_elf.e_shoff, 4);
        hs_cat(out, c, ", count "); hs_cat_u64(out, c, g_elf.e_shnum);
        hs_cat(out, c, ", entsize "); hs_cat_u64(out, c, g_elf.e_shentsize); hs_cat(out, c, "\n");

        hs_cat(out, c, "\n--- PT_LOAD Program Segments (");
        hs_cat_u64(out, c, (vu_u64)g_elf.pt_load_count);
        hs_cat(out, c, ") ---\n");
        hs_cat(out, c, "IDX  VADDR               OFFSET      FILESZ      MEMSZ       FLAGS\n");
        for (int i = 0; i < g_elf.pt_load_count; ++i) {
            const HsPhdr *ph = &g_elf.pt_loads[i];
            hs_cat(out, c, "#"); hs_cat_u64(out, c, (vu_u64)i); hs_cat(out, c, "   ");
            hs_cat(out, c, "0x"); hs_cat_hex(out, c, ph->p_vaddr, 16); hs_cat(out, c, "  ");
            hs_cat(out, c, "0x"); hs_cat_hex(out, c, ph->p_offset, 8); hs_cat(out, c, "  ");
            hs_cat(out, c, "0x"); hs_cat_hex(out, c, ph->p_filesz, 8); hs_cat(out, c, "  ");
            hs_cat(out, c, "0x"); hs_cat_hex(out, c, ph->p_memsz, 8); hs_cat(out, c, "  ");
            hs_cat_ch(out, c, (ph->p_flags & ELF_PF_R) ? 'R' : '-');
            hs_cat_ch(out, c, (ph->p_flags & ELF_PF_W) ? 'W' : '-');
            hs_cat_ch(out, c, (ph->p_flags & ELF_PF_X) ? 'X' : '-');
            hs_cat(out, c, "\n");
        }
    } else {
        hs_cat(out, c, "\n--- ELF64 Inspector ---\n");
        hs_cat(out, c, "No valid ELF64 header detected.\n");
    }

    hs_cat(out, c, "\n--- Hex Preview (first 256 bytes) ---\n");
    unsigned dump_len = g_len < 256u ? g_len : 256u;
    for (unsigned row = 0; row < dump_len; row += 16u) {
        hs_cat_hex(out, c, row, 6);
        hs_cat(out, c, "  ");
        for (unsigned col = 0; col < 16u; ++col) {
            if (col == 8u) hs_cat_ch(out, c, ' ');
            if (row + col < dump_len) {
                hs_cat_hex(out, c, g_buf[row + col], 2);
                hs_cat_ch(out, c, ' ');
            } else {
                hs_cat(out, c, "   ");
            }
        }
        hs_cat(out, c, " |");
        for (unsigned col = 0; col < 16u && row + col < dump_len; ++col) {
            vu_u8 b = g_buf[row + col];
            hs_cat_ch(out, c, hs_is_printable(b) ? (char)b : '.');
        }
        hs_cat(out, c, "|\n");
    }

    return (unsigned)ag_slen(out);
}

static long hs_save_report_path(const char *path) {
    if (!ag_io_scratch) return -VIBE_ENOMEM;
    char *rpt = (char *)ag_io_scratch;
    unsigned rlen = hs_build_report(rpt, 16384u);
    if (rlen == 0u) return -VIBE_EINVAL;
    return vibe_save_file(path, rpt, rlen);
}

static void hs_export_report_interactive(unsigned now_ms) {
    char path[64];
    ag_scpy(path, "/home/user/hexstudio.txt", (int)sizeof(path));
    long rc = hs_save_report_path(path);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            path[0] = 0;
            hs_cat(path, (int)sizeof(path), "/home/user/hexstudio-");
            hs_cat_u64(path, (int)sizeof(path), (vu_u64)n);
            hs_cat(path, (int)sizeof(path), ".txt");
            rc = hs_save_report_path(path);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    char msg[112];
    msg[0] = 0;
    if (rc > 0) {
        hs_cat(msg, (int)sizeof(msg), "Exported report: ");
        hs_cat(msg, (int)sizeof(msg), path);
        hs_cat(msg, (int)sizeof(msg), " (");
        hs_cat_u64(msg, (int)sizeof(msg), (vu_u64)rc);
        hs_cat(msg, (int)sizeof(msg), " B)");
        hs_set_status(msg);
        hs_set_toast("SAVED TXT", now_ms);
    } else {
        hs_cat(msg, (int)sizeof(msg), "Report export failed (err ");
        hs_cat_i64(msg, (int)sizeof(msg), rc);
        hs_cat(msg, (int)sizeof(msg), ")");
        hs_set_status(msg);
        hs_set_toast("TXT ERR", now_ms);
    }
}

static void hs_export_bmp_interactive(unsigned now_ms) {
    char path[64];
    ag_scpy(path, "/home/user/hexstudio.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int n = 2; n <= 99; ++n) {
            path[0] = 0;
            hs_cat(path, (int)sizeof(path), "/home/user/hexstudio-");
            hs_cat_u64(path, (int)sizeof(path), (vu_u64)n);
            hs_cat(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    char msg[112];
    msg[0] = 0;
    if (rc >= 54) {
        hs_cat(msg, (int)sizeof(msg), "Saved BMP: ");
        hs_cat(msg, (int)sizeof(msg), path);
        hs_cat(msg, (int)sizeof(msg), " (");
        hs_cat_u64(msg, (int)sizeof(msg), (vu_u64)rc);
        hs_cat(msg, (int)sizeof(msg), " B)");
        hs_set_status(msg);
        hs_set_toast("SAVED BMP", now_ms);
    } else {
        hs_cat(msg, (int)sizeof(msg), "BMP export failed (err ");
        hs_cat_i64(msg, (int)sizeof(msg), rc);
        hs_cat(msg, (int)sizeof(msg), ")");
        hs_set_status(msg);
        hs_set_toast("BMP ERR", now_ms);
    }
}

/* =========================================================================
 * UI Drawing Helpers
 * ========================================================================= */

static void hs_draw_kv_row(int x, int y, int w, const char *label,
                           const char *val, unsigned val_col) {
    ag_panel(x, y, w, 15, AG_WELL, 0x222c42u);
    ag_text(x + 4, y + 4, label, AG_MUTED);
    int vw = ag_slen(val) * 6;
    int vx = x + w - vw - 4;
    int min_vx = x + ag_slen(label) * 6 + 8;
    if (vx < min_vx) vx = min_vx;
    ag_text_clip(vx, y + 4, x + w - vx - 3, val, val_col);
}

static void hs_draw_rwx_badge(int x, int y, char ch, int active, unsigned col) {
    unsigned bg = active ? ag_blend(AG_WELL, col, 85) : AG_WELL;
    unsigned bd = active ? col : 0x253048u;
    unsigned fg = active ? 0xffffffu : 0x3b4963u;
    ag_panel(x, y, 22, 14, bg, bd);
    ag_char(x + 8, y + 4, active ? ch : '-', fg, 1);
}

/* =========================================================================
 * View 1: Hex & ASCII Editor/Viewer + Live Data Inspector
 * ========================================================================= */

static void hs_draw_view_hex(int clicked, int mx, int my,
                             int *changed, unsigned now_ms) {
    /* Left Panel: Hex + ASCII Grid (x=6..472, y=52..338) */
    const int hx = 6, hy = 52, hw = 466, hh = 286;
    ag_panel(hx, hy, hw, hh, AG_PANEL, AG_BORDER);

    /* Column header bar */
    ag_rect(hx + 1, hy + 1, hw - 2, 16, 0x141b28u);
    ag_rect(hx + 1, hy + 17, hw - 2, 1, AG_BORDER);
    ag_text(12, hy + 5, "OFFSET", AG_MUTED);
    for (int c = 0; c < 16; ++c) {
        int bx = (c < 8) ? (56 + c * 16) : (190 + (c - 8) * 16);
        char hdr[3];
        hdr[0] = '0';
        hdr[1] = hs_hex_upper[c];
        hdr[2] = 0;
        int is_cur_col = (g_len > 0u && (int)(g_cursor & 15u) == c);
        ag_text(bx, hy + 5, hdr, is_cur_col ? AG_ACCENT : AG_MUTED);
    }
    ag_rect(319, hy + 1, 1, hh - 2, 0x26334cu);
    ag_text(326, hy + 5, "ASCII 0..F", AG_MUTED);

    /* Hex + ASCII body rows */
    if (g_len == 0u) {
        ag_text(120, 180, "Empty file (0 bytes)", AG_MUTED);
    } else {
        unsigned total_rows = hs_total_rows();
        for (int r = 0; r < HS_HEX_ROWS; ++r) {
            unsigned row_idx = g_scroll_row + (unsigned)r;
            if (row_idx >= total_rows) break;
            unsigned row_off = row_idx * HS_BYTES_PER_ROW;
            int ry = 72 + r * 13;
            int is_cur_row = (g_cursor / HS_BYTES_PER_ROW == row_idx);

            unsigned row_bg = is_cur_row ? 0x1b263bu : ((r & 1) ? 0x131926u : 0x0f141fu);
            ag_rect(hx + 2, ry, 449, 12, row_bg);

            /* 6-digit hex offset */
            char obuf[8];
            obuf[0] = 0;
            hs_cat_hex(obuf, (int)sizeof(obuf), row_off, 6);
            ag_text(12, ry + 2, obuf, is_cur_row ? AG_ACCENT : 0x6f82a3u);

            for (unsigned col = 0; col < HS_BYTES_PER_ROW; ++col) {
                unsigned idx = row_off + col;
                if (idx >= g_len) break;
                vu_u8 b = g_buf[idx];
                int is_sel = (idx == g_cursor);
                int is_mod = (b != g_orig[idx]);

                int bx = (col < 8u) ? (56 + (int)col * 16) : (190 + (int)(col - 8u) * 16);
                int ax = 326 + (int)col * 7 + (col >= 8u ? 3 : 0);

                if (clicked && (ag_hit(mx, my, bx - 2, ry, 15, 13) ||
                                ag_hit(mx, my, ax - 1, ry, 7, 13))) {
                    g_cursor = idx;
                    g_edit_mode = 0;
                    g_edit_low = 0;
                    *changed = 1;
                    is_sel = 1;
                }

                unsigned fg = hs_byte_color(b, 0);
                if (is_sel) {
                    unsigned sel_bg = g_edit_mode ? 0x4a2505u : 0x133b59u;
                    unsigned sel_bd = g_edit_mode ? AG_WARN : AG_ACCENT;
                    ag_panel(bx - 2, ry, 15, 12, sel_bg, sel_bd);
                    ag_panel(ax - 1, ry, 7, 12, sel_bg, sel_bd);
                    fg = 0xffffffu;
                } else if (is_mod) {
                    ag_rect(bx - 1, ry + 11, 13, 1, HS_COL_MOD);
                }

                char h2[3];
                h2[0] = hs_hex_upper[b >> 4];
                h2[1] = hs_hex_upper[b & 15u];
                h2[2] = 0;
                ag_text(bx, ry + 2, h2, fg);

                /* Highlight active nibble underline in edit mode */
                if (is_sel && g_edit_mode) {
                    int nx = bx + (g_edit_low ? 6 : 0);
                    ag_rect(nx, ry + 10, 5, 1, AG_WARN);
                }

                char ach = hs_is_printable(b) ? (char)b : '.';
                unsigned afg;
                if (is_sel) afg = 0xffffffu;
                else if (hs_is_printable(b)) afg = HS_COL_PRINT;
                else if (b == 0x00u) afg = 0x334158u;
                else if (b >= 0x80u) afg = 0x6c4d9cu;
                else afg = 0x8c6218u;
                ag_char(ax, ry + 2, ach, afg, 1);
            }
        }
    }

    /* Interactive Vertical Scrollbar (x=454, y=71..335) */
    const int sbx = 454, sbw = 14;
    unsigned max_sr = hs_max_scroll_row();
    /* Up arrow button */
    if (ag_button(sbx, 71, sbw, 14, "^", 0, AG_ACCENT, clicked, mx, my)) {
        unsigned step = (unsigned)HS_HEX_ROWS;
        g_scroll_row = (g_scroll_row > step) ? (g_scroll_row - step) : 0u;
        g_cursor = g_scroll_row * HS_BYTES_PER_ROW;
        *changed = 1;
    }
    /* Track */
    const int tr_y = 86, tr_h = 234;
    ag_panel(sbx, tr_y, sbw, tr_h, AG_WELL, 0x26334cu);
    if (max_sr > 0u) {
        unsigned tot = hs_total_rows();
        int thumb_h = (int)(((unsigned)tr_h * (unsigned)HS_HEX_ROWS) / tot);
        if (thumb_h < 18) thumb_h = 18;
        if (thumb_h > tr_h - 2) thumb_h = tr_h - 2;
        int travel = tr_h - 2 - thumb_h;
        int thumb_y = tr_y + 1 + (int)(((vu_u64)g_scroll_row * (vu_u64)travel) / (vu_u64)max_sr);
        ag_rect(sbx + 2, thumb_y, sbw - 4, thumb_h, AG_ACCENT);
        ag_rect(sbx + 3, thumb_y + 1, sbw - 6, 2, 0xbae6fdu);

        if (clicked && ag_hit(mx, my, sbx, tr_y, sbw, tr_h)) {
            int rel = ag_clamp(my - tr_y - thumb_h / 2, 0, ag_max(travel, 1));
            g_scroll_row = (unsigned)(((vu_u64)rel * (vu_u64)max_sr) / (vu_u64)ag_max(travel, 1));
            g_cursor = g_scroll_row * HS_BYTES_PER_ROW;
            if (g_cursor >= g_len && g_len > 0u) g_cursor = g_len - 1u;
            *changed = 1;
        }
    } else {
        ag_rect(sbx + 2, tr_y + 2, sbw - 4, tr_h - 4, 0x25324au);
    }
    /* Down arrow button */
    if (ag_button(sbx, 321, sbw, 14, "v", 0, AG_ACCENT, clicked, mx, my)) {
        unsigned step = (unsigned)HS_HEX_ROWS;
        g_scroll_row = (g_scroll_row + step <= max_sr) ? (g_scroll_row + step) : max_sr;
        g_cursor = g_scroll_row * HS_BYTES_PER_ROW;
        if (g_cursor >= g_len && g_len > 0u) g_cursor = g_len - 1u;
        *changed = 1;
    }

    /* Right Panel: Live Data Inspector (x=476..634, y=52..338) */
    const int ix = 476, iy = 52, iw = 158, ih = 286;
    ag_panel(ix, iy, iw, ih, AG_PANEL, AG_BORDER);
    ag_rect(ix + 1, iy + 1, iw - 2, 16, 0x141b28u);
    ag_rect(ix + 1, iy + 17, iw - 2, 1, AG_BORDER);
    ag_text(ix + 8, iy + 5, "DATA INSPECTOR", AG_ACCENT);
    if (g_edit_mode) {
        ag_panel(ix + iw - 36, iy + 3, 30, 12, 0x4a2505u, AG_WARN);
        ag_text(ix + iw - 33, iy + 6, "EDIT", AG_WARN);
    }

    if (g_len > 0u && g_cursor < g_len) {
        vu_u8 b0 = g_buf[g_cursor];
        unsigned rem = g_len - g_cursor;
        unsigned bcol = hs_byte_color(b0, 1);

        /* Selected offset + class pill */
        char off_s[16];
        off_s[0] = 0;
        hs_cat(off_s, (int)sizeof(off_s), "0x");
        hs_cat_hex(off_s, (int)sizeof(off_s), g_cursor, 6);
        ag_text(ix + 7, 76, off_s, AG_TEXT);

        char mnem[8];
        hs_byte_mnemonic(b0, mnem);
        ag_text(ix + 60, 76, mnem, bcol);

        const char *cname = hs_byte_class_name(b0);
        ag_panel(ix + iw - 44, 73, 38, 13, ag_blend(AG_WELL, bcol, 65), bcol);
        ag_text(ix + iw - 40, 76, cname, 0xffffffu);

        /* Decoded values */
        char vbuf[24];

        /* u8 */
        vbuf[0] = 0;
        hs_cat_u64(vbuf, (int)sizeof(vbuf), b0);
        hs_cat(vbuf, (int)sizeof(vbuf), " (");
        hs_cat_hex(vbuf, (int)sizeof(vbuf), b0, 2);
        hs_cat(vbuf, (int)sizeof(vbuf), "h)");
        hs_draw_kv_row(ix + 6, 91, iw - 12, "u8", vbuf, HS_COL_PRINT);

        /* i8 */
        signed char s8 = (signed char)b0;
        vbuf[0] = 0;
        hs_cat_i64(vbuf, (int)sizeof(vbuf), (vu_i64)s8);
        hs_draw_kv_row(ix + 6, 108, iw - 12, "i8", vbuf, AG_TEXT);

        /* u16 LE */
        if (rem >= 2u) {
            vu_u16 u16 = hs_rd16_le(g_buf + g_cursor);
            vbuf[0] = 0;
            hs_cat_u64(vbuf, (int)sizeof(vbuf), u16);
            hs_cat(vbuf, (int)sizeof(vbuf), " ");
            hs_cat_hex(vbuf, (int)sizeof(vbuf), u16, 4);
            hs_draw_kv_row(ix + 6, 125, iw - 12, "u16 LE", vbuf, AG_TEXT);

            short s16 = (short)u16;
            vbuf[0] = 0;
            hs_cat_i64(vbuf, (int)sizeof(vbuf), (vu_i64)s16);
            hs_draw_kv_row(ix + 6, 142, iw - 12, "i16 LE", vbuf, AG_TEXT);
        } else {
            hs_draw_kv_row(ix + 6, 125, iw - 12, "u16 LE", "--", AG_MUTED);
            hs_draw_kv_row(ix + 6, 142, iw - 12, "i16 LE", "--", AG_MUTED);
        }

        /* u32 LE + hex32 */
        if (rem >= 4u) {
            vu_u32 u32 = hs_rd32_le(g_buf + g_cursor);
            vbuf[0] = 0;
            hs_cat_u64(vbuf, (int)sizeof(vbuf), u32);
            hs_draw_kv_row(ix + 6, 159, iw - 12, "u32 LE", vbuf, AG_TEXT);

            vbuf[0] = 0;
            hs_cat(vbuf, (int)sizeof(vbuf), "0x");
            hs_cat_hex(vbuf, (int)sizeof(vbuf), u32, 8);
            hs_draw_kv_row(ix + 6, 176, iw - 12, "hex32", vbuf, HS_COL_HIGH);
        } else {
            hs_draw_kv_row(ix + 6, 159, iw - 12, "u32 LE", "--", AG_MUTED);
            hs_draw_kv_row(ix + 6, 176, iw - 12, "hex32", "--", AG_MUTED);
        }

        /* 8-bit Binary (interactive clickable bit switches!) */
        char bin_s[12];
        int bp = 0;
        for (int bit = 7; bit >= 0; --bit) {
            if (bit == 3) bin_s[bp++] = ' ';
            bin_s[bp++] = (b0 & (1u << bit)) ? '1' : '0';
        }
        bin_s[bp] = 0;
        ag_text(ix + 7, 196, "8-BIT BIN", AG_MUTED);
        ag_text(ix + iw - 60, 196, bin_s, AG_ACCENT);

        for (int i = 0; i < 8; ++i) {
            int bit = 7 - i;
            int on = (b0 & (1u << bit)) ? 1 : 0;
            int bx = ix + 9 + i * 17 + (i >= 4 ? 4 : 0);
            int by = 207;
            unsigned bbg = on ? ag_blend(AG_WELL, AG_ACCENT, 110) : AG_WELL;
            unsigned bbd = on ? AG_ACCENT : 0x2a3650u;
            ag_panel(bx, by, 15, 17, bbg, bbd);
            ag_char(bx + 5, by + 5, on ? '1' : '0', on ? 0xffffffu : AG_MUTED, 1);

            if (clicked && ag_hit(mx, my, bx, by, 15, 17)) {
                hs_modify_byte(g_cursor, (vu_u8)(b0 ^ (1u << bit)));
                hs_set_toast("BIT FLIP", now_ms);
                *changed = 1;
            }
        }
        ag_text(ix + 10, 227, "Click bits to toggle", 0x5d7090u);
    } else {
        hs_draw_kv_row(ix + 6, 91,  iw - 12, "u8",     "--", AG_MUTED);
        hs_draw_kv_row(ix + 6, 108, iw - 12, "i8",     "--", AG_MUTED);
        hs_draw_kv_row(ix + 6, 125, iw - 12, "u16 LE", "--", AG_MUTED);
        hs_draw_kv_row(ix + 6, 142, iw - 12, "i16 LE", "--", AG_MUTED);
        hs_draw_kv_row(ix + 6, 159, iw - 12, "u32 LE", "--", AG_MUTED);
        hs_draw_kv_row(ix + 6, 176, iw - 12, "hex32",  "--", AG_MUTED);
    }

    ag_rect(ix + 6, 237, iw - 12, 1, AG_BORDER);

    /* Byte Edit & Page Nav buttons */
    if (ag_button(ix + 6, 241, 32, 18, "-1", 0, AG_ACCENT, clicked, mx, my)) {
        if (g_len > 0u) {
            hs_modify_byte(g_cursor, (vu_u8)(g_buf[g_cursor] - 1u));
            *changed = 1;
        }
    }
    if (ag_button(ix + 41, 241, 32, 18, "+1", 0, AG_ACCENT, clicked, mx, my)) {
        if (g_len > 0u) {
            hs_modify_byte(g_cursor, (vu_u8)(g_buf[g_cursor] + 1u));
            *changed = 1;
        }
    }
    if (ag_button(ix + 76, 241, 44, 18, "EDIT", g_edit_mode, AG_WARN, clicked, mx, my)) {
        if (g_len > 0u) {
            g_edit_mode = !g_edit_mode;
            g_edit_low = 0;
            hs_set_status(g_edit_mode
                ? "HEX EDIT: type 0-9 / A-F to write nibbles, Enter to finish"
                : "Exited hex edit mode");
            *changed = 1;
        }
    }
    if (ag_button(ix + 123, 241, 29, 18, "00", 0, HS_COL_NUL, clicked, mx, my)) {
        if (g_len > 0u) {
            hs_modify_byte(g_cursor, 0x00u);
            *changed = 1;
        }
    }

    if (ag_button(ix + 6, 263, 46, 18, "PGUP", 0, AG_ACCENT, clicked, mx, my)) {
        unsigned step = (unsigned)HS_HEX_ROWS * HS_BYTES_PER_ROW;
        g_cursor = (g_cursor > step) ? (g_cursor - step) : 0u;
        hs_ensure_cursor_visible();
        *changed = 1;
    }
    if (ag_button(ix + 56, 263, 46, 18, "PGDN", 0, AG_ACCENT, clicked, mx, my)) {
        if (g_len > 0u) {
            unsigned step = (unsigned)HS_HEX_ROWS * HS_BYTES_PER_ROW;
            g_cursor = (g_cursor + step < g_len) ? (g_cursor + step) : (g_len - 1u);
            hs_ensure_cursor_visible();
            *changed = 1;
        }
    }
    if (ag_button(ix + 106, 263, 46, 18, "HOME", 0, AG_ACCENT, clicked, mx, my)) {
        g_cursor = 0u;
        g_scroll_row = 0u;
        *changed = 1;
    }

    /* Color Legend + Position Indicator Card */
    ag_panel(ix + 6, 286, iw - 12, 47, AG_WELL, 0x253048u);
    ag_text(ix + 11, 290, "BYTE COLOR LEGEND", AG_MUTED);
    ag_rect(ix + 11, 303, 6, 6, HS_COL_NUL);
    ag_text(ix + 20, 302, "NUL 00", AG_TEXT);
    ag_rect(ix + 78, 303, 6, 6, HS_COL_PRINT);
    ag_text(ix + 87, 302, "ASC 20-7E", AG_TEXT);

    ag_rect(ix + 11, 315, 6, 6, HS_COL_CTRL);
    ag_text(ix + 20, 314, "CTL 01-1F", AG_TEXT);
    ag_rect(ix + 78, 315, 6, 6, HS_COL_HIGH);
    ag_text(ix + 87, 314, "HI  80-FF", AG_TEXT);

    /* File offset position bar */
    ag_rect(ix + 11, 326, iw - 22, 4, 0x1a2234u);
    if (g_len > 0u) {
        int bar_w = iw - 22;
        int fill = (int)(((vu_u64)(g_cursor + 1u) * (vu_u64)bar_w) / (vu_u64)g_len);
        if (fill < 2) fill = 2;
        if (fill > bar_w) fill = bar_w;
        ag_rect(ix + 11, 326, fill, 4, AG_ACCENT);
    }
}

/* =========================================================================
 * View 2: ELF64 Binary & PT_LOAD Segment Inspector
 * ========================================================================= */

static void hs_draw_view_elf(int clicked, int mx, int my,
                             int *changed, unsigned now_ms) {
    if (!g_elf.is_elf || !g_elf.is_64 || g_elf.truncated_hdr) {
        ag_panel(6, 52, 628, 286, AG_PANEL, AG_BORDER);
        ag_rect(7, 53, 626, 22, 0x141b28u);
        ag_rect(7, 75, 626, 1, AG_BORDER);

        const char *badge = g_elf.is_elf
            ? (g_elf.truncated_hdr ? "TRUNCATED ELF" : "NON-64BIT ELF")
            : "NOT AN ELF64";
        ag_panel(14, 57, 94, 14, ag_blend(AG_WELL, AG_WARN, 75), AG_WARN);
        ag_text(20, 61, badge, 0xffffffu);
        ag_text(118, 61, "Expected ELF64 magic: 7F 45 4C 46, EI_CLASS = 2", AG_MUTED);

        /* Detected format & first 16 bytes diagnostic */
        ag_panel(20, 92, 600, 128, AG_WELL, 0x26334cu);
        ag_text(32, 104, "CURRENT FILE:", AG_MUTED);
        ag_text_clip(124, 104, 480, g_path, AG_TEXT);

        ag_text(32, 122, "DETECTED TYPE:", AG_MUTED);
        ag_text(124, 122, g_format_name, AG_ACCENT);

        ag_text(32, 140, "FILE SIZE:", AG_MUTED);
        char sbuf[40];
        sbuf[0] = 0;
        hs_cat_u64(sbuf, (int)sizeof(sbuf), g_file_size);
        hs_cat(sbuf, (int)sizeof(sbuf), " bytes");
        ag_text(124, 140, sbuf, AG_TEXT);

        ag_text(32, 162, "FIRST 16 BYTES:", AG_MUTED);
        char hex16[64];
        hex16[0] = 0;
        unsigned n16 = g_len < 16u ? g_len : 16u;
        for (unsigned i = 0; i < n16; ++i) {
            hs_cat_hex(hex16, (int)sizeof(hex16), g_buf[i], 2);
            hs_cat_ch(hex16, (int)sizeof(hex16), ' ');
        }
        ag_text(124, 162, n16 ? hex16 : "(empty)", HS_COL_CTRL);

        char asc16[24];
        for (unsigned i = 0; i < n16; ++i)
            asc16[i] = hs_is_printable(g_buf[i]) ? (char)g_buf[i] : '.';
        asc16[n16] = 0;
        ag_text(32, 180, "ASCII PREVIEW:", AG_MUTED);
        ag_text(124, 180, n16 ? asc16 : "(empty)", HS_COL_PRINT);

        ag_text(32, 200, "Tip: Load an ELF64 executable below to inspect headers & PT_LOAD segments.", AG_MUTED);

        /* Quick-load ELF64 buttons right inside the panel */
        if (ag_button(20, 236, 152, 24, "INSPECT /bin/wc", 0, AG_ACCENT, clicked, mx, my)) {
            if (hs_load_file("/bin/wc") == 0) hs_set_toast("LOADED wc", now_ms);
            else hs_set_status("Could not load /bin/wc");
            *changed = 1;
        }
        if (ag_button(182, 236, 152, 24, "INSPECT /bin/cc", 0, AG_ACCENT2, clicked, mx, my)) {
            if (hs_load_file("/bin/cc") == 0) hs_set_toast("LOADED cc", now_ms);
            else hs_set_status("Could not load /bin/cc");
            *changed = 1;
        }
        if (ag_button(344, 236, 168, 24, "LOAD SYNTHETIC ELF64", 0, AG_OK, clicked, mx, my)) {
            hs_load_synthetic_elf();
            hs_set_toast("SYNTH ELF", now_ms);
            *changed = 1;
        }
        return;
    }

    /* --- Valid ELF64 Banner (y=52..76) --- */
    ag_panel(6, 52, 628, 24, AG_PANEL, AG_BORDER);
    ag_panel(11, 56, 46, 16, ag_blend(AG_WELL, AG_OK, 80), AG_OK);
    ag_text(19, 61, "ELF64", 0xffffffu);

    char banner[96];
    banner[0] = 0;
    hs_cat(banner, (int)sizeof(banner), "MAGIC 7F 45 4C 46 | ");
    hs_cat(banner, (int)sizeof(banner), hs_elf_machine_name(g_elf.e_machine));
    hs_cat(banner, (int)sizeof(banner), g_elf.ei_data == 2u ? " MSB | " : " LSB | ");
    hs_cat_u64(banner, (int)sizeof(banner), (vu_u64)g_elf.pt_load_count);
    hs_cat(banner, (int)sizeof(banner), " PT_LOAD segs");
    ag_text_clip(64, 61, 468, banner, AG_TEXT);

    if (ag_button(538, 55, 90, 18, "JUMP ENTRY>", 0, AG_ACCENT, clicked, mx, my)) {
        unsigned entry_off = 0u;
        if (hs_elf_entry_file_offset(&entry_off)) {
            hs_jump_to_offset(entry_off);
            char m[80];
            m[0] = 0;
            hs_cat(m, (int)sizeof(m), "Jumped to entry point file offset 0x");
            hs_cat_hex(m, (int)sizeof(m), entry_off, 6);
            hs_set_status(m);
            hs_set_toast("ENTRY OFF", now_ms);
        } else {
            hs_set_status("Entry VAddr outside loaded 64 KiB file range");
            hs_set_toast("OUT OF RNG", now_ms);
        }
        *changed = 1;
    }

    /* --- ELF64 Header Fields Panel (y=80..172, h=92) --- */
    ag_panel(6, 80, 628, 92, AG_PANEL, AG_BORDER);
    ag_rect(7, 81, 626, 15, 0x141b28u);
    ag_rect(7, 96, 626, 1, AG_BORDER);
    ag_text(14, 85, "ELF64 HEADER FIELDS (64 BYTES)", AG_ACCENT2);
    char hdr_r[48];
    hdr_r[0] = 0;
    hs_cat(hdr_r, (int)sizeof(hdr_r), "EHSize:");
    hs_cat_u64(hdr_r, (int)sizeof(hdr_r), g_elf.e_ehsize);
    hs_cat(hdr_r, (int)sizeof(hdr_r), "  ABI:");
    hs_cat(hdr_r, (int)sizeof(hdr_r), hs_elf_osabi_name(g_elf.ei_osabi));
    ag_text(446, 85, hdr_r, AG_MUTED);

    char val[48];

    /* Left column (x=14..314, w=300) */
    hs_draw_kv_row(14, 100, 300, "Class",   "ELF64 (2)", AG_OK);
    hs_draw_kv_row(14, 117, 300, "Endian",
        g_elf.ei_data == 2u ? "Big-Endian (MSB, 2)" : "Little-Endian (LSB, 1)", AG_TEXT);

    val[0] = 0;
    hs_cat(val, (int)sizeof(val), hs_elf_type_name(g_elf.e_type));
    hs_cat(val, (int)sizeof(val), " [");
    hs_cat_u64(val, (int)sizeof(val), g_elf.e_type);
    hs_cat(val, (int)sizeof(val), "]");
    hs_draw_kv_row(14, 134, 300, "Type", val, AG_TEXT);

    val[0] = 0;
    hs_cat(val, (int)sizeof(val), hs_elf_machine_name(g_elf.e_machine));
    hs_cat(val, (int)sizeof(val), " (0x");
    hs_cat_hex(val, (int)sizeof(val), g_elf.e_machine, 2);
    hs_cat(val, (int)sizeof(val), ")");
    hs_draw_kv_row(14, 151, 300, "Machine", val, HS_COL_PRINT);

    /* Right column (x=322..626, w=304) */
    val[0] = 0;
    hs_cat(val, (int)sizeof(val), "0x");
    hs_cat_hex(val, (int)sizeof(val), g_elf.e_entry, 16);
    hs_draw_kv_row(322, 100, 304, "Entry VAddr", val, AG_ACCENT);

    val[0] = 0;
    hs_cat(val, (int)sizeof(val), "Off ");
    hs_cat_hex_compact(val, (int)sizeof(val), g_elf.e_phoff, 2);
    hs_cat(val, (int)sizeof(val), " | Cnt ");
    hs_cat_u64(val, (int)sizeof(val), g_elf.e_phnum);
    hs_cat(val, (int)sizeof(val), " (");
    hs_cat_u64(val, (int)sizeof(val), g_elf.e_phentsize);
    hs_cat(val, (int)sizeof(val), "B)");
    hs_draw_kv_row(322, 117, 304, "PH Offset/Cnt", val, AG_TEXT);

    val[0] = 0;
    hs_cat(val, (int)sizeof(val), "Off ");
    hs_cat_hex_compact(val, (int)sizeof(val), g_elf.e_shoff, 2);
    hs_cat(val, (int)sizeof(val), " | Cnt ");
    hs_cat_u64(val, (int)sizeof(val), g_elf.e_shnum);
    hs_cat(val, (int)sizeof(val), " (");
    hs_cat_u64(val, (int)sizeof(val), g_elf.e_shentsize);
    hs_cat(val, (int)sizeof(val), "B)");
    hs_draw_kv_row(322, 134, 304, "SH Offset/Cnt", val, AG_TEXT);

    val[0] = 0;
    hs_cat(val, (int)sizeof(val), "0x");
    hs_cat_hex(val, (int)sizeof(val), g_elf.e_flags, 4);
    hs_cat(val, (int)sizeof(val), " | PH Parsed ");
    hs_cat_u64(val, (int)sizeof(val), (vu_u64)g_elf.phdr_parsed);
    hs_cat(val, (int)sizeof(val), "/");
    hs_cat_u64(val, (int)sizeof(val), g_elf.e_phnum);
    hs_draw_kv_row(322, 151, 304, "Flags / PHDR", val, AG_MUTED);

    /* --- PT_LOAD Program Segments Table (y=176..338, h=162) --- */
    ag_panel(6, 176, 628, 162, AG_PANEL, AG_BORDER);
    ag_rect(7, 177, 626, 16, 0x141b28u);
    ag_rect(7, 193, 626, 1, AG_BORDER);

    char seg_hdr[64];
    seg_hdr[0] = 0;
    hs_cat(seg_hdr, (int)sizeof(seg_hdr), "PT_LOAD PROGRAM SEGMENTS (");
    hs_cat_u64(seg_hdr, (int)sizeof(seg_hdr), (vu_u64)g_elf.pt_load_count);
    hs_cat(seg_hdr, (int)sizeof(seg_hdr), ")");
    ag_text(14, 181, seg_hdr, AG_ACCENT);
    ag_text(350, 181, "Click row or HEX> to inspect in Hex", AG_MUTED);

    if (g_elf.pt_load_count > HS_ELF_VIS_ROWS) {
        if (ag_button(586, 178, 18, 14, "^", 0, AG_ACCENT, clicked, mx, my)) {
            if (g_elf_scroll > 0) g_elf_scroll--;
            *changed = 1;
        }
        if (ag_button(608, 178, 18, 14, "v", 0, AG_ACCENT, clicked, mx, my)) {
            if (g_elf_scroll + HS_ELF_VIS_ROWS < g_elf.pt_load_count) g_elf_scroll++;
            *changed = 1;
        }
    }

    /* Table Column Headers */
    ag_rect(7, 194, 626, 14, 0x101623u);
    ag_text(14,  198, "SEG",    AG_MUTED);
    ag_text(44,  198, "VADDR",  AG_MUTED);
    ag_text(168, 198, "OFFSET", AG_MUTED);
    ag_text(246, 198, "FILESZ", AG_MUTED);
    ag_text(332, 198, "MEMSZ",  AG_MUTED);
    ag_text(418, 198, "ALIGN",  AG_MUTED);
    ag_text(486, 198, "R / W / X", AG_MUTED);
    ag_text(576, 198, "INSPECT", AG_MUTED);
    ag_rect(7, 208, 626, 1, 0x243049u);

    if (g_elf.pt_load_count == 0) {
        ag_text(180, 248, "No PT_LOAD segments found within loaded bytes", AG_MUTED);
    } else {
        for (int row = 0; row < HS_ELF_VIS_ROWS; ++row) {
            int idx = g_elf_scroll + row;
            if (idx >= g_elf.pt_load_count) break;
            const HsPhdr *ph = &g_elf.pt_loads[idx];
            int ry = 212 + row * 19;

            unsigned rbg = (row & 1) ? 0x131a29u : 0x0f1522u;
            ag_rect(10, ry, 620, 17, rbg);

            /* Segment index */
            char sidx[8];
            sidx[0] = '#'; sidx[1] = 0;
            hs_cat_u64(sidx, (int)sizeof(sidx), (vu_u64)idx);
            ag_text(14, ry + 5, sidx, AG_ACCENT);

            /* VADDR */
            char s_va[24];
            s_va[0] = 0;
            hs_cat(s_va, (int)sizeof(s_va), "0x");
            hs_cat_hex(s_va, (int)sizeof(s_va), ph->p_vaddr, 16);
            ag_text(44, ry + 5, s_va, AG_TEXT);

            /* OFFSET */
            char s_off[20];
            s_off[0] = 0;
            hs_cat(s_off, (int)sizeof(s_off), "0x");
            hs_cat_hex(s_off, (int)sizeof(s_off), ph->p_offset, 8);
            ag_text_clip(168, ry + 5, 74, s_off, HS_COL_PRINT);

            /* FILESZ */
            char s_fsz[20];
            s_fsz[0] = 0;
            hs_cat(s_fsz, (int)sizeof(s_fsz), "0x");
            hs_cat_hex(s_fsz, (int)sizeof(s_fsz), ph->p_filesz, 8);
            ag_text_clip(246, ry + 5, 82, s_fsz, AG_TEXT);

            /* MEMSZ */
            char s_msz[20];
            s_msz[0] = 0;
            hs_cat(s_msz, (int)sizeof(s_msz), "0x");
            hs_cat_hex(s_msz, (int)sizeof(s_msz), ph->p_memsz, 8);
            ag_text_clip(332, ry + 5, 82, s_msz,
                ph->p_memsz > ph->p_filesz ? AG_WARN : AG_TEXT);

            /* ALIGN */
            char s_aln[16];
            s_aln[0] = 0;
            hs_cat_hex_compact(s_aln, (int)sizeof(s_aln), ph->p_align, 2);
            ag_text_clip(418, ry + 5, 62, s_aln, AG_MUTED);

            /* R / W / X Badges */
            hs_draw_rwx_badge(486, ry + 1, 'R', (ph->p_flags & ELF_PF_R) != 0u, AG_OK);
            hs_draw_rwx_badge(511, ry + 1, 'W', (ph->p_flags & ELF_PF_W) != 0u, AG_WARN);
            hs_draw_rwx_badge(536, ry + 1, 'X', (ph->p_flags & ELF_PF_X) != 0u, HS_COL_EXEC);

            /* Jump button or row click */
            int jump = ag_button(574, ry + 1, 50, 15, "HEX>", 0, AG_ACCENT, clicked, mx, my);
            if (!jump && clicked && ag_hit(mx, my, 10, ry, 560, 17)) jump = 1;
            if (jump) {
                if (ph->p_offset < (vu_u64)g_len) {
                    hs_jump_to_offset((unsigned)ph->p_offset);
                    char m[80];
                    m[0] = 0;
                    hs_cat(m, (int)sizeof(m), "Inspecting PT_LOAD #");
                    hs_cat_u64(m, (int)sizeof(m), (vu_u64)idx);
                    hs_cat(m, (int)sizeof(m), " at offset 0x");
                    hs_cat_hex(m, (int)sizeof(m), ph->p_offset, 6);
                    hs_set_status(m);
                } else {
                    hs_set_status("Segment offset beyond loaded 64 KiB window");
                }
                *changed = 1;
            }
        }
    }

    /* Visual File Segment Map Bar at bottom (y=311..333) */
    ag_panel(12, 311, 616, 22, AG_WELL, 0x26334cu);
    ag_text(18, 319, "FILE MAP", AG_MUTED);
    const int mx0 = 74, mw = 546, my0 = 315, mh = 14;
    ag_rect(mx0, my0, mw, mh, 0x0d1320u);
    ag_frame(mx0, my0, mw, mh, 0x2b3954u);
    if (g_file_size > 0u) {
        for (int i = 0; i < g_elf.pt_load_count; ++i) {
            const HsPhdr *ph = &g_elf.pt_loads[i];
            if (ph->p_filesz == 0u || ph->p_offset >= g_file_size) continue;
            vu_u64 rem_file = g_file_size - ph->p_offset;
            vu_u64 seg_len = ph->p_filesz > rem_file ? rem_file : ph->p_filesz;
            vu_u64 end_off = ph->p_offset + seg_len;
            int x0 = mx0 + 1 + (int)((ph->p_offset * (vu_u64)(mw - 2)) / g_file_size);
            int x1 = mx0 + 1 + (int)((end_off * (vu_u64)(mw - 2)) / g_file_size);
            if (x1 <= x0) x1 = x0 + 2;
            if (x1 > mx0 + mw - 1) x1 = mx0 + mw - 1;
            unsigned scol = (ph->p_flags & ELF_PF_X)
                ? ((ph->p_flags & ELF_PF_W) ? HS_COL_EXEC : AG_ACCENT)
                : ((ph->p_flags & ELF_PF_W) ? AG_WARN : AG_OK);
            ag_rect(x0, my0 + 1, x1 - x0, mh - 2, ag_blend(AG_WELL, scol, 175));
            ag_frame(x0, my0 + 1, x1 - x0, mh - 2, scol);
            if (x1 - x0 >= 24) {
                char tag[10];
                tag[0] = '#'; tag[1] = 0;
                hs_cat_u64(tag, (int)sizeof(tag), (vu_u64)i);
                ag_text_clip(x0 + 3, my0 + 4, x1 - x0 - 4, tag, 0xffffffu);
            }
        }
    }
}

/* =========================================================================
 * View 3: 256-Bin Byte Frequency Histogram & IEEE CRC-32 Stats
 * ========================================================================= */

static void hs_draw_stat_card(int x, int y, int w, int h, unsigned accent,
                              const char *title, const char *big, const char *sub) {
    ag_panel(x, y, w, h, AG_PANEL, AG_BORDER);
    ag_rect(x + 1, y + 1, w - 2, 2, accent);
    ag_text(x + 8, y + 7, title, AG_MUTED);
    ag_text_clip(x + 8, y + 19, w - 16, big, AG_TEXT);
    ag_text_clip(x + 8, y + 32, w - 16, sub, accent);
}

static void hs_draw_class_card(int x, int y, int w, int h, unsigned col,
                               const char *title, unsigned count, unsigned total) {
    ag_panel(x, y, w, h, AG_WELL, 0x26334cu);
    ag_rect(x + 1, y + 1, 3, h - 2, col);
    ag_text(x + 8, y + 5, title, AG_MUTED);

    char num[32];
    num[0] = 0;
    hs_cat_u64(num, (int)sizeof(num), count);
    hs_cat(num, (int)sizeof(num), " B");
    ag_text(x + 8, y + 17, num, AG_TEXT);

    char pct[16];
    pct[0] = 0;
    hs_cat_pct_x10(pct, (int)sizeof(pct), count, total);
    int pw = ag_slen(pct) * 6;
    ag_text(x + w - pw - 6, y + 17, pct, col);

    /* Proportional fill bar */
    int bw = w - 14;
    ag_rect(x + 8, y + 31, bw, 5, 0x161e30u);
    if (total > 0u && count > 0u) {
        int fw = (int)(((vu_u64)count * (vu_u64)bw) / (vu_u64)total);
        if (fw < 1) fw = 1;
        if (fw > bw) fw = bw;
        ag_rect(x + 8, y + 31, fw, 5, col);
    }
}

static void hs_draw_view_stats(int clicked, int mx, int my,
                               int *changed, unsigned now_ms) {
    /* --- Top 4 Summary Cards (y=52..96, h=44) --- */
    char big[36], sub[36];

    /* Card 1: File Size */
    big[0] = 0;
    hs_cat_u64(big, (int)sizeof(big), g_file_size);
    hs_cat(big, (int)sizeof(big), " bytes");
    sub[0] = 0;
    if (g_truncated) {
        hs_cat(sub, (int)sizeof(sub), "Loaded ");
        hs_cat_u64(sub, (int)sizeof(sub), g_len);
        hs_cat(sub, (int)sizeof(sub), " B (64K)");
    } else if (g_file_size >= 1024u) {
        unsigned kib10 = (unsigned)((g_file_size * 10u) / 1024u);
        hs_cat_u64(sub, (int)sizeof(sub), kib10 / 10u);
        hs_cat(sub, (int)sizeof(sub), ".");
        hs_cat_u64(sub, (int)sizeof(sub), kib10 % 10u);
        hs_cat(sub, (int)sizeof(sub), " KiB (full file)");
    } else {
        hs_cat(sub, (int)sizeof(sub), "100% loaded in RAM");
    }
    hs_draw_stat_card(6, 52, 152, 44, AG_ACCENT, "FILE SIZE", big, sub);

    /* Card 2: Exact IEEE CRC-32 */
    big[0] = 0;
    hs_cat(big, (int)sizeof(big), "0x");
    hs_cat_hex(big, (int)sizeof(big), g_crc32, 8);
    hs_draw_stat_card(164, 52, 152, 44, AG_OK, "IEEE CRC-32", big,
                      g_modified ? "Live (modified buf)" : "IEEE 802.3 exact");

    /* Card 3: Entropy & Unique */
    big[0] = 0;
    hs_cat_u64(big, (int)sizeof(big), g_entropy_x100 / 100u);
    hs_cat(big, (int)sizeof(big), ".");
    if ((g_entropy_x100 % 100u) < 10u) hs_cat(big, (int)sizeof(big), "0");
    hs_cat_u64(big, (int)sizeof(big), g_entropy_x100 % 100u);
    hs_cat(big, (int)sizeof(big), " bits/byte");
    sub[0] = 0;
    hs_cat_u64(sub, (int)sizeof(sub), (vu_u64)g_unique_bytes);
    hs_cat(sub, (int)sizeof(sub), " / 256 unique bins");
    hs_draw_stat_card(322, 52, 152, 44, AG_WARN, "SHANNON ENTROPY", big, sub);

    /* Card 4: Detected Format & Peak Byte */
    sub[0] = 0;
    hs_cat(sub, (int)sizeof(sub), "Peak 0x");
    hs_cat_hex(sub, (int)sizeof(sub), (vu_u64)g_peak_byte, 2);
    hs_cat(sub, (int)sizeof(sub), " (");
    hs_cat_u64(sub, (int)sizeof(sub), g_hist_max);
    hs_cat(sub, (int)sizeof(sub), ")");
    hs_draw_stat_card(480, 52, 154, 44, AG_ACCENT2, "FORMAT & PEAK", g_format_name, sub);

    /* --- 256-Bin Byte Frequency Bar Chart (y=102..260, h=158) --- */
    ag_panel(6, 102, 628, 158, AG_PANEL, AG_BORDER);
    ag_rect(7, 103, 626, 16, 0x141b28u);
    ag_rect(7, 119, 626, 1, AG_BORDER);
    ag_text(14, 107, "256-BIN BYTE FREQUENCY HISTOGRAM (0x00..0xFF)", AG_ACCENT);

    /* Selected bin telemetry on right side of chart header */
    vu_u8 sb = (vu_u8)ag_clamp(g_hist_sel, 0, 255);
    char sel_txt[48], mnem[8];
    hs_byte_mnemonic(sb, mnem);
    sel_txt[0] = 0;
    hs_cat(sel_txt, (int)sizeof(sel_txt), "BIN 0x");
    hs_cat_hex(sel_txt, (int)sizeof(sel_txt), sb, 2);
    hs_cat(sel_txt, (int)sizeof(sel_txt), " ");
    hs_cat(sel_txt, (int)sizeof(sel_txt), mnem);
    hs_cat(sel_txt, (int)sizeof(sel_txt), ": ");
    hs_cat_u64(sel_txt, (int)sizeof(sel_txt), g_hist[sb]);
    hs_cat(sel_txt, (int)sizeof(sel_txt), " (");
    hs_cat_pct_x10(sel_txt, (int)sizeof(sel_txt), g_hist[sb], g_len);
    hs_cat(sel_txt, (int)sizeof(sel_txt), ")");
    int stw = ag_slen(sel_txt) * 6;
    ag_text(628 - stw, 107, sel_txt, hs_byte_color(sb, 1));

    /* Plot well: 512px inner width = EXACTLY 2px per byte bin (0..255) */
    const int px = 66, py = 123, pw = 516, ph = 115;
    const int bx0 = px + 2;
    const int plot_top = py + 5;
    const int plot_h = ph - 9; /* 106px max bar height */
    const int plot_bot = plot_top + plot_h;
    ag_panel(px, py, pw, ph, AG_WELL, 0x26334cu);

    /* Horizontal gridlines + Y-axis labels */
    for (int g = 0; g <= 4; ++g) {
        int gy = plot_top + (g * plot_h) / 4;
        ag_rect(px + 1, gy, pw - 2, 1, (g == 4) ? 0x2b3954u : 0x161f30u);
    }
    char ylbl[16];
    ylbl[0] = 0; hs_cat_u64(ylbl, (int)sizeof(ylbl), g_hist_max);
    ag_text(px - ag_slen(ylbl) * 6 - 4, plot_top - 2, ylbl, AG_MUTED);

    ylbl[0] = 0; hs_cat_u64(ylbl, (int)sizeof(ylbl), g_hist_max / 2u);
    ag_text(px - ag_slen(ylbl) * 6 - 4, plot_top + plot_h / 2 - 3, ylbl, AG_MUTED);

    ag_text(px - 10, plot_bot - 5, "0", AG_MUTED);
    ag_text(14, py + ph + 5, g_hist_sqrt ? "SQRT" : "LIN", 0x5c7299u);

    /* Click anywhere in histogram well to select bin */
    if (clicked && ag_hit(mx, my, bx0, py, 512, ph)) {
        g_hist_sel = ag_clamp((mx - bx0) / 2, 0, 255);
        *changed = 1;
    }

    /* Draw all 256 frequency bars */
    unsigned max_metric = g_hist_sqrt ? ag_isqrt(g_hist_max) : g_hist_max;
    for (int b = 0; b < 256; ++b) {
        unsigned cnt = g_hist[b];
        int x = bx0 + b * 2;
        if (b == g_hist_sel) {
            ag_rect(x, py + 1, 2, ph - 2, 0x1e2c45u);
        }
        if (cnt > 0u && max_metric > 0u) {
            unsigned m = g_hist_sqrt ? ag_isqrt(cnt) : cnt;
            int bh = (int)(((vu_u64)m * (vu_u64)plot_h) / (vu_u64)max_metric);
            if (bh < 2) bh = 2;
            if (bh > plot_h) bh = plot_h;
            unsigned col = (b == g_hist_sel) ? 0xffffffu : hs_byte_color((vu_u8)b, 1);
            ag_rect(x, plot_bot - bh, 2, bh, col);
        }
    }

    /* X-axis ticks aligned directly to bins 0x00, 0x20, ..., 0xE0, 0xFF */
    static const int xticks[9] = { 0, 32, 64, 96, 128, 160, 192, 224, 255 };
    for (int t = 0; t < 9; ++t) {
        int b = xticks[t];
        int tx = bx0 + b * 2;
        ag_rect(tx, py + ph, 1, 3, AG_BORDER2);
        char xl[4];
        xl[0] = hs_hex_upper[b >> 4];
        xl[1] = hs_hex_upper[b & 15];
        xl[2] = 0;
        int lx = tx - 5;
        if (lx < px) lx = px;
        if (lx > px + pw - 12) lx = px + pw - 12;
        ag_text(lx, py + ph + 5, xl, AG_MUTED);
    }

    /* Right Controls Strip inside Histogram panel (x=587..629) */
    if (ag_button(587, 123, 42, 18, g_hist_sqrt ? "SQRT" : "LIN",
                  g_hist_sqrt, AG_WARN, clicked, mx, my)) {
        g_hist_sqrt = !g_hist_sqrt;
        *changed = 1;
    }
    if (ag_button(587, 145, 42, 18, "PEAK", 0, AG_ACCENT, clicked, mx, my)) {
        g_hist_sel = g_peak_byte;
        *changed = 1;
    }
    if (ag_button(587, 167, 42, 18, "FIND", 0, AG_OK, clicked, mx, my)) {
        /* Locate next occurrence of selected byte in file and jump to Hex View */
        if (g_len > 0u) {
            vu_u8 target = (vu_u8)g_hist_sel;
            int found = 0;
            for (unsigned step = 1u; step <= g_len; ++step) {
                unsigned idx = (g_cursor + step) % g_len;
                if (g_buf[idx] == target) {
                    hs_jump_to_offset(idx);
                    char m[80];
                    m[0] = 0;
                    hs_cat(m, (int)sizeof(m), "Found byte 0x");
                    hs_cat_hex(m, (int)sizeof(m), target, 2);
                    hs_cat(m, (int)sizeof(m), " at offset 0x");
                    hs_cat_hex(m, (int)sizeof(m), idx, 6);
                    hs_set_status(m);
                    found = 1;
                    break;
                }
            }
            if (!found) {
                hs_set_status("Selected byte value does not occur in file");
                hs_set_toast("NOT FOUND", now_ms);
            }
        }
        *changed = 1;
    }

    /* Large selected-byte glyph badge */
    ag_panel(587, 190, 42, 48, AG_WELL, hs_byte_color(sb, 1));
    char h2[3];
    h2[0] = hs_hex_upper[sb >> 4];
    h2[1] = hs_hex_upper[sb & 15u];
    h2[2] = 0;
    ag_text_s(597, 198, h2, hs_byte_color(sb, 1), 2);
    int mw_px = ag_slen(mnem) * 6;
    ag_text(587 + (42 - mw_px) / 2, 222, mnem, AG_TEXT);

    /* --- Byte-Class Breakdown Panel (y=264..338, h=74) --- */
    ag_panel(6, 264, 628, 74, AG_PANEL, AG_BORDER);

    /* Stacked composition bar */
    const int sx = 14, sy = 271, sw = 612, sh = 13;
    ag_panel(sx, sy, sw, sh, AG_WELL, 0x2b3954u);
    if (g_len > 0u) {
        int inner_w = sw - 2;
        int w_nul   = (int)(((vu_u64)g_cnt_nul   * (vu_u64)inner_w) / (vu_u64)g_len);
        int w_ctrl  = (int)(((vu_u64)g_cnt_ctrl  * (vu_u64)inner_w) / (vu_u64)g_len);
        int w_print = (int)(((vu_u64)g_cnt_print * (vu_u64)inner_w) / (vu_u64)g_len);
        int w_high  = inner_w - w_nul - w_ctrl - w_print;
        if (w_high < 0) w_high = 0;
        int cx = sx + 1;
        if (w_nul   > 0) { ag_rect(cx, sy + 1, w_nul,   sh - 2, HS_COL_NUL);   cx += w_nul; }
        if (w_ctrl  > 0) { ag_rect(cx, sy + 1, w_ctrl,  sh - 2, HS_COL_CTRL);  cx += w_ctrl; }
        if (w_print > 0) { ag_rect(cx, sy + 1, w_print, sh - 2, HS_COL_PRINT); cx += w_print; }
        if (w_high  > 0) { ag_rect(cx, sy + 1, w_high,  sh - 2, HS_COL_HIGH); }
    }

    /* 4 Class Breakdown Cards */
    hs_draw_class_card(14,  290, 149, 42, HS_COL_NUL,   "NUL (0x00)",       g_cnt_nul,   g_len);
    hs_draw_class_card(168, 290, 149, 42, HS_COL_CTRL,  "CTRL (01-1F,7F)",  g_cnt_ctrl,  g_len);
    hs_draw_class_card(322, 290, 149, 42, HS_COL_PRINT, "PRINTABLE (20-7E)",g_cnt_print, g_len);
    hs_draw_class_card(476, 290, 150, 42, HS_COL_HIGH,  "HIGH (80-FF)",     g_cnt_high,  g_len);
}

/* =========================================================================
 * Full Frame Renderer & Toolbar Interaction
 * ========================================================================= */

static void hs_draw_frame(int clicked, int mx, int my, unsigned now_ms,
                          int *changed, int *want_txt, int *want_bmp) {
    ag_clear(AG_BG);

    /* Top Studio Header Bar (y=0..23) */
    ag_grad_h(0, 0, AG_W, 24, 0x141b29u, 0x1e2942u);
    ag_rect(0, 23, AG_W, 1, AG_BORDER);
    ag_rect(6, 5, 4, 14, AG_ACCENT);
    ag_text(14, 8, "HEXSTUDIO", AG_TEXT);

    char sub[80];
    sub[0] = 0;
    hs_cat(sub, (int)sizeof(sub), g_path);
    hs_cat(sub, (int)sizeof(sub), " [");
    hs_cat(sub, (int)sizeof(sub), g_format_name);
    hs_cat(sub, (int)sizeof(sub), "] ");
    hs_cat_u64(sub, (int)sizeof(sub), g_file_size);
    hs_cat(sub, (int)sizeof(sub), "B");
    if (g_modified) hs_cat(sub, (int)sizeof(sub), " *MOD");
    ag_text_clip(76, 8, 434, sub, AG_MUTED);

    /* Right status pill (toast or live CRC-32) */
    char pill[28];
    unsigned pill_col = AG_ACCENT;
    if (g_toast[0] && (int)(g_toast_until - now_ms) > 0) {
        ag_scpy(pill, g_toast, (int)sizeof(pill));
        pill_col = AG_OK;
    } else {
        pill[0] = 0;
        hs_cat(pill, (int)sizeof(pill), "CRC ");
        hs_cat_hex(pill, (int)sizeof(pill), g_crc32, 8);
    }
    int pw = ag_slen(pill) * 6;
    ag_panel(AG_W - pw - 16, 4, pw + 10, 16, AG_WELL, AG_BORDER);
    ag_text(AG_W - pw - 11, 8, pill, pill_col);

    /* Toolbar Row (y=24..48) */
    ag_rect(0, 24, AG_W, 25, 0x121825u);
    ag_rect(0, 48, AG_W, 1, AG_BORDER);

    /* 3 View Tabs */
    if (ag_button(6, 27, 54, 19, "1 HEX", g_view == VIEW_HEX, AG_ACCENT, clicked, mx, my)) {
        g_view = VIEW_HEX;
        *changed = 1;
    }
    if (ag_button(63, 27, 64, 19, "2 ELF64", g_view == VIEW_ELF, AG_ACCENT2, clicked, mx, my)) {
        g_view = VIEW_ELF;
        g_edit_mode = 0;
        *changed = 1;
    }
    if (g_elf.is_elf && g_elf.is_64 && !g_elf.truncated_hdr) {
        ag_rect(120, 30, 4, 4, AG_OK);
    }
    if (ag_button(130, 27, 64, 19, "3 STATS", g_view == VIEW_STATS, AG_WARN, clicked, mx, my)) {
        g_view = VIEW_STATS;
        g_edit_mode = 0;
        *changed = 1;
    }

    ag_rect(198, 29, 1, 15, AG_BORDER);

    /* 4 Quick-Switch Preset Buttons */
    static const int px_pos[HS_PRESET_COUNT] = { 203, 240, 277, 342 };
    static const int px_wid[HS_PRESET_COUNT] = {  34,  34,  62,  66 };
    for (int i = 0; i < HS_PRESET_COUNT; ++i) {
        int active = ag_streq(g_path, hs_preset_paths[i]);
        if (ag_button(px_pos[i], 27, px_wid[i], 19, hs_preset_labels[i],
                      active, AG_ACCENT, clicked, mx, my)) {
            if (hs_load_file(hs_preset_paths[i]) == 0) {
                char t[24];
                t[0] = 0;
                hs_cat(t, (int)sizeof(t), "OPEN ");
                hs_cat(t, (int)sizeof(t), hs_preset_labels[i]);
                hs_set_toast(t, now_ms);
            } else {
                char m[80];
                m[0] = 0;
                hs_cat(m, (int)sizeof(m), "Cannot open ");
                hs_cat(m, (int)sizeof(m), hs_preset_paths[i]);
                hs_set_status(m);
                hs_set_toast("NO FILE", now_ms);
            }
            *changed = 1;
        }
    }

    /* Revert / Arg / Reload button */
    const char *aux_lbl = g_modified ? "REVERT" : (g_arg_path[0] ? "ARG" : "RELOAD");
    unsigned aux_col = g_modified ? AG_WARN : AG_ACCENT;
    if (ag_button(411, 27, 48, 19, aux_lbl, g_modified, aux_col, clicked, mx, my)) {
        if (g_modified) {
            hs_revert_edits(now_ms);
        } else if (g_arg_path[0]) {
            if (hs_load_file(g_arg_path) == 0) hs_set_toast("OPEN ARG", now_ms);
            else hs_set_status("Cannot reload argv[1] file");
        } else if (!g_synthetic) {
            if (hs_load_file(g_path) == 0) hs_set_toast("RELOADED", now_ms);
        }
        *changed = 1;
    }

    ag_rect(463, 29, 1, 15, AG_BORDER);

    /* Export Buttons */
    if (ag_button(468, 27, 82, 19, "E:TXT RPT", 0, AG_OK, clicked, mx, my)) {
        *want_txt = 1;
        *changed = 1;
    }
    if (ag_button(554, 27, 80, 19, "S:BMP CAP", 0, AG_ACCENT, clicked, mx, my)) {
        *want_bmp = 1;
        *changed = 1;
    }

    /* Render Active View */
    if (g_view == VIEW_HEX)
        hs_draw_view_hex(clicked, mx, my, changed, now_ms);
    else if (g_view == VIEW_ELF)
        hs_draw_view_elf(clicked, mx, my, changed, now_ms);
    else
        hs_draw_view_stats(clicked, mx, my, changed, now_ms);

    /* Bottom Status Bar (y=342..359) */
    char right[44];
    right[0] = 0;
    if (g_view == VIEW_HEX) {
        hs_cat(right, (int)sizeof(right), "OFF 0x");
        hs_cat_hex(right, (int)sizeof(right), g_cursor, 6);
        hs_cat(right, (int)sizeof(right), "  ");
        hs_cat_u64(right, (int)sizeof(right), g_len);
        hs_cat(right, (int)sizeof(right), "B");
    } else if (g_view == VIEW_ELF) {
        hs_cat(right, (int)sizeof(right), g_elf.is_64 ? "ELF64  PT_LOAD:" : "NON-ELF64  ");
        if (g_elf.is_64) hs_cat_u64(right, (int)sizeof(right), (vu_u64)g_elf.pt_load_count);
        else { hs_cat_u64(right, (int)sizeof(right), g_len); hs_cat(right, (int)sizeof(right), "B"); }
    } else {
        hs_cat(right, (int)sizeof(right), "BIN 0x");
        hs_cat_hex(right, (int)sizeof(right), (vu_u64)g_hist_sel, 2);
        hs_cat(right, (int)sizeof(right), "  CNT:");
        hs_cat_u64(right, (int)sizeof(right), g_hist[g_hist_sel & 255]);
    }
    ag_statusbar(g_status, right);
}

/* =========================================================================
 * Keyboard Input Handler
 * ========================================================================= */

static int hs_hex_nibble(int k) {
    if (k >= '0' && k <= '9') return k - '0';
    if (k >= 'a' && k <= 'f') return 10 + (k - 'a');
    if (k >= 'A' && k <= 'F') return 10 + (k - 'A');
    return -1;
}

/* Returns: -1 = quit, 0 = ignored, 1 = redraw needed */
static int hs_handle_key(int key, unsigned now_ms, int *want_txt, int *want_bmp) {
    if (key == 27) return -1; /* Esc always quits */

    /* Hex nibble edit mode in View 1 */
    if (g_view == VIEW_HEX && g_edit_mode && g_len > 0u) {
        if (key == '\n' || key == '\r' || key == '\t') {
            g_edit_mode = 0;
            g_edit_low = 0;
            hs_set_status("Finished hex edit");
            return 1;
        }
        int nib = hs_hex_nibble(key);
        if (nib >= 0) {
            vu_u8 cur = g_buf[g_cursor];
            if (!g_edit_low) {
                cur = (vu_u8)((cur & 0x0fu) | ((vu_u8)nib << 4));
                hs_modify_byte(g_cursor, cur);
                g_edit_low = 1;
            } else {
                cur = (vu_u8)((cur & 0xf0u) | (vu_u8)nib);
                hs_modify_byte(g_cursor, cur);
                g_edit_low = 0;
                if (g_cursor + 1u < g_len) g_cursor++;
                hs_ensure_cursor_visible();
            }
            return 1;
        }
        if (key == 'q' || key == 'Q') return -1;
        return 0;
    }

    if (key == 'q' || key == 'Q') return -1;

    /* View switching: 1, 2, 3 or Tab */
    if (key == '1') { g_view = VIEW_HEX;   return 1; }
    if (key == '2') { g_view = VIEW_ELF;   g_edit_mode = 0; return 1; }
    if (key == '3') { g_view = VIEW_STATS; g_edit_mode = 0; return 1; }
    if (key == '\t') {
        g_view = (g_view + 1) % 3;
        g_edit_mode = 0;
        return 1;
    }

    /* Export shortcuts */
    if (key == 'e' || key == 'E') { *want_txt = 1; return 1; }
    if (key == 'S' || key == 'b' || key == 'B') { *want_bmp = 1; return 1; }

    /* Revert edits / Reload */
    if (key == 'r' || key == 'R') {
        if (g_modified) hs_revert_edits(now_ms);
        else if (!g_synthetic) {
            if (hs_load_file(g_path) == 0) hs_set_toast("RELOADED", now_ms);
        }
        return 1;
    }

    /* Enter edit mode in Hex View */
    if ((key == '\n' || key == '\r') && g_view == VIEW_HEX && g_len > 0u) {
        g_edit_mode = 1;
        g_edit_low = 0;
        hs_set_status("HEX EDIT: type 0-9 / A-F to edit byte, Enter to exit");
        return 1;
    }

    /* View-specific navigation */
    if (g_view == VIEW_HEX && g_len > 0u) {
        unsigned page = (unsigned)HS_HEX_ROWS * HS_BYTES_PER_ROW;
        if (key == 'w' || key == 'k') {
            if (g_cursor >= HS_BYTES_PER_ROW) g_cursor -= HS_BYTES_PER_ROW;
            else g_cursor = 0u;
            hs_ensure_cursor_visible();
            return 1;
        }
        if (key == 's' || key == 'j') {
            if (g_cursor + HS_BYTES_PER_ROW < g_len) g_cursor += HS_BYTES_PER_ROW;
            else g_cursor = g_len - 1u;
            hs_ensure_cursor_visible();
            return 1;
        }
        if (key == 'a' || key == 'h') {
            if (g_cursor > 0u) g_cursor--;
            hs_ensure_cursor_visible();
            return 1;
        }
        if (key == 'd' || key == 'l') {
            if (g_cursor + 1u < g_len) g_cursor++;
            hs_ensure_cursor_visible();
            return 1;
        }
        if (key == '[' || key == 'u' || key == 'W') {
            g_cursor = (g_cursor > page) ? (g_cursor - page) : 0u;
            hs_ensure_cursor_visible();
            return 1;
        }
        if (key == ']' || key == 'n') {
            g_cursor = (g_cursor + page < g_len) ? (g_cursor + page) : (g_len - 1u);
            hs_ensure_cursor_visible();
            return 1;
        }
        if (key == 'g') {
            g_cursor = 0u;
            g_scroll_row = 0u;
            return 1;
        }
        if (key == 'G') {
            g_cursor = g_len - 1u;
            hs_ensure_cursor_visible();
            return 1;
        }
        if (key == '+' || key == '=') {
            hs_modify_byte(g_cursor, (vu_u8)(g_buf[g_cursor] + 1u));
            return 1;
        }
        if (key == '-' || key == '_') {
            hs_modify_byte(g_cursor, (vu_u8)(g_buf[g_cursor] - 1u));
            return 1;
        }
    } else if (g_view == VIEW_ELF) {
        if ((key == 'w' || key == '[' || key == 'k') && g_elf_scroll > 0) {
            g_elf_scroll--;
            return 1;
        }
        if ((key == 's' || key == ']' || key == 'j') &&
            g_elf_scroll + HS_ELF_VIS_ROWS < g_elf.pt_load_count) {
            g_elf_scroll++;
            return 1;
        }
    } else if (g_view == VIEW_STATS) {
        if (key == 'a' || key == 'h') { g_hist_sel = (g_hist_sel + 255) & 255; return 1; }
        if (key == 'd' || key == 'l') { g_hist_sel = (g_hist_sel + 1) & 255; return 1; }
        if (key == 'w' || key == '[') { g_hist_sel = (g_hist_sel + 240) & 255; return 1; }
        if (key == 's' || key == ']') { g_hist_sel = (g_hist_sel + 16) & 255; return 1; }
        if (key == ' ') { g_hist_sqrt = !g_hist_sqrt; return 1; }
    }

    return 0;
}

/* =========================================================================
 * CLI Help & Headless Self-Test
 * ========================================================================= */

static void hs_print_help(void) {
    vibe_print(
        "HexStudio - Interactive Hex Editor, ELF64 Inspector & Histogram Studio\n"
        "Usage: run hexstudio [FILE | --self-test | --help]\n"
        "  FILE         Inspect file (defaults to /bin/wc, reads up to 64 KiB)\n"
        "  --self-test  Verify ELF64 parser & CRC-32, export test TXT & BMP\n"
        "  --help       Show this usage message\n"
        "Controls (640x360 studio):\n"
        "  1 / 2 / 3 / Tab   Switch view (Hex+Inspector, ELF64, Histogram+Stats)\n"
        "  w/a/s/d           Move cursor / scroll rows / select histogram bin\n"
        "  [ / ] or PgUp/Dn  Page Up / Page Down (g/G = Home/End)\n"
        "  Enter / +/-       Edit selected byte in memory (r = Revert/Reload)\n"
        "  e                 Export report to /home/user/hexstudio.txt\n"
        "  S (Shift+S) / b   Export BMP screenshot to /home/user/hexstudio.bmp\n"
        "  q / Esc           Quit cleanly\n"
    );
}

static int hs_run_self_test(void) {
    /* Allocate framebuffer & I/O scratch headlessly (no GUI window needed) */
    if (!ag_fb) {
        ag_fb = (unsigned *)vibe_alloc(AG_W * AG_H * 4u);
        if (!ag_fb) { vibe_print("hexstudio: alloc fb failed\n"); return 1; }
    }
    if (!ag_io_scratch) {
        ag_io_scratch = (unsigned char *)vibe_alloc(65536u);
        if (!ag_io_scratch) { vibe_print("hexstudio: alloc scratch failed\n"); return 1; }
    }
    if (hs_alloc_buffers() < 0) {
        vibe_print("hexstudio: alloc buffers failed\n");
        return 1;
    }

    /* 1. Verify IEEE 802.3 CRC-32 standard test vector ("123456789" -> 0xCBF43926) */
    vu_u32 vec_crc = vu_crc32_update(0u, "123456789", 9u);
    if (vec_crc != 0xcbf43926u) {
        vibe_print("hexstudio: crc32 vector mismatch\n");
        return 1;
    }

    /* 2. Load /bin/wc, falling back to synthetic ELF64 header if absent */
    if (hs_load_file("/bin/wc") < 0 || !g_elf.is_elf || !g_elf.is_64) {
        hs_load_synthetic_elf();
    }

    /* 3. Verify ELF64 parsing */
    if (!g_elf.is_elf || !g_elf.is_64 || g_elf.truncated_hdr ||
        g_elf.e_machine != 62u || g_elf.pt_load_count < 1 || g_elf.e_entry == 0u) {
        vibe_print("hexstudio: ELF64 verification failed\n");
        return 1;
    }

    /* 4. Verify histogram partition & streaming CRC-32 consistency */
    unsigned hsum = 0u;
    for (int i = 0; i < 256; ++i) hsum += g_hist[i];
    if (hsum != g_len ||
        g_cnt_nul + g_cnt_ctrl + g_cnt_print + g_cnt_high != g_len) {
        vibe_print("hexstudio: histogram count mismatch\n");
        return 1;
    }
    unsigned split = g_len / 2u;
    vu_u32 crc_a = vu_crc32_update(0u, g_buf, split);
    vu_u32 crc_b = vu_crc32_update(crc_a, g_buf + split, g_len - split);
    if (crc_b != g_crc32) {
        vibe_print("hexstudio: incremental crc32 mismatch\n");
        return 1;
    }

    /* 5. Exercise all 3 render views headlessly into ag_fb */
    int chg = 0, wt = 0, wb = 0;
    g_view = VIEW_STATS;
    hs_draw_frame(0, -1, -1, 0u, &chg, &wt, &wb);
    g_view = VIEW_ELF;
    hs_draw_frame(0, -1, -1, 0u, &chg, &wt, &wb);
    g_view = VIEW_HEX;
    hs_draw_frame(0, -1, -1, 0u, &chg, &wt, &wb);

    /* 6. Export & read-back verify /home/user/hexstudio-test.txt & .bmp */
    const char *txt_path = "/home/user/hexstudio-test.txt";
    long rc_txt = hs_save_report_path(txt_path);
    if (rc_txt < 0 && rc_txt != -VIBE_EEXIST) {
        vibe_print("hexstudio: test report export failed\n");
        return 1;
    }
    char txt_chk[16];
    if (vibe_pread_file(txt_path, txt_chk, 13u, 0u) < 13 ||
        vu_memcmp(txt_chk, "=== HexStudio", 13u) != 0) {
        vibe_print("hexstudio: test report verification failed\n");
        return 1;
    }

    const char *bmp_path = "/home/user/hexstudio-test.bmp";
    long rc_bmp = ag_save_bmp_region(bmp_path, 0, 0, AG_W, AG_H);
    if (rc_bmp < 54 && rc_bmp != -VIBE_EEXIST) {
        vibe_print("hexstudio: test bmp export failed\n");
        return 1;
    }
    unsigned char bmp_hdr[54];
    if (vibe_pread_file(bmp_path, bmp_hdr, 54u, 0u) < 54 ||
        bmp_hdr[0] != 'B' || bmp_hdr[1] != 'M' || ag_rd16(bmp_hdr + 28) != 24u) {
        vibe_print("hexstudio: test bmp verification failed\n");
        return 1;
    }

    vibe_print("hexstudio: OK\n");
    return 0;
}

/* =========================================================================
 * Main Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    g_arg_path[0] = 0;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            hs_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return hs_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("hexstudio: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            hs_print_help();
            return 1;
        }
        if (!g_arg_path[0]) {
            ag_scpy(g_arg_path, argv[i], (int)sizeof(g_arg_path));
        }
    }

    if (ag_init() < 0) {
        vibe_print("hexstudio: canvas unavailable\n");
        return 1;
    }
    if (hs_alloc_buffers() < 0) {
        vibe_print("hexstudio: out of memory\n");
        return 1;
    }

    /* Load argv[1] if given, else /bin/wc, else remaining presets, else synthetic ELF64 */
    int loaded = 0;
    if (g_arg_path[0]) {
        if (hs_load_file(g_arg_path) == 0) loaded = 1;
    }
    if (!loaded) {
        for (int i = 0; i < HS_PRESET_COUNT; ++i) {
            if (hs_load_file(hs_preset_paths[i]) == 0) {
                loaded = 1;
                if (g_arg_path[0]) {
                    char m[112];
                    m[0] = 0;
                    hs_cat(m, (int)sizeof(m), "Cannot open ");
                    hs_cat(m, (int)sizeof(m), g_arg_path);
                    hs_cat(m, (int)sizeof(m), "; opened ");
                    hs_cat(m, (int)sizeof(m), hs_preset_paths[i]);
                    hs_set_status(m);
                }
                break;
            }
        }
    }
    if (!loaded) {
        hs_load_synthetic_elf();
    } else if (!g_arg_path[0]) {
        hs_set_status("WASD:Move  [/]:PgUp/Dn  Enter:Edit  1-3:Views  E:TXT  S/B:BMP  Q:Quit");
    }

    int need_redraw = 1;

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();

        /* Clear expired toast pill */
        if (g_toast[0] && (int)(now_ms - g_toast_until) >= 0) {
            g_toast[0] = 0;
            need_redraw = 1;
        }

        if (need_redraw) {
            int chg = 0, wt = 0, wb = 0;
            hs_draw_frame(0, -1, -1, now_ms, &chg, &wt, &wb);
            if (ag_present() < 0) break;
            need_redraw = 0;
        }

        int quit = 0;
        int want_txt = 0;
        int want_bmp = 0;

        /* Drain keyboard events */
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            int res = hs_handle_key((int)k, now_ms, &want_txt, &want_bmp);
            if (res < 0) { quit = 1; break; }
            if (res > 0) need_redraw = 1;
        }
        if (quit) break;

        /* Drain mouse clicks */
        for (;;) {
            long clk = vibe_click();
            if (clk < 0) { quit = 1; break; }
            if (clk == 0) break;
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) { quit = 1; break; }
            int chg = 0;
            hs_draw_frame(1, (int)rx, (int)ry, now_ms, &chg, &want_txt, &want_bmp);
            if (chg) need_redraw = 1;
        }
        if (quit) break;

        if (want_txt) {
            hs_export_report_interactive(now_ms);
            need_redraw = 1;
        }
        if (want_bmp) {
            /* Ensure ag_fb holds the current clean frame before BMP capture */
            int chg = 0, wt = 0, wb = 0;
            hs_draw_frame(0, -1, -1, now_ms, &chg, &wt, &wb);
            hs_export_bmp_interactive(now_ms);
            need_redraw = 1;
        }

        if (!need_redraw) {
            vibe_sleep(16);
        }
    }

    return 0;
}
