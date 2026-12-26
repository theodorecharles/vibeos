/* VibeCPU — Interactive 16-Bit RISC CPU Architecture Simulator, Two-Pass
 * Assembler, Live Assembly Debugger & Animated Datapath Explorer for VibeOS
 * (640x360 freestanding x86-64 ELF64).
 *
 * Architecture:
 *   - 16-bit RISC ISA with fixed 16-bit machine words (256-word Instruction
 *     Memory, 256-word 16-bit Data RAM, 8 general-purpose registers R0..R7,
 *     PC, SP, FLAGS Z/N/C, and 16-bit Console Output Register + LED bar).
 *   - Real Two-Pass Label-Resolving Assembler supporting all 21 mnemonics:
 *     MOV, ADD, SUB, MUL, AND, OR, XOR, SHL, SHR, CMP, JMP, JZ, JNZ, JL, JG,
 *     CALL, RET, LD, ST, OUT, HLT (plus direct/indexed RAM addressing).
 *   - 5 Preloaded Assembly Programs (1..5):
 *     1. Fibonacci Sequence (1..144)
 *     2. Sieve of Eratosthenes (primes 2..47)
 *     3. Array Bubble Sort (8 numbers sorted live in Data RAM)
 *     4. Recursive Factorial (1!..6!=720 with live CALL/RET stack frames)
 *     5. 16-Bit Binary LED Chaser (SHL/SHR/OR/XOR animated output bar)
 *   - Live animated datapath diagram, scrollable assembly listing with
 *     clickable breakpoints, register/flag monitor, Data RAM hex inspector,
 *     console output stream, clock speed slider, and 24-bit BMP export.
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * Architecture & UI Constants (640 x 360)
 * ========================================================================= */

#define CPU_IMEM_MAX    256
#define CPU_RAM_MAX     256
#define CPU_OUT_MAX     64
#define ASM_MAX_LINES   128
#define ASM_LINE_CAP    64
#define ASM_MAX_LABELS  64
#define ASM_LABEL_CAP   24
#define NUM_PROGRAMS    5

#define SPEED_MIN       1
#define SPEED_MAX       60

/* Extended neon accents for animated datapath visualization */
#define COL_CYAN        0x22d3eeu
#define COL_CYAN_DIM    0x0e7490u
#define COL_AMBER       0xf59e0bu
#define COL_AMBER_HI    0xfbbf24u
#define COL_AMBER_DIM   0x92400eu
#define COL_VIOLET      0xa855f7u
#define COL_WIRE_OFF    0x243148u
#define COL_GRID_DOT    0x162033u

/* Layout Regions */
#define DP_X            6
#define DP_Y            50
#define DP_W            408
#define DP_H            178

#define REG_X           6
#define REG_Y           231
#define REG_W           214
#define REG_H           108

#define RAM_X           224
#define RAM_Y           231
#define RAM_W           190
#define RAM_H           108

#define ASM_X           418
#define ASM_Y           50
#define ASM_W           216
#define ASM_H           186
#define ASM_VIS_ROWS    15

#define OUT_X           418
#define OUT_Y           239
#define OUT_W           216
#define OUT_H           100

/* =========================================================================
 * 16-Bit RISC Opcode Encoding
 *
 * Word format (16 bits):
 *   [15:11] 5-bit opcode (0..23)
 *   ALU / MOV / OUT (reg or imm7):
 *     [10:8] Rd/Rs, [7] imm_flag,
 *     if imm_flag==0: [6:4] Rs2, [3:0] 0
 *     if imm_flag==1: [6:0] imm7 (0..127)
 *   MOVI / LDD / STD:
 *     [10:8] reg, [7:0] imm8/addr8 (0..255)
 *   LD / ST (indexed):
 *     [10:8] reg, [7] 0, [6:4] base_reg, [3:0] off4 (0..15)
 *   JMP / JZ / JNZ / JL / JG / CALL:
 *     [10:0] target PC (0..255)
 * ========================================================================= */

enum CpuOpcode {
    OP_HLT  = 0,
    OP_MOV  = 1,
    OP_ADD  = 2,
    OP_SUB  = 3,
    OP_MUL  = 4,
    OP_AND  = 5,
    OP_OR   = 6,
    OP_XOR  = 7,
    OP_SHL  = 8,
    OP_SHR  = 9,
    OP_CMP  = 10,
    OP_JMP  = 11,
    OP_JZ   = 12,
    OP_JNZ  = 13,
    OP_JL   = 14,
    OP_JG   = 15,
    OP_CALL = 16,
    OP_RET  = 17,
    OP_LD   = 18,
    OP_ST   = 19,
    OP_OUT  = 20,
    OP_MOVI = 21,
    OP_LDD  = 22,
    OP_STD  = 23
};

/* Active datapath bitmask per clock cycle */
#define DP_FETCH        (1u << 0)  /* PC -> INSTR MEM -> DECODE */
#define DP_DEC_REG      (1u << 1)  /* DECODE -> REG FILE */
#define DP_DEC_PC       (1u << 2)  /* DECODE -> PC (branch/jump/call/ret taken) */
#define DP_DEC_ALU      (1u << 3)  /* DECODE -> ALU (op/imm control) */
#define DP_DEC_STACK    (1u << 4)  /* DECODE -> STACK (CALL/RET) */
#define DP_STACK_RAM    (1u << 5)  /* STACK <-> DATA RAM (push/pop ret PC) */
#define DP_REG_ALU      (1u << 6)  /* REG FILE -> ALU */
#define DP_ALU_WB       (1u << 7)  /* ALU -> REG FILE writeback */
#define DP_ALU_RAM      (1u << 8)  /* ALU -> DATA RAM address */
#define DP_RAM_WB       (1u << 9)  /* DATA RAM -> REG FILE (LD/LDD) */
#define DP_REG_RAM      (1u << 10) /* REG FILE -> DATA RAM (ST/STD) */
#define DP_REG_OUT      (1u << 11) /* REG FILE / DEC -> OUT REG */

/* Datapath block highlight flags */
#define BLK_PC          (1u << 0)
#define BLK_IMEM        (1u << 1)
#define BLK_DEC         (1u << 2)
#define BLK_STACK       (1u << 3)
#define BLK_REG         (1u << 4)
#define BLK_ALU         (1u << 5)
#define BLK_RAM         (1u << 6)
#define BLK_OUT         (1u << 7)

/* =========================================================================
 * Preloaded Real Assembly Programs (1..5)
 * ========================================================================= */

typedef struct {
    const char *tab_label;
    const char *title;
    const char *src;
} BuiltinProgram;

static const char prog_fibonacci[] =
    "; Fibonacci F(1)..F(12) -> 144\n"
    "start:\n"
    "  MOV R0, 0    ; prev=0\n"
    "  MOV R1, 1    ; curr=1\n"
    "  MOV R2, 12   ; count\n"
    "  MOV R4, 0    ; RAM idx\n"
    "loop:\n"
    "  OUT R1       ; emit F(n)\n"
    "  ST [R4], R1  ; save RAM\n"
    "  ADD R4, 1\n"
    "  MOV R3, R0   ; next=a+b\n"
    "  ADD R3, R1\n"
    "  MOV R0, R1   ; a = b\n"
    "  MOV R1, R3   ; b = next\n"
    "  SUB R2, 1\n"
    "  JNZ loop\n"
    "  HLT\n";

static const char prog_primes[] =
    "; Sieve of Eratosthenes 2..47\n"
    "; RAM[n]=0 prime, 1 composite\n"
    "start:\n"
    "  MOV R0, 2    ; p = 2\n"
    "  MOV R5, 1    ; mark = 1\n"
    "sieve:\n"
    "  MOV R1, R0   ; R1=p*p\n"
    "  MUL R1, R0\n"
    "  CMP R1, 47\n"
    "  JG emit_init\n"
    "  LD R2, [R0]\n"
    "  CMP R2, 0\n"
    "  JNZ next_p\n"
    "mark:\n"
    "  ST [R1], R5  ; composite\n"
    "  ADD R1, R0\n"
    "  CMP R1, 48\n"
    "  JL mark\n"
    "next_p:\n"
    "  ADD R0, 1\n"
    "  JMP sieve\n"
    "emit_init:\n"
    "  MOV R0, 2\n"
    "emit:\n"
    "  LD R2, [R0]\n"
    "  CMP R2, 0\n"
    "  JNZ skip\n"
    "  OUT R0       ; prime!\n"
    "skip:\n"
    "  ADD R0, 1\n"
    "  CMP R0, 48\n"
    "  JL emit\n"
    "  HLT\n";

static const char prog_bubblesort[] =
    "; Array Bubble Sort RAM[0..7]\n"
    "; [42,17,93,8,65,29,51,14]\n"
    "start:\n"
    "  MOV R0, 42\n"
    "  ST [0], R0\n"
    "  MOV R0, 17\n"
    "  ST [1], R0\n"
    "  MOV R0, 93\n"
    "  ST [2], R0\n"
    "  MOV R0, 8\n"
    "  ST [3], R0\n"
    "  MOV R0, 65\n"
    "  ST [4], R0\n"
    "  MOV R0, 29\n"
    "  ST [5], R0\n"
    "  MOV R0, 51\n"
    "  ST [6], R0\n"
    "  MOV R0, 14\n"
    "  ST [7], R0\n"
    "  MOV R5, 7    ; pass lim\n"
    "outer:\n"
    "  MOV R1, 0    ; j = 0\n"
    "inner:\n"
    "  LD R2, [R1]  ; a=RAM[j]\n"
    "  LD R3, [R1+1]; b=RAM[j+1]\n"
    "  CMP R2, R3\n"
    "  JL noswap\n"
    "  JZ noswap\n"
    "  ST [R1], R3  ; swap\n"
    "  ST [R1+1], R2\n"
    "noswap:\n"
    "  ADD R1, 1\n"
    "  CMP R1, R5\n"
    "  JL inner\n"
    "  SUB R5, 1\n"
    "  JNZ outer\n"
    "  MOV R1, 0    ; dump\n"
    "dump:\n"
    "  LD R2, [R1]\n"
    "  OUT R2\n"
    "  ADD R1, 1\n"
    "  CMP R1, 8\n"
    "  JL dump\n"
    "  HLT\n";

static const char prog_factorial[] =
    "; Recursive Factorial 1!..6!\n"
    "; CALL/RET SP=0xFF, frm=0x10\n"
    "start:\n"
    "  MOV R3, 1    ; k = 1..6\n"
    "  MOV R6, 0    ; RAM idx\n"
    "  MOV R7, 16   ; frame=0x10\n"
    "main_loop:\n"
    "  MOV R0, R3   ; arg n=k\n"
    "  CALL fact    ; R1 = n!\n"
    "  OUT R1\n"
    "  ST [R6], R1  ; save k!\n"
    "  ADD R6, 1\n"
    "  ADD R3, 1\n"
    "  CMP R3, 7\n"
    "  JL main_loop\n"
    "  HLT\n"
    "fact:\n"
    "  CMP R0, 1    ; base<=1\n"
    "  JG recurse\n"
    "  MOV R1, 1\n"
    "  RET\n"
    "recurse:\n"
    "  ST [R7], R0  ; save n\n"
    "  ADD R7, 1\n"
    "  SUB R0, 1    ; n - 1\n"
    "  CALL fact    ; (n-1)!\n"
    "  SUB R7, 1\n"
    "  LD R2, [R7]  ; pop n\n"
    "  MUL R1, R2   ; n*(n-1)!\n"
    "  RET\n";

static const char prog_led_chaser[] =
    "; 16-Bit Binary LED Chaser\n"
    "; SHL/SHR sweep + XOR flash\n"
    "start:\n"
    "  MOV R0, 1    ; bit 0\n"
    "  MOV R1, 0    ; step\n"
    "  MOV R6, 255  ; 0x00FF\n"
    "  MOV R4, R6\n"
    "  SHL R4, 8\n"
    "  OR R4, R6    ; 0xFFFF\n"
    "sweep_l:\n"
    "  AND R0, R4   ; mask 16b\n"
    "  OUT R0       ; LEDs!\n"
    "  ST [0], R0\n"
    "  SHL R0, 1\n"
    "  ADD R1, 1\n"
    "  CMP R1, 15\n"
    "  JL sweep_l\n"
    "  MOV R1, 0\n"
    "sweep_r:\n"
    "  OUT R0\n"
    "  ST [0], R0\n"
    "  SHR R0, 1\n"
    "  ADD R1, 1\n"
    "  CMP R1, 15\n"
    "  JL sweep_r\n"
    "  MOV R2, 170  ; 0x00AA\n"
    "  MOV R3, R2\n"
    "  SHL R3, 8\n"
    "  OR R2, R3    ; 0xAAAA\n"
    "  MOV R5, 4    ; flashes\n"
    "flash:\n"
    "  OUT R2\n"
    "  ST [0], R2\n"
    "  XOR R2, R4   ; invert\n"
    "  SUB R5, 1\n"
    "  JNZ flash\n"
    "  JMP start\n";

static const BuiltinProgram g_programs[NUM_PROGRAMS] = {
    { "1:Fib",   "Fibonacci Sequence (F1..F12)",   prog_fibonacci  },
    { "2:Prime", "Prime Sieve (2..47)",            prog_primes     },
    { "3:Sort",  "Array Bubble Sort (RAM 0..7)",   prog_bubblesort },
    { "4:Fact",  "Recursive Factorial (CALL/RET)", prog_factorial  },
    { "5:LEDs",  "16-Bit Binary LED Chaser",       prog_led_chaser }
};

/* =========================================================================
 * Data Structures: Assembler & CPU State
 * ========================================================================= */

typedef struct {
    char name[ASM_LABEL_CAP];
    vu_u16 addr;
} AsmLabel;

typedef struct {
    char lines[ASM_MAX_LINES][ASM_LINE_CAP];
    int  line_count;
    int  line_pc[ASM_MAX_LINES];  /* PC for line, or -1 if label/comment only */
    int  pc_line[CPU_IMEM_MAX];   /* source line index for each PC, or -1 */
    vu_u16 code[CPU_IMEM_MAX];
    int  code_len;
    AsmLabel labels[ASM_MAX_LABELS];
    int  label_count;
    int  err_line;
    char err_msg[80];
} AsmProgram;

typedef struct {
    vu_u16 imem[CPU_IMEM_MAX];
    int    code_len;
    vu_u16 ram[CPU_RAM_MAX];
    vu_u16 r[8];
    vu_u16 pc;
    vu_u16 sp;
    int    flag_z;
    int    flag_n;
    int    flag_c;
    int    halted;
    vu_u32 cycles;

    /* Console output register & history */
    vu_u16 out_reg;
    vu_u16 out_log[CPU_OUT_MAX];
    int    out_count;
    vu_u32 out_total;

    /* Live datapath & debugger telemetry for the most recent cycle */
    vu_u16 last_pc;
    vu_u16 last_ir;
    vu_u8  last_op;
    vu_u32 dp_active;       /* active wires bitmask */
    vu_u32 blk_active;      /* active hardware blocks bitmask */
    vu_u32 dp_glow_mask;    /* recently active wires for visual persistence */
    int    dp_glow_timer;   /* frames remaining for glow */

    int    last_reg_rd;     /* 0..7 or -1 */
    int    last_reg_wr;     /* 0..7 or -1 */
    vu_u16 last_reg_rd_val;
    vu_u16 last_reg_wr_val;

    int    last_alu_used;
    vu_u16 last_alu_a;
    vu_u16 last_alu_b;
    vu_u16 last_alu_res;
    char   last_alu_op[8];

    int    last_ram_op;     /* 0=idle, 1=LD, 2=ST, 3=PUSH, 4=POP */
    vu_u16 last_ram_addr;
    vu_u16 last_ram_val;

    int    last_branch_taken;
    int    last_out_active;

    /* Per-register & per-RAM highlight decay counters */
    vu_u8  reg_flash[8];
    vu_u8  ram_flash[CPU_RAM_MAX];
    vu_u8  ram_flash_wr[CPU_RAM_MAX]; /* 1=write(amber), 0=read(cyan) */
    vu_u8  sp_flash;
    vu_u8  out_flash;

    /* Breakpoints per PC address */
    vu_u8  bp[CPU_IMEM_MAX];
} CpuState;

/* Global Application State */
static AsmProgram g_asm;
static CpuState   g_cpu;
static int        g_cur_prog     = 0;
static int        g_running      = 1;
static int        g_speed        = 8;     /* cycles per second (1..60) */
static int        g_follow_pc    = 1;
static int        g_asm_scroll   = 0;
static int        g_ram_mode     = 0;     /* 0=AUTO (00..17 + F8..FF), 1=PAGED */
static int        g_ram_base     = 0;     /* 0x00..0xE0 step 0x10 when paged */
static int        g_out_hex      = 0;     /* 0=DEC, 1=HEX */
static int        g_has_ext      = 0;
static char       g_ext_src[8192];
static char       g_ext_name[32];
static char       g_status_msg[96];
static unsigned   g_clk_accum_ms = 0;
static unsigned   g_anim_ms      = 0;

/* =========================================================================
 * Bounded String & Hex Formatting Helpers (Zero Libc)
 * ========================================================================= */

static void s_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    if (cap > 0) dst[n] = 0;
}

static void s_append_u32(char *dst, int cap, vu_u32 v) {
    char tmp[16];
    ag_int_str(tmp, (long)v);
    s_append(dst, cap, tmp);
}

static void fmt_hex4(char *out, vu_u16 v) {
    static const char hx[] = "0123456789ABCDEF";
    out[0] = hx[(v >> 12) & 0xFu];
    out[1] = hx[(v >> 8)  & 0xFu];
    out[2] = hx[(v >> 4)  & 0xFu];
    out[3] = hx[v & 0xFu];
    out[4] = 0;
}

static void fmt_hex2(char *out, vu_u8 v) {
    static const char hx[] = "0123456789ABCDEF";
    out[0] = hx[(v >> 4) & 0xFu];
    out[1] = hx[v & 0xFu];
    out[2] = 0;
}

static void s_append_hex4(char *dst, int cap, vu_u16 v) {
    char b[6];
    fmt_hex4(b, v);
    s_append(dst, cap, b);
}

static void s_append_hex2(char *dst, int cap, vu_u8 v) {
    char b[4];
    fmt_hex2(b, v);
    s_append(dst, cap, b);
}

static int is_space_c(char c) {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static int is_ident_c(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
           (c >= '0' && c <= '9') || c == '_';
}

/* =========================================================================
 * Opcode Name Table & Disassembler
 * ========================================================================= */

static const char *op_mnemonic(vu_u8 op) {
    switch (op) {
    case OP_HLT:  return "HLT";
    case OP_MOV:  return "MOV";
    case OP_MOVI: return "MOV";
    case OP_ADD:  return "ADD";
    case OP_SUB:  return "SUB";
    case OP_MUL:  return "MUL";
    case OP_AND:  return "AND";
    case OP_OR:   return "OR";
    case OP_XOR:  return "XOR";
    case OP_SHL:  return "SHL";
    case OP_SHR:  return "SHR";
    case OP_CMP:  return "CMP";
    case OP_JMP:  return "JMP";
    case OP_JZ:   return "JZ";
    case OP_JNZ:  return "JNZ";
    case OP_JL:   return "JL";
    case OP_JG:   return "JG";
    case OP_CALL: return "CALL";
    case OP_RET:  return "RET";
    case OP_LD:   return "LD";
    case OP_LDD:  return "LD";
    case OP_ST:   return "ST";
    case OP_STD:  return "ST";
    case OP_OUT:  return "OUT";
    default:      return "???";
    }
}

static void cpu_disasm(vu_u16 word, char *out, int cap) {
    vu_u8 op = (vu_u8)((word >> 11) & 0x1Fu);
    vu_u8 rd = (vu_u8)((word >> 8) & 0x7u);
    vu_u8 im = (vu_u8)((word >> 7) & 0x1u);
    vu_u8 rs = (vu_u8)((word >> 4) & 0x7u);
    vu_u8 o4 = (vu_u8)(word & 0xFu);
    vu_u8 i7 = (vu_u8)(word & 0x7Fu);
    vu_u8 i8 = (vu_u8)(word & 0xFFu);
    vu_u16 a11 = (vu_u16)(word & 0x7FFu);

    char rbuf[4];
    out[0] = 0;
    s_append(out, cap, op_mnemonic(op));

    switch (op) {
    case OP_HLT:
    case OP_RET:
        break;
    case OP_MOVI:
        rbuf[0] = ' '; rbuf[1] = 'R'; rbuf[2] = (char)('0' + rd); rbuf[3] = 0;
        s_append(out, cap, rbuf);
        s_append(out, cap, ",");
        s_append_u32(out, cap, i8);
        break;
    case OP_MOV:
    case OP_ADD: case OP_SUB: case OP_MUL:
    case OP_AND: case OP_OR:  case OP_XOR:
    case OP_SHL: case OP_SHR: case OP_CMP:
        rbuf[0] = ' '; rbuf[1] = 'R'; rbuf[2] = (char)('0' + rd); rbuf[3] = 0;
        s_append(out, cap, rbuf);
        s_append(out, cap, ",");
        if (im && op != OP_MOV) {
            s_append_u32(out, cap, i7);
        } else {
            rbuf[0] = 'R'; rbuf[1] = (char)('0' + rs); rbuf[2] = 0;
            s_append(out, cap, rbuf);
        }
        break;
    case OP_JMP: case OP_JZ: case OP_JNZ:
    case OP_JL:  case OP_JG: case OP_CALL:
        s_append(out, cap, " 0x");
        s_append_hex2(out, cap, (vu_u8)(a11 & 0xFFu));
        break;
    case OP_LD:
        rbuf[0] = ' '; rbuf[1] = 'R'; rbuf[2] = (char)('0' + rd); rbuf[3] = 0;
        s_append(out, cap, rbuf);
        s_append(out, cap, ",[R");
        rbuf[0] = (char)('0' + rs); rbuf[1] = 0;
        s_append(out, cap, rbuf);
        if (o4) {
            s_append(out, cap, "+");
            s_append_u32(out, cap, o4);
        }
        s_append(out, cap, "]");
        break;
    case OP_LDD:
        rbuf[0] = ' '; rbuf[1] = 'R'; rbuf[2] = (char)('0' + rd); rbuf[3] = 0;
        s_append(out, cap, rbuf);
        s_append(out, cap, ",[");
        s_append_u32(out, cap, i8);
        s_append(out, cap, "]");
        break;
    case OP_ST:
        s_append(out, cap, " [R");
        rbuf[0] = (char)('0' + rs); rbuf[1] = 0;
        s_append(out, cap, rbuf);
        if (o4) {
            s_append(out, cap, "+");
            s_append_u32(out, cap, o4);
        }
        s_append(out, cap, "],R");
        rbuf[0] = (char)('0' + rd); rbuf[1] = 0;
        s_append(out, cap, rbuf);
        break;
    case OP_STD:
        s_append(out, cap, " [");
        s_append_u32(out, cap, i8);
        s_append(out, cap, "],R");
        rbuf[0] = (char)('0' + rd); rbuf[1] = 0;
        s_append(out, cap, rbuf);
        break;
    case OP_OUT:
        if (im) {
            s_append(out, cap, " ");
            s_append_u32(out, cap, i7);
        } else {
            rbuf[0] = ' '; rbuf[1] = 'R'; rbuf[2] = (char)('0' + rd); rbuf[3] = 0;
            s_append(out, cap, rbuf);
        }
        break;
    default:
        break;
    }
}

/* =========================================================================
 * Real Two-Pass Label-Resolving Assembler
 * ========================================================================= */

static int asm_find_label(const AsmProgram *p, const char *name) {
    for (int i = 0; i < p->label_count; ++i) {
        if (vu_stricmp(p->labels[i].name, name) == 0) {
            return (int)p->labels[i].addr;
        }
    }
    return -1;
}

static int asm_parse_reg(const char *tok) {
    if (!tok || (tok[0] != 'R' && tok[0] != 'r')) return -1;
    if (tok[1] >= '0' && tok[1] <= '7' && tok[2] == 0) {
        return tok[1] - '0';
    }
    return -1;
}

static int asm_parse_num_or_label(const AsmProgram *p, const char *tok, int *out) {
    vu_i64 v = 0;
    if (vu_parse_i64(tok, &v)) {
        *out = (int)v;
        return 1;
    }
    int lbl = asm_find_label(p, tok);
    if (lbl >= 0) {
        *out = lbl;
        return 1;
    }
    return 0;
}

static void asm_trim(char *s) {
    int i = 0;
    while (s[i] && is_space_c(s[i])) ++i;
    if (i > 0) {
        int j = 0;
        while (s[i]) s[j++] = s[i++];
        s[j] = 0;
    }
    int len = ag_slen(s);
    while (len > 0 && is_space_c(s[len - 1])) {
        s[--len] = 0;
    }
}

/* Strip comment and optional leading label from line copy; return label name if found */
static void asm_strip_comment_and_label(const char *src, char *lbl_out, int lbl_cap,
                                        char *inst_out, int inst_cap) {
    char buf[ASM_LINE_CAP];
    int n = 0;
    while (src[n] && src[n] != ';' && src[n] != '#' && n < ASM_LINE_CAP - 1) {
        buf[n] = src[n];
        ++n;
    }
    buf[n] = 0;
    asm_trim(buf);

    lbl_out[0] = 0;
    inst_out[0] = 0;
    if (!buf[0]) return;

    /* Check for "label:" prefix */
    int colon = -1;
    for (int i = 0; buf[i]; ++i) {
        if (buf[i] == ':') { colon = i; break; }
        if (!is_ident_c(buf[i])) break;
    }

    const char *rest = buf;
    if (colon > 0) {
        int k = 0;
        while (k < colon && k < lbl_cap - 1) {
            lbl_out[k] = buf[k];
            ++k;
        }
        lbl_out[k] = 0;
        rest = buf + colon + 1;
    }

    ag_scpy(inst_out, rest, inst_cap);
    asm_trim(inst_out);
}

/* Parse memory operand: "[R1]", "[R1+1]", "[R1 + 3]", "[16]", "[0x10]" */
static int asm_parse_mem_operand(const AsmProgram *p, const char *tok,
                                 int *is_indirect, int *base_reg, int *imm_or_off) {
    char inner[40];
    int len = ag_slen(tok);
    if (len < 3 || tok[0] != '[' || tok[len - 1] != ']') return 0;
    int k = 0;
    for (int i = 1; i < len - 1 && k < (int)sizeof(inner) - 1; ++i) {
        if (!is_space_c(tok[i])) inner[k++] = tok[i];
    }
    inner[k] = 0;
    if (!inner[0]) return 0;

    /* Check for '+' inside brackets (e.g. R1+1) */
    int plus = -1;
    for (int i = 0; inner[i]; ++i) {
        if (inner[i] == '+') { plus = i; break; }
    }

    if (plus > 0) {
        char lhs[16], rhs[24];
        int li = 0, ri = 0;
        for (int i = 0; i < plus && li < 15; ++i) lhs[li++] = inner[i];
        lhs[li] = 0;
        for (int i = plus + 1; inner[i] && ri < 23; ++i) rhs[ri++] = inner[i];
        rhs[ri] = 0;

        int br = asm_parse_reg(lhs);
        int off = 0;
        if (br < 0 || !asm_parse_num_or_label(p, rhs, &off)) return 0;
        if (off < 0 || off > 15) return 0;
        *is_indirect = 1;
        *base_reg = br;
        *imm_or_off = off;
        return 1;
    }

    int br = asm_parse_reg(inner);
    if (br >= 0) {
        *is_indirect = 1;
        *base_reg = br;
        *imm_or_off = 0;
        return 1;
    }

    int addr = 0;
    if (asm_parse_num_or_label(p, inner, &addr) && addr >= 0 && addr <= 255) {
        *is_indirect = 0;
        *base_reg = 0;
        *imm_or_off = addr;
        return 1;
    }

    return 0;
}

static void asm_set_err(AsmProgram *p, int line_idx, const char *msg) {
    if (p->err_line < 0) {
        p->err_line = line_idx + 1;
        ag_scpy(p->err_msg, msg, (int)sizeof(p->err_msg));
    }
}

static int asm_lookup_alu_op(const char *mnem) {
    if (vu_stricmp(mnem, "ADD") == 0) return OP_ADD;
    if (vu_stricmp(mnem, "SUB") == 0) return OP_SUB;
    if (vu_stricmp(mnem, "MUL") == 0) return OP_MUL;
    if (vu_stricmp(mnem, "AND") == 0) return OP_AND;
    if (vu_stricmp(mnem, "OR")  == 0) return OP_OR;
    if (vu_stricmp(mnem, "XOR") == 0) return OP_XOR;
    if (vu_stricmp(mnem, "SHL") == 0) return OP_SHL;
    if (vu_stricmp(mnem, "SHR") == 0) return OP_SHR;
    if (vu_stricmp(mnem, "CMP") == 0) return OP_CMP;
    return -1;
}

static int asm_lookup_branch_op(const char *mnem) {
    if (vu_stricmp(mnem, "JMP")  == 0) return OP_JMP;
    if (vu_stricmp(mnem, "JZ")   == 0) return OP_JZ;
    if (vu_stricmp(mnem, "JNZ")  == 0) return OP_JNZ;
    if (vu_stricmp(mnem, "JL")   == 0) return OP_JL;
    if (vu_stricmp(mnem, "JG")   == 0) return OP_JG;
    if (vu_stricmp(mnem, "CALL") == 0) return OP_CALL;
    return -1;
}

static int asm_assemble(AsmProgram *p, const char *source) {
    vu_memset(p, 0, sizeof(*p));
    p->err_line = -1;
    for (int i = 0; i < ASM_MAX_LINES; ++i) p->line_pc[i] = -1;
    for (int i = 0; i < CPU_IMEM_MAX; ++i) p->pc_line[i] = -1;

    /* Split source into stored lines */
    int pos = 0;
    while (source[pos] && p->line_count < ASM_MAX_LINES) {
        int col = 0;
        while (source[pos] && source[pos] != '\n') {
            char c = source[pos++];
            if (c == '\r') continue;
            if (c == '\t') c = ' ';
            if (col < ASM_LINE_CAP - 1) p->lines[p->line_count][col++] = c;
        }
        p->lines[p->line_count][col] = 0;
        if (source[pos] == '\n') ++pos;
        p->line_count++;
    }

    /* PASS 1: Record label addresses & PC-to-line map */
    int pc = 0;
    for (int li = 0; li < p->line_count; ++li) {
        char lbl[ASM_LABEL_CAP], inst[ASM_LINE_CAP];
        asm_strip_comment_and_label(p->lines[li], lbl, (int)sizeof(lbl),
                                    inst, (int)sizeof(inst));
        if (lbl[0]) {
            if (asm_find_label(p, lbl) >= 0) {
                asm_set_err(p, li, "duplicate label");
                return -1;
            }
            if (p->label_count >= ASM_MAX_LABELS) {
                asm_set_err(p, li, "too many labels");
                return -1;
            }
            ag_scpy(p->labels[p->label_count].name, lbl, ASM_LABEL_CAP);
            p->labels[p->label_count].addr = (vu_u16)pc;
            p->label_count++;
        }
        if (inst[0]) {
            if (pc >= CPU_IMEM_MAX) {
                asm_set_err(p, li, "program exceeds 256 words");
                return -1;
            }
            p->line_pc[li] = pc;
            p->pc_line[pc] = li;
            ++pc;
        }
    }
    p->code_len = pc;

    /* PASS 2: Encode instructions & resolve all label references */
    for (int li = 0; li < p->line_count; ++li) {
        if (p->line_pc[li] < 0) continue;
        int cur_pc = p->line_pc[li];
        char lbl[ASM_LABEL_CAP], inst[ASM_LINE_CAP];
        asm_strip_comment_and_label(p->lines[li], lbl, (int)sizeof(lbl),
                                    inst, (int)sizeof(inst));

        /* Extract mnemonic */
        char mnem[16], rest[ASM_LINE_CAP];
        int k = 0, i = 0;
        while (inst[i] && !is_space_c(inst[i]) && k < 15) mnem[k++] = inst[i++];
        mnem[k] = 0;
        while (inst[i] && is_space_c(inst[i])) ++i;
        ag_scpy(rest, inst + i, (int)sizeof(rest));
        asm_trim(rest);

        /* Split up to 2 operands by ',' (respecting '[...]') */
        char op1[36], op2[36];
        op1[0] = 0; op2[0] = 0;
        int comma = -1, depth = 0;
        for (int j = 0; rest[j]; ++j) {
            if (rest[j] == '[') depth++;
            else if (rest[j] == ']') depth--;
            else if (rest[j] == ',' && depth == 0) { comma = j; break; }
        }
        if (comma >= 0) {
            int a = 0, b = 0;
            for (int j = 0; j < comma && a < 35; ++j) op1[a++] = rest[j];
            op1[a] = 0;
            for (int j = comma + 1; rest[j] && b < 35; ++j) op2[b++] = rest[j];
            op2[b] = 0;
            asm_trim(op1);
            asm_trim(op2);
        } else if (rest[0]) {
            ag_scpy(op1, rest, (int)sizeof(op1));
            asm_trim(op1);
        }

        vu_u16 word = 0;

        /* Zero-operand instructions */
        if (vu_stricmp(mnem, "HLT") == 0) {
            word = (vu_u16)(OP_HLT << 11);
        } else if (vu_stricmp(mnem, "RET") == 0) {
            word = (vu_u16)(OP_RET << 11);
        } else if (vu_stricmp(mnem, "OUT") == 0) {
            if (!op1[0]) { asm_set_err(p, li, "OUT requires operand"); return -1; }
            int rs = asm_parse_reg(op1);
            if (rs >= 0) {
                word = (vu_u16)((OP_OUT << 11) | (rs << 8));
            } else {
                int imm = 0;
                if (!asm_parse_num_or_label(p, op1, &imm) || imm < 0 || imm > 127) {
                    asm_set_err(p, li, "OUT bad operand (R0..R7 or 0..127)");
                    return -1;
                }
                word = (vu_u16)((OP_OUT << 11) | (1u << 7) | (vu_u16)(imm & 0x7F));
            }
        } else if (vu_stricmp(mnem, "MOV") == 0) {
            int rd = asm_parse_reg(op1);
            if (rd < 0 || !op2[0]) {
                asm_set_err(p, li, "MOV syntax: MOV Rd, Rs|imm8");
                return -1;
            }
            int rs = asm_parse_reg(op2);
            if (rs >= 0) {
                word = (vu_u16)((OP_MOV << 11) | (rd << 8) | (rs << 4));
            } else {
                int imm = 0;
                if (!asm_parse_num_or_label(p, op2, &imm) || imm < 0 || imm > 255) {
                    asm_set_err(p, li, "MOV imm out of range (0..255)");
                    return -1;
                }
                word = (vu_u16)((OP_MOVI << 11) | (rd << 8) | (vu_u16)(imm & 0xFF));
            }
        } else if (asm_lookup_alu_op(mnem) >= 0) {
            int aop = asm_lookup_alu_op(mnem);
            int rd = asm_parse_reg(op1);
            if (rd < 0 || !op2[0]) {
                asm_set_err(p, li, "ALU syntax: OP Rd, Rs|imm7");
                return -1;
            }
            int rs = asm_parse_reg(op2);
            if (rs >= 0) {
                word = (vu_u16)((aop << 11) | (rd << 8) | (rs << 4));
            } else {
                int imm = 0;
                if (!asm_parse_num_or_label(p, op2, &imm) || imm < 0 || imm > 127) {
                    asm_set_err(p, li, "ALU imm out of range (0..127)");
                    return -1;
                }
                word = (vu_u16)((aop << 11) | (rd << 8) | (1u << 7) | (vu_u16)(imm & 0x7F));
            }
        } else if (asm_lookup_branch_op(mnem) >= 0) {
            int bop = asm_lookup_branch_op(mnem);
            int target = 0;
            if (!op1[0] || !asm_parse_num_or_label(p, op1, &target) ||
                target < 0 || target >= CPU_IMEM_MAX) {
                asm_set_err(p, li, "unresolved branch target");
                return -1;
            }
            word = (vu_u16)((bop << 11) | (vu_u16)(target & 0x7FF));
        } else if (vu_stricmp(mnem, "LD") == 0) {
            int rd = asm_parse_reg(op1);
            int is_ind = 0, br = 0, val = 0;
            if (rd < 0 || !asm_parse_mem_operand(p, op2, &is_ind, &br, &val)) {
                asm_set_err(p, li, "LD syntax: LD Rd, [Rb+off] or [addr]");
                return -1;
            }
            if (is_ind) {
                word = (vu_u16)((OP_LD << 11) | (rd << 8) | (br << 4) | (val & 0xF));
            } else {
                word = (vu_u16)((OP_LDD << 11) | (rd << 8) | (val & 0xFF));
            }
        } else if (vu_stricmp(mnem, "ST") == 0) {
            int is_ind = 0, br = 0, val = 0, rs = -1;
            /* Support canonical "ST [addr], Rs" as well as "ST Rs, [addr]" */
            if (asm_parse_mem_operand(p, op1, &is_ind, &br, &val)) {
                rs = asm_parse_reg(op2);
            } else {
                rs = asm_parse_reg(op1);
                if (rs < 0 || !asm_parse_mem_operand(p, op2, &is_ind, &br, &val)) {
                    rs = -1;
                }
            }
            if (rs < 0) {
                asm_set_err(p, li, "ST syntax: ST [Rb+off|addr], Rs");
                return -1;
            }
            if (is_ind) {
                word = (vu_u16)((OP_ST << 11) | (rs << 8) | (br << 4) | (val & 0xF));
            } else {
                word = (vu_u16)((OP_STD << 11) | (rs << 8) | (val & 0xFF));
            }
        } else {
            asm_set_err(p, li, "unknown mnemonic");
            return -1;
        }

        p->code[cur_pc] = word;
    }

    return 0;
}

/* =========================================================================
 * 16-Bit RISC CPU Execution Core
 * ========================================================================= */

static void cpu_reset(CpuState *c, const AsmProgram *p, int keep_bp) {
    vu_u8 saved_bp[CPU_IMEM_MAX];
    if (keep_bp) vu_memcpy(saved_bp, c->bp, sizeof(saved_bp));
    vu_memset(c, 0, sizeof(*c));
    if (keep_bp) vu_memcpy(c->bp, saved_bp, sizeof(saved_bp));

    c->code_len = p->code_len;
    for (int i = 0; i < p->code_len && i < CPU_IMEM_MAX; ++i) {
        c->imem[i] = p->code[i];
    }
    c->pc = 0;
    c->sp = 0x00FFu;
    c->last_reg_rd = -1;
    c->last_reg_wr = -1;
    ag_scpy(c->last_alu_op, "IDLE", (int)sizeof(c->last_alu_op));
}

static void cpu_set_flags(CpuState *c, vu_u16 res, int carry) {
    c->flag_z = (res == 0u) ? 1 : 0;
    c->flag_n = ((res & 0x8000u) != 0u) ? 1 : 0;
    c->flag_c = carry ? 1 : 0;
}

static void cpu_push_out(CpuState *c, vu_u16 val) {
    c->out_reg = val;
    c->out_total++;
    c->out_flash = 18;
    if (c->out_count < CPU_OUT_MAX) {
        c->out_log[c->out_count++] = val;
    } else {
        for (int i = 1; i < CPU_OUT_MAX; ++i) c->out_log[i - 1] = c->out_log[i];
        c->out_log[CPU_OUT_MAX - 1] = val;
    }
}

static int cpu_step(CpuState *c) {
    if (c->halted) return 0;
    if (c->pc >= (vu_u16)c->code_len || c->pc >= CPU_IMEM_MAX) {
        c->halted = 1;
        return 0;
    }

    vu_u16 pc = c->pc;
    vu_u16 ir = c->imem[pc];
    vu_u8  op = (vu_u8)((ir >> 11) & 0x1Fu);
    vu_u8  rd = (vu_u8)((ir >> 8)  & 0x7u);
    vu_u8  im = (vu_u8)((ir >> 7)  & 0x1u);
    vu_u8  rs = (vu_u8)((ir >> 4)  & 0x7u);
    vu_u8  o4 = (vu_u8)(ir & 0xFu);
    vu_u8  i7 = (vu_u8)(ir & 0x7Fu);
    vu_u8  i8 = (vu_u8)(ir & 0xFFu);
    vu_u16 a11 = (vu_u16)(ir & 0x7FFu);

    vu_u16 next_pc = (vu_u16)(pc + 1u);

    c->last_pc = pc;
    c->last_ir = ir;
    c->last_op = op;
    c->dp_active = DP_FETCH;
    c->blk_active = BLK_PC | BLK_IMEM | BLK_DEC;
    c->last_reg_rd = -1;
    c->last_reg_wr = -1;
    c->last_alu_used = 0;
    c->last_ram_op = 0;
    c->last_branch_taken = 0;
    c->last_out_active = 0;
    ag_scpy(c->last_alu_op, "IDLE", (int)sizeof(c->last_alu_op));

    switch (op) {
    case OP_HLT:
        c->halted = 1;
        next_pc = pc;
        break;

    case OP_MOV: {
        vu_u16 v = c->r[rs];
        c->r[rd] = v;
        c->reg_flash[rd] = 16;
        c->last_reg_rd = rs; c->last_reg_rd_val = v;
        c->last_reg_wr = rd; c->last_reg_wr_val = v;
        c->dp_active |= DP_DEC_REG;
        c->blk_active |= BLK_REG;
        break;
    }

    case OP_MOVI: {
        vu_u16 v = (vu_u16)i8;
        c->r[rd] = v;
        c->reg_flash[rd] = 16;
        c->last_reg_wr = rd; c->last_reg_wr_val = v;
        c->dp_active |= DP_DEC_REG;
        c->blk_active |= BLK_REG;
        break;
    }

    case OP_ADD:
    case OP_SUB:
    case OP_MUL:
    case OP_AND:
    case OP_OR:
    case OP_XOR:
    case OP_SHL:
    case OP_SHR:
    case OP_CMP: {
        vu_u16 a = c->r[rd];
        vu_u16 b = im ? (vu_u16)i7 : c->r[rs];
        vu_u16 res = 0;
        int carry = 0;

        if (op == OP_ADD) {
            vu_u32 s = (vu_u32)a + (vu_u32)b;
            res = (vu_u16)(s & 0xFFFFu);
            carry = (s > 0xFFFFu);
        } else if (op == OP_SUB || op == OP_CMP) {
            res = (vu_u16)((a - b) & 0xFFFFu);
            carry = (a < b);
        } else if (op == OP_MUL) {
            vu_u32 m = (vu_u32)a * (vu_u32)b;
            res = (vu_u16)(m & 0xFFFFu);
            carry = (m > 0xFFFFu);
        } else if (op == OP_AND) {
            res = (vu_u16)(a & b);
        } else if (op == OP_OR) {
            res = (vu_u16)(a | b);
        } else if (op == OP_XOR) {
            res = (vu_u16)(a ^ b);
        } else if (op == OP_SHL) {
            unsigned k = (unsigned)(b & 31u);
            if (k == 0u) { res = a; carry = 0; }
            else if (k < 16u) { res = (vu_u16)((a << k) & 0xFFFFu); carry = (int)((a >> (16u - k)) & 1u); }
            else if (k == 16u) { res = 0; carry = (int)(a & 1u); }
            else { res = 0; carry = 0; }
        } else if (op == OP_SHR) {
            unsigned k = (unsigned)(b & 31u);
            if (k == 0u) { res = a; carry = 0; }
            else if (k <= 16u) { carry = (int)((a >> (k - 1u)) & 1u); res = (k == 16u) ? 0u : (vu_u16)(a >> k); }
            else { res = 0; carry = 0; }
        }

        cpu_set_flags(c, res, carry);
        c->last_alu_used = 1;
        c->last_alu_a = a;
        c->last_alu_b = b;
        c->last_alu_res = res;
        ag_scpy(c->last_alu_op, op_mnemonic(op), (int)sizeof(c->last_alu_op));
        c->last_reg_rd = im ? rd : rs;
        c->last_reg_rd_val = im ? a : b;
        c->dp_active |= DP_DEC_REG | DP_DEC_ALU | DP_REG_ALU;
        c->blk_active |= BLK_REG | BLK_ALU;

        if (op != OP_CMP) {
            c->r[rd] = res;
            c->reg_flash[rd] = 16;
            c->last_reg_wr = rd;
            c->last_reg_wr_val = res;
            c->dp_active |= DP_ALU_WB;
        }
        break;
    }

    case OP_JMP:
        next_pc = a11;
        c->last_branch_taken = 1;
        c->dp_active |= DP_DEC_PC;
        break;

    case OP_JZ:
        if (c->flag_z) { next_pc = a11; c->last_branch_taken = 1; c->dp_active |= DP_DEC_PC; }
        break;

    case OP_JNZ:
        if (!c->flag_z) { next_pc = a11; c->last_branch_taken = 1; c->dp_active |= DP_DEC_PC; }
        break;

    case OP_JL:
        if (c->flag_n) { next_pc = a11; c->last_branch_taken = 1; c->dp_active |= DP_DEC_PC; }
        break;

    case OP_JG:
        if (!c->flag_z && !c->flag_n) { next_pc = a11; c->last_branch_taken = 1; c->dp_active |= DP_DEC_PC; }
        break;

    case OP_CALL: {
        vu_u16 addr = (vu_u16)(c->sp & 0xFFu);
        vu_u16 ret_pc = (vu_u16)(pc + 1u);
        c->ram[addr] = ret_pc;
        c->ram_flash[addr] = 18;
        c->ram_flash_wr[addr] = 1;
        c->sp = (vu_u16)((c->sp - 1u) & 0xFFu);
        c->sp_flash = 18;
        next_pc = a11;
        c->last_branch_taken = 1;
        c->last_ram_op = 3; /* PUSH */
        c->last_ram_addr = addr;
        c->last_ram_val = ret_pc;
        c->dp_active |= DP_DEC_PC | DP_DEC_STACK | DP_STACK_RAM;
        c->blk_active |= BLK_STACK | BLK_RAM;
        break;
    }

    case OP_RET: {
        c->sp = (vu_u16)((c->sp + 1u) & 0xFFu);
        vu_u16 addr = (vu_u16)(c->sp & 0xFFu);
        vu_u16 ret_pc = c->ram[addr];
        c->ram_flash[addr] = 18;
        c->ram_flash_wr[addr] = 0;
        c->sp_flash = 18;
        next_pc = ret_pc;
        c->last_branch_taken = 1;
        c->last_ram_op = 4; /* POP */
        c->last_ram_addr = addr;
        c->last_ram_val = ret_pc;
        c->dp_active |= DP_DEC_PC | DP_DEC_STACK | DP_STACK_RAM;
        c->blk_active |= BLK_STACK | BLK_RAM;
        break;
    }

    case OP_LD: {
        vu_u16 base = c->r[rs];
        vu_u16 addr = (vu_u16)((base + o4) & 0xFFu);
        vu_u16 val = c->ram[addr];
        c->r[rd] = val;
        c->reg_flash[rd] = 16;
        c->ram_flash[addr] = 16;
        c->ram_flash_wr[addr] = 0;
        c->last_reg_rd = rs; c->last_reg_rd_val = base;
        c->last_reg_wr = rd; c->last_reg_wr_val = val;
        c->last_alu_used = 1;
        c->last_alu_a = base; c->last_alu_b = o4; c->last_alu_res = addr;
        ag_scpy(c->last_alu_op, "EA+", (int)sizeof(c->last_alu_op));
        c->last_ram_op = 1; c->last_ram_addr = addr; c->last_ram_val = val;
        c->dp_active |= DP_DEC_REG | DP_REG_ALU | DP_ALU_RAM | DP_RAM_WB;
        c->blk_active |= BLK_REG | BLK_ALU | BLK_RAM;
        break;
    }

    case OP_LDD: {
        vu_u16 addr = (vu_u16)i8;
        vu_u16 val = c->ram[addr];
        c->r[rd] = val;
        c->reg_flash[rd] = 16;
        c->ram_flash[addr] = 16;
        c->ram_flash_wr[addr] = 0;
        c->last_reg_wr = rd; c->last_reg_wr_val = val;
        c->last_ram_op = 1; c->last_ram_addr = addr; c->last_ram_val = val;
        c->dp_active |= DP_DEC_ALU | DP_ALU_RAM | DP_RAM_WB;
        c->blk_active |= BLK_REG | BLK_RAM;
        break;
    }

    case OP_ST: {
        vu_u16 base = c->r[rs];
        vu_u16 addr = (vu_u16)((base + o4) & 0xFFu);
        vu_u16 val = c->r[rd];
        c->ram[addr] = val;
        c->ram_flash[addr] = 18;
        c->ram_flash_wr[addr] = 1;
        c->last_reg_rd = rd; c->last_reg_rd_val = val;
        c->last_alu_used = 1;
        c->last_alu_a = base; c->last_alu_b = o4; c->last_alu_res = addr;
        ag_scpy(c->last_alu_op, "EA+", (int)sizeof(c->last_alu_op));
        c->last_ram_op = 2; c->last_ram_addr = addr; c->last_ram_val = val;
        c->dp_active |= DP_DEC_REG | DP_REG_ALU | DP_ALU_RAM | DP_REG_RAM;
        c->blk_active |= BLK_REG | BLK_ALU | BLK_RAM;
        break;
    }

    case OP_STD: {
        vu_u16 addr = (vu_u16)i8;
        vu_u16 val = c->r[rd];
        c->ram[addr] = val;
        c->ram_flash[addr] = 18;
        c->ram_flash_wr[addr] = 1;
        c->last_reg_rd = rd; c->last_reg_rd_val = val;
        c->last_ram_op = 2; c->last_ram_addr = addr; c->last_ram_val = val;
        c->dp_active |= DP_DEC_REG | DP_DEC_ALU | DP_ALU_RAM | DP_REG_RAM;
        c->blk_active |= BLK_REG | BLK_RAM;
        break;
    }

    case OP_OUT: {
        vu_u16 val = im ? (vu_u16)i7 : c->r[rd];
        cpu_push_out(c, val);
        c->last_out_active = 1;
        if (!im) {
            c->last_reg_rd = rd;
            c->last_reg_rd_val = val;
            c->dp_active |= DP_DEC_REG;
            c->blk_active |= BLK_REG;
        }
        c->dp_active |= DP_REG_OUT;
        c->blk_active |= BLK_OUT;
        break;
    }

    default:
        c->halted = 1;
        next_pc = pc;
        break;
    }

    c->pc = next_pc;
    c->cycles++;
    c->dp_glow_mask = c->dp_active;
    c->dp_glow_timer = 14;
    return 1;
}

/* =========================================================================
 * Program Loading & Screenshot Export
 * ========================================================================= */

static void app_sync_asm_scroll(void) {
    if (!g_follow_pc) return;
    int pc = (int)g_cpu.pc;
    if (pc >= CPU_IMEM_MAX) pc = CPU_IMEM_MAX - 1;
    int li = (pc >= 0 && pc < CPU_IMEM_MAX) ? g_asm.pc_line[pc] : -1;
    if (li < 0) return;
    int max_scr = ag_max(0, g_asm.line_count - ASM_VIS_ROWS);
    if (li < g_asm_scroll + 2) {
        g_asm_scroll = ag_clamp(li - 2, 0, max_scr);
    } else if (li >= g_asm_scroll + ASM_VIS_ROWS - 2) {
        g_asm_scroll = ag_clamp(li - ASM_VIS_ROWS + 3, 0, max_scr);
    }
}

static void app_load_program(int idx, int keep_bp) {
    const char *src = (const char *)0;
    const char *title = "";
    if (idx >= 0 && idx < NUM_PROGRAMS) {
        g_cur_prog = idx;
        src = g_programs[idx].src;
        title = g_programs[idx].title;
    } else if (g_has_ext) {
        g_cur_prog = NUM_PROGRAMS;
        src = g_ext_src;
        title = g_ext_name;
    } else {
        g_cur_prog = 0;
        src = g_programs[0].src;
        title = g_programs[0].title;
    }

    if (asm_assemble(&g_asm, src) < 0) {
        vu_memset(&g_cpu, 0, sizeof(g_cpu));
        g_cpu.halted = 1;
        g_running = 0;
        ag_scpy(g_status_msg, "ASM ERR line ", (int)sizeof(g_status_msg));
        s_append_u32(g_status_msg, (int)sizeof(g_status_msg), (vu_u32)g_asm.err_line);
        s_append(g_status_msg, (int)sizeof(g_status_msg), ": ");
        s_append(g_status_msg, (int)sizeof(g_status_msg), g_asm.err_msg);
        return;
    }

    cpu_reset(&g_cpu, &g_asm, keep_bp);
    g_asm_scroll = 0;
    g_ram_mode = 0;
    g_ram_base = 0;
    g_clk_accum_ms = 0;

    ag_scpy(g_status_msg, title, (int)sizeof(g_status_msg));
    s_append(g_status_msg, (int)sizeof(g_status_msg), " (");
    s_append_u32(g_status_msg, (int)sizeof(g_status_msg), (vu_u32)g_asm.code_len);
    s_append(g_status_msg, (int)sizeof(g_status_msg), "w, ");
    s_append_u32(g_status_msg, (int)sizeof(g_status_msg), (vu_u32)g_asm.label_count);
    s_append(g_status_msg, (int)sizeof(g_status_msg), " labels)");
}

static void app_export_bmp(void) {
    char path[64];
    ag_scpy(path, "/home/user/vibecpu.bmp", (int)sizeof(path));
    long rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        for (int n = 1; n <= 9; ++n) {
            ag_scpy(path, "/home/user/vibecpu_", (int)sizeof(path));
            s_append_u32(path, (int)sizeof(path), (vu_u32)n);
            s_append(path, (int)sizeof(path), ".bmp");
            rc = ag_save_bmp_region(path, 0, 0, AG_W, AG_H);
            if (rc != -VIBE_EEXIST) break;
        }
    }
    if (rc > 0) {
        ag_scpy(g_status_msg, "Exported BMP: ", (int)sizeof(g_status_msg));
        s_append(g_status_msg, (int)sizeof(g_status_msg), path);
    } else if (rc == -VIBE_EEXIST) {
        ag_scpy(g_status_msg, "BMP export: files already exist in /home/user",
                (int)sizeof(g_status_msg));
    } else {
        ag_scpy(g_status_msg, "BMP export failed", (int)sizeof(g_status_msg));
    }
}

/* =========================================================================
 * Animated Datapath Rendering Helpers
 * ========================================================================= */

static void draw_arrow(int x, int y, int dir, unsigned col) {
    /* dir: 0=right, 1=left, 2=down, 3=up */
    if (dir == 0)      ag_tri(x, y, x - 4, y - 3, x - 4, y + 3, col);
    else if (dir == 1) ag_tri(x, y, x + 4, y - 3, x + 4, y + 3, col);
    else if (dir == 2) ag_tri(x, y, x - 3, y - 4, x + 3, y - 4, col);
    else               ag_tri(x, y, x - 3, y + 4, x + 3, y + 4, col);
}

/* Draw an orthogonal wire polyline (up to 4 points) with optional neon glow
 * and animated traveling signal pulse packet. */
static void draw_bus_poly(const int *pts, int npts, int active,
                          unsigned color, int arrow_dir) {
    if (npts < 2) return;
    unsigned core = active ? color : COL_WIRE_OFF;
    int total_len = 0;

    for (int i = 0; i < npts - 1; ++i) {
        int x0 = pts[i * 2],     y0 = pts[i * 2 + 1];
        int x1 = pts[i * 2 + 2], y1 = pts[i * 2 + 3];
        int rx = ag_min(x0, x1), ry = ag_min(y0, y1);
        int rw = ag_abs(x1 - x0) + 1, rh = ag_abs(y1 - y0) + 1;
        total_len += ag_abs(x1 - x0) + ag_abs(y1 - y0);

        if (active) {
            ag_rect_a(rx - 1, ry - 1, rw + 2, rh + 2, color, 65);
        }
        ag_rect(rx, ry, rw, rh, core);
    }

    /* Animated traveling signal pulse along active datapath */
    if (active && total_len > 6) {
        int pos = (int)((g_anim_ms / 14u) % (unsigned)total_len);
        int acc = 0;
        for (int i = 0; i < npts - 1; ++i) {
            int x0 = pts[i * 2],     y0 = pts[i * 2 + 1];
            int x1 = pts[i * 2 + 2], y1 = pts[i * 2 + 3];
            int seg = ag_abs(x1 - x0) + ag_abs(y1 - y0);
            if (pos <= acc + seg && seg > 0) {
                int d = pos - acc;
                int px = x0 + ((x1 - x0) * d) / seg;
                int py = y0 + ((y1 - y0) * d) / seg;
                ag_rect_a(px - 2, py - 2, 5, 5, color, 150);
                ag_rect(px - 1, py - 1, 3, 3, 0xffffffu);
                break;
            }
            acc += seg;
        }
    }

    if (arrow_dir >= 0) {
        int ex = pts[(npts - 1) * 2];
        int ey = pts[(npts - 1) * 2 + 1];
        draw_arrow(ex, ey, arrow_dir, core);
    }
}

static void draw_hw_block(int x, int y, int w, int h, const char *title,
                          int active, unsigned accent) {
    unsigned bg = active ? ag_blend(AG_PANEL, accent, 42) : AG_PANEL;
    unsigned bd = active ? accent : AG_BORDER;
    if (active) {
        ag_rect_a(x - 1, y - 1, w + 2, h + 2, accent, 55);
    }
    ag_panel(x, y, w, h, bg, bd);
    /* Top accent bar */
    ag_rect(x + 1, y + 1, w - 2, 2, active ? accent : AG_BORDER2);
    ag_text_clip(x + 4, y + 5, w - 8, title, active ? 0xffffffu : AG_MUTED);
}

/* =========================================================================
 * Panel 1: Animated CPU Datapath Diagram + 16-Bit Binary Output LEDs
 * ========================================================================= */

static void draw_datapath_panel(int clicked, int mx, int my) {
    ag_panel(DP_X, DP_Y, DP_W, DP_H, AG_WELL, AG_BORDER);

    /* Subtle PCB background dot grid */
    for (int gy = DP_Y + 20; gy < DP_Y + DP_H - 30; gy += 12) {
        for (int gx = DP_X + 10; gx < DP_X + DP_W - 6; gx += 12) {
            ag_px(gx, gy, COL_GRID_DOT);
        }
    }

    /* Header bar */
    ag_rect(DP_X + 1, DP_Y + 1, DP_W - 2, 13, AG_PANEL);
    ag_rect(DP_X + 1, DP_Y + 14, DP_W - 2, 1, AG_BORDER);
    ag_text(DP_X + 6, DP_Y + 4, "CPU DATAPATH", COL_CYAN);

    /* Current decoded instruction telemetry in header */
    char hdr[44];
    if (g_cpu.cycles == 0u) {
        ag_scpy(hdr, "READY (PC=0x00)", (int)sizeof(hdr));
    } else {
        char dis[24];
        cpu_disasm(g_cpu.last_ir, dis, (int)sizeof(dis));
        ag_scpy(hdr, dis, (int)sizeof(hdr));
        s_append(hdr, (int)sizeof(hdr), " [");
        s_append_hex4(hdr, (int)sizeof(hdr), g_cpu.last_ir);
        s_append(hdr, (int)sizeof(hdr), "]");
    }
    int hw = ag_slen(hdr) * 6;
    ag_text_clip(DP_X + DP_W - hw - 6, DP_Y + 4, 240, hdr,
                 g_cpu.halted ? AG_DANGER : COL_AMBER_HI);

    vu_u32 dp = (g_cpu.dp_glow_timer > 0) ? g_cpu.dp_glow_mask : 0u;
    vu_u32 bk = (g_cpu.dp_glow_timer > 0) ? g_cpu.blk_active : 0u;

    /* ---- Orthogonal Inter-Block Buses (drawn beneath blocks) ---- */

    /* 1. PC -> INSTR MEM (cyan) */
    {
        int p[] = { 82, 86, 100, 86 };
        draw_bus_poly(p, 2, (dp & DP_FETCH) != 0u, COL_CYAN, 0);
    }
    /* 2. INSTR MEM -> DECODE (cyan) */
    {
        int p[] = { 196, 86, 214, 86 };
        draw_bus_poly(p, 2, (dp & DP_FETCH) != 0u, COL_CYAN, 0);
    }
    /* 3. DECODE -> STACK (amber on CALL/RET) */
    {
        int p[] = { 318, 86, 336, 86 };
        draw_bus_poly(p, 2, (dp & DP_DEC_STACK) != 0u, COL_AMBER, 0);
    }
    /* 4. DECODE -> PC branch/jump/call/ret feedback (amber) */
    {
        int p[] = { 228, 104, 228, 110, 48, 110, 48, 104 };
        draw_bus_poly(p, 4, (dp & DP_DEC_PC) != 0u, COL_AMBER, 3);
    }
    /* 5. DECODE -> REG FILE select/imm bus (cyan) */
    {
        int p[] = { 250, 104, 250, 117, 64, 117, 64, 129 };
        draw_bus_poly(p, 4, (dp & DP_DEC_REG) != 0u, COL_CYAN, 2);
    }
    /* 6. DECODE -> ALU control/imm bus (cyan) */
    {
        int p[] = { 266, 104, 266, 123, 182, 123, 182, 129 };
        draw_bus_poly(p, 4, (dp & DP_DEC_ALU) != 0u, COL_CYAN, 2);
    }
    /* 7. STACK <-> DATA RAM push/pop bus (amber) */
    {
        int p[] = { 370, 104, 370, 117, 294, 117, 294, 129 };
        draw_bus_poly(p, 4, (dp & DP_STACK_RAM) != 0u, COL_AMBER,
                      (g_cpu.last_ram_op == 4) ? -1 : 2);
        if ((dp & DP_STACK_RAM) && g_cpu.last_ram_op == 4) {
            draw_arrow(370, 104, 3, COL_AMBER);
        }
    }
    /* 8. REG FILE -> ALU operand bus (cyan) */
    {
        int p[] = { 116, 154, 134, 154 };
        draw_bus_poly(p, 2, (dp & DP_REG_ALU) != 0u, COL_CYAN, 0);
    }
    /* 9. ALU -> DATA RAM effective address bus (cyan) */
    {
        int p[] = { 230, 154, 248, 154 };
        draw_bus_poly(p, 2, (dp & DP_ALU_RAM) != 0u, COL_CYAN, 0);
    }
    /* 10. Writeback Bus: ALU -> REG FILE (amber) */
    {
        int p[] = { 182, 180, 182, 186, 48, 186, 48, 180 };
        draw_bus_poly(p, 4, (dp & DP_ALU_WB) != 0u, COL_AMBER, 3);
    }
    /* 11. Load Writeback Bus: DATA RAM -> REG FILE (cyan) */
    {
        int p[] = { 276, 180, 276, 186, 48, 186, 48, 180 };
        draw_bus_poly(p, 4, (dp & DP_RAM_WB) != 0u, COL_CYAN, 3);
    }
    /* 12. Store Data Bus: REG FILE -> DATA RAM (amber) */
    {
        int p[] = { 82, 180, 82, 191, 298, 191, 298, 180 };
        draw_bus_poly(p, 4, (dp & DP_REG_RAM) != 0u, COL_AMBER, 3);
    }
    /* 13. Output Bus: REG FILE -> OUT REG (amber) */
    {
        int p[] = { 82, 180, 82, 191, 372, 191, 372, 180 };
        draw_bus_poly(p, 4, (dp & DP_REG_OUT) != 0u, COL_AMBER, 3);
    }

    /* ---- Row 1 Hardware Blocks (y=68..103, h=36) ---- */

    /* Block 1: PC */
    {
        int act = (bk & BLK_PC) != 0u;
        unsigned col = (dp & DP_DEC_PC) ? COL_AMBER : COL_CYAN;
        draw_hw_block(14, 68, 68, 36, "PC", act, col);
        char b[16];
        ag_scpy(b, "0x", (int)sizeof(b));
        s_append_hex4(b, (int)sizeof(b), g_cpu.pc);
        ag_text(18, 82, b, act ? col : AG_TEXT);
        ag_text(18, 93, g_cpu.last_branch_taken ? "BRANCH!" : "SEQ +1",
                g_cpu.last_branch_taken ? COL_AMBER_HI : AG_MUTED);
        if (clicked && ag_hit(mx, my, 14, 68, 68, 36)) {
            ag_scpy(g_status_msg, "PC: Program Counter fetches next 16-bit word",
                    (int)sizeof(g_status_msg));
        }
    }

    /* Block 2: INSTR MEM */
    {
        int act = (bk & BLK_IMEM) != 0u;
        draw_hw_block(100, 68, 96, 36, "INSTR MEM", act, COL_CYAN);
        char b[20];
        ag_scpy(b, "IR:0x", (int)sizeof(b));
        s_append_hex4(b, (int)sizeof(b), g_cpu.last_ir);
        ag_text(104, 82, b, act ? COL_CYAN : AG_TEXT);
        ag_scpy(b, "ROM[0x", (int)sizeof(b));
        s_append_hex2(b, (int)sizeof(b), (vu_u8)(g_cpu.last_pc & 0xFFu));
        s_append(b, (int)sizeof(b), "]");
        ag_text(104, 93, b, AG_MUTED);
        if (clicked && ag_hit(mx, my, 100, 68, 96, 36)) {
            ag_scpy(g_status_msg, "INSTR MEM: 256x16b instruction store (Harvard fetch)",
                    (int)sizeof(g_status_msg));
        }
    }

    /* Block 3: DECODE / CU */
    {
        int act = (bk & BLK_DEC) != 0u;
        draw_hw_block(214, 68, 104, 36, "DECODE / CU", act, COL_CYAN);
        char b[24];
        ag_scpy(b, "OP:", (int)sizeof(b));
        s_append(b, (int)sizeof(b), g_cpu.cycles ? op_mnemonic(g_cpu.last_op) : "NOP");
        ag_text_clip(218, 82, 96, b, act ? COL_AMBER_HI : AG_TEXT);
        if (g_cpu.cycles) {
            vu_u8 rd = (vu_u8)((g_cpu.last_ir >> 8) & 0x7u);
            vu_u8 im = (vu_u8)((g_cpu.last_ir >> 7) & 0x1u);
            vu_u8 rs = (vu_u8)((g_cpu.last_ir >> 4) & 0x7u);
            vu_u8 o4 = (vu_u8)(g_cpu.last_ir & 0xFu);
            if (g_cpu.last_op == OP_HLT) {
                ag_scpy(b, "HALT CPU", (int)sizeof(b));
            } else if (g_cpu.last_op == OP_RET) {
                ag_scpy(b, "POP PC", (int)sizeof(b));
            } else if (g_cpu.last_op == OP_OUT) {
                if (im) {
                    ag_scpy(b, "PORT #", (int)sizeof(b));
                    s_append_u32(b, (int)sizeof(b), (vu_u32)(g_cpu.last_ir & 0x7Fu));
                } else {
                    ag_scpy(b, "SRC:R", (int)sizeof(b));
                    s_append_u32(b, (int)sizeof(b), rd);
                }
            } else if (g_cpu.last_op == OP_MOVI || g_cpu.last_op == OP_LDD || g_cpu.last_op == OP_STD) {
                ag_scpy(b, "R", (int)sizeof(b));
                s_append_u32(b, (int)sizeof(b), rd);
                s_append(b, (int)sizeof(b), (g_cpu.last_op == OP_MOVI) ? " IMM:" : " ADR:");
                s_append_u32(b, (int)sizeof(b), (vu_u32)(g_cpu.last_ir & 0xFFu));
            } else if (g_cpu.last_op == OP_LD || g_cpu.last_op == OP_ST) {
                ag_scpy(b, "R", (int)sizeof(b));
                s_append_u32(b, (int)sizeof(b), rd);
                s_append(b, (int)sizeof(b), " [R");
                s_append_u32(b, (int)sizeof(b), rs);
                if (o4) {
                    s_append(b, (int)sizeof(b), "+");
                    s_append_u32(b, (int)sizeof(b), o4);
                }
                s_append(b, (int)sizeof(b), "]");
            } else if (g_cpu.last_op >= OP_JMP && g_cpu.last_op <= OP_CALL) {
                ag_scpy(b, "TGT:0x", (int)sizeof(b));
                s_append_hex2(b, (int)sizeof(b), (vu_u8)(g_cpu.last_ir & 0xFFu));
            } else if (im) {
                ag_scpy(b, "D:R", (int)sizeof(b));
                s_append_u32(b, (int)sizeof(b), rd);
                s_append(b, (int)sizeof(b), " #");
                s_append_u32(b, (int)sizeof(b), (vu_u32)(g_cpu.last_ir & 0x7Fu));
            } else {
                ag_scpy(b, "D:R", (int)sizeof(b));
                s_append_u32(b, (int)sizeof(b), rd);
                s_append(b, (int)sizeof(b), " S:R");
                s_append_u32(b, (int)sizeof(b), rs);
            }
        } else {
            ag_scpy(b, "CTRL:IDLE", (int)sizeof(b));
        }
        ag_text_clip(218, 93, 96, b, AG_MUTED);
        if (clicked && ag_hit(mx, my, 214, 68, 104, 36)) {
            ag_scpy(g_status_msg, "DECODE: Extracts 5b opcode, reg selectors & immediates",
                    (int)sizeof(g_status_msg));
        }
    }

    /* Block 4: STACK */
    {
        int act = (bk & BLK_STACK) != 0u || g_cpu.sp_flash > 0;
        draw_hw_block(336, 68, 70, 36, "STACK", act, COL_AMBER);
        char b[16];
        ag_scpy(b, "SP:0x", (int)sizeof(b));
        s_append_hex2(b, (int)sizeof(b), (vu_u8)(g_cpu.sp & 0xFFu));
        ag_text(340, 82, b, act ? COL_AMBER_HI : COL_VIOLET);
        int depth = (int)((0xFFu - (g_cpu.sp & 0xFFu)) & 0xFFu);
        ag_scpy(b, "FRM:", (int)sizeof(b));
        s_append_u32(b, (int)sizeof(b), (vu_u32)depth);
        ag_text(340, 93, b, AG_MUTED);
        if (clicked && ag_hit(mx, my, 336, 68, 70, 36)) {
            g_ram_mode = 1;
            g_ram_base = 0xE0;
            ag_scpy(g_status_msg, "STACK: CALL pushes PC+1 to RAM[SP], RET pops PC",
                    (int)sizeof(g_status_msg));
        }
    }

    /* ---- Row 2 Hardware Blocks (y=129..179, h=51) ---- */

    /* Block 5: REG FILE R0..R7 */
    {
        int act = (bk & BLK_REG) != 0u;
        unsigned col = (g_cpu.last_reg_wr >= 0 && act) ? COL_AMBER : COL_CYAN;
        draw_hw_block(14, 129, 102, 51, "REG FILE", act, col);
        ag_text(18, 143, "8 x 16b R0-R7", AG_MUTED);
        char b[20];
        if (g_cpu.last_reg_rd >= 0) {
            ag_scpy(b, "RD:R", (int)sizeof(b));
            s_append_u32(b, (int)sizeof(b), (vu_u32)g_cpu.last_reg_rd);
            s_append(b, (int)sizeof(b), "=");
            s_append_hex4(b, (int)sizeof(b), g_cpu.last_reg_rd_val);
            ag_text_clip(18, 155, 94, b, act ? COL_CYAN : AG_TEXT);
        } else {
            ag_text(18, 155, "RD: ---", AG_MUTED);
        }
        if (g_cpu.last_reg_wr >= 0) {
            ag_scpy(b, "WR:R", (int)sizeof(b));
            s_append_u32(b, (int)sizeof(b), (vu_u32)g_cpu.last_reg_wr);
            s_append(b, (int)sizeof(b), "=");
            s_append_hex4(b, (int)sizeof(b), g_cpu.last_reg_wr_val);
            ag_text_clip(18, 167, 94, b, act ? COL_AMBER_HI : AG_TEXT);
        } else {
            ag_text(18, 167, "WR: ---", AG_MUTED);
        }
        if (clicked && ag_hit(mx, my, 14, 129, 102, 51)) {
            ag_scpy(g_status_msg, "REG FILE: Dual-read single-write 16-bit R0..R7 bank",
                    (int)sizeof(g_status_msg));
        }
    }

    /* Block 6: 16-BIT ALU */
    {
        int act = (bk & BLK_ALU) != 0u;
        draw_hw_block(134, 129, 96, 51, "16-BIT ALU", act, COL_CYAN);
        /* Authentic ALU notch motif on left border */
        ag_tri(134, 150, 134, 160, 139, 155, AG_WELL);
        ag_line(134, 150, 139, 155, act ? COL_CYAN : AG_BORDER);
        ag_line(134, 160, 139, 155, act ? COL_CYAN : AG_BORDER);

        char b[20];
        if (g_cpu.last_alu_used) {
            ag_scpy(b, g_cpu.last_alu_op, (int)sizeof(b));
            s_append(b, (int)sizeof(b), " -> ");
            s_append_hex4(b, (int)sizeof(b), g_cpu.last_alu_res);
            ag_text_clip(142, 144, 84, b, act ? COL_AMBER_HI : AG_TEXT);

            ag_scpy(b, "", (int)sizeof(b));
            s_append_u32(b, (int)sizeof(b), g_cpu.last_alu_a);
            s_append(b, (int)sizeof(b), ",");
            s_append_u32(b, (int)sizeof(b), g_cpu.last_alu_b);
            ag_text_clip(142, 155, 84, b, act ? COL_CYAN : AG_MUTED);
        } else {
            ag_text(142, 144, "OP: IDLE", AG_MUTED);
            ag_text(142, 155, "A,B: ---", AG_MUTED);
        }
        /* Live Z N C mini flags inside ALU */
        ag_text(142, 167, "Z", g_cpu.flag_z ? AG_OK : AG_MUTED);
        ag_fill_circle(152, 170, 2, g_cpu.flag_z ? AG_OK : AG_BORDER);
        ag_text(162, 167, "N", g_cpu.flag_n ? AG_DANGER : AG_MUTED);
        ag_fill_circle(172, 170, 2, g_cpu.flag_n ? AG_DANGER : AG_BORDER);
        ag_text(182, 167, "C", g_cpu.flag_c ? COL_AMBER_HI : AG_MUTED);
        ag_fill_circle(192, 170, 2, g_cpu.flag_c ? COL_AMBER_HI : AG_BORDER);

        if (clicked && ag_hit(mx, my, 134, 129, 96, 51)) {
            ag_scpy(g_status_msg, "ALU: 16-bit ADD/SUB/MUL/AND/OR/XOR/SHL/SHR/CMP + ZNC",
                    (int)sizeof(g_status_msg));
        }
    }

    /* Block 7: DATA RAM */
    {
        int act = (bk & BLK_RAM) != 0u;
        int is_wr = (g_cpu.last_ram_op == 2 || g_cpu.last_ram_op == 3);
        unsigned col = is_wr ? COL_AMBER : COL_CYAN;
        draw_hw_block(248, 129, 76, 51, "DATA RAM", act, col);
        ag_text(252, 143, "256 x 16b", AG_MUTED);
        char b[16];
        if (g_cpu.last_ram_op > 0) {
            const char *tag = (g_cpu.last_ram_op == 1) ? "LD[" :
                              (g_cpu.last_ram_op == 2) ? "ST[" :
                              (g_cpu.last_ram_op == 3) ? "PSH[" : "POP[";
            ag_scpy(b, tag, (int)sizeof(b));
            s_append_hex2(b, (int)sizeof(b), (vu_u8)(g_cpu.last_ram_addr & 0xFFu));
            s_append(b, (int)sizeof(b), "]");
            ag_text_clip(252, 155, 68, b, act ? col : AG_TEXT);
            ag_scpy(b, "V:", (int)sizeof(b));
            s_append_hex4(b, (int)sizeof(b), g_cpu.last_ram_val);
            ag_text_clip(252, 167, 68, b, act ? 0xffffffu : AG_MUTED);
        } else {
            ag_text(252, 155, "IDLE", AG_MUTED);
            ag_text(252, 167, "ADDR:--", AG_MUTED);
        }
        if (clicked && ag_hit(mx, my, 248, 129, 76, 51)) {
            g_ram_mode = 0;
            ag_scpy(g_status_msg, "DATA RAM: 256 words (0x00..0xFF), stack grows from 0xFF",
                    (int)sizeof(g_status_msg));
        }
    }

    /* Block 8: OUT REG */
    {
        int act = (bk & BLK_OUT) != 0u || g_cpu.out_flash > 0;
        draw_hw_block(340, 129, 66, 51, "OUT REG", act, COL_AMBER);
        char b[16];
        ag_scpy(b, "0x", (int)sizeof(b));
        s_append_hex4(b, (int)sizeof(b), g_cpu.out_reg);
        ag_text(344, 145, b, act ? COL_AMBER_HI : AG_TEXT);
        ag_int_str(b, (long)g_cpu.out_reg);
        ag_text_clip(344, 157, 58, b, act ? 0xffffffu : COL_CYAN);
        ag_scpy(b, "#", (int)sizeof(b));
        s_append_u32(b, (int)sizeof(b), g_cpu.out_total);
        ag_text_clip(344, 168, 58, b, AG_MUTED);
        if (clicked && ag_hit(mx, my, 340, 129, 66, 51)) {
            ag_scpy(g_status_msg, "OUT REG: 16-bit console & hardware binary LED port",
                    (int)sizeof(g_status_msg));
        }
    }

    /* ---- 16-Bit Binary Output LED Strip (y=197..223, h=26) ---- */
    ag_panel(14, 197, 392, 26, 0x090d14u, (g_cpu.out_flash > 0) ? COL_AMBER : AG_BORDER);
    ag_text(19, 206, "OUT[15:0]", (g_cpu.out_flash > 0) ? COL_AMBER_HI : AG_MUTED);

    static const char bit_lbl[16] = {
        'F','E','D','C','B','A','9','8','7','6','5','4','3','2','1','0'
    };
    for (int i = 0; i < 16; ++i) {
        int bit = 15 - i;
        int on = ((g_cpu.out_reg >> bit) & 1u) != 0u;
        int lx = 84 + i * 14 + (i / 4) * 6;
        int cy = 205;
        if (on) {
            unsigned led_col = (bit >= 8) ? COL_CYAN : COL_AMBER_HI;
            ag_fill_circle(lx, cy, 5, ag_blend(0x090d14u, led_col, 95));
            ag_fill_circle(lx, cy, 3, led_col);
            ag_px(lx - 1, cy - 1, 0xffffffu);
        } else {
            ag_fill_circle(lx, cy, 3, 0x1c2536u);
            ag_circle(lx, cy, 3, 0x2d3a54u);
        }
        ag_char(lx - 2, 213, bit_lbl[i], on ? AG_TEXT : 0x50607eu, 1);
    }

    /* Live hex & dec readout at right of LED bar */
    {
        char b[12];
        ag_scpy(b, "0x", (int)sizeof(b));
        s_append_hex4(b, (int)sizeof(b), g_cpu.out_reg);
        ag_text(332, 201, b, COL_AMBER_HI);
        ag_int_str(b, (long)g_cpu.out_reg);
        ag_text_clip(332, 212, 68, b, COL_CYAN);
    }
}

/* =========================================================================
 * Panel 2: Live Registers (R0..R7, PC, SP) & Hardware Flags (Z/N/C)
 * ========================================================================= */

static void draw_registers_panel(void) {
    ag_panel(REG_X, REG_Y, REG_W, REG_H, AG_PANEL, AG_BORDER);
    ag_rect(REG_X + 1, REG_Y + 1, REG_W - 2, 13, AG_PANEL2);
    ag_rect(REG_X + 1, REG_Y + 14, REG_W - 2, 1, AG_BORDER);
    ag_text(REG_X + 6, REG_Y + 4, "REGISTERS & FLAGS", AG_TEXT);

    /* 2 columns x 4 rows for R0..R7 */
    for (int i = 0; i < 8; ++i) {
        int col = i & 1;
        int row = i >> 1;
        int cx = REG_X + 4 + col * 104;
        int cy = REG_Y + 18 + row * 16;
        int cw = 102;
        int ch = 14;
        int flash = (int)g_cpu.reg_flash[i];
        unsigned bg = flash ? ag_blend(AG_WELL, COL_AMBER, flash * 6) : AG_WELL;
        unsigned bd = flash ? COL_AMBER : AG_BORDER;
        ag_panel(cx, cy, cw, ch, bg, bd);

        char name[4];
        name[0] = 'R'; name[1] = (char)('0' + i); name[2] = 0;
        ag_text(cx + 3, cy + 4, name, flash ? COL_AMBER_HI : COL_CYAN);

        char hx[6];
        fmt_hex4(hx, g_cpu.r[i]);
        ag_text(cx + 20, cy + 4, hx, flash ? 0xffffffu : AG_TEXT);

        char dec[10];
        ag_int_str(dec, (long)g_cpu.r[i]);
        int dw = ag_slen(dec) * 6;
        ag_text(cx + cw - dw - 3, cy + 4, dec, flash ? COL_AMBER_HI : AG_MUTED);
    }

    /* Bottom row: PC, SP, and Z / N / C Hardware Flag Badges */
    int fy = REG_Y + 85;
    ag_panel(REG_X + 4, fy, 62, 18, AG_WELL, AG_BORDER);
    ag_text(REG_X + 7, fy + 6, "PC", COL_CYAN);
    {
        char hx[6];
        fmt_hex4(hx, g_cpu.pc);
        ag_text(REG_X + 24, fy + 6, hx, AG_TEXT);
    }

    ag_panel(REG_X + 69, fy, 62, 18, AG_WELL,
             g_cpu.sp_flash ? COL_VIOLET : AG_BORDER);
    ag_text(REG_X + 72, fy + 6, "SP", COL_VIOLET);
    {
        char hx[6];
        fmt_hex4(hx, g_cpu.sp);
        ag_text(REG_X + 89, fy + 6, hx, g_cpu.sp_flash ? 0xffffffu : AG_TEXT);
    }

    /* Z, N, C flag pills */
    struct { const char *lbl; int val; unsigned col; } flags[3] = {
        { "Z", g_cpu.flag_z, AG_OK },
        { "N", g_cpu.flag_n, AG_DANGER },
        { "C", g_cpu.flag_c, COL_AMBER }
    };
    for (int i = 0; i < 3; ++i) {
        int bx = REG_X + 135 + i * 25;
        unsigned bg = flags[i].val ? ag_blend(AG_WELL, flags[i].col, 110) : AG_WELL;
        unsigned bd = flags[i].val ? flags[i].col : AG_BORDER;
        ag_panel(bx, fy, 23, 18, bg, bd);
        ag_text(bx + 4, fy + 6, flags[i].lbl, flags[i].val ? 0xffffffu : AG_MUTED);
        ag_text(bx + 12, fy + 6, flags[i].val ? "1" : "0",
                flags[i].val ? 0xffffffu : 0x50607eu);
    }
}

/* =========================================================================
 * Panel 3: Data RAM Hex Inspector (256 x 16-bit words)
 * ========================================================================= */

static void draw_ram_row(int y, int base_addr) {
    char ab[4];
    fmt_hex2(ab, (vu_u8)(base_addr & 0xFF));
    ag_text(RAM_X + 4, y + 1, ab, AG_MUTED);
    ag_text(RAM_X + 16, y + 1, ":", 0x47597eu);

    for (int c = 0; c < 4; ++c) {
        int addr = (base_addr + c) & 0xFF;
        int cx = RAM_X + 23 + c * 41;
        int fl = (int)g_cpu.ram_flash[addr];
        int is_wr = (int)g_cpu.ram_flash_wr[addr];
        int is_sp = (addr == (int)(g_cpu.sp & 0xFFu));
        vu_u16 val = g_cpu.ram[addr];

        if (fl > 0) {
            unsigned fc = is_wr ? COL_AMBER : COL_CYAN;
            ag_rect(cx - 2, y, 39, 9, ag_blend(AG_WELL, fc, fl * 7));
        }
        if (is_sp) {
            ag_frame(cx - 2, y, 39, 9, COL_VIOLET);
        }

        char hx[6];
        fmt_hex4(hx, val);
        unsigned fg = (fl > 0) ? 0xffffffu : (val != 0u ? AG_TEXT : 0x45536eu);
        if (is_sp && fl == 0) fg = COL_VIOLET;
        ag_text(cx + 5, y + 1, hx, fg);
    }
}

static void draw_ram_panel(int clicked, int mx, int my) {
    ag_panel(RAM_X, RAM_Y, RAM_W, RAM_H, AG_WELL, AG_BORDER);
    ag_rect(RAM_X + 1, RAM_Y + 1, RAM_W - 2, 13, AG_PANEL2);
    ag_rect(RAM_X + 1, RAM_Y + 14, RAM_W - 2, 1, AG_BORDER);
    ag_text(RAM_X + 5, RAM_Y + 4, "DATA RAM", AG_TEXT);

    /* Compact page navigation buttons in RAM header */
    if (ag_button(RAM_X + 57, RAM_Y + 2, 26, 11, "AUT",
                  g_ram_mode == 0, COL_CYAN, clicked, mx, my)) {
        g_ram_mode = 0;
    }
    if (ag_button(RAM_X + 85, RAM_Y + 2, 20, 11, "00",
                  g_ram_mode == 1 && g_ram_base == 0x00, COL_CYAN, clicked, mx, my)) {
        g_ram_mode = 1; g_ram_base = 0x00;
    }
    if (ag_button(RAM_X + 107, RAM_Y + 2, 20, 11, "20",
                  g_ram_mode == 1 && g_ram_base == 0x20, COL_CYAN, clicked, mx, my)) {
        g_ram_mode = 1; g_ram_base = 0x20;
    }
    if (ag_button(RAM_X + 129, RAM_Y + 2, 20, 11, "F0",
                  g_ram_mode == 1 && g_ram_base == 0xE0, COL_VIOLET, clicked, mx, my)) {
        g_ram_mode = 1; g_ram_base = 0xE0;
    }
    if (ag_button(RAM_X + 151, RAM_Y + 2, 17, 11, "-",
                  0, AG_ACCENT, clicked, mx, my)) {
        g_ram_mode = 1;
        g_ram_base = ag_clamp(g_ram_base - 0x10, 0x00, 0xE0);
    }
    if (ag_button(RAM_X + 170, RAM_Y + 2, 17, 11, "+",
                  0, AG_ACCENT, clicked, mx, my)) {
        g_ram_mode = 1;
        g_ram_base = ag_clamp(g_ram_base + 0x10, 0x00, 0xE0);
    }

    if (g_ram_mode == 0) {
        /* AUTO mode: 0x00..0x17 (6 rows) + dedicated Stack strip 0xF8..0xFF */
        for (int r = 0; r < 6; ++r) {
            draw_ram_row(RAM_Y + 16 + r * 10, r * 4);
        }
        int sy = RAM_Y + 76;
        ag_rect(RAM_X + 1, sy, RAM_W - 2, 10, 0x141225u);
        ag_rect(RAM_X + 1, sy, RAM_W - 2, 1, 0x3b2a5eu);
        ag_text(RAM_X + 5, sy + 2, "CALL STACK (0xF8..0xFF)", COL_VIOLET);
        draw_ram_row(RAM_Y + 87, 0xF8);
        draw_ram_row(RAM_Y + 97, 0xFC);
    } else {
        for (int r = 0; r < 8; ++r) {
            draw_ram_row(RAM_Y + 18 + r * 11, g_ram_base + r * 4);
        }
    }
}

/* =========================================================================
 * Panel 4: Scrollable Assembly Listing (with Live PC Highlight & Breakpoints)
 * ========================================================================= */

static void draw_asm_panel(int clicked, int mx, int my) {
    ag_panel(ASM_X, ASM_Y, ASM_W, ASM_H, AG_WELL, AG_BORDER);
    ag_rect(ASM_X + 1, ASM_Y + 1, ASM_W - 2, 13, AG_PANEL2);
    ag_rect(ASM_X + 1, ASM_Y + 14, ASM_W - 2, 1, AG_BORDER);
    ag_text(ASM_X + 6, ASM_Y + 4, "ASSEMBLY LISTING", COL_CYAN);

    int max_scr = ag_max(0, g_asm.line_count - ASM_VIS_ROWS);
    if (ag_button(ASM_X + ASM_W - 44, ASM_Y + 2, 20, 11, "Up",
                  0, AG_ACCENT, clicked, mx, my)) {
        g_follow_pc = 0;
        g_asm_scroll = ag_clamp(g_asm_scroll - 3, 0, max_scr);
    }
    if (ag_button(ASM_X + ASM_W - 22, ASM_Y + 2, 20, 11, "Dn",
                  0, AG_ACCENT, clicked, mx, my)) {
        g_follow_pc = 0;
        g_asm_scroll = ag_clamp(g_asm_scroll + 3, 0, max_scr);
    }

    /* Render visible source lines */
    int list_y = ASM_Y + 17;
    for (int row = 0; row < ASM_VIS_ROWS; ++row) {
        int li = g_asm_scroll + row;
        if (li >= g_asm.line_count) break;
        int ry = list_y + row * 11;
        int lpc = g_asm.line_pc[li];
        int is_pc = (lpc >= 0 && lpc == (int)g_cpu.pc);
        int is_bp = (lpc >= 0 && lpc < CPU_IMEM_MAX && g_cpu.bp[lpc]);

        /* Clicking a line with an instruction toggles breakpoint */
        if (clicked && lpc >= 0 && lpc < CPU_IMEM_MAX &&
            ag_hit(mx, my, ASM_X + 2, ry, ASM_W - 12, 11)) {
            g_cpu.bp[lpc] = g_cpu.bp[lpc] ? 0 : 1;
            is_bp = g_cpu.bp[lpc];
            ag_scpy(g_status_msg, is_bp ? "Breakpoint SET at PC=0x" : "Breakpoint CLR at PC=0x",
                    (int)sizeof(g_status_msg));
            s_append_hex2(g_status_msg, (int)sizeof(g_status_msg), (vu_u8)lpc);
        }

        if (is_pc) {
            unsigned hcol = g_cpu.halted ? AG_DANGER : COL_CYAN;
            ag_rect_a(ASM_X + 2, ry, ASM_W - 12, 10, hcol, 68);
            ag_rect(ASM_X + 2, ry, 2, 10, hcol);
        } else if ((row & 1) == 1) {
            ag_rect(ASM_X + 2, ry, ASM_W - 12, 10, 0x0e131eu);
        }

        if (is_bp) {
            ag_fill_circle(ASM_X + 6, ry + 5, 3, AG_DANGER);
        } else if (is_pc) {
            ag_text(ASM_X + 4, ry + 2, ">", COL_AMBER_HI);
        }

        if (lpc >= 0) {
            char ab[4], wb[6];
            fmt_hex2(ab, (vu_u8)(lpc & 0xFF));
            fmt_hex4(wb, g_asm.code[lpc]);
            ag_text(ASM_X + 11, ry + 2, ab, is_pc ? COL_AMBER_HI : AG_MUTED);
            ag_text(ASM_X + 26, ry + 2, wb, is_pc ? COL_CYAN : 0x526585u);

            /* Trim leading spaces of instruction for tight readability */
            const char *src = g_asm.lines[li];
            while (*src == ' ') ++src;
            ag_text_clip(ASM_X + 54, ry + 2, ASM_W - 65, src,
                         is_pc ? 0xffffffu : AG_TEXT);
        } else {
            /* Label or comment line */
            const char *src = g_asm.lines[li];
            while (*src == ' ') ++src;
            unsigned lc = (src[0] == ';') ? 0x5d7294u : COL_AMBER;
            ag_text_clip(ASM_X + 11, ry + 2, ASM_W - 22, src, lc);
        }
    }

    /* Interactive scrollbar on right edge */
    int sb_x = ASM_X + ASM_W - 8;
    int sb_y = ASM_Y + 17;
    int sb_h = ASM_H - 20;
    ag_rect(sb_x, sb_y, 5, sb_h, 0x131a28u);
    if (max_scr > 0) {
        int thumb_h = ag_max(16, (sb_h * ASM_VIS_ROWS) / g_asm.line_count);
        int thumb_y = sb_y + ((sb_h - thumb_h) * g_asm_scroll) / max_scr;
        ag_rect(sb_x, thumb_y, 5, thumb_h, COL_CYAN_DIM);
        if (clicked && ag_hit(mx, my, sb_x - 2, sb_y, 9, sb_h)) {
            g_follow_pc = 0;
            g_asm_scroll = ag_clamp(((my - sb_y) * max_scr) / ag_max(sb_h - 1, 1),
                                    0, max_scr);
        }
    }
}

/* =========================================================================
 * Panel 5: Console Output Stream & Mini Value Bar
 * ========================================================================= */

static void draw_output_panel(int clicked, int mx, int my) {
    ag_panel(OUT_X, OUT_Y, OUT_W, OUT_H, AG_WELL, AG_BORDER);
    ag_rect(OUT_X + 1, OUT_Y + 1, OUT_W - 2, 13, AG_PANEL2);
    ag_rect(OUT_X + 1, OUT_Y + 14, OUT_W - 2, 1, AG_BORDER);

    char hdr[32];
    ag_scpy(hdr, "CONSOLE OUT (", (int)sizeof(hdr));
    s_append_u32(hdr, (int)sizeof(hdr), g_cpu.out_total);
    s_append(hdr, (int)sizeof(hdr), ")");
    ag_text(OUT_X + 6, OUT_Y + 4, hdr, COL_AMBER_HI);

    if (ag_button(OUT_X + OUT_W - 34, OUT_Y + 2, 32, 11,
                  g_out_hex ? "HEX" : "DEC", 1, COL_AMBER, clicked, mx, my)) {
        g_out_hex = !g_out_hex;
    }

    if (g_cpu.out_count == 0) {
        ag_text(OUT_X + 8, OUT_Y + 24, "(no OUT instructions yet)", AG_MUTED);
        return;
    }

    /* Flow-wrap emitted values in neat chips/tokens */
    int tx = OUT_X + 6;
    int ty = OUT_Y + 19;
    int max_x = OUT_X + OUT_W - 6;
    int max_y = OUT_Y + OUT_H - 28;

    /* Show up to last 28 values so recent output is always visible */
    int start = (g_cpu.out_count > 28) ? (g_cpu.out_count - 28) : 0;
    for (int i = start; i < g_cpu.out_count; ++i) {
        char tok[12];
        if (g_out_hex) {
            fmt_hex4(tok, g_cpu.out_log[i]);
        } else {
            ag_int_str(tok, (long)g_cpu.out_log[i]);
        }
        int tw = ag_slen(tok) * 6 + 6;
        if (tx + tw > max_x) {
            tx = OUT_X + 6;
            ty += 12;
            if (ty > max_y) break;
        }
        int is_last = (i == g_cpu.out_count - 1);
        if (is_last) {
            ag_rect(tx - 2, ty - 1, tw, 10, ag_blend(AG_WELL, COL_AMBER, 100));
            ag_frame(tx - 2, ty - 1, tw, 10, COL_AMBER);
        }
        ag_text(tx + 1, ty + 1, tok, is_last ? 0xffffffu : COL_CYAN);
        tx += tw + 2;
    }

    /* Mini bar visualizer of last 16 outputs along the bottom */
    int vy = OUT_Y + OUT_H - 18;
    ag_rect(OUT_X + 4, vy - 2, OUT_W - 8, 1, AG_BORDER);
    int nbars = ag_min(g_cpu.out_count, 16);
    vu_u16 vmax = 1;
    for (int i = g_cpu.out_count - nbars; i < g_cpu.out_count; ++i) {
        if (g_cpu.out_log[i] > vmax) vmax = g_cpu.out_log[i];
    }
    int bw = (OUT_W - 14) / 16;
    for (int k = 0; k < nbars; ++k) {
        vu_u16 v = g_cpu.out_log[g_cpu.out_count - nbars + k];
        int bh = (int)(((vu_u32)v * 14u) / (vu_u32)vmax);
        if (v > 0 && bh < 2) bh = 2;
        int bx = OUT_X + 6 + k * bw;
        unsigned bc = (k == nbars - 1) ? COL_AMBER_HI : COL_CYAN_DIM;
        ag_rect(bx, vy + 14 - bh, ag_max(bw - 2, 2), bh, bc);
    }
}

/* =========================================================================
 * Full Frame Composition & Toolbar Controls
 * ========================================================================= */

static void draw_frame(int clicked, int mx, int my) {
    ag_clear(AG_BG);

    /* Top bar with live run state & cycle count */
    char badge[32];
    ag_scpy(badge, g_cpu.halted ? "HALT " : (g_running ? "RUN  " : "PAUSE "),
            (int)sizeof(badge));
    s_append(badge, (int)sizeof(badge), "CYC:");
    s_append_u32(badge, (int)sizeof(badge), g_cpu.cycles);
    ag_topbar("VibeCPU", "16-bit RISC Simulator & Datapath", badge);

    /* Toolbar Row (y = 26..45, h = 20) */
    int tx = 6;
    static const int tab_w[NUM_PROGRAMS] = { 44, 50, 46, 46, 44 };
    for (int i = 0; i < NUM_PROGRAMS; ++i) {
        if (ag_button(tx, 26, tab_w[i], 20, g_programs[i].tab_label,
                      g_cur_prog == i, COL_CYAN, clicked, mx, my)) {
            app_load_program(i, 0);
            g_running = 1;
        }
        tx += tab_w[i] + 2;
    }

    ag_rect(248, 28, 1, 16, AG_BORDER);

    if (ag_button(253, 26, 48, 20, g_running ? "Pause" : "Run",
                  g_running, g_running ? AG_OK : COL_AMBER, clicked, mx, my)) {
        if (g_cpu.halted) {
            cpu_reset(&g_cpu, &g_asm, 1);
            g_asm_scroll = 0;
            g_running = 1;
        } else {
            g_running = !g_running;
        }
    }

    if (ag_button(303, 26, 42, 20, "Step", 0, COL_CYAN, clicked, mx, my)) {
        g_running = 0;
        if (!g_cpu.halted) {
            cpu_step(&g_cpu);
            app_sync_asm_scroll();
        }
    }

    if (ag_button(347, 26, 44, 20, "Reset", 0, COL_AMBER, clicked, mx, my)) {
        cpu_reset(&g_cpu, &g_asm, 1);
        g_asm_scroll = 0;
        g_clk_accum_ms = 0;
        ag_scpy(g_status_msg, "CPU reset (PC=0x00, SP=0xFF, RAM cleared)",
                (int)sizeof(g_status_msg));
    }

    ag_slider(395, 26, 128, 20, "Hz:", &g_speed, SPEED_MIN, SPEED_MAX,
              clicked, mx, my);

    if (ag_button(527, 26, 50, 20, "Follow", g_follow_pc, COL_CYAN,
                  clicked, mx, my)) {
        g_follow_pc = !g_follow_pc;
        if (g_follow_pc) app_sync_asm_scroll();
    }

    int want_bmp = ag_button(579, 26, 55, 20, "BMP [S]", 0, COL_AMBER,
                             clicked, mx, my);

    /* Main Workspace Panels */
    draw_datapath_panel(clicked, mx, my);
    draw_registers_panel();
    draw_ram_panel(clicked, mx, my);
    draw_asm_panel(clicked, mx, my);
    draw_output_panel(clicked, mx, my);

    /* Status bar */
    ag_statusbar(g_status_msg, "Space:Run N:Step R:Reset 1-5:Prog S:BMP Q:Quit");

    if (want_bmp) {
        app_export_bmp();
        ag_statusbar(g_status_msg, "Space:Run N:Step R:Reset 1-5:Prog S:BMP Q:Quit");
    }
}

/* =========================================================================
 * Input Handling
 * ========================================================================= */

static int handle_key(int key) {
    if (key == 'q' || key == 'Q' || key == 27 || key == 1003) {
        return 1;
    }

    if (key == ' ') {
        if (g_cpu.halted) {
            cpu_reset(&g_cpu, &g_asm, 1);
            g_asm_scroll = 0;
            g_running = 1;
        } else {
            g_running = !g_running;
        }
    } else if (key == 'n' || key == 'N') {
        g_running = 0;
        if (!g_cpu.halted) {
            cpu_step(&g_cpu);
            app_sync_asm_scroll();
        }
    } else if (key == 'r' || key == 'R') {
        cpu_reset(&g_cpu, &g_asm, 1);
        g_asm_scroll = 0;
        g_clk_accum_ms = 0;
        ag_scpy(g_status_msg, "CPU reset (PC=0x00, SP=0xFF, RAM cleared)",
                (int)sizeof(g_status_msg));
    } else if (key >= '1' && key <= '5') {
        app_load_program(key - '1', 0);
        g_running = 1;
    } else if (key == '6' && g_has_ext) {
        app_load_program(NUM_PROGRAMS, 0);
        g_running = 1;
    } else if (key == 's' || key == 'S') {
        draw_frame(0, -1, -1);
        app_export_bmp();
    } else if (key == '+' || key == '=' || key == ']') {
        g_speed = ag_clamp(g_speed + 2, SPEED_MIN, SPEED_MAX);
    } else if (key == '-' || key == '[') {
        g_speed = ag_clamp(g_speed - 2, SPEED_MIN, SPEED_MAX);
    } else if (key == 'f' || key == 'F') {
        g_follow_pc = !g_follow_pc;
        if (g_follow_pc) app_sync_asm_scroll();
    } else if (key == 'h' || key == 'H') {
        g_out_hex = !g_out_hex;
    } else if (key == 'j' || key == 'J' || key == 1006) {
        int max_scr = ag_max(0, g_asm.line_count - ASM_VIS_ROWS);
        g_follow_pc = 0;
        g_asm_scroll = ag_clamp(g_asm_scroll + 2, 0, max_scr);
    } else if (key == 'k' || key == 'K' || key == 1005) {
        int max_scr = ag_max(0, g_asm.line_count - ASM_VIS_ROWS);
        g_follow_pc = 0;
        g_asm_scroll = ag_clamp(g_asm_scroll - 2, 0, max_scr);
    } else if (key == ',') {
        g_ram_mode = 1;
        g_ram_base = ag_clamp(g_ram_base - 0x10, 0x00, 0xE0);
    } else if (key == '.') {
        g_ram_mode = 1;
        g_ram_base = ag_clamp(g_ram_base + 0x10, 0x00, 0xE0);
    }

    return 0;
}

/* =========================================================================
 * External Assembly File Loader, CLI Help & Self-Test Mode
 * ========================================================================= */

static int load_external_asm(const char *path) {
    long n = vibe_read_file(path, g_ext_src, (unsigned)(sizeof(g_ext_src) - 1));
    if (n <= 0) {
        vibe_print("vibecpu: cannot read file: ");
        vibe_print(path);
        vibe_print("\n");
        return -1;
    }
    g_ext_src[n] = 0;
    g_has_ext = 1;
    /* Extract basename for title */
    const char *base = path;
    for (int i = 0; path[i]; ++i) {
        if (path[i] == '/') base = path + i + 1;
    }
    ag_scpy(g_ext_name, base, (int)sizeof(g_ext_name));
    return 0;
}

static void print_help(void) {
    vibe_print(
        "VibeCPU - Visual 16-bit RISC CPU Simulator, Assembler & Datapath Explorer\n"
        "Usage: run vibecpu [program.asm | options]\n"
        "  (no args)     Launch 640x360 interactive CPU simulator & debugger\n"
        "  <file.asm>    Assemble & load external 16-bit RISC assembly file\n"
        "  --self-test   Verify assembler, Fibonacci F(12)=144, Bubble Sort,\n"
        "                Factorial 6!=720, Prime Sieve, LED Chaser & BMP export\n"
        "  --help        Show this usage message\n"
        "ISA (21 ops): MOV ADD SUB MUL AND OR XOR SHL SHR CMP JMP JZ JNZ JL JG\n"
        "              CALL RET LD ST OUT HLT | R0..R7, PC, SP, Z/N/C, 256w RAM\n"
        "Controls:\n"
        "  1-5: Preloaded Programs   Space: Run/Pause   N: Step   R: Reset\n"
        "  +/-: Clock Speed (1..60Hz)   J/K: Scroll ASM   ,/.: Scroll RAM\n"
        "  Click ASM line: Breakpoint   H: DEC/HEX   S: Save BMP   Q/Esc: Quit\n"
    );
}

static int alloc_offscreen(void) {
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
    if (alloc_offscreen() < 0) {
        vibe_print("vibecpu: FAIL (alloc)\n");
        return 1;
    }

    /* 1. Assemble & execute Program 1: Fibonacci -> verify F(1)..F(12) & F(12)=144 */
    {
        static const vu_u16 expect_fib[12] = {
            1, 1, 2, 3, 5, 8, 13, 21, 34, 55, 89, 144
        };
        if (asm_assemble(&g_asm, g_programs[0].src) < 0) {
            vibe_print("vibecpu: FAIL (assemble fibonacci)\n");
            return 1;
        }
        cpu_reset(&g_cpu, &g_asm, 0);
        for (int s = 0; s < 5000 && !g_cpu.halted; ++s) cpu_step(&g_cpu);
        if (!g_cpu.halted || g_cpu.out_count != 12) {
            vibe_print("vibecpu: FAIL (fibonacci count/halt)\n");
            return 1;
        }
        for (int i = 0; i < 12; ++i) {
            if (g_cpu.out_log[i] != expect_fib[i] || g_cpu.ram[i] != expect_fib[i]) {
                vibe_print("vibecpu: FAIL (fibonacci mismatch)\n");
                return 1;
            }
        }
        if (g_cpu.out_reg != 144u) {
            vibe_print("vibecpu: FAIL (F(12) != 144)\n");
            return 1;
        }
    }

    /* 2. Assemble & execute Program 2: Prime Sieve -> verify primes 2..47 */
    {
        static const vu_u16 expect_primes[15] = {
            2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37, 41, 43, 47
        };
        if (asm_assemble(&g_asm, g_programs[1].src) < 0) {
            vibe_print("vibecpu: FAIL (assemble primes)\n");
            return 1;
        }
        cpu_reset(&g_cpu, &g_asm, 0);
        for (int s = 0; s < 5000 && !g_cpu.halted; ++s) cpu_step(&g_cpu);
        if (!g_cpu.halted || g_cpu.out_count != 15) {
            vibe_print("vibecpu: FAIL (primes count/halt)\n");
            return 1;
        }
        for (int i = 0; i < 15; ++i) {
            if (g_cpu.out_log[i] != expect_primes[i]) {
                vibe_print("vibecpu: FAIL (primes mismatch)\n");
                return 1;
            }
        }
    }

    /* 3. Assemble & execute Program 3: Bubble Sort -> verify sorted Data RAM */
    {
        static const vu_u16 expect_sorted[8] = {
            8, 14, 17, 29, 42, 51, 65, 93
        };
        if (asm_assemble(&g_asm, g_programs[2].src) < 0) {
            vibe_print("vibecpu: FAIL (assemble bubblesort)\n");
            return 1;
        }
        cpu_reset(&g_cpu, &g_asm, 0);
        for (int s = 0; s < 5000 && !g_cpu.halted; ++s) cpu_step(&g_cpu);
        if (!g_cpu.halted || g_cpu.out_count != 8) {
            vibe_print("vibecpu: FAIL (bubblesort halt/out)\n");
            return 1;
        }
        for (int i = 0; i < 8; ++i) {
            if (g_cpu.ram[i] != expect_sorted[i] || g_cpu.out_log[i] != expect_sorted[i]) {
                vibe_print("vibecpu: FAIL (bubblesort ram mismatch)\n");
                return 1;
            }
        }
    }

    /* 4. Assemble & execute Program 4: Recursive Factorial -> verify 6! = 720 */
    {
        static const vu_u16 expect_fact[6] = {
            1, 2, 6, 24, 120, 720
        };
        if (asm_assemble(&g_asm, g_programs[3].src) < 0) {
            vibe_print("vibecpu: FAIL (assemble factorial)\n");
            return 1;
        }
        cpu_reset(&g_cpu, &g_asm, 0);
        for (int s = 0; s < 5000 && !g_cpu.halted; ++s) cpu_step(&g_cpu);
        if (!g_cpu.halted || g_cpu.out_count != 6 || g_cpu.sp != 0x00FFu) {
            vibe_print("vibecpu: FAIL (factorial halt/sp)\n");
            return 1;
        }
        for (int i = 0; i < 6; ++i) {
            if (g_cpu.out_log[i] != expect_fact[i] || g_cpu.ram[i] != expect_fact[i]) {
                vibe_print("vibecpu: FAIL (factorial value mismatch)\n");
                return 1;
            }
        }
        if (g_cpu.out_reg != 720u) {
            vibe_print("vibecpu: FAIL (6! != 720)\n");
            return 1;
        }
    }

    /* 5. Assemble & step Program 5: Binary LED Chaser -> verify bit shifting & XOR */
    {
        if (asm_assemble(&g_asm, g_programs[4].src) < 0) {
            vibe_print("vibecpu: FAIL (assemble led chaser)\n");
            return 1;
        }
        cpu_reset(&g_cpu, &g_asm, 0);
        for (int s = 0; s < 260; ++s) cpu_step(&g_cpu);
        int saw_lsb = 0, saw_msb = 0, saw_aa = 0, saw_55 = 0;
        for (int i = 0; i < g_cpu.out_count; ++i) {
            if (g_cpu.out_log[i] == 0x0001u) saw_lsb = 1;
            if (g_cpu.out_log[i] == 0x8000u) saw_msb = 1;
            if (g_cpu.out_log[i] == 0xAAAAu) saw_aa  = 1;
            if (g_cpu.out_log[i] == 0x5555u) saw_55  = 1;
        }
        if (!saw_lsb || !saw_msb || !saw_aa || !saw_55) {
            vibe_print("vibecpu: FAIL (led chaser patterns)\n");
            return 1;
        }
    }

    /* Render showcase frame (Fibonacci right after F(12)=144 OUT + active datapath) */
    app_load_program(0, 0);
    g_running = 0;
    for (int s = 0; s < 105 && !g_cpu.halted; ++s) {
        for (int i = 0; i < 8; ++i) {
            if (g_cpu.reg_flash[i] > 3) g_cpu.reg_flash[i] -= 4;
            else g_cpu.reg_flash[i] = 0;
        }
        for (int i = 0; i < CPU_RAM_MAX; ++i) {
            if (g_cpu.ram_flash[i] > 3) g_cpu.ram_flash[i] -= 4;
            else g_cpu.ram_flash[i] = 0;
        }
        cpu_step(&g_cpu);
        if (g_cpu.out_count == 12 && g_cpu.last_out_active) break;
    }
    app_sync_asm_scroll();
    g_anim_ms = 240u;
    ag_scpy(g_status_msg, "Self-Test PASS: Fib=144 Sort=OK 6!=720 Sieve=15p",
            (int)sizeof(g_status_msg));
    draw_frame(0, -1, -1);

    const char *test_bmp = "/home/user/vibecpu-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        rc = vibe_file_size(test_bmp);
    }
    if (rc <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
        vibe_print("vibecpu: FAIL (save bmp)\n");
        return 1;
    }

    vibe_print("vibecpu: OK\n");
    return 0;
}

/* =========================================================================
 * Main Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *ext_path = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("vibecpu: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            print_help();
            return 1;
        }
        ext_path = argv[i];
    }

    if (ext_path) {
        if (load_external_asm(ext_path) < 0) return 1;
    }

    if (ag_init() < 0) {
        vibe_print("vibecpu: canvas unavailable\n");
        return 1;
    }

    g_running = 1;
    g_speed = 8;
    g_follow_pc = 1;
    g_out_hex = 0;

    if (g_has_ext) {
        app_load_program(NUM_PROGRAMS, 0);
    } else {
        app_load_program(0, 0);
    }

    unsigned last_ms = (unsigned)vibe_clock_ms();

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 100u) dt_ms = 100u;
        last_ms = now_ms;
        g_anim_ms += dt_ms;

        /* Drain queued keyboard events */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (handle_key((int)k)) { quit = 1; break; }
        }
        if (quit) break;

        /* Poll next mouse click */
        int clicked = 0, mx = -1, my = -1;
        long clk = vibe_click();
        if (clk < 0) break;
        if (clk > 0) {
            long rx = vibe_mouse_x();
            long ry = vibe_mouse_y();
            if (rx < 0 || ry < 0) break;
            clicked = 1;
            mx = (int)rx;
            my = (int)ry;
        }

        /* Clock-paced RISC CPU execution */
        if (g_running && !g_cpu.halted) {
            unsigned period = 1000u / (unsigned)ag_clamp(g_speed, SPEED_MIN, SPEED_MAX);
            if (period < 16u) period = 16u;
            g_clk_accum_ms += dt_ms;
            int steps_this_frame = 0;
            while (g_clk_accum_ms >= period && steps_this_frame < 4 && !g_cpu.halted) {
                g_clk_accum_ms -= period;
                cpu_step(&g_cpu);
                steps_this_frame++;
                app_sync_asm_scroll();

                if (g_cpu.halted) {
                    g_running = 0;
                    ag_scpy(g_status_msg, "CPU Halted after ", (int)sizeof(g_status_msg));
                    s_append_u32(g_status_msg, (int)sizeof(g_status_msg), g_cpu.cycles);
                    s_append(g_status_msg, (int)sizeof(g_status_msg), " cycles");
                    break;
                }
                if (g_cpu.pc < CPU_IMEM_MAX && g_cpu.bp[g_cpu.pc]) {
                    g_running = 0;
                    ag_scpy(g_status_msg, "Breakpoint hit at PC=0x",
                            (int)sizeof(g_status_msg));
                    s_append_hex2(g_status_msg, (int)sizeof(g_status_msg),
                                  (vu_u8)(g_cpu.pc & 0xFFu));
                    break;
                }
            }
            if (g_clk_accum_ms > period * 4u) g_clk_accum_ms = 0u;
        }

        /* Smooth decay for visual highlights */
        for (int i = 0; i < 8; ++i) {
            if (g_cpu.reg_flash[i] > 0) g_cpu.reg_flash[i]--;
        }
        for (int i = 0; i < CPU_RAM_MAX; ++i) {
            if (g_cpu.ram_flash[i] > 0) g_cpu.ram_flash[i]--;
        }
        if (g_cpu.sp_flash > 0) g_cpu.sp_flash--;
        if (g_cpu.out_flash > 0) g_cpu.out_flash--;
        if (g_cpu.dp_glow_timer > 0 && g_running) g_cpu.dp_glow_timer--;

        /* Compose frame & handle interactive clicks */
        draw_frame(clicked, mx, my);
        if (clicked) {
            draw_frame(0, -1, -1);
        }

        if (ag_present() < 0) break;
        vibe_sleep(16);
    }

    return 0;
}
