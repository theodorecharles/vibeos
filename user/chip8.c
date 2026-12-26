/* VibeChip8 — Complete CHIP-8 Virtual Machine, Retro Console Emulator &
 * Live CPU Debugger for VibeOS (640x360 freestanding x86-64 ELF64).
 *
 * Features:
 *   - Full 35-opcode CHIP-8 CPU core (4096-byte RAM, 0x050..0x09F hex fontset,
 *     V0..VF, I, PC, SP, 16-level stack, real 60 Hz DT/ST timers, 64x32 gfx).
 *   - Crisp 6x upscaled (384x192) retro CRT display with switchable Phosphor
 *     Green / Amber CRT / Cyber Cyan palettes and scanline toggle.
 *   - 4 authentic built-in hand-assembled CHIP-8 bytecode ROMs (MazeGen,
 *     BounceBox, PaddlePong, CounterClock) plus external .ch8 loading via argv[1].
 *   - Live CPU debugger (PC, I, SP, DT, ST, decoded mnemonic, 4-line live
 *     disassembler, stack inspector, V0..VF change highlighting) & clickable
 *     4x4 hex keypad (0..F).
 *   - 24-bit BMP screenshot export (/home/user/chip8.bmp) & --self-test CLI mode.
 */

#include "vibe_util.h"
#include "art_gfx.h"

/* =========================================================================
 * CHIP-8 Architecture Constants & Layout (640 x 360)
 * ========================================================================= */

#define C8_MEM_SIZE    4096
#define C8_ROM_START   0x200
#define C8_MAX_ROM     (C8_MEM_SIZE - C8_ROM_START)
#define C8_FONT_BASE   0x050
#define C8_W           64
#define C8_H           32
#define C8_STACK_MAX   16
#define C8_NUM_BUILTIN 4
#define C8_SPEED_MIN   1
#define C8_SPEED_MAX   20

/* Left column: ROM tabs, 6x CRT (384x192), controls & live disassembler */
#define LEFT_X         8
#define LEFT_W         394

#define TABS_Y         28
#define TABS_H         20

#define BEZEL_X        8
#define BEZEL_Y        52
#define BEZEL_W        394
#define BEZEL_H        202

#define CRT_X          13
#define CRT_Y          57
#define CRT_SCALE      6
#define CRT_W          (C8_W * CRT_SCALE) /* 384 */
#define CRT_H          (C8_H * CRT_SCALE) /* 192 */

#define CTRL_X         8
#define CTRL_Y         258
#define CTRL_W         394
#define CTRL_H         80

/* Right column: CPU debugger & clickable 4x4 hex keypad */
#define RIGHT_X        408
#define RIGHT_W        224

#define DBG_Y          28
#define DBG_H          170

#define PAD_Y          203
#define PAD_H          135

/* =========================================================================
 * Standard CHIP-8 4x5 Hex Fontset (loaded at 0x050..0x09F)
 * ========================================================================= */

static const unsigned char c8_fontset[80] = {
    0xF0, 0x90, 0x90, 0x90, 0xF0, /* 0 */
    0x20, 0x60, 0x20, 0x20, 0x70, /* 1 */
    0xF0, 0x10, 0xF0, 0x80, 0xF0, /* 2 */
    0xF0, 0x10, 0xF0, 0x10, 0xF0, /* 3 */
    0x90, 0x90, 0xF0, 0x10, 0x10, /* 4 */
    0xF0, 0x80, 0xF0, 0x10, 0xF0, /* 5 */
    0xF0, 0x80, 0xF0, 0x90, 0xF0, /* 6 */
    0xF0, 0x10, 0x20, 0x40, 0x40, /* 7 */
    0xF0, 0x90, 0xF0, 0x90, 0xF0, /* 8 */
    0xF0, 0x90, 0xF0, 0x10, 0xF0, /* 9 */
    0xF0, 0x90, 0xF0, 0x90, 0x90, /* A */
    0xE0, 0x90, 0xE0, 0x90, 0xE0, /* B */
    0xF0, 0x80, 0x80, 0x80, 0xF0, /* C */
    0xE0, 0x90, 0x90, 0x90, 0xE0, /* D */
    0xF0, 0x80, 0xF0, 0x80, 0xF0, /* E */
    0xF0, 0x80, 0xF0, 0x80, 0x80  /* F */
};

/* =========================================================================
 * 4 Authentic Hand-Assembled CHIP-8 Bytecode ROMs (loaded at 0x200)
 * ========================================================================= */

/* ROM 1: MazeGen (50 bytes)
 * Classic 2-sprite random 4x4 diagonal maze generator across 64x32 screen,
 * pauses 1.5s via hardware DT timer, then clears and builds a new maze. */
static const unsigned char rom_mazegen[] = {
    0x00, 0xE0, /* 0200: CLS                  */
    0x60, 0x00, /* 0202: LD   V0, 0x00 (x=0)  */
    0x61, 0x00, /* 0204: LD   V1, 0x00 (y=0)  */
    0xA2, 0x2A, /* 0206: LD   I, 0x22A (\)    */
    0xC2, 0x01, /* 0208: RND  V2, 0x01        */
    0x32, 0x00, /* 020A: SE   V2, 0x00        */
    0xA2, 0x2E, /* 020C: LD   I, 0x22E (/)    */
    0xD0, 0x14, /* 020E: DRW  V0, V1, 4       */
    0x70, 0x04, /* 0210: ADD  V0, 0x04 (x+=4) */
    0x30, 0x40, /* 0212: SE   V0, 0x40 (64?)  */
    0x12, 0x06, /* 0214: JP   0x206           */
    0x60, 0x00, /* 0216: LD   V0, 0x00 (x=0)  */
    0x71, 0x04, /* 0218: ADD  V1, 0x04 (y+=4) */
    0x31, 0x20, /* 021A: SE   V1, 0x20 (32?)  */
    0x12, 0x06, /* 021C: JP   0x206           */
    0x63, 0x5A, /* 021E: LD   V3, 0x5A (90)   */
    0xF3, 0x15, /* 0220: LD   DT, V3          */
    0xF3, 0x07, /* 0222: LD   V3, DT          */
    0x33, 0x00, /* 0224: SE   V3, 0x00        */
    0x12, 0x22, /* 0226: JP   0x222           */
    0x12, 0x00, /* 0228: JP   0x200           */
    /* Data */
    0x80, 0x40, 0x20, 0x10, /* 022A: sprite '\' */
    0x10, 0x20, 0x40, 0x80  /* 022E: sprite '/' */
};

/* ROM 2: BounceBox (142 bytes)
 * XOR hollow-box sprite physics inside bordered arena with 4-wall collision
 * detection, sound timer beep on bounce, and live 3-digit BCD score counter. */
static const unsigned char rom_bouncebox[] = {
    0x00, 0xE0, /* 0200: CLS                  */
    0xA2, 0x84, /* 0202: LD   I, 0x284 (bar)  */
    0x60, 0x00, /* 0204: LD   V0, 0x00        */
    0x61, 0x06, /* 0206: LD   V1, 0x06        */
    0xD0, 0x11, /* 0208: DRW  V0, V1, 1       */
    0x70, 0x08, /* 020A: ADD  V0, 0x08        */
    0x30, 0x40, /* 020C: SE   V0, 0x40        */
    0x12, 0x08, /* 020E: JP   0x208           */
    0x64, 0x0A, /* 0210: LD   V4, 0x0A (x=10) */
    0x65, 0x0E, /* 0212: LD   V5, 0x0E (y=14) */
    0x66, 0x01, /* 0214: LD   V6, 0x01 (dx=1) */
    0x67, 0x01, /* 0216: LD   V7, 0x01 (dy=1) */
    0x68, 0x00, /* 0218: LD   V8, 0x00 (hits) */
    0x22, 0x68, /* 021A: CALL 0x268 (score)   */
    0xA2, 0x86, /* 021C: LD   I, 0x286 (box)  */
    0xD4, 0x54, /* 021E: DRW  V4, V5, 4       */
    /* Main loop (0220) */
    0x6A, 0x02, /* 0220: LD   VA, 0x02        */
    0xFA, 0x15, /* 0222: LD   DT, VA          */
    0xFA, 0x07, /* 0224: LD   VA, DT          */
    0x3A, 0x00, /* 0226: SE   VA, 0x00        */
    0x12, 0x24, /* 0228: JP   0x224           */
    0xA2, 0x86, /* 022A: LD   I, 0x286 (box)  */
    0xD4, 0x54, /* 022C: DRW  V4, V5, 4 (clr) */
    0x84, 0x64, /* 022E: ADD  V4, V6          */
    0x85, 0x74, /* 0230: ADD  V5, V7          */
    0x69, 0x00, /* 0232: LD   V9, 0x00 (hit)  */
    0x44, 0x00, /* 0234: SNE  V4, 0x00        */
    0x66, 0x01, /* 0236: LD   V6, 0x01        */
    0x44, 0x00, /* 0238: SNE  V4, 0x00        */
    0x69, 0x01, /* 023A: LD   V9, 0x01        */
    0x44, 0x3C, /* 023C: SNE  V4, 0x3C (60)   */
    0x66, 0xFF, /* 023E: LD   V6, 0xFF        */
    0x44, 0x3C, /* 0240: SNE  V4, 0x3C        */
    0x69, 0x01, /* 0242: LD   V9, 0x01        */
    0x45, 0x08, /* 0244: SNE  V5, 0x08 (top)  */
    0x67, 0x01, /* 0246: LD   V7, 0x01        */
    0x45, 0x08, /* 0248: SNE  V5, 0x08        */
    0x69, 0x01, /* 024A: LD   V9, 0x01        */
    0x45, 0x1C, /* 024C: SNE  V5, 0x1C (28)   */
    0x67, 0xFF, /* 024E: LD   V7, 0xFF        */
    0x45, 0x1C, /* 0250: SNE  V5, 0x1C        */
    0x69, 0x01, /* 0252: LD   V9, 0x01        */
    0xA2, 0x86, /* 0254: LD   I, 0x286 (box)  */
    0xD4, 0x54, /* 0256: DRW  V4, V5, 4       */
    0x39, 0x01, /* 0258: SE   V9, 0x01        */
    0x12, 0x20, /* 025A: JP   0x220           */
    0x22, 0x68, /* 025C: CALL 0x268 (erase)   */
    0x78, 0x01, /* 025E: ADD  V8, 0x01        */
    0x22, 0x68, /* 0260: CALL 0x268 (draw)    */
    0x6A, 0x03, /* 0262: LD   VA, 0x03        */
    0xFA, 0x18, /* 0264: LD   ST, VA (beep)   */
    0x12, 0x20, /* 0266: JP   0x220           */
    /* Sub draw_score (0268) */
    0xA2, 0x8A, /* 0268: LD   I, 0x28A (bcd)  */
    0xF8, 0x33, /* 026A: LD   B, V8           */
    0xF2, 0x65, /* 026C: LD   V2, [I]         */
    0x63, 0x00, /* 026E: LD   V3, 0x00 (y=0)  */
    0x6A, 0x18, /* 0270: LD   VA, 0x18 (x=24) */
    0xF0, 0x29, /* 0272: LD   F, V0           */
    0xDA, 0x35, /* 0274: DRW  VA, V3, 5       */
    0x6A, 0x1E, /* 0276: LD   VA, 0x1E (x=30) */
    0xF1, 0x29, /* 0278: LD   F, V1           */
    0xDA, 0x35, /* 027A: DRW  VA, V3, 5       */
    0x6A, 0x24, /* 027C: LD   VA, 0x24 (x=36) */
    0xF2, 0x29, /* 027E: LD   F, V2           */
    0xDA, 0x35, /* 0280: DRW  VA, V3, 5       */
    0x00, 0xEE, /* 0282: RET                  */
    /* Data */
    0xFF, 0x00,             /* 0284: line_sprite (0xFF) */
    0xF0, 0x90, 0x90, 0xF0, /* 0286: box_sprite (4x4)   */
    0x00, 0x00, 0x00, 0x00  /* 028A: bcd_buf            */
};

/* ROM 3: PaddlePong (270 bytes)
 * Playable solo wall-pong! Left paddle controlled by CHIP-8 key 0x1 (Up)
 * and key 0x4 (Down) — mapped to keyboard W/S or clickable keypad 1/4.
 * Tracks live BCD rally score, bounces off paddle & walls, resets on miss. */
static const unsigned char rom_paddlepong[] = {
    0x00, 0xE0, /* 0200: CLS                  */
    /* Top divider bar y=6 */
    0xA2, 0xF8, /* 0202: LD   I, 0x2F8        */
    0x60, 0x00, /* 0204: LD   V0, 0x00        */
    0x61, 0x06, /* 0206: LD   V1, 0x06        */
    0xD0, 0x11, /* 0208: DRW  V0, V1, 1       */
    0x70, 0x08, /* 020A: ADD  V0, 0x08        */
    0x30, 0x40, /* 020C: SE   V0, 0x40        */
    0x12, 0x08, /* 020E: JP   0x208           */
    /* Right bounce wall x=63, y=7..31 */
    0xA2, 0xFA, /* 0210: LD   I, 0x2FA        */
    0x60, 0x3F, /* 0212: LD   V0, 0x3F (63)   */
    0x61, 0x07, /* 0214: LD   V1, 0x07        */
    0xD0, 0x18, /* 0216: DRW  V0, V1, 8       */
    0x61, 0x0F, /* 0218: LD   V1, 0x0F        */
    0xD0, 0x18, /* 021A: DRW  V0, V1, 8       */
    0x61, 0x17, /* 021C: LD   V1, 0x17        */
    0xD0, 0x18, /* 021E: DRW  V0, V1, 8       */
    0x61, 0x1F, /* 0220: LD   V1, 0x1F        */
    0xD0, 0x11, /* 0222: DRW  V0, V1, 1       */
    /* Init paddle & ball */
    0x6B, 0x02, /* 0224: LD   VB, 0x02 (px=2) */
    0x64, 0x0F, /* 0226: LD   V4, 0x0F (py=15)*/
    0x65, 0x1E, /* 0228: LD   V5, 0x1E (bx=30)*/
    0x66, 0x10, /* 022A: LD   V6, 0x10 (by=16)*/
    0x67, 0x01, /* 022C: LD   V7, 0x01 (dx=1) */
    0x68, 0x01, /* 022E: LD   V8, 0x01 (dy=1) */
    0x69, 0x00, /* 0230: LD   V9, 0x00 (scr=0)*/
    0x22, 0xDC, /* 0232: CALL 0x2DC (score)   */
    0xA3, 0x02, /* 0234: LD   I, 0x302 (pad)  */
    0xDB, 0x46, /* 0236: DRW  VB, V4, 6       */
    0xA3, 0x08, /* 0238: LD   I, 0x308 (ball) */
    0xD5, 0x62, /* 023A: DRW  V5, V6, 2       */
    /* Main frame loop (023C) */
    0x6A, 0x02, /* 023C: LD   VA, 0x02        */
    0xFA, 0x15, /* 023E: LD   DT, VA          */
    0xFA, 0x07, /* 0240: LD   VA, DT          */
    0x3A, 0x00, /* 0242: SE   VA, 0x00        */
    0x12, 0x40, /* 0244: JP   0x240           */
    /* Poll key 1 (Up) and key 4 (Down) */
    0x6A, 0x01, /* 0246: LD   VA, 0x01        */
    0xEA, 0xA1, /* 0248: SKNP VA              */
    0x22, 0xBC, /* 024A: CALL 0x2BC (up)      */
    0x6A, 0x04, /* 024C: LD   VA, 0x04        */
    0xEA, 0xA1, /* 024E: SKNP VA              */
    0x22, 0xCC, /* 0250: CALL 0x2CC (down)    */
    /* Erase & advance ball */
    0xA3, 0x08, /* 0252: LD   I, 0x308 (ball) */
    0xD5, 0x62, /* 0254: DRW  V5, V6, 2 (clr) */
    0x85, 0x74, /* 0256: ADD  V5, V7          */
    0x86, 0x84, /* 0258: ADD  V6, V8          */
    /* Top (y=7) & bottom (y=30) bounces */
    0x46, 0x07, /* 025A: SNE  V6, 0x07        */
    0x68, 0x01, /* 025C: LD   V8, 0x01        */
    0x46, 0x1E, /* 025E: SNE  V6, 0x1E        */
    0x68, 0xFF, /* 0260: LD   V8, 0xFF        */
    /* Right wall (x=61) bounce */
    0x45, 0x3D, /* 0262: SNE  V5, 0x3D        */
    0x67, 0xFF, /* 0264: LD   V7, 0xFF        */
    0x45, 0x3D, /* 0266: SNE  V5, 0x3D        */
    0x6A, 0x02, /* 0268: LD   VA, 0x02        */
    0x45, 0x3D, /* 026A: SNE  V5, 0x3D        */
    0xFA, 0x18, /* 026C: LD   ST, VA          */
    /* Paddle collision check at x=4 while moving left */
    0x35, 0x04, /* 026E: SE   V5, 0x04        */
    0x12, 0x98, /* 0270: JP   0x298 (miss?)   */
    0x37, 0xFF, /* 0272: SE   V7, 0xFF        */
    0x12, 0x98, /* 0274: JP   0x298           */
    0x80, 0x60, /* 0276: LD   V0, V6          */
    0x70, 0x01, /* 0278: ADD  V0, 0x01        */
    0x80, 0x45, /* 027A: SUB  V0, V4 (by+1>=py)*/
    0x3F, 0x01, /* 027C: SE   VF, 0x01        */
    0x12, 0x98, /* 027E: JP   0x298           */
    0x80, 0x40, /* 0280: LD   V0, V4          */
    0x70, 0x05, /* 0282: ADD  V0, 0x05        */
    0x80, 0x65, /* 0284: SUB  V0, V6 (py+5>=by)*/
    0x3F, 0x01, /* 0286: SE   VF, 0x01        */
    0x12, 0x98, /* 0288: JP   0x298           */
    /* Paddle hit! */
    0x67, 0x01, /* 028A: LD   V7, 0x01 (dx=1) */
    0x22, 0xDC, /* 028C: CALL 0x2DC (erase)   */
    0x79, 0x01, /* 028E: ADD  V9, 0x01 (scr++)*/
    0x22, 0xDC, /* 0290: CALL 0x2DC (draw)    */
    0x6A, 0x04, /* 0292: LD   VA, 0x04        */
    0xFA, 0x18, /* 0294: LD   ST, VA (beep)   */
    0x12, 0xB6, /* 0296: JP   0x2B6 (drawball)*/
    /* Check miss at x=0 (0298) */
    0x35, 0x00, /* 0298: SE   V5, 0x00        */
    0x12, 0xB6, /* 029A: JP   0x2B6           */
    0x6A, 0x0C, /* 029C: LD   VA, 0x0C        */
    0xFA, 0x18, /* 029E: LD   ST, VA (buzz)   */
    0x22, 0xDC, /* 02A0: CALL 0x2DC (erase)   */
    0x69, 0x00, /* 02A2: LD   V9, 0x00        */
    0x22, 0xDC, /* 02A4: CALL 0x2DC (draw 0)  */
    0x65, 0x1E, /* 02A6: LD   V5, 0x1E (bx=30)*/
    0x66, 0x10, /* 02A8: LD   V6, 0x10 (by=16)*/
    0x67, 0x01, /* 02AA: LD   V7, 0x01        */
    0x6A, 0x12, /* 02AC: LD   VA, 0x12 (18)   */
    0xFA, 0x15, /* 02AE: LD   DT, VA          */
    0xFA, 0x07, /* 02B0: LD   VA, DT          */
    0x3A, 0x00, /* 02B2: SE   VA, 0x00        */
    0x12, 0xB0, /* 02B4: JP   0x2B0           */
    /* Draw ball & continue (02B6) */
    0xA3, 0x08, /* 02B6: LD   I, 0x308 (ball) */
    0xD5, 0x62, /* 02B8: DRW  V5, V6, 2       */
    0x12, 0x3C, /* 02BA: JP   0x23C           */
    /* Sub move_up (02BC) */
    0x34, 0x07, /* 02BC: SE   V4, 0x07        */
    0x12, 0xC2, /* 02BE: JP   0x2C2           */
    0x00, 0xEE, /* 02C0: RET                  */
    0xA3, 0x02, /* 02C2: LD   I, 0x302 (pad)  */
    0xDB, 0x46, /* 02C4: DRW  VB, V4, 6 (clr) */
    0x74, 0xFF, /* 02C6: ADD  V4, 0xFF (y--)  */
    0xDB, 0x46, /* 02C8: DRW  VB, V4, 6       */
    0x00, 0xEE, /* 02CA: RET                  */
    /* Sub move_down (02CC) */
    0x34, 0x19, /* 02CC: SE   V4, 0x19 (25)   */
    0x12, 0xD2, /* 02CE: JP   0x2D2           */
    0x00, 0xEE, /* 02D0: RET                  */
    0xA3, 0x02, /* 02D2: LD   I, 0x302 (pad)  */
    0xDB, 0x46, /* 02D4: DRW  VB, V4, 6 (clr) */
    0x74, 0x01, /* 02D6: ADD  V4, 0x01 (y++)  */
    0xDB, 0x46, /* 02D8: DRW  VB, V4, 6       */
    0x00, 0xEE, /* 02DA: RET                  */
    /* Sub draw_score (02DC) */
    0xA3, 0x0A, /* 02DC: LD   I, 0x30A (bcd)  */
    0xF9, 0x33, /* 02DE: LD   B, V9           */
    0xF2, 0x65, /* 02E0: LD   V2, [I]         */
    0x63, 0x00, /* 02E2: LD   V3, 0x00        */
    0x6A, 0x18, /* 02E4: LD   VA, 0x18 (24)   */
    0xF0, 0x29, /* 02E6: LD   F, V0           */
    0xDA, 0x35, /* 02E8: DRW  VA, V3, 5       */
    0x6A, 0x1E, /* 02EA: LD   VA, 0x1E (30)   */
    0xF1, 0x29, /* 02EC: LD   F, V1           */
    0xDA, 0x35, /* 02EE: DRW  VA, V3, 5       */
    0x6A, 0x24, /* 02F0: LD   VA, 0x24 (36)   */
    0xF2, 0x29, /* 02F2: LD   F, V2           */
    0xDA, 0x35, /* 02F4: DRW  VA, V3, 5       */
    0x00, 0xEE, /* 02F6: RET                  */
    /* Data */
    0xFF, 0x00,                                     /* 02F8: line_h     */
    0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, 0x80, /* 02FA: wall_v     */
    0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0,             /* 0302: paddle_spr */
    0xC0, 0xC0,                                     /* 0308: ball_spr   */
    0x00, 0x00, 0x00, 0x00                          /* 030A: bcd_buf    */
};

/* ROM 4: CounterClock (212 bytes)
 * Uses built-in fontset (FX29) and BCD (FX33) to display a live animated
 * decimal = hexadecimal byte counter on top and a 1 Hz MM:SS digital clock
 * with blinking colon on the bottom! */
static const unsigned char rom_counterclock[] = {
    0x00, 0xE0, /* 0200: CLS                  */
    /* Dotted horizontal rule at y=13 across x=8..55 */
    0xA2, 0xC4, /* 0202: LD   I, 0x2C4 (rule) */
    0x60, 0x08, /* 0204: LD   V0, 0x08        */
    0x61, 0x0D, /* 0206: LD   V1, 0x0D        */
    0xD0, 0x11, /* 0208: DRW  V0, V1, 1       */
    0x70, 0x08, /* 020A: ADD  V0, 0x08        */
    0x30, 0x38, /* 020C: SE   V0, 0x38        */
    0x12, 0x08, /* 020E: JP   0x208           */
    /* Draw '=' between DEC and HEX at (32, 6) */
    0xA2, 0xC6, /* 0210: LD   I, 0x2C6 (=)    */
    0x60, 0x20, /* 0212: LD   V0, 0x20        */
    0x61, 0x06, /* 0214: LD   V1, 0x06        */
    0xD0, 0x13, /* 0216: DRW  V0, V1, 3       */
    /* Init counters */
    0x64, 0x00, /* 0218: LD   V4, 0x00 (byte) */
    0x65, 0x00, /* 021A: LD   V5, 0x00 (min)  */
    0x66, 0x00, /* 021C: LD   V6, 0x00 (sec)  */
    0x67, 0x00, /* 021E: LD   V7, 0x00 (sub)  */
    0x22, 0x64, /* 0220: CALL 0x264 (top)     */
    0x22, 0x9C, /* 0222: CALL 0x29C (clock)   */
    0x22, 0x5A, /* 0224: CALL 0x25A (colon)   */
    /* Main loop (0226): 12 DT ticks = 0.20s @ 60 Hz */
    0x6A, 0x0C, /* 0226: LD   VA, 0x0C        */
    0xFA, 0x15, /* 0228: LD   DT, VA          */
    0xFA, 0x07, /* 022A: LD   VA, DT          */
    0x3A, 0x00, /* 022C: SE   VA, 0x00        */
    0x12, 0x2A, /* 022E: JP   0x22A           */
    /* Update DEC = HEX byte counter */
    0x22, 0x64, /* 0230: CALL 0x264 (erase)   */
    0x74, 0x01, /* 0232: ADD  V4, 0x01        */
    0x22, 0x64, /* 0234: CALL 0x264 (draw)    */
    /* Sub-tick & colon blink */
    0x77, 0x01, /* 0236: ADD  V7, 0x01        */
    0x47, 0x03, /* 0238: SNE  V7, 0x03        */
    0x22, 0x5A, /* 023A: CALL 0x25A (blink)   */
    0x37, 0x05, /* 023C: SE   V7, 0x05        */
    0x12, 0x26, /* 023E: JP   0x226           */
    0x67, 0x00, /* 0240: LD   V7, 0x00        */
    0x22, 0x5A, /* 0242: CALL 0x25A (colon on)*/
    /* Advance MM:SS */
    0x22, 0x9C, /* 0244: CALL 0x29C (erase)   */
    0x76, 0x01, /* 0246: ADD  V6, 0x01 (sec++)*/
    0x36, 0x3C, /* 0248: SE   V6, 0x3C (60?)  */
    0x12, 0x56, /* 024A: JP   0x256           */
    0x66, 0x00, /* 024C: LD   V6, 0x00        */
    0x75, 0x01, /* 024E: ADD  V5, 0x01 (min++)*/
    0x35, 0x64, /* 0250: SE   V5, 0x64 (100?) */
    0x12, 0x56, /* 0252: JP   0x256           */
    0x65, 0x00, /* 0254: LD   V5, 0x00        */
    0x22, 0x9C, /* 0256: CALL 0x29C (draw)    */
    0x12, 0x26, /* 0258: JP   0x226           */
    /* Sub toggle_colon (025A) */
    0xA2, 0xCA, /* 025A: LD   I, 0x2CA (:)    */
    0x68, 0x1F, /* 025C: LD   V8, 0x1F (x=31) */
    0x69, 0x12, /* 025E: LD   V9, 0x12 (y=18) */
    0xD8, 0x95, /* 0260: DRW  V8, V9, 5       */
    0x00, 0xEE, /* 0262: RET                  */
    /* Sub draw_top (0264): DEC(V4) at x=12,18,24 & HEX(V4) at x=40,46 */
    0xA2, 0xD0, /* 0264: LD   I, 0x2D0 (bcd)  */
    0xF4, 0x33, /* 0266: LD   B, V4           */
    0xF2, 0x65, /* 0268: LD   V2, [I]         */
    0x69, 0x05, /* 026A: LD   V9, 0x05 (y=5)  */
    0x68, 0x0C, /* 026C: LD   V8, 0x0C (x=12) */
    0xF0, 0x29, /* 026E: LD   F, V0           */
    0xD8, 0x95, /* 0270: DRW  V8, V9, 5       */
    0x68, 0x12, /* 0272: LD   V8, 0x12 (x=18) */
    0xF1, 0x29, /* 0274: LD   F, V1           */
    0xD8, 0x95, /* 0276: DRW  V8, V9, 5       */
    0x68, 0x18, /* 0278: LD   V8, 0x18 (x=24) */
    0xF2, 0x29, /* 027A: LD   F, V2           */
    0xD8, 0x95, /* 027C: DRW  V8, V9, 5       */
    0x80, 0x40, /* 027E: LD   V0, V4          */
    0x80, 0x06, /* 0280: SHR  V0              */
    0x80, 0x06, /* 0282: SHR  V0              */
    0x80, 0x06, /* 0284: SHR  V0              */
    0x80, 0x06, /* 0286: SHR  V0 (hi nibble)  */
    0x68, 0x28, /* 0288: LD   V8, 0x28 (x=40) */
    0xF0, 0x29, /* 028A: LD   F, V0           */
    0xD8, 0x95, /* 028C: DRW  V8, V9, 5       */
    0x80, 0x40, /* 028E: LD   V0, V4          */
    0x61, 0x0F, /* 0290: LD   V1, 0x0F        */
    0x80, 0x12, /* 0292: AND  V0, V1 (lo nib) */
    0x68, 0x2E, /* 0294: LD   V8, 0x2E (x=46) */
    0xF0, 0x29, /* 0296: LD   F, V0           */
    0xD8, 0x95, /* 0298: DRW  V8, V9, 5       */
    0x00, 0xEE, /* 029A: RET                  */
    /* Sub draw_clock (029C): MM(V5) at x=18,24 & SS(V6) at x=35,41 */
    0xA2, 0xD0, /* 029C: LD   I, 0x2D0 (bcd)  */
    0xF5, 0x33, /* 029E: LD   B, V5           */
    0xF2, 0x65, /* 02A0: LD   V2, [I]         */
    0x69, 0x12, /* 02A2: LD   V9, 0x12 (y=18) */
    0x68, 0x12, /* 02A4: LD   V8, 0x12 (x=18) */
    0xF1, 0x29, /* 02A6: LD   F, V1           */
    0xD8, 0x95, /* 02A8: DRW  V8, V9, 5       */
    0x68, 0x18, /* 02AA: LD   V8, 0x18 (x=24) */
    0xF2, 0x29, /* 02AC: LD   F, V2           */
    0xD8, 0x95, /* 02AE: DRW  V8, V9, 5       */
    0xA2, 0xD0, /* 02B0: LD   I, 0x2D0 (bcd)  */
    0xF6, 0x33, /* 02B2: LD   B, V6           */
    0xF2, 0x65, /* 02B4: LD   V2, [I]         */
    0x68, 0x23, /* 02B6: LD   V8, 0x23 (x=35) */
    0xF1, 0x29, /* 02B8: LD   F, V1           */
    0xD8, 0x95, /* 02BA: DRW  V8, V9, 5       */
    0x68, 0x29, /* 02BC: LD   V8, 0x29 (x=41) */
    0xF2, 0x29, /* 02BE: LD   F, V2           */
    0xD8, 0x95, /* 02C0: DRW  V8, V9, 5       */
    0x00, 0xEE, /* 02C2: RET                  */
    /* Data */
    0xAA, 0x00,                         /* 02C4: rule_spr  */
    0xE0, 0x00, 0xE0, 0x00,             /* 02C6: eq_spr    */
    0x00, 0x80, 0x00, 0x80, 0x00, 0x00, /* 02CA: colon_spr */
    0x00, 0x00, 0x00, 0x00              /* 02D0: bcd_buf   */
};

/* Self-Test CHIP-8 Bytecode ROM (120 bytes)
 * Exercises ALU (ADD+carry, SUB, OR, AND, XOR, SHR, SHL), CALL/RET, skips
 * (SE/SNE/5XY0/9XY0), BCD (FX33), FX65, fontset (FX29), sprite DRW + XOR
 * collision detection (VF=1), FX1E, DT/ST load, and halts at 0x266. */
static const unsigned char rom_selftest[] = {
    0x00, 0xE0, /* 0200: CLS                  */
    0x63, 0xD0, /* 0202: LD   V3, 0xD0 (208)  */
    0x64, 0x50, /* 0204: LD   V4, 0x50 (80)   */
    0x83, 0x44, /* 0206: ADD  V3, V4 => 20,c=1*/
    0x89, 0xF0, /* 0208: LD   V9, VF (V9=1)   */
    0x65, 0x55, /* 020A: LD   V5, 0x55        */
    0x66, 0x33, /* 020C: LD   V6, 0x33        */
    0x87, 0x50, /* 020E: LD   V7, V5          */
    0x87, 0x61, /* 0210: OR   V7, V6 => 0x77  */
    0x88, 0x50, /* 0212: LD   V8, V5          */
    0x88, 0x62, /* 0214: AND  V8, V6 => 0x11  */
    0x8A, 0x50, /* 0216: LD   VA, V5          */
    0x8A, 0x63, /* 0218: XOR  VA, V6 => 0x66  */
    0x85, 0x65, /* 021A: SUB  V5, V6 => 0x22  */
    0x87, 0x76, /* 021C: SHR  V7     => 0x3B  */
    0x88, 0x8E, /* 021E: SHL  V8     => 0x22  */
    0x6B, 0x00, /* 0220: LD   VB, 0x00        */
    0x22, 0x68, /* 0222: CALL 0x268 (VB+=0x2A)*/
    0x3B, 0x2A, /* 0224: SE   VB, 0x2A        */
    0x6B, 0xFF, /* 0226: LD   VB, 0xFF (trap) */
    0x4B, 0x00, /* 0228: SNE  VB, 0x00        */
    0x6B, 0xEE, /* 022A: LD   VB, 0xEE (trap) */
    0x55, 0x80, /* 022C: SE   V5, V8          */
    0x6B, 0xDD, /* 022E: LD   VB, 0xDD (trap) */
    0x93, 0x40, /* 0230: SNE  V3, V4          */
    0x6B, 0xCC, /* 0232: LD   VB, 0xCC (trap) */
    0x6C, 0xEF, /* 0234: LD   VC, 0xEF (239)  */
    0xA2, 0x70, /* 0236: LD   I, 0x270 (bcd)  */
    0xFC, 0x33, /* 0238: LD   B, VC => 2,3,9  */
    0xF2, 0x65, /* 023A: LD   V2, [I]         */
    0x6D, 0x14, /* 023C: LD   VD, 0x14 (20)   */
    0x6E, 0x0C, /* 023E: LD   VE, 0x0C (12)   */
    0xF0, 0x29, /* 0240: LD   F, V0 ('2')     */
    0xDD, 0xE5, /* 0242: DRW  VD, VE, 5       */
    0x6D, 0x1C, /* 0244: LD   VD, 0x1C (28)   */
    0xF1, 0x29, /* 0246: LD   F, V1 ('3')     */
    0xDD, 0xE5, /* 0248: DRW  VD, VE, 5       */
    0x6D, 0x24, /* 024A: LD   VD, 0x24 (36)   */
    0xF2, 0x29, /* 024C: LD   F, V2 ('9')     */
    0xDD, 0xE5, /* 024E: DRW  VD, VE, 5       */
    0xA2, 0x74, /* 0250: LD   I, 0x274 (box)  */
    0x6D, 0x06, /* 0252: LD   VD, 0x06        */
    0x6E, 0x0A, /* 0254: LD   VE, 0x0A        */
    0xDD, 0xE4, /* 0256: DRW  VD, VE, 4       */
    0x6D, 0x08, /* 0258: LD   VD, 0x08 (ovlp) */
    0xDD, 0xE4, /* 025A: DRW  VD, VE, 4 =>VF=1*/
    0xF0, 0x1E, /* 025C: ADD  I, V0 => 0x276  */
    0x6D, 0x0A, /* 025E: LD   VD, 0x0A        */
    0xFD, 0x15, /* 0260: LD   DT, VD (10)     */
    0x6E, 0x03, /* 0262: LD   VE, 0x03        */
    0xFE, 0x18, /* 0264: LD   ST, VE (3)      */
    0x12, 0x66, /* 0266: JP   0x266 (halt)    */
    /* Sub (0268) */
    0x7B, 0x2A, /* 0268: ADD  VB, 0x2A        */
    0x00, 0xEE, /* 026A: RET                  */
    0x00, 0x00, /* 026C: pad                  */
    0x00, 0x00, /* 026E: pad                  */
    /* Data */
    0x00, 0x00, 0x00, 0x00, /* 0270: bcd_buf  */
    0xF0, 0x90, 0x90, 0xF0  /* 0274: test_spr */
};

typedef struct {
    const char *tab_label;
    const char *full_name;
    const char *hint;
    const unsigned char *data;
    int size;
} RomEntry;

static const RomEntry g_builtin_roms[C8_NUM_BUILTIN] = {
    {
        "1:MAZE", "MazeGen",
        "MazeGen: Classic 2-sprite random diagonal maze  |  Space:Run N:Step R:Reset S:BMP",
        rom_mazegen, (int)sizeof(rom_mazegen)
    },
    {
        "2:BOUNCE", "BounceBox",
        "BounceBox: XOR sprite physics + BCD score  |  Space:Run N:Step R:Reset S:BMP",
        rom_bouncebox, (int)sizeof(rom_bouncebox)
    },
    {
        "3:PONG", "PaddlePong",
        "PaddlePong: W/S or Keypad 1/4 moves paddle  |  Shift+S:BMP  Space:Run  Q:Quit",
        rom_paddlepong, (int)sizeof(rom_paddlepong)
    },
    {
        "4:CLOCK", "CounterClock",
        "CounterClock: Live FX33 BCD + FX29 Hex counter & MM:SS clock  |  S:BMP  P:CRT",
        rom_counterclock, (int)sizeof(rom_counterclock)
    }
};

/* =========================================================================
 * CRT Display Palettes (Phosphor Green, Amber CRT, Cyber Cyan)
 * ========================================================================= */

typedef struct {
    const char *name;
    unsigned bg;
    unsigned fg;
    unsigned scan_bg;
    unsigned scan_fg;
    unsigned edge_fg;
    unsigned accent;
} CrtPalette;

static const CrtPalette g_palettes[3] = {
    { "GREEN", 0x041208u, 0x39ff6au, 0x020904u, 0x1fc44bu, 0x26d855u, 0x22c55eu },
    { "AMBER", 0x160c02u, 0xffb326u, 0x0c0601u, 0xc88416u, 0xdc961cu, 0xf59e0bu },
    { "CYAN",  0x04101au, 0x38e8ffu, 0x02080eu, 0x1eaec8u, 0x28c8e2u, 0x38bdf8u }
};

/* Standard COSMAC VIP 4x4 physical keypad layout */
static const unsigned char g_keypad_map[16] = {
    0x1, 0x2, 0x3, 0xC,
    0x4, 0x5, 0x6, 0xD,
    0x7, 0x8, 0x9, 0xE,
    0xA, 0x0, 0xB, 0xF
};

/* =========================================================================
 * CHIP-8 VM State & Studio State
 * ========================================================================= */

typedef struct {
    unsigned char mem[C8_MEM_SIZE];
    unsigned char gfx[C8_W * C8_H];
    unsigned char V[16];
    unsigned char v_flash[16];
    unsigned char v_step_chg[16];
    unsigned short stack[C8_STACK_MAX];
    unsigned short I;
    unsigned short PC;
    unsigned short last_op;
    unsigned char SP;
    unsigned char DT;
    unsigned char ST;
    unsigned char i_flash;
    unsigned char sp_flash;
    unsigned char keys[16];
    int key_hold_ms[16];
    unsigned char waiting_key;
    unsigned char wait_reg;
    unsigned int rng;
    unsigned long ops_executed;
} Chip8;

static Chip8 g_c8;

static unsigned char g_ext_rom[C8_MAX_ROM];
static int g_ext_rom_len = 0;
static char g_ext_rom_name[24];

static int g_cur_rom = 0;       /* 0..3 built-in, 4 external .ch8 */
static int g_running = 1;
static int g_speed = 10;        /* 1..20 ops/frame */
static int g_palette = 0;       /* 0=Green, 1=Amber, 2=Cyan */
static int g_scanlines = 1;
static int g_pad_mode = 0;      /* 0=CTRL hotkeys, 1=direct hex keypad */
static int g_step_timer_div = 0;
static unsigned g_timer_accum_us = 0;

static char g_status_msg[96];
static char g_top_badge[24];
static unsigned g_badge_until_ms = 0;

/* =========================================================================
 * Freestanding String & Hex Formatting Helpers
 * ========================================================================= */

static char c8_hex_digit(unsigned v) {
    v &= 0xFu;
    return (char)(v < 10u ? ('0' + v) : ('A' + (v - 10u)));
}

static void c8_append(char *dst, int cap, const char *src) {
    int n = ag_slen(dst);
    int i = 0;
    while (src && src[i] && n < cap - 1) {
        dst[n++] = src[i++];
    }
    if (cap > 0) dst[n] = 0;
}

static void c8_append_char(char *dst, int cap, char c) {
    int n = ag_slen(dst);
    if (n < cap - 1) {
        dst[n] = c;
        dst[n + 1] = 0;
    }
}

static void c8_append_int(char *dst, int cap, long v) {
    char tmp[24];
    ag_int_str(tmp, v);
    c8_append(dst, cap, tmp);
}

static void c8_append_hex(char *dst, int cap, unsigned v, int width) {
    char tmp[12];
    if (width > 8) width = 8;
    for (int i = width - 1; i >= 0; --i) {
        tmp[i] = c8_hex_digit(v);
        v >>= 4;
    }
    tmp[width] = 0;
    c8_append(dst, cap, tmp);
}

static void c8_set_badge(const char *msg, unsigned now_ms, unsigned dur_ms) {
    ag_scpy(g_top_badge, msg, (int)sizeof(g_top_badge));
    g_badge_until_ms = now_ms + dur_ms;
}

/* =========================================================================
 * CHIP-8 Full 35-Opcode CPU Core & Disassembler
 * ========================================================================= */

static unsigned char c8_rand_byte(Chip8 *c) {
    unsigned int x = c->rng;
    if (x == 0u) x = 0x2468ACE1u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    c->rng = x;
    return (unsigned char)(x & 0xFFu);
}

static void c8_reset(Chip8 *c, const unsigned char *rom, int rom_len, unsigned int seed) {
    vu_memset(c, 0, sizeof(*c));
    vu_memcpy(c->mem + C8_FONT_BASE, c8_fontset, sizeof(c8_fontset));
    if (rom && rom_len > 0) {
        int n = rom_len > C8_MAX_ROM ? C8_MAX_ROM : rom_len;
        vu_memcpy(c->mem + C8_ROM_START, rom, (unsigned long)n);
    }
    c->PC = C8_ROM_START;
    c->rng = seed ? seed : 0x13579BDFu;
}

static unsigned short c8_fetch_at(const Chip8 *c, unsigned short addr) {
    unsigned a0 = (unsigned)addr & 0xFFFu;
    unsigned a1 = (a0 + 1u) & 0xFFFu;
    return (unsigned short)(((unsigned)c->mem[a0] << 8) | (unsigned)c->mem[a1]);
}

static void c8_press_key(Chip8 *c, int key_idx, int hold_ms) {
    if (key_idx < 0 || key_idx > 15) return;
    c->keys[key_idx] = 1;
    if (c->key_hold_ms[key_idx] < hold_ms) {
        c->key_hold_ms[key_idx] = hold_ms;
    }
}

static void c8_decay_keys(Chip8 *c, int dt_ms) {
    for (int i = 0; i < 16; ++i) {
        if (c->key_hold_ms[i] > 0) {
            c->key_hold_ms[i] -= dt_ms;
            if (c->key_hold_ms[i] <= 0) {
                c->key_hold_ms[i] = 0;
                c->keys[i] = 0;
            }
        }
    }
}

static void c8_tick_timers(Chip8 *c) {
    if (c->DT > 0) c->DT--;
    if (c->ST > 0) c->ST--;
}

static void c8_step(Chip8 *c, int single_step_mode) {
    unsigned char old_v[16];
    for (int i = 0; i < 16; ++i) old_v[i] = c->V[i];
    unsigned short old_i = c->I;
    unsigned char old_sp = c->SP;

    if (single_step_mode) {
        vu_memset(c->v_step_chg, 0, sizeof(c->v_step_chg));
    }

    unsigned short op = c8_fetch_at(c, c->PC);
    c->last_op = op;
    c->PC = (unsigned short)((c->PC + 2u) & 0xFFFu);
    c->waiting_key = 0;

    unsigned short nnn = (unsigned short)(op & 0x0FFFu);
    unsigned char nn = (unsigned char)(op & 0x00FFu);
    unsigned char n = (unsigned char)(op & 0x000Fu);
    unsigned char x = (unsigned char)((op >> 8) & 0x0Fu);
    unsigned char y = (unsigned char)((op >> 4) & 0x0Fu);

    switch (op & 0xF000u) {
    case 0x0000u:
        if (op == 0x00E0u) {
            /* 00E0: CLS */
            vu_memset(c->gfx, 0, sizeof(c->gfx));
        } else if (op == 0x00EEu) {
            /* 00EE: RET */
            if (c->SP > 0) {
                c->SP--;
                c->PC = c->stack[c->SP];
            }
        }
        /* 0NNN: SYS addr (ignored on modern CHIP-8 interpreters) */
        break;

    case 0x1000u:
        /* 1NNN: JP addr */
        c->PC = nnn;
        break;

    case 0x2000u:
        /* 2NNN: CALL addr */
        if (c->SP < C8_STACK_MAX) {
            c->stack[c->SP++] = c->PC;
            c->PC = nnn;
        }
        break;

    case 0x3000u:
        /* 3XNN: SE Vx, byte */
        if (c->V[x] == nn) c->PC = (unsigned short)((c->PC + 2u) & 0xFFFu);
        break;

    case 0x4000u:
        /* 4XNN: SNE Vx, byte */
        if (c->V[x] != nn) c->PC = (unsigned short)((c->PC + 2u) & 0xFFFu);
        break;

    case 0x5000u:
        /* 5XY0: SE Vx, Vy */
        if (n == 0u && c->V[x] == c->V[y]) {
            c->PC = (unsigned short)((c->PC + 2u) & 0xFFFu);
        }
        break;

    case 0x6000u:
        /* 6XNN: LD Vx, byte */
        c->V[x] = nn;
        break;

    case 0x7000u:
        /* 7XNN: ADD Vx, byte */
        c->V[x] = (unsigned char)(c->V[x] + nn);
        break;

    case 0x8000u:
        switch (n) {
        case 0x0u: /* 8XY0: LD Vx, Vy */
            c->V[x] = c->V[y];
            break;
        case 0x1u: /* 8XY1: OR Vx, Vy */
            c->V[x] |= c->V[y];
            break;
        case 0x2u: /* 8XY2: AND Vx, Vy */
            c->V[x] &= c->V[y];
            break;
        case 0x3u: /* 8XY3: XOR Vx, Vy */
            c->V[x] ^= c->V[y];
            break;
        case 0x4u: { /* 8XY4: ADD Vx, Vy (VF = carry) */
            unsigned sum = (unsigned)c->V[x] + (unsigned)c->V[y];
            c->V[x] = (unsigned char)(sum & 0xFFu);
            c->V[0xF] = (sum > 0xFFu) ? 1u : 0u;
            break;
        }
        case 0x5u: { /* 8XY5: SUB Vx, Vy (VF = NOT borrow) */
            unsigned char nb = (c->V[x] >= c->V[y]) ? 1u : 0u;
            c->V[x] = (unsigned char)(c->V[x] - c->V[y]);
            c->V[0xF] = nb;
            break;
        }
        case 0x6u: { /* 8XY6: SHR Vx (VF = LSB) */
            unsigned char lsb = (unsigned char)(c->V[x] & 1u);
            c->V[x] >>= 1;
            c->V[0xF] = lsb;
            break;
        }
        case 0x7u: { /* 8XY7: SUBN Vx, Vy (VF = NOT borrow) */
            unsigned char nb = (c->V[y] >= c->V[x]) ? 1u : 0u;
            c->V[x] = (unsigned char)(c->V[y] - c->V[x]);
            c->V[0xF] = nb;
            break;
        }
        case 0xEu: { /* 8XYE: SHL Vx (VF = MSB) */
            unsigned char msb = (unsigned char)((c->V[x] >> 7) & 1u);
            c->V[x] <<= 1;
            c->V[0xF] = msb;
            break;
        }
        default:
            break;
        }
        break;

    case 0x9000u:
        /* 9XY0: SNE Vx, Vy */
        if (n == 0u && c->V[x] != c->V[y]) {
            c->PC = (unsigned short)((c->PC + 2u) & 0xFFFu);
        }
        break;

    case 0xA000u:
        /* ANNN: LD I, addr */
        c->I = nnn;
        break;

    case 0xB000u:
        /* BNNN: JP V0, addr */
        c->PC = (unsigned short)((nnn + (unsigned short)c->V[0]) & 0xFFFu);
        break;

    case 0xC000u:
        /* CXNN: RND Vx, byte */
        c->V[x] = (unsigned char)(c8_rand_byte(c) & nn);
        break;

    case 0xD000u: {
        /* DXYN: DRW Vx, Vy, nibble */
        int sx = (int)(c->V[x] & 63u);
        int sy = (int)(c->V[y] & 31u);
        c->V[0xF] = 0;
        for (int row = 0; row < (int)n; ++row) {
            unsigned char spr = c->mem[(c->I + (unsigned)row) & 0xFFFu];
            int py = (sy + row) & 31;
            for (int col = 0; col < 8; ++col) {
                if (spr & (unsigned char)(0x80u >> col)) {
                    int px = (sx + col) & 63;
                    int idx = py * C8_W + px;
                    if (c->gfx[idx]) c->V[0xF] = 1;
                    c->gfx[idx] ^= 1u;
                }
            }
        }
        break;
    }

    case 0xE000u:
        if (nn == 0x9Eu) {
            /* EX9E: SKP Vx */
            if (c->keys[c->V[x] & 0xFu]) {
                c->PC = (unsigned short)((c->PC + 2u) & 0xFFFu);
            }
        } else if (nn == 0xA1u) {
            /* EXA1: SKNP Vx */
            if (!c->keys[c->V[x] & 0xFu]) {
                c->PC = (unsigned short)((c->PC + 2u) & 0xFFFu);
            }
        }
        break;

    case 0xF000u:
        switch (nn) {
        case 0x07u: /* FX07: LD Vx, DT */
            c->V[x] = c->DT;
            break;
        case 0x0Au: { /* FX0A: LD Vx, K (block until key press) */
            int pressed = -1;
            for (int k = 0; k < 16; ++k) {
                if (c->keys[k]) { pressed = k; break; }
            }
            if (pressed >= 0) {
                c->V[x] = (unsigned char)pressed;
                c->keys[pressed] = 0;
                c->key_hold_ms[pressed] = 0;
            } else {
                c->PC = (unsigned short)((c->PC - 2u) & 0xFFFu);
                c->waiting_key = 1;
                c->wait_reg = x;
            }
            break;
        }
        case 0x15u: /* FX15: LD DT, Vx */
            c->DT = c->V[x];
            break;
        case 0x18u: /* FX18: LD ST, Vx */
            c->ST = c->V[x];
            break;
        case 0x1Eu: /* FX1E: ADD I, Vx */
            c->I = (unsigned short)((c->I + (unsigned short)c->V[x]) & 0xFFFu);
            break;
        case 0x29u: /* FX29: LD F, Vx */
            c->I = (unsigned short)(C8_FONT_BASE + (unsigned)(c->V[x] & 0xFu) * 5u);
            break;
        case 0x33u: { /* FX33: LD B, Vx (BCD) */
            unsigned char val = c->V[x];
            c->mem[c->I & 0xFFFu] = (unsigned char)(val / 100u);
            c->mem[(c->I + 1u) & 0xFFFu] = (unsigned char)((val / 10u) % 10u);
            c->mem[(c->I + 2u) & 0xFFFu] = (unsigned char)(val % 10u);
            break;
        }
        case 0x55u: /* FX55: LD [I], Vx */
            for (unsigned i = 0; i <= (unsigned)x; ++i) {
                c->mem[(c->I + i) & 0xFFFu] = c->V[i];
            }
            break;
        case 0x65u: /* FX65: LD Vx, [I] */
            for (unsigned i = 0; i <= (unsigned)x; ++i) {
                c->V[i] = c->mem[(c->I + i) & 0xFFFu];
            }
            break;
        default:
            break;
        }
        break;

    default:
        break;
    }

    if (!c->waiting_key) {
        c->ops_executed++;
    }

    /* Track changed registers for live debugger highlighting */
    for (int i = 0; i < 16; ++i) {
        if (c->V[i] != old_v[i]) {
            c->v_flash[i] = 16;
            if (single_step_mode) c->v_step_chg[i] = 1;
        }
    }
    if (c->I != old_i) c->i_flash = 16;
    if (c->SP != old_sp) c->sp_flash = 16;
}

static void c8_disasm(unsigned short op, char *out, int cap) {
    unsigned nnn = op & 0x0FFFu;
    unsigned nn = op & 0x00FFu;
    unsigned n = op & 0x000Fu;
    unsigned x = (op >> 8) & 0x0Fu;
    unsigned y = (op >> 4) & 0x0Fu;

    out[0] = 0;
    switch (op & 0xF000u) {
    case 0x0000u:
        if (op == 0x00E0u) { c8_append(out, cap, "CLS"); return; }
        if (op == 0x00EEu) { c8_append(out, cap, "RET"); return; }
        c8_append(out, cap, "SYS  0x");
        c8_append_hex(out, cap, nnn, 3);
        return;
    case 0x1000u:
        c8_append(out, cap, "JP   0x");
        c8_append_hex(out, cap, nnn, 3);
        return;
    case 0x2000u:
        c8_append(out, cap, "CALL 0x");
        c8_append_hex(out, cap, nnn, 3);
        return;
    case 0x3000u:
        c8_append(out, cap, "SE   V"); c8_append_char(out, cap, c8_hex_digit(x));
        c8_append(out, cap, ", 0x"); c8_append_hex(out, cap, nn, 2);
        return;
    case 0x4000u:
        c8_append(out, cap, "SNE  V"); c8_append_char(out, cap, c8_hex_digit(x));
        c8_append(out, cap, ", 0x"); c8_append_hex(out, cap, nn, 2);
        return;
    case 0x5000u:
        if (n == 0u) {
            c8_append(out, cap, "SE   V"); c8_append_char(out, cap, c8_hex_digit(x));
            c8_append(out, cap, ", V"); c8_append_char(out, cap, c8_hex_digit(y));
            return;
        }
        break;
    case 0x6000u:
        c8_append(out, cap, "LD   V"); c8_append_char(out, cap, c8_hex_digit(x));
        c8_append(out, cap, ", 0x"); c8_append_hex(out, cap, nn, 2);
        return;
    case 0x7000u:
        c8_append(out, cap, "ADD  V"); c8_append_char(out, cap, c8_hex_digit(x));
        c8_append(out, cap, ", 0x"); c8_append_hex(out, cap, nn, 2);
        return;
    case 0x8000u: {
        const char *mn = (const char *)0;
        switch (n) {
        case 0x0u: mn = "LD   V"; break;
        case 0x1u: mn = "OR   V"; break;
        case 0x2u: mn = "AND  V"; break;
        case 0x3u: mn = "XOR  V"; break;
        case 0x4u: mn = "ADD  V"; break;
        case 0x5u: mn = "SUB  V"; break;
        case 0x6u:
            c8_append(out, cap, "SHR  V"); c8_append_char(out, cap, c8_hex_digit(x));
            return;
        case 0x7u: mn = "SUBN V"; break;
        case 0xEu:
            c8_append(out, cap, "SHL  V"); c8_append_char(out, cap, c8_hex_digit(x));
            return;
        default: break;
        }
        if (mn) {
            c8_append(out, cap, mn); c8_append_char(out, cap, c8_hex_digit(x));
            c8_append(out, cap, ", V"); c8_append_char(out, cap, c8_hex_digit(y));
            return;
        }
        break;
    }
    case 0x9000u:
        if (n == 0u) {
            c8_append(out, cap, "SNE  V"); c8_append_char(out, cap, c8_hex_digit(x));
            c8_append(out, cap, ", V"); c8_append_char(out, cap, c8_hex_digit(y));
            return;
        }
        break;
    case 0xA000u:
        c8_append(out, cap, "LD   I, 0x"); c8_append_hex(out, cap, nnn, 3);
        return;
    case 0xB000u:
        c8_append(out, cap, "JP   V0, 0x"); c8_append_hex(out, cap, nnn, 3);
        return;
    case 0xC000u:
        c8_append(out, cap, "RND  V"); c8_append_char(out, cap, c8_hex_digit(x));
        c8_append(out, cap, ", 0x"); c8_append_hex(out, cap, nn, 2);
        return;
    case 0xD000u:
        c8_append(out, cap, "DRW  V"); c8_append_char(out, cap, c8_hex_digit(x));
        c8_append(out, cap, ", V"); c8_append_char(out, cap, c8_hex_digit(y));
        c8_append(out, cap, ", "); c8_append_char(out, cap, c8_hex_digit(n));
        return;
    case 0xE000u:
        if (nn == 0x9Eu) {
            c8_append(out, cap, "SKP  V"); c8_append_char(out, cap, c8_hex_digit(x));
            return;
        }
        if (nn == 0xA1u) {
            c8_append(out, cap, "SKNP V"); c8_append_char(out, cap, c8_hex_digit(x));
            return;
        }
        break;
    case 0xF000u:
        switch (nn) {
        case 0x07u: c8_append(out, cap, "LD   V"); c8_append_char(out, cap, c8_hex_digit(x)); c8_append(out, cap, ", DT"); return;
        case 0x0Au: c8_append(out, cap, "LD   V"); c8_append_char(out, cap, c8_hex_digit(x)); c8_append(out, cap, ", K"); return;
        case 0x15u: c8_append(out, cap, "LD   DT, V"); c8_append_char(out, cap, c8_hex_digit(x)); return;
        case 0x18u: c8_append(out, cap, "LD   ST, V"); c8_append_char(out, cap, c8_hex_digit(x)); return;
        case 0x1Eu: c8_append(out, cap, "ADD  I, V"); c8_append_char(out, cap, c8_hex_digit(x)); return;
        case 0x29u: c8_append(out, cap, "LD   F, V"); c8_append_char(out, cap, c8_hex_digit(x)); return;
        case 0x33u: c8_append(out, cap, "LD   B, V"); c8_append_char(out, cap, c8_hex_digit(x)); return;
        case 0x55u: c8_append(out, cap, "LD   [I], V"); c8_append_char(out, cap, c8_hex_digit(x)); return;
        case 0x65u: c8_append(out, cap, "LD   V"); c8_append_char(out, cap, c8_hex_digit(x)); c8_append(out, cap, ", [I]"); return;
        default: break;
        }
        break;
    default:
        break;
    }
    c8_append(out, cap, "DATA 0x");
    c8_append_hex(out, cap, op, 4);
}

/* =========================================================================
 * ROM Selection & External .ch8 Loader
 * ========================================================================= */

static const char *c8_cur_rom_name(void) {
    if (g_cur_rom >= 0 && g_cur_rom < C8_NUM_BUILTIN) {
        return g_builtin_roms[g_cur_rom].full_name;
    }
    if (g_cur_rom == C8_NUM_BUILTIN && g_ext_rom_len > 0) {
        return g_ext_rom_name;
    }
    return "SelfTest";
}

static void c8_load_rom_slot(int slot, unsigned int seed) {
    if (slot == C8_NUM_BUILTIN && g_ext_rom_len > 0) {
        g_cur_rom = slot;
        c8_reset(&g_c8, g_ext_rom, g_ext_rom_len, seed);
        ag_scpy(g_status_msg, "Loaded ROM: ", (int)sizeof(g_status_msg));
        c8_append(g_status_msg, (int)sizeof(g_status_msg), g_ext_rom_name);
        c8_append(g_status_msg, (int)sizeof(g_status_msg), "  |  Tab:PadMode  Space:Run  S:BMP");
        g_timer_accum_us = 0;
        return;
    }
    if (slot < 0 || slot >= C8_NUM_BUILTIN) slot = 0;
    g_cur_rom = slot;
    c8_reset(&g_c8, g_builtin_roms[slot].data, g_builtin_roms[slot].size, seed);
    ag_scpy(g_status_msg, g_builtin_roms[slot].hint, (int)sizeof(g_status_msg));
    g_timer_accum_us = 0;
}

static int c8_load_external_rom(const char *path) {
    long sz = vibe_file_size(path);
    if (sz <= 0) {
        vibe_print("chip8: cannot open ROM: ");
        vibe_print(path);
        vibe_print("\n");
        return -1;
    }
    if (sz > C8_MAX_ROM) {
        vibe_print("chip8: ROM too large (max 3584 bytes)\n");
        return -1;
    }
    long got = vibe_read_file(path, g_ext_rom, (unsigned)sz);
    if (got <= 0) {
        vibe_print("chip8: failed reading ROM: ");
        vibe_print(path);
        vibe_print("\n");
        return -1;
    }
    g_ext_rom_len = (int)got;

    /* Extract short basename for tab / title display */
    const char *base = path;
    for (const char *p = path; *p; ++p) {
        if (*p == '/') base = p + 1;
    }
    ag_scpy(g_ext_rom_name, base[0] ? base : "EXT.CH8", (int)sizeof(g_ext_rom_name));
    return 0;
}

/* =========================================================================
 * BMP Export Helper (/home/user/chip8.bmp with unique fallback)
 * ========================================================================= */

static long c8_export_bmp(const char *preferred, char *saved_path, int cap) {
    long rc = ag_save_bmp_region(preferred, 0, 0, AG_W, AG_H);
    if (rc > 54) {
        if (saved_path) ag_scpy(saved_path, preferred, cap);
        return rc;
    }
    if (rc != -VIBE_EEXIST) return rc;

    /* Try numbered exports if /home/user/chip8.bmp already exists */
    for (int idx = 2; idx <= 99; ++idx) {
        char alt[64];
        ag_scpy(alt, "/home/user/chip8-", (int)sizeof(alt));
        c8_append_int(alt, (int)sizeof(alt), idx);
        c8_append(alt, (int)sizeof(alt), ".bmp");
        rc = ag_save_bmp_region(alt, 0, 0, AG_W, AG_H);
        if (rc > 54) {
            if (saved_path) ag_scpy(saved_path, alt, cap);
            return rc;
        }
        if (rc != -VIBE_EEXIST) return rc;
    }
    return -VIBE_EEXIST;
}

static void c8_trigger_export(unsigned now_ms) {
    char out_path[64];
    out_path[0] = 0;
    long rc = c8_export_bmp("/home/user/chip8.bmp", out_path, (int)sizeof(out_path));
    if (rc > 54) {
        ag_scpy(g_status_msg, "Exported BMP: ", (int)sizeof(g_status_msg));
        c8_append(g_status_msg, (int)sizeof(g_status_msg), out_path);
        c8_set_badge("SAVED BMP!", now_ms, 2000u);
    } else {
        ag_scpy(g_status_msg, "BMP export failed (err ", (int)sizeof(g_status_msg));
        c8_append_int(g_status_msg, (int)sizeof(g_status_msg), rc);
        c8_append(g_status_msg, (int)sizeof(g_status_msg), ")");
        c8_set_badge("SAVE ERR", now_ms, 2000u);
    }
}

/* =========================================================================
 * UI Rendering (640 x 360 Studio Interface)
 * ========================================================================= */

static void c8_draw_rom_tabs(int clicked, int mx, int my, unsigned now_ms) {
    const CrtPalette *pal = &g_palettes[g_palette];
    int total_tabs = g_ext_rom_len > 0 ? (C8_NUM_BUILTIN + 1) : C8_NUM_BUILTIN;
    int tab_area_w = 282;
    int gap = 3;
    int tab_w = (tab_area_w - gap * (total_tabs - 1)) / total_tabs;
    int x = LEFT_X;

    for (int i = 0; i < total_tabs; ++i) {
        const char *lbl = (i < C8_NUM_BUILTIN) ? g_builtin_roms[i].tab_label : "5:FILE";
        int active = (g_cur_rom == i);
        if (ag_button(x, TABS_Y, tab_w, TABS_H, lbl, active, pal->accent, clicked, mx, my)) {
            c8_load_rom_slot(i, now_ms ^ 0xA5A55A5Au);
        }
        x += tab_w + gap;
    }

    /* CRT Palette switch button */
    int pal_x = LEFT_X + 286;
    if (ag_button(pal_x, TABS_Y, 56, TABS_H, pal->name, 1, pal->accent, clicked, mx, my)) {
        g_palette = (g_palette + 1) % 3;
        ag_scpy(g_status_msg, "CRT palette: ", (int)sizeof(g_status_msg));
        c8_append(g_status_msg, (int)sizeof(g_status_msg), g_palettes[g_palette].name);
    }

    /* Scanline toggle button */
    int scan_x = pal_x + 59;
    if (ag_button(scan_x, TABS_Y, 49, TABS_H, "SCAN", g_scanlines, AG_ACCENT, clicked, mx, my)) {
        g_scanlines = !g_scanlines;
        ag_scpy(g_status_msg, g_scanlines ? "CRT scanlines: ON" : "CRT scanlines: OFF",
                (int)sizeof(g_status_msg));
    }
}

static void c8_draw_crt(void) {
    const CrtPalette *pal = &g_palettes[g_palette];

    /* Bezel frame with subtle phosphor rim */
    ag_panel(BEZEL_X, BEZEL_Y, BEZEL_W, BEZEL_H, 0x070a10u, AG_BORDER2);
    ag_frame(BEZEL_X + 2, BEZEL_Y + 2, BEZEL_W - 4, BEZEL_H - 4,
             ag_blend(AG_BORDER, pal->accent, 75));
    ag_frame(CRT_X - 1, CRT_Y - 1, CRT_W + 2, CRT_H + 2, 0x020408u);

    /* Upscale 64x32 framebuffer 6x -> 384x192 directly into ag_fb */
    for (int cy = 0; cy < C8_H; ++cy) {
        const unsigned char *crow = g_c8.gfx + cy * C8_W;
        for (int sy = 0; sy < CRT_SCALE; ++sy) {
            int scan_dim = g_scanlines && ((sy & 1) == 1);
            unsigned col_bg = scan_dim ? pal->scan_bg : pal->bg;
            unsigned col_fg = scan_dim ? pal->scan_fg : pal->fg;
            unsigned col_edge = scan_dim ? pal->scan_fg : pal->edge_fg;
            unsigned *dst = ag_fb + (CRT_Y + cy * CRT_SCALE + sy) * AG_W + CRT_X;

            for (int cx = 0; cx < C8_W; ++cx) {
                if (crow[cx]) {
                    dst[0] = col_fg;
                    dst[1] = col_fg;
                    dst[2] = col_fg;
                    dst[3] = col_fg;
                    dst[4] = col_fg;
                    dst[5] = g_scanlines ? col_edge : col_fg;
                } else {
                    dst[0] = col_bg;
                    dst[1] = col_bg;
                    dst[2] = col_bg;
                    dst[3] = col_bg;
                    dst[4] = col_bg;
                    dst[5] = col_bg;
                }
                dst += CRT_SCALE;
            }
        }
    }

    /* Subtle LED indicators on bezel top rim */
    ag_rect(BEZEL_X + 6, BEZEL_Y + 2, 18, 2, g_running ? AG_OK : AG_WARN);
    if (g_c8.ST > 0) {
        ag_rect(BEZEL_X + BEZEL_W - 24, BEZEL_Y + 2, 18, 2, AG_DANGER);
    }
}

static void c8_draw_controls_and_disasm(int clicked, int mx, int my, unsigned now_ms) {
    ag_panel(CTRL_X, CTRL_Y, CTRL_W, CTRL_H, AG_PANEL, AG_BORDER);

    int row_y = CTRL_Y + 5;
    /* Run / Pause button */
    if (ag_button(CTRL_X + 5, row_y, 64, 20, g_running ? "PAUSE" : "RUN",
                  g_running, AG_OK, clicked, mx, my)) {
        g_running = !g_running;
    }

    /* Single-Step button */
    if (ag_button(CTRL_X + 73, row_y, 48, 20, "STEP", 0, AG_ACCENT, clicked, mx, my)) {
        g_running = 0;
        c8_step(&g_c8, 1);
        g_step_timer_div++;
        if ((g_step_timer_div & 3) == 0) c8_tick_timers(&g_c8);
    }

    /* Reset button */
    if (ag_button(CTRL_X + 125, row_y, 50, 20, "RESET", 0, AG_WARN, clicked, mx, my)) {
        c8_load_rom_slot(g_cur_rom, now_ms ^ 0x55AA33CCu);
    }

    /* Speed slider (1..20 ops/frame) */
    ag_slider(CTRL_X + 179, row_y, 134, 20, "OPS/F", &g_speed,
              C8_SPEED_MIN, C8_SPEED_MAX, clicked, mx, my);

    /* Export BMP button */
    if (ag_button(CTRL_X + 317, row_y, 72, 20, "SAVE BMP", 0, AG_ACCENT2, clicked, mx, my)) {
        c8_trigger_export(now_ms);
    }

    /* Live 4-line Disassembler Well + Stack/Telemetry sidebar */
    int well_x = CTRL_X + 5;
    int well_y = CTRL_Y + 30;
    int well_w = CTRL_W - 10; /* 384 */
    int well_h = 45;
    ag_panel(well_x, well_y, well_w, well_h, AG_WELL, AG_BORDER);

    /* Vertical divider between disassembler (left 234px) and stack/info (right 150px) */
    int div_x = well_x + 234;
    ag_rect(div_x, well_y + 1, 1, well_h - 2, AG_BORDER);

    unsigned short base_pc = (g_c8.PC >= C8_ROM_START + 2u)
                                 ? (unsigned short)(g_c8.PC - 2u)
                                 : g_c8.PC;
    for (int row = 0; row < 4; ++row) {
        unsigned short addr = (unsigned short)((base_pc + (unsigned)(row * 2)) & 0xFFFu);
        unsigned short op = c8_fetch_at(&g_c8, addr);
        int is_pc = (addr == g_c8.PC);
        int ly = well_y + 3 + row * 10;

        if (is_pc) {
            ag_rect(well_x + 2, ly - 1, 230, 9, ag_blend(AG_WELL, AG_ACCENT, 55));
        }

        char mn[28];
        c8_disasm(op, mn, (int)sizeof(mn));

        char line[48];
        line[0] = 0;
        c8_append(line, (int)sizeof(line), is_pc ? ">" : " ");
        c8_append_hex(line, (int)sizeof(line), addr, 4);
        c8_append(line, (int)sizeof(line), ":");
        c8_append_hex(line, (int)sizeof(line), op, 4);
        c8_append(line, (int)sizeof(line), " ");
        c8_append(line, (int)sizeof(line), mn);

        ag_text_clip(well_x + 5, ly, 226, line, is_pc ? 0xffffffu : AG_MUTED);
    }

    /* Stack & Runtime Telemetry right sub-pane */
    int sx = div_x + 6;
    ag_text(sx, well_y + 4, "STACK", AG_MUTED);
    char stk_line[28];
    stk_line[0] = 0;
    if (g_c8.SP == 0) {
        c8_append(stk_line, (int)sizeof(stk_line), "EMPTY");
    } else {
        int show = g_c8.SP > 2 ? 2 : (int)g_c8.SP;
        for (int i = 0; i < show; ++i) {
            int idx = (int)g_c8.SP - 1 - i;
            if (i > 0) c8_append(stk_line, (int)sizeof(stk_line), " ");
            c8_append_hex(stk_line, (int)sizeof(stk_line), g_c8.stack[idx], 3);
        }
    }
    ag_text_clip(sx + 36, well_y + 4, 106, stk_line, g_c8.SP ? AG_ACCENT : AG_MUTED);

    char ops_line[28];
    ops_line[0] = 0;
    c8_append(ops_line, (int)sizeof(ops_line), "OPS: ");
    c8_append_int(ops_line, (int)sizeof(ops_line), (long)g_c8.ops_executed);
    ag_text_clip(sx, well_y + 18, 140, ops_line, AG_TEXT);

    char rom_line[28];
    rom_line[0] = 0;
    if (g_c8.waiting_key) {
        c8_append(rom_line, (int)sizeof(rom_line), "WAIT KEY -> V");
        c8_append_char(rom_line, (int)sizeof(rom_line), c8_hex_digit(g_c8.wait_reg));
        ag_text_clip(sx, well_y + 32, 140, rom_line, AG_WARN);
    } else {
        c8_append(rom_line, (int)sizeof(rom_line), "ROM: ");
        c8_append(rom_line, (int)sizeof(rom_line), c8_cur_rom_name());
        ag_text_clip(sx, well_y + 32, 140, rom_line, AG_MUTED);
    }
}

static void c8_draw_debugger(void) {
    ag_panel(RIGHT_X, DBG_Y, RIGHT_W, DBG_H, AG_PANEL, AG_BORDER);

    /* Header row */
    ag_text(RIGHT_X + 6, DBG_Y + 5, "CPU DEBUGGER", AG_TEXT);
    if (g_c8.ST > 0) {
        ag_panel(RIGHT_X + RIGHT_W - 44, DBG_Y + 3, 39, 11, ag_blend(AG_WELL, AG_DANGER, 110), AG_DANGER);
        ag_text(RIGHT_X + RIGHT_W - 39, DBG_Y + 5, "BEEP", 0xffffffu);
    } else {
        ag_text(RIGHT_X + RIGHT_W - 32, DBG_Y + 5, "60HZ", AG_MUTED);
    }

    /* Special Registers Well: PC, I, SP, DT, ST, OP */
    int wx = RIGHT_X + 5;
    int wy = DBG_Y + 17;
    int ww = RIGHT_W - 10; /* 214 */
    ag_panel(wx, wy, ww, 30, AG_WELL, AG_BORDER);

    char buf[24];
    /* Row 1: PC, I, SP */
    buf[0] = 0; c8_append(buf, 24, "PC:"); c8_append_hex(buf, 24, g_c8.PC, 4);
    ag_text(wx + 6, wy + 4, buf, AG_ACCENT);

    buf[0] = 0; c8_append(buf, 24, "I:"); c8_append_hex(buf, 24, g_c8.I, 4);
    ag_text(wx + 80, wy + 4, buf, g_c8.i_flash ? AG_WARN : AG_TEXT);

    buf[0] = 0; c8_append(buf, 24, "SP:"); c8_append_hex(buf, 24, g_c8.SP, 2);
    ag_text(wx + 154, wy + 4, buf, g_c8.sp_flash ? AG_WARN : AG_TEXT);

    /* Row 2: DT, ST, OP */
    buf[0] = 0; c8_append(buf, 24, "DT:"); c8_append_hex(buf, 24, g_c8.DT, 2);
    ag_text(wx + 6, wy + 17, buf, g_c8.DT ? AG_WARN : AG_MUTED);

    buf[0] = 0; c8_append(buf, 24, "ST:"); c8_append_hex(buf, 24, g_c8.ST, 2);
    ag_text(wx + 80, wy + 17, buf, g_c8.ST ? AG_DANGER : AG_MUTED);

    unsigned short cur_op = c8_fetch_at(&g_c8, g_c8.PC);
    buf[0] = 0; c8_append(buf, 24, "OP:"); c8_append_hex(buf, 24, cur_op, 4);
    ag_text(wx + 154, wy + 17, buf, AG_TEXT);

    /* Current Decoded Mnemonic Highlight Bar */
    int my = wy + 34;
    ag_panel(wx, my, ww, 18, ag_blend(AG_WELL, AG_ACCENT, 30), AG_ACCENT);
    char mn[32];
    char cur_line[40];
    c8_disasm(cur_op, mn, (int)sizeof(mn));
    cur_line[0] = 0;
    c8_append(cur_line, (int)sizeof(cur_line), "NEXT > ");
    c8_append(cur_line, (int)sizeof(cur_line), mn);
    ag_text_clip(wx + 6, my + 5, ww - 12, cur_line, 0xffffffu);

    /* 16 General Purpose Registers V0..VF in crisp 4x4 grid */
    int gx = wx;
    int gy = my + 22;
    int cell_w = 51;
    int cell_h = 20;
    int gap = 3;

    for (int i = 0; i < 16; ++i) {
        int col = i & 3;
        int row = i >> 2;
        int cx = gx + col * (cell_w + gap);
        int cy = gy + row * (cell_h + gap);

        int hot = g_c8.v_flash[i] > 0 || (!g_running && g_c8.v_step_chg[i]);
        unsigned bg = AG_WELL;
        unsigned bd = AG_BORDER;
        unsigned fg = AG_TEXT;

        if (hot) {
            int alpha = g_c8.v_flash[i] > 0 ? (30 + (int)g_c8.v_flash[i] * 9) : 110;
            unsigned hl = (i == 0xF) ? AG_ACCENT2 : AG_WARN;
            bg = ag_blend(AG_WELL, hl, alpha);
            bd = hl;
            fg = 0xffffffu;
        } else if (i == 0xF && g_c8.V[0xF]) {
            bg = ag_blend(AG_WELL, AG_ACCENT2, 60);
            bd = AG_ACCENT2;
            fg = 0xffffffu;
        }

        ag_panel(cx, cy, cell_w, cell_h, bg, bd);

        char reg[10];
        reg[0] = 'V';
        reg[1] = c8_hex_digit((unsigned)i);
        reg[2] = ':';
        reg[3] = c8_hex_digit((unsigned)(g_c8.V[i] >> 4));
        reg[4] = c8_hex_digit((unsigned)(g_c8.V[i] & 0xFu));
        reg[5] = 0;

        /* Color register label muted when idle, bright when hot */
        char lbl[4];
        lbl[0] = reg[0]; lbl[1] = reg[1]; lbl[2] = ':'; lbl[3] = 0;
        ag_text(cx + 6, cy + 6, lbl, hot ? fg : AG_MUTED);
        ag_text(cx + 24, cy + 6, reg + 3, (hot || g_c8.V[i] != 0) ? fg : AG_MUTED);
    }
}

static void c8_draw_keypad(int clicked, int mx, int my) {
    ag_panel(RIGHT_X, PAD_Y, RIGHT_W, PAD_H, AG_PANEL, AG_BORDER);

    ag_text(RIGHT_X + 6, PAD_Y + 5, "HEX KEYPAD (0-F)", AG_TEXT);

    /* Mode pill: CTRL vs KEYS (Tab toggle) */
    if (ag_button(RIGHT_X + RIGHT_W - 60, PAD_Y + 2, 55, 14,
                  g_pad_mode ? "KEYS" : "CTRL", g_pad_mode, AG_ACCENT2,
                  clicked, mx, my)) {
        g_pad_mode = !g_pad_mode;
        ag_scpy(g_status_msg,
                g_pad_mode ? "Keypad mode: KEYS (0-9, A-F -> CHIP-8 keypad, Tab to exit)"
                           : "Keypad mode: CTRL (1-4 switch ROMs, W/S plays Pong)",
                (int)sizeof(g_status_msg));
    }

    int kx0 = RIGHT_X + 5;
    int ky0 = PAD_Y + 20;
    int bw = 51;
    int bh = 25;
    int gap = 3;

    for (int r = 0; r < 4; ++r) {
        for (int c = 0; c < 4; ++c) {
            int key_val = (int)g_keypad_map[r * 4 + c];
            int bx = kx0 + c * (bw + gap);
            int by = ky0 + r * (bh + gap);
            int active = g_c8.keys[key_val] ? 1 : 0;

            char lbl[8];
            lbl[0] = c8_hex_digit((unsigned)key_val);
            lbl[1] = 0;
            /* Helpful Pong hints on keys 1 and 4 when PaddlePong is active */
            if (g_cur_rom == 2 && key_val == 1) {
                ag_scpy(lbl, "1 UP", (int)sizeof(lbl));
            } else if (g_cur_rom == 2 && key_val == 4) {
                ag_scpy(lbl, "4 DN", (int)sizeof(lbl));
            }

            if (ag_button(bx, by, bw, bh, lbl, active, AG_ACCENT, clicked, mx, my)) {
                c8_press_key(&g_c8, key_val, 220);
            }
        }
    }
}

static void c8_draw_frame(int clicked, int mx, int my, unsigned now_ms) {
    ag_clear(AG_BG);

    /* Top studio bar */
    char pill[28];
    if (g_top_badge[0] && (int)(g_badge_until_ms - now_ms) > 0) {
        ag_scpy(pill, g_top_badge, (int)sizeof(pill));
    } else if (g_running) {
        ag_scpy(pill, "RUN ", (int)sizeof(pill));
        c8_append_int(pill, (int)sizeof(pill), g_speed);
        c8_append(pill, (int)sizeof(pill), "op/f");
    } else {
        ag_scpy(pill, "PAUSED", (int)sizeof(pill));
    }
    ag_topbar("VIBECHIP8", "CHIP-8 VM & Live Debugger", pill);

    c8_draw_rom_tabs(clicked, mx, my, now_ms);
    c8_draw_crt();
    c8_draw_controls_and_disasm(clicked, mx, my, now_ms);
    c8_draw_debugger();
    c8_draw_keypad(clicked, mx, my);

    /* Right status metrics */
    char right[40];
    right[0] = 0;
    c8_append(right, (int)sizeof(right), c8_cur_rom_name());
    c8_append(right, (int)sizeof(right), "  PC:");
    c8_append_hex(right, (int)sizeof(right), g_c8.PC, 4);
    ag_statusbar(g_status_msg, right);
}

/* =========================================================================
 * Keyboard Input Handling
 * ========================================================================= */

static int c8_hex_char_to_key(int key) {
    if (key >= '0' && key <= '9') return key - '0';
    if (key >= 'a' && key <= 'f') return 10 + (key - 'a');
    if (key >= 'A' && key <= 'F') return 10 + (key - 'A');
    return -1;
}

static int c8_handle_key(int key, unsigned now_ms) {
    /* Always allow clean exit */
    if (key == 'q' || key == 'Q' || key == 27) {
        return 1;
    }

    if (key == '\t') {
        g_pad_mode = !g_pad_mode;
        ag_scpy(g_status_msg,
                g_pad_mode ? "Keypad mode: KEYS (0-9, A-F -> CHIP-8 keypad, Tab to exit)"
                           : "Keypad mode: CTRL (1-4 switch ROMs, W/S plays Pong)",
                (int)sizeof(g_status_msg));
        return 0;
    }

    if (key == ' ') {
        g_running = !g_running;
        return 0;
    }

    /* Direct CHIP-8 hex keypad mode */
    if (g_pad_mode) {
        if (key == 'w' || key == 'W') { c8_press_key(&g_c8, 0x1, 180); return 0; }
        if (key == 's') { c8_press_key(&g_c8, 0x4, 180); return 0; }
        if (key == 'S') { c8_trigger_export(now_ms); return 0; }
        int hk = c8_hex_char_to_key(key);
        if (hk >= 0) { c8_press_key(&g_c8, hk, 180); return 0; }
    }

    /* PaddlePong W/S paddle control (and W everywhere maps to key 1) */
    if (key == 'w' || key == 'W') {
        c8_press_key(&g_c8, 0x1, 180);
        return 0;
    }
    if (key == 's' && g_cur_rom == 2) {
        c8_press_key(&g_c8, 0x4, 180);
        return 0;
    }

    /* Studio & debugger controls */
    if (key == 'n' || key == 'N') {
        g_running = 0;
        c8_step(&g_c8, 1);
        g_step_timer_div++;
        if ((g_step_timer_div & 3) == 0) c8_tick_timers(&g_c8);
    } else if (key == 'r' || key == 'R') {
        c8_load_rom_slot(g_cur_rom, now_ms ^ 0x55AA33CCu);
    } else if (key == 's' || key == 'S') {
        c8_trigger_export(now_ms);
    } else if (key == 'p' || key == 'P') {
        g_palette = (g_palette + 1) % 3;
        ag_scpy(g_status_msg, "CRT palette: ", (int)sizeof(g_status_msg));
        c8_append(g_status_msg, (int)sizeof(g_status_msg), g_palettes[g_palette].name);
    } else if (key == 'l' || key == 'L') {
        g_scanlines = !g_scanlines;
        ag_scpy(g_status_msg, g_scanlines ? "CRT scanlines: ON" : "CRT scanlines: OFF",
                (int)sizeof(g_status_msg));
    } else if (key == '[' || key == '-') {
        g_speed = ag_clamp(g_speed - 1, C8_SPEED_MIN, C8_SPEED_MAX);
    } else if (key == ']' || key == '+' || key == '=') {
        g_speed = ag_clamp(g_speed + 1, C8_SPEED_MIN, C8_SPEED_MAX);
    } else if (key >= '1' && key <= '4') {
        c8_load_rom_slot(key - '1', now_ms ^ 0x12345678u);
    } else if (key == '5' && g_ext_rom_len > 0) {
        c8_load_rom_slot(C8_NUM_BUILTIN, now_ms ^ 0x12345678u);
    } else {
        /* Non-conflicting hex keys (0, 5..9, A..F) still drive the CHIP-8 keypad */
        int hk = c8_hex_char_to_key(key);
        if (hk >= 0) {
            c8_press_key(&g_c8, hk, 180);
        }
    }
    return 0;
}

/* =========================================================================
 * CLI Usage & Self-Test Mode (--help, --self-test)
 * ========================================================================= */

static void c8_print_help(void) {
    vibe_print(
        "VibeChip8 - Complete CHIP-8 VM, Retro Console & Live CPU Debugger\n"
        "Usage: run chip8 [rom.ch8 | options]\n"
        "  (no args)     Launch 640x360 interactive CHIP-8 console & debugger\n"
        "  <rom.ch8>     Load an external CHIP-8 ROM at 0x200 (max 3584 bytes)\n"
        "  --self-test   Verify 35-opcode CPU, sprites, BCD & render /home/user/chip8-test.bmp\n"
        "  --help        Show this usage message\n"
        "Controls:\n"
        "  1-4: Built-in ROMs (MazeGen, BounceBox, PaddlePong, CounterClock)\n"
        "  Space: Run/Pause   N: Single-Step   R: Reset   +/-: Speed (1..20)\n"
        "  P: CRT Palette     L: Scanlines     S: Export /home/user/chip8.bmp\n"
        "  W/S or Keypad 1/4: PaddlePong       Tab: Keypad mode   Q/Esc: Quit\n"
    );
}

static int c8_count_lit_pixels(const Chip8 *c) {
    int lit = 0;
    for (int i = 0; i < C8_W * C8_H; ++i) {
        if (c->gfx[i]) ++lit;
    }
    return lit;
}

static int c8_alloc_offscreen(void) {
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

static int c8_run_self_test(void) {
    if (c8_alloc_offscreen() < 0) {
        vibe_print("chip8: FAIL (alloc)\n");
        return 1;
    }

    /* Smoke-test all 4 built-in ROMs for real execution & non-empty CRT output */
    for (int r = 0; r < C8_NUM_BUILTIN; ++r) {
        c8_reset(&g_c8, g_builtin_roms[r].data, g_builtin_roms[r].size,
                 0xCAFE0001u + (unsigned)r * 17u);
        if (r == 2) {
            /* Exercise PaddlePong keypad 1/4 movement too */
            c8_press_key(&g_c8, 0x1, 500);
        }
        for (int step = 0; step < 300; ++step) {
            c8_step(&g_c8, 0);
            if ((step & 7) == 7) c8_tick_timers(&g_c8);
        }
        if (c8_count_lit_pixels(&g_c8) < 10) {
            vibe_print("chip8: FAIL (builtin rom empty)\n");
            return 1;
        }
    }

    /* Execute deterministic arithmetic/jump/CALL/sprite/BCD self-test ROM */
    g_cur_rom = -1;
    g_running = 0;
    g_palette = 0;
    g_scanlines = 1;
    c8_reset(&g_c8, rom_selftest, (int)sizeof(rom_selftest), 0x12345678u);

    for (int step = 0; step < 80; ++step) {
        c8_step(&g_c8, 0);
        if (g_c8.PC == 0x266u) break;
    }

    /* Verify exact CPU register, memory, and framebuffer results */
    int ok = 1;
    if (g_c8.PC != 0x266u) ok = 0;
    if (g_c8.V[0] != 2u || g_c8.V[1] != 3u || g_c8.V[2] != 9u) ok = 0;
    if (g_c8.mem[0x270] != 2u || g_c8.mem[0x271] != 3u || g_c8.mem[0x272] != 9u) ok = 0;
    if (g_c8.V[3] != 0x20u || g_c8.V[4] != 0x50u) ok = 0;
    if (g_c8.V[5] != 0x22u || g_c8.V[6] != 0x33u) ok = 0;
    if (g_c8.V[7] != 0x3Bu || g_c8.V[8] != 0x22u) ok = 0;
    if (g_c8.V[9] != 0x01u || g_c8.V[0xA] != 0x66u) ok = 0;
    if (g_c8.V[0xB] != 0x2Au || g_c8.V[0xC] != 0xEFu) ok = 0;
    if (g_c8.V[0xD] != 0x0Au || g_c8.V[0xE] != 0x03u) ok = 0;
    if (g_c8.V[0xF] != 0x01u) ok = 0; /* XOR sprite collision verified */
    if (g_c8.I != 0x276u) ok = 0;     /* FX1E ADD I, V0 verified */
    if (g_c8.DT != 10u || g_c8.ST != 3u) ok = 0;
    if (g_c8.SP != 0u) ok = 0;

    int lit = c8_count_lit_pixels(&g_c8);
    if (lit < 40) ok = 0;

    if (!ok) {
        vibe_print("chip8: FAIL (cpu self-test mismatch)\n");
        return 1;
    }

    /* Render full studio UI + CRT offscreen & save /home/user/chip8-test.bmp */
    ag_scpy(g_status_msg, "Self-Test PASS: ALU/CALL/BCD/DRW/VF verified",
            (int)sizeof(g_status_msg));
    c8_draw_frame(0, -1, -1, 0u);

    const char *test_bmp = "/home/user/chip8-test.bmp";
    long rc = ag_save_bmp_region(test_bmp, 0, 0, AG_W, AG_H);
    if (rc == -VIBE_EEXIST) {
        rc = vibe_file_size(test_bmp);
    }
    if (rc <= 54 || ag_io_scratch[0] != 'B' || ag_io_scratch[1] != 'M') {
        vibe_print("chip8: FAIL (save bmp)\n");
        return 1;
    }

    vibe_print("chip8: OK\n");
    return 0;
}

/* =========================================================================
 * Entry Point
 * ========================================================================= */

int main(int argc, char **argv) {
    const char *rom_path = (const char *)0;

    for (int i = 1; i < argc; ++i) {
        if (ag_streq(argv[i], "--help") || ag_streq(argv[i], "-h")) {
            c8_print_help();
            return 0;
        }
        if (ag_streq(argv[i], "--self-test")) {
            return c8_run_self_test();
        }
        if (argv[i][0] == '-') {
            vibe_print("chip8: unknown option: ");
            vibe_print(argv[i]);
            vibe_print("\n");
            c8_print_help();
            return 1;
        }
        rom_path = argv[i];
    }

    if (rom_path) {
        if (c8_load_external_rom(rom_path) < 0) {
            return 1;
        }
    }

    if (ag_init() < 0) {
        vibe_print("chip8: canvas unavailable\n");
        return 1;
    }

    unsigned seed = (unsigned)vibe_clock_ms() ^ 0x9E3779B9u;
    g_running = 1;
    g_speed = 10;
    g_palette = 0;
    g_scanlines = 1;
    g_pad_mode = 0;

    if (g_ext_rom_len > 0) {
        c8_load_rom_slot(C8_NUM_BUILTIN, seed);
    } else {
        c8_load_rom_slot(0, seed);
    }

    unsigned last_ms = (unsigned)vibe_clock_ms();

    for (;;) {
        unsigned now_ms = (unsigned)vibe_clock_ms();
        unsigned dt_ms = now_ms - last_ms;
        if (dt_ms > 100u) dt_ms = 100u;
        last_ms = now_ms;

        /* Decay held keypad timers */
        if (dt_ms > 0u) {
            c8_decay_keys(&g_c8, (int)dt_ms);
        }

        /* Drain queued keyboard events */
        int quit = 0;
        for (;;) {
            long k = vibe_key();
            if (k < 0) { quit = 1; break; }
            if (k == 0) break;
            if (c8_handle_key((int)k, now_ms)) { quit = 1; break; }
        }
        if (quit) break;

        /* Poll next queued mouse click */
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

        /* Advance CHIP-8 CPU & real 60 Hz hardware timers */
        if (g_running) {
            for (int i = 0; i < g_speed; ++i) {
                c8_step(&g_c8, 0);
                if (g_c8.waiting_key) break;
            }
            g_timer_accum_us += dt_ms * 1000u;
            while (g_timer_accum_us >= 16667u) {
                g_timer_accum_us -= 16667u;
                c8_tick_timers(&g_c8);
            }
        }

        /* Decay register change highlight glow */
        for (int i = 0; i < 16; ++i) {
            if (g_c8.v_flash[i] > 0) g_c8.v_flash[i]--;
        }
        if (g_c8.i_flash > 0) g_c8.i_flash--;
        if (g_c8.sp_flash > 0) g_c8.sp_flash--;

        /* Draw frame (also handles UI button/slider/keypad clicks) */
        c8_draw_frame(clicked, mx, my, now_ms);

        /* Immediate visual refresh after interactive clicks */
        if (clicked) {
            c8_draw_frame(0, -1, -1, now_ms);
        }

        if (ag_present() < 0) break;
        vibe_sleep(16);
    }

    return 0;
}
