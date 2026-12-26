#include "platform.h"
#include "../audio.h"
#include "doomgeneric.h"
#include "doomkeys.h"
#include "doomstat.h"
#include "m_controls.h"
#include "runtime.h"

static int initialized, runtime_initialized, running, ended, boundary_active;
static unsigned frames;
static unsigned suspended_at, suspended_total;
static int suspended;
static intptr_t escape_context[5];
static const char *status_text = "Not started";
static unsigned short key_queue[256];
static unsigned key_head, key_tail;
static unsigned char held[256];
static unsigned char scancode_keys[128];

extern unsigned char __doom_data_start[], __doom_data_end[], __doom_defaults[];
extern unsigned char __doom_bss_start[], __doom_bss_end[];

void doom_prepare(void)
{
    memcpy(__doom_defaults, __doom_data_start, (uintptr_t)__doom_data_end - (uintptr_t)__doom_data_start);
}

/* The game has returned through its guarded entry point. Audio callbacks
 * have been disconnected and the normal exit handlers have finished. Reset
 * the embedded engine's C globals and allocator so the next launch starts
 * cold; desktop state and the disk's WAD/save regions belong to the OS. */
static void reset_after_exit(void)
{
    const char *reason = status_text;
    memcpy(__doom_data_start, __doom_defaults, (uintptr_t)__doom_data_end - (uintptr_t)__doom_data_start);
    memset(__doom_bss_start, 0, (uintptr_t)__doom_bss_end - (uintptr_t)__doom_bss_start);
    status_text = reason;
}

void doom_runtime_escape(int code)
{
    doom_audio_suspend(1);
    running = 0;
    ended = 1;
    status_text =
        code ? "DOOM stopped after an engine error. See serial log." : "DOOM closed.";
    if (boundary_active)
        __builtin_longjmp(escape_context, 1);
    for (;;)
        doom_platform_pump();
}
int doom_has_wad(void)
{
    if (!runtime_initialized)
    {
        doom_runtime_init();
        runtime_initialized = 1;
    }
    return doom_runtime_has_wad();
}
int doom_start(void)
{
    static char *args[] = {"doom", "-iwad", NULL, "-nogui", "-mb", "32"};
    if (!doom_has_wad())
    {
        status_text = "No IWAD installed; run make doom-image";
        return 0;
    }
    running = 1;
    doom_audio_suspend(0);
    if (initialized)
    {
        if (suspended)
        {
            suspended_total += doom_platform_ticks_ms() - suspended_at;
            suspended = 0;
        }
        status_text = "Running";
        return 1;
    }
    boundary_active = 1;
    if (__builtin_setjmp(escape_context))
    {
        boundary_active = 0;
        reset_after_exit();
        return 0;
    }
    status_text = "Loading original DOOM engine";
    args[2] = (char *)doom_runtime_wad_name();
    doomgeneric_Create(sizeof(args) / sizeof(args[0]), args);
    /* Bind ASCII movement keys so menus, save names, and cheat codes retain text. */
    key_up = 'w';
    key_down = 's';
    key_strafeleft = 'a';
    key_straferight = 'd';
    key_use = 'e';
    initialized = 1;
    boundary_active = 0;
    status_text = "Running";
    return running;
}
void doom_tick(void)
{
    if (!running || !initialized)
        return;
    boundary_active = 1;
    if (!__builtin_setjmp(escape_context))
        doomgeneric_Tick();
    boundary_active = 0;
    if (ended)
        reset_after_exit();
    else if (suspended)
        suspended_at = doom_platform_ticks_ms();
}
static void queue_key(unsigned char key, int down)
{
    unsigned next = (key_head + 1) & 255;
    if (next == key_tail)
        key_tail = (key_tail + 1) & 255;
    key_queue[key_head] = (unsigned short)(key | (down ? 256 : 0));
    key_head = next;
}
void doom_stop(void)
{
    doom_audio_suspend(1);
    unsigned i;
    for (i = 0; i < 256; i++)
        if (held[i])
        {
            queue_key((unsigned char)i, 0);
            held[i] = 0;
        }
    if (running)
    {
        suspended_at = doom_platform_ticks_ms();
        suspended = 1;
    }
    running = 0;
    if (!ended)
        status_text = "Suspended; launch DOOM to resume";
}
int doom_is_running(void) { return running; }
int doom_has_session(void) { return initialized && !ended; }
/* Use the engine's normal confirmation and exit handlers for the WM close
 * button too. The user can keep playing or save before confirming. */
extern void M_QuitDOOM(int choice);
void doom_request_quit(void)
{
    if (!doom_has_session()) return;
    boundary_active = 1;
    if (!__builtin_setjmp(escape_context)) M_QuitDOOM(0);
    boundary_active = 0;
    if (ended) reset_after_exit();
}
const unsigned *doom_framebuffer(void) { return DG_ScreenBuffer; }
unsigned doom_frame_number(void) { return frames; }
const char *doom_status(void) { return status_text; }
void doom_key(unsigned char scancode)
{
    static const unsigned char ascii[128] = {[2] = '1',
                                             [3] = '2',
                                             [4] = '3',
                                             [5] = '4',
                                             [6] = '5',
                                             [7] = '6',
                                             [8] = '7',
                                             [9] = '8',
                                             [10] = '9',
                                             [11] = '0',
                                             [12] = '-',
                                             [13] = '=',
                                             [14] = KEY_BACKSPACE,
                                             [15] = KEY_TAB,
                                             [16] = 'q',
                                             [17] = 'w',
                                             [18] = 'e',
                                             [19] = 'r',
                                             [20] = 't',
                                             [21] = 'y',
                                             [22] = 'u',
                                             [23] = 'i',
                                             [24] = 'o',
                                             [25] = 'p',
                                             [26] = '[',
                                             [27] = ']',
                                             [28] = KEY_ENTER,
                                             [29] = KEY_FIRE,
                                             [30] = 'a',
                                             [31] = 's',
                                             [32] = 'd',
                                             [33] = 'f',
                                             [34] = 'g',
                                             [35] = 'h',
                                             [36] = 'j',
                                             [37] = 'k',
                                             [38] = 'l',
                                             [39] = ';',
                                             [40] = '\'',
                                             [41] = '`',
                                             [42] = KEY_RSHIFT,
                                             [43] = '\\',
                                             [44] = 'z',
                                             [45] = 'x',
                                             [46] = 'c',
                                             [47] = 'v',
                                             [48] = 'b',
                                             [49] = 'n',
                                             [50] = 'm',
                                             [51] = ',',
                                             [52] = '.',
                                             [53] = '/',
                                             [54] = KEY_RSHIFT,
                                             [56] = KEY_RALT,
                                             [57] = ' ',
                                             [59] = KEY_F1,
                                             [60] = KEY_F2,
                                             [61] = KEY_F3,
                                             [62] = KEY_F4,
                                             [63] = KEY_F5,
                                             [64] = KEY_F6,
                                             [65] = KEY_F7,
                                             [66] = KEY_F8,
                                             [67] = KEY_F9,
                                             [68] = KEY_F10,
                                             [71] = KEY_HOME,
                                             [72] = KEY_UPARROW,
                                             [73] = KEY_PGUP,
                                             [75] = KEY_LEFTARROW,
                                             [77] = KEY_RIGHTARROW,
                                             [79] = KEY_END,
                                             [80] = KEY_DOWNARROW,
                                             [81] = KEY_PGDN,
                                             [82] = KEY_INS,
                                             [83] = KEY_DEL,
                                             [87] = KEY_F11};
    unsigned char key;
    int down;
    if (scancode == 0xe0 || scancode == 0xe1)
        return;
    if ((scancode & 127) == 88)
    {
        if (!(scancode & 128))
            doom_stop();
        return;
    }
    down = !(scancode & 128);
    key = (scancode & 127) == 1 ? KEY_ESCAPE : ascii[scancode & 127];
    /* Keep typed letters unchanged. Arrow movement and Space are aliases only
       during play; their releases follow the mapping chosen on key-down. */
    if (down)
    {
        if (!menuactive && gamestate == GS_LEVEL)
        {
            if (key == KEY_UPARROW)
                key = 'w';
            else if (key == KEY_DOWNARROW)
                key = 's';
            else if (key == ' ')
                key = 'e';
        }
        scancode_keys[scancode & 127] = key;
    }
    else if (scancode_keys[scancode & 127])
    {
        key = scancode_keys[scancode & 127];
        scancode_keys[scancode & 127] = 0;
    }
    if (key)
    {
        held[key] = down;
        queue_key(key, down);
    }
}
void DG_Init(void) {}
void DG_DrawFrame(void) { frames++; }
void DG_SleepMs(uint32_t ms)
{
    unsigned start = doom_platform_ticks_ms();
    do
    {
        doom_platform_pump();
        if (doom_platform_ticks_ms() - start < ms)
            __asm__ volatile("hlt");
    } while (doom_platform_ticks_ms() - start < ms);
}
uint32_t DG_GetTicksMs(void)
{
    return (suspended && !boundary_active ? suspended_at : doom_platform_ticks_ms()) -
           suspended_total;
}
int DG_GetKey(int *pressed, unsigned char *key)
{
    unsigned event;
    doom_platform_pump();
    if (key_tail == key_head)
        return 0;
    event = key_queue[key_tail];
    key_tail = (key_tail + 1) & 255;
    *pressed = !!(event & 256);
    *key = event & 255;
    return 1;
}
void DG_SetWindowTitle(const char *title)
{
    doom_platform_log(title);
    doom_platform_log("\n");
}
