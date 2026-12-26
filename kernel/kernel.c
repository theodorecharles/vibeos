#include "doom/platform.h"
#include "net/net.h"
#include "net/picture.h"
#include "audio.h"
#include "net/sshd.h"

typedef unsigned char u8;
typedef unsigned short u16;
typedef unsigned int u32;
typedef int i32;

#define NULL ((void *)0)

#define BOOTINFO_ADDR 0x5000u
#define BOOTINFO_MAGIC_VBE 0x31454256u
#define BOOTINFO_MAGIC_VGA 0x31414756u
#define MAX_SCREEN_W 1920
#define MAX_SCREEN_H 1080
#define BACKBUFFER_ADDR 0x800000u
#define SHADOWBUFFER_ADDR 0x1000000u

#define FONT_W 8
#define FONT_H 12
#define TERM_COLS 96
#define TERM_ROWS 256
#define INPUT_MAX 128

static unsigned fs_account;
#define FS_START_LBA 2048u
#define FS_VOLUME_COUNT 3u
#define FS_EXTRA_LBA 2600u
#define FS_SUPER_LBA (fs_account ? FS_EXTRA_LBA + (fs_account - 1u) * (1u + FS_DIR_SECTORS) : FS_START_LBA)
#define FS_DIR_LBA (FS_SUPER_LBA + 1u)
#define FS_DIR_SECTORS 8u
#define FS_MAX_NODES 64
#define FS_NAME_MAX 27
#define FS_LEGACY_SECTORS 8u
#define FS_SLOT_SECTORS 128u
/* Each account owns two copy-on-write banks, between DOOM and AppFS. */
#define FS_BANK_LBA 212992u
#define FS_BANK_SECTORS (FS_MAX_NODES * FS_SLOT_SECTORS)
#define FS_USER_BANK (FS_BANK_LBA + fs_account * 2u * FS_BANK_SECTORS)
/* The original volume alone may contain legacy 4 KiB file data. */
#define FS_DATA_LBA (FS_START_LBA + 1u + FS_DIR_SECTORS)
#define FS_FILE_MAX (FS_SLOT_SECTORS * 512u)
#define FS_ROOT 0
#define FS_TYPE_FILE 1
#define FS_TYPE_DIR 2

#define KEY_NONE 0
#define KEY_ENTER 1001
#define KEY_BACKSPACE 1002
#define KEY_ESC 1003
#define KEY_F1 1004
#define KEY_UP 1005
#define KEY_DOWN 1006
#define KEY_LEFT 1007
#define KEY_RIGHT 1008
#define KEY_TAB 1009
#define KEY_F2 1010
#define KEY_F3 1011
#define KEY_F4 1012
#define KEY_F5 1013
#define KEY_F6 1014
#define KEY_F7 1015
#define KEY_F8 1016
#define KEY_F9 1017
#define KEY_F10 1018
#define KEY_F11 1019
#define KEY_CLOSE 1020
#define KEY_HOME 1021
#define KEY_END 1022
#define KEY_DELETE 1023
#define KEY_PGUP 1024
#define KEY_PGDOWN 1025

#define MAX_WINDOWS 8
#define APP_TERMINAL 1
#define APP_FILES 2
#define APP_EDITOR 3
#define APP_SETTINGS 4
#define APP_SYSTEM 5
#define APP_ABOUT 6
#define APP_BROWSER 7
#define APP_DOOM 8

#define TASKBAR_H 38
#define TITLEBAR_H 24
#define WM_TOP 38
#define WM_GAP 8
#define WM_SETTINGS_COUNT 12
#define WM_FILE_ROW 18
#define WM_RESIZE_LEFT 1
#define WM_RESIZE_RIGHT 2
#define WM_RESIZE_TOP 4
#define WM_RESIZE_BOTTOM 8
#define MENU_W 220
#define MENU_H 250
#define MENU_ITEMS 16
#define DIRTY_FULL 1
#define DIRTY_CURSOR 2
#define DIRTY_MOTION 4

#define RGB(r, g, b) ((((u32)(r)) << 16) | (((u32)(g)) << 8) | ((u32)(b)))

struct FsEntry {
    u8 used;
    u8 type;
    u16 parent;
    char name[28];
    u32 size;
    u32 start_lba;
    u8 reserved[24];
} __attribute__((packed));

struct BootInfo {
    u32 magic;
    u32 framebuffer;
    u32 pitch;
    u32 width;
    u32 height;
    u32 bpp;
    u32 memory_map_count;
} __attribute__((packed));

struct Window {
    u8 used;
    u8 app;
    u8 minimized;
    u8 maximized;
    u8 closed;
    u8 snapped;
    u8 workspace;
    int x;
    int y;
    int w;
    int h;
    int restore_x;
    int restore_y;
    int restore_w;
    int restore_h;
    int min_w;
    int min_h;
    int z;
    char title[24];
};

static volatile u8 *framebuffer;
static u32 screen_w;
static u32 screen_h;
static u32 screen_pitch;
static u32 screen_bpp;
static int bytes_per_pixel;
static u32 *backbuffer;
static volatile u32 timer_ms;
static u32 memory_bytes;
static int doom_memory_ready;
static u32 frame_count, frame_time_ms, presented_kib, doom_frame_count;
static u32 doom_sample_ms, doom_sample_frames, doom_fps;
static int frame_invalid = 1;
static int desktop_gpu, gpu_paint_layer, gpu_staging_ready;
static int clip_x, clip_y, clip_right, clip_bottom;
static int paint_x, paint_y, paint_right = MAX_SCREEN_W, paint_bottom = MAX_SCREEN_H;
static int damage_x, damage_y, damage_right = MAX_SCREEN_W, damage_bottom = MAX_SCREEN_H;
static int doom_suspended, doom_windowed, doom_view_transition;
static void draw_game_window(struct Window *w);
static int keyboard_alt, keyboard_shift, keyboard_ctrl, keyboard_extended;
static void doom_launch(void);
static void activity_note(const char *message);
static void cmd_video(void);
static void cmd_perf(void);
static int pacing_bench_active(void);
static void cmd_free(void);
unsigned int platform_ticks_ms(void) { return timer_ms; }

static char term[TERM_ROWS][TERM_COLS + 1];
static int term_row;
static int term_origin;
static int term_col;
static char input[INPUT_MAX];
static int input_len;
static int input_cursor;
#define SHELL_HISTORY_MAX 16
#define SHELL_ARG_MAX 32
#define SHELL_SCRIPT_MAX 4
static char shell_history[SHELL_HISTORY_MAX][INPUT_MAX];
static int shell_history_count;
static int shell_history_position;
static char shell_history_draft[INPUT_MAX];
static char shell_scripts[SHELL_SCRIPT_MAX][FS_FILE_MAX + 1];
static int shell_script_depth;
static char shell_captures[SHELL_SCRIPT_MAX + 1][FS_FILE_MAX + 1];
static int shell_capture_depth;
static char *shell_output_capture;
static u32 shell_output_size;
static int shell_output_overflow;
static int login_active, keyboard_caps, lock_requested;
static int login_pointer(int x, int y, int pressed);
static int app_menu_open;
static int tray_open;
static int menu_index;
static int menu_scroll;
static char menu_search[24];
static int current_workspace;
static int switch_order[MAX_WINDOWS], switch_count, switch_position;
static struct Window windows[MAX_WINDOWS];
static int active_window;
static int next_z;
static int cwd_node;
static int files_dir;
static int files_selection;
static int editor_node;
static int editor_len;
static int editor_cursor;
static int editor_preferred_col = -1;
static int editor_dirty;
static char editor_path[128];
static char editor_buf[FS_FILE_MAX + 1];
static char desktop_clipboard[FS_FILE_MAX + 1];
static int editor_anchor = -1;
static int editor_scroll_row;
static int editor_follow_cursor = 1;
static int editor_finding, find_selected;
static char editor_find[64];
static int term_scroll_rows;
static const char *editor_status;
/* A decision stays attached to the editor when the user switches windows. */
#define EDITOR_NO_ACTION -2
#define EDITOR_CLOSE -1
static int editor_pending = EDITOR_NO_ACTION;
static int editor_choice;
struct EditSnapshot {
    char text[FS_FILE_MAX + 1];
    int cursor;
    int anchor;
};
#define EDIT_HISTORY 6
static struct EditSnapshot editor_history[EDIT_HISTORY];
static int edit_first, edit_count, edit_position;
static char editor_saved_text[FS_FILE_MAX + 1];
static char editor_disk_text[FS_FILE_MAX + 1];
static int settings_selection;
static int setting_accent;
static int setting_wallpaper;
static int setting_shadows = 1;
static int setting_edge_snap = 1;
static int fs_verify_writes;
static u32 fs_write_ops, fs_read_ops;
static int fs_verify_sector_written(u32 lba, const void *expected);
#if !__STDC_HOSTED__
static int a11y_high_contrast, a11y_bold_text, a11y_reduced_motion;
static int a11y_sticky_keys, a11y_sticky_shift, a11y_sticky_ctrl, a11y_sticky_alt;
static int studio_opening;
static void studio_reset_to_help(void);
static void studio_open(int which);
static void dmesg_log(const char *msg);
static int klog_format_proc(char *buf, int cap, int min_level, int tag_filter);
static int telem_format_proc(char *buf, int cap);
static int mixer_proc_format(char *buf, int cap);
static int vpkg_proc_format(char *buf, int cap);
static void klog_emit(int level, int tag, const char *msg);
static void klog_shell_cmd(int argc, char **argv);
static void telemetry_shell_cmd(int argc, char **argv);
static void debug_shell_cmd(int argc, char **argv);
static void theme_shell_cmd(int argc, char **argv);
static void font_shell_cmd(int argc, char **argv);
static void wallpaper_shell_cmd(int argc, char **argv);
static void mixer_shell_cmd(int argc, char **argv);
static void vpkg_shell_cmd(int argc, char **argv);
static void cmd_sshd(int argc, char **argv);
#endif
static int wm_desktop_mask;
static int files_scroll;
static int drag_edges;
static int wm_last_title_window = -1;
static u32 wm_last_title_time;
static int wm_last_title_x;
static int wm_last_title_y;
static int mouse_x;
static int mouse_y;
static int cursor_dirty_x;
static int cursor_dirty_y;
static int cursor_drawn_x, cursor_drawn_y;
static int mouse_buttons;
static int mouse_prev_buttons;
static int mouse_packet_index;
static u8 mouse_packet[4];
static int mouse_has_wheel;
static int ui_hover_x = -1;
static int ui_hover_y = -1;
static u32 ui_blink_ms __attribute__((unused));
static int drag_window;
static int drag_mode;
static int snap_preview;
static int drag_origin_x;
static int drag_origin_y;
static int drag_start_x;
static int drag_start_y;
static int drag_start_w;
static int drag_start_h;
static struct FsEntry fs_dir[FS_MAX_NODES];
static u8 sector_buf[512];
static u8 file_buf[FS_FILE_MAX + 1];

static inline void outb(u16 port, u8 value)
{
    __asm__ volatile ("outb %0, %1" : : "a"(value), "Nd"(port));
}

static inline u8 inb(u16 port)
{
    u8 value;
    __asm__ volatile ("inb %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outw(u16 port, u16 value)
{
    __asm__ volatile ("outw %0, %1" : : "a"(value), "Nd"(port));
}

static inline u16 inw(u16 port)
{
    u16 value;
    __asm__ volatile ("inw %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline u32 inl(u16 port)
{
    u32 value;
    __asm__ volatile ("inl %1, %0" : "=a"(value) : "Nd"(port));
    return value;
}

static inline void outl(u16 port, u32 value)
{
    __asm__ volatile ("outl %0, %1" : : "a"(value), "Nd"(port));
}

/* VMware absolute mouse (also emulated by QEMU -device vmmouse).
   Gives host-locked absolute coordinates so guest and host cursors
   always line up edge-to-edge. Falls back to relative PS/2. */
#define VMMOUSE_PORT 0x5658u
#define VMMOUSE_MAGIC 0x564D5868u
#define VMMOUSE_CMD_DATA 39u
#define VMMOUSE_CMD_STATUS 40u
#define VMMOUSE_CMD_COMMAND 41u
#define VMMOUSE_SUB_ENABLE 0x45414552u
#define VMMOUSE_SUB_DISABLE 0x000000F5u
#define VMMOUSE_SUB_REQ_ABS 0x53424152u
#define VMMOUSE_SUB_REQ_REL 0x4C455252u
#define VMMOUSE_VERSION_ID 0x3442554Au
#define VMMOUSE_ERROR 0xFFFF0000u
#define VMMOUSE_REL_FLAG 0x00010000u
static int vmmouse_present;

static void vmmouse_init(void);
static void serial_puts(const char *s);

static u32 vmware_call(u32 cmd, u32 arg, u32 *bx_out, u32 *cx_out, u32 *dx_out)
{
    u32 ax = VMMOUSE_MAGIC, bx = arg, cx = cmd, dx = VMMOUSE_PORT;
    __asm__ volatile ("inl %%dx, %%eax"
                      : "+a"(ax), "+b"(bx), "+c"(cx), "+d"(dx) : : "memory", "cc");
    if (bx_out) *bx_out = bx;
    if (cx_out) *cx_out = cx;
    if (dx_out) *dx_out = dx;
    return ax;
}

static void vmmouse_init(void)
{
    u32 status, version, bx, cx, dx;
    vmmouse_present = 0;
    /* Enable, then expect version ID back. Any error means no device. */
    vmware_call(VMMOUSE_CMD_COMMAND, VMMOUSE_SUB_ENABLE, NULL, NULL, NULL);
    status = vmware_call(VMMOUSE_CMD_STATUS, 0, NULL, NULL, NULL);
    if ((status & VMMOUSE_ERROR) == VMMOUSE_ERROR || (status & 0xFFFFu) == 0) return;
    version = vmware_call(VMMOUSE_CMD_DATA, 1, &bx, &cx, &dx);
    if (version != VMMOUSE_VERSION_ID) {
        vmware_call(VMMOUSE_CMD_COMMAND, VMMOUSE_SUB_DISABLE, NULL, NULL, NULL);
        return;
    }
    vmware_call(VMMOUSE_CMD_COMMAND, VMMOUSE_SUB_REQ_ABS, NULL, NULL, NULL);
    vmmouse_present = 1;
    serial_puts("vmmouse absolute pointer enabled\n");
}

static void io_wait(void)
{
    outb(0x80, 0);
}

static void k_memset(void *dst, u8 value, u32 count)
{
    u8 *p = (u8 *)dst;
    /* Fast path: align then bulk-store dwords. */
    while (count && ((__UINTPTR_TYPE__)p & 3u)) {
        *p++ = value;
        count--;
    }
    if (count >= 4) {
        u32 quad = (u32)value | ((u32)value << 8) | ((u32)value << 16) | ((u32)value << 24);
        u32 *wp = (u32 *)p;
        u32 words = count >> 2;
        __asm__ volatile ("rep stosl" : "+D"(wp), "+c"(words) : "a"(quad) : "memory");
        p = (u8 *)wp;
        count &= 3u;
    }
    while (count--) {
        *p++ = value;
    }
}

static void k_memcpy(void *dst, const void *src, u32 count)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
    if (count >= 4 && !((__UINTPTR_TYPE__)d & 3u) && !((__UINTPTR_TYPE__)s & 3u)) {
        u32 *dw = (u32 *)d;
        const u32 *sw = (const u32 *)s;
        u32 words = count >> 2;
        __asm__ volatile ("rep movsl" : "+D"(dw), "+S"(sw), "+c"(words) : : "memory");
        d = (u8 *)dw;
        s = (const u8 *)sw;
        count &= 3u;
    }
    if (count >= 1 && !(((__UINTPTR_TYPE__)d ^ (__UINTPTR_TYPE__)s) & 1u)) {
        /* Fall back to fast byte-string ops; rep movsb is microcoded. */
        __asm__ volatile ("rep movsb" : "+D"(d), "+S"(s), "+c"(count) : : "memory");
        return;
    }
    while (count--) {
        *d++ = *s++;
    }
}

static int k_strlen(const char *s)
{
    int n = 0;
    while (s[n]) {
        n++;
    }
    return n;
}

static char upper_char(char c)
{
    if (c >= 'a' && c <= 'z') {
        return (char)(c - 32);
    }
    return c;
}

static int str_eq_ci(const char *a, const char *b)
{
    while (*a && *b) {
        if (upper_char(*a) != upper_char(*b)) {
            return 0;
        }
        a++;
        b++;
    }
    return *a == 0 && *b == 0;
}

static int name_eq(const char *a, const char *b)
{
    return str_eq_ci(a, b);
}

static void str_copy(char *dst, const char *src, int max)
{
    int i = 0;
    if (max <= 0) {
        return;
    }
    while (i < max - 1 && src[i]) {
        dst[i] = src[i];
        i++;
    }
    dst[i] = 0;
}

static void append_str(char *dst, int max, const char *src)
{
    int i = k_strlen(dst);
    int j = 0;
    while (i < max - 1 && src[j]) {
        dst[i++] = src[j++];
    }
    dst[i] = 0;
}

static void append_u32(char *dst, int max, u32 value)
{
    char tmp[12];
    int n = 0;
    if (value == 0) {
        append_str(dst, max, "0");
        return;
    }
    while (value && n < 11) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        char c[2];
        c[0] = tmp[--n];
        c[1] = 0;
        append_str(dst, max, c);
    }
}

static void serial_init(void)
{
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x80);
    outb(0x3F8 + 0, 0x03);
    outb(0x3F8 + 1, 0x00);
    outb(0x3F8 + 3, 0x03);
    outb(0x3F8 + 2, 0xC7);
    outb(0x3F8 + 4, 0x0B);
}

static int serial_ready(void)
{
    return inb(0x3F8 + 5) & 0x20;
}

static void serial_putc(char c)
{
    int guard = 100000;
    while (!serial_ready() && guard--) {
    }
    outb(0x3F8, (u8)c);
}

static void serial_puts(const char *s)
{
    while (*s) {
        if (*s == '\n') {
            serial_putc('\r');
        }
        serial_putc(*s++);
    }
}

static void serial_put_u32(u32 value)
{
    char tmp[12];
    int n = 0;
    if (value == 0) {
        serial_putc('0');
        return;
    }
    while (value && n < 11) {
        tmp[n++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (n > 0) {
        serial_putc(tmp[--n]);
    }
}

struct IdtGate { u16 low, selector; u8 zero, flags; u16 high; } __attribute__((packed));
struct IdtPointer { u16 size; u32 address; } __attribute__((packed));
struct MemoryRange { unsigned long long base, size; u32 type, attributes; } __attribute__((packed));
static struct IdtGate idt[256];
extern void irq_timer_stub(void);
extern void exception_stub(void);
static void job_install(void);

void timer_interrupt(void)
{
    timer_ms++;
    audio_tick(timer_ms);
    outb(0x20, 0x20);
}

void kernel_fault(void)
{
    serial_puts("\nKERNEL FAULT: CPU exception; halted.\n");
    for (;;) __asm__ volatile ("cli; hlt");
}

static void interrupts_init(void)
{
    for (int i = 0; i < 256; i++) {
        u32 handler = (u32)exception_stub;
        idt[i] = (struct IdtGate){handler & 0xffff, 8, 0, 0x8e, handler >> 16};
    }
    u32 handler = (u32)irq_timer_stub;
    idt[32] = (struct IdtGate){handler & 0xffff, 8, 0, 0x8e, handler >> 16};
    job_install();
    struct IdtPointer ptr = {sizeof(idt) - 1, (u32)idt};
    __asm__ volatile ("lidt %0" : : "m"(ptr));
    outb(0x20, 0x11); io_wait(); outb(0xa0, 0x11); io_wait();
    outb(0x21, 0x20); io_wait(); outb(0xa1, 0x28); io_wait();
    outb(0x21, 4); io_wait(); outb(0xa1, 2); io_wait();
    outb(0x21, 1); io_wait(); outb(0xa1, 1); io_wait();
    outb(0x21, 0xfe); outb(0xa1, 0xff); /* Timer IRQ only, PS/2 drained in event loop. */
    outb(0x43, 0x34); outb(0x40, 1193 & 255); outb(0x40, 1193 >> 8);
    __asm__ volatile ("sti");
    serial_puts("PIT 1000 Hz; timer interrupts and idle halt enabled\n");
}

/* Every fixed arena must fit in one usable E820 range, with no conflicting
 * reserved entries. Treat malformed or truncated maps conservatively. */
static int memory_range_usable(const struct MemoryRange *ranges, u32 count, u32 lo, u32 hi)
{
    if (count > 64 || lo >= hi) return 0;
    int covered = 0;
    for (u32 i = 0; i < count; ++i) {
        unsigned long long base = ranges[i].base, size = ranges[i].size;
        if (!size || base >= hi) continue;
        if (base + size < base) return 0;
        if (ranges[i].type == 1) {
            if (base <= lo && base + size >= hi) covered = 1;
        } else if (base + size > lo) return 0;
    }
    return covered;
}

static int memory_usable(u32 lo, u32 hi)
{
    const struct BootInfo *boot = (const struct BootInfo *)BOOTINFO_ADDR;
    return memory_range_usable((const struct MemoryRange *)0x6000, boot->memory_map_count, lo, hi);
}

static void memory_init(void)
{
    const struct BootInfo *boot = (const struct BootInfo *)BOOTINFO_ADDR;
    const struct MemoryRange *ranges = (const struct MemoryRange *)0x6000;
    unsigned long long total = 0;
    for (u32 i = 0; i < boot->memory_map_count && i < 64; i++)
        if (ranges[i].type == 1) total += ranges[i].size;
    gpu_staging_ready = memory_usable(0x07000000, 0x07800000);
    if (memory_usable(0x06000000, 0x06800000)) picture_enable();
    doom_memory_ready = memory_usable(0x02000000, 0x06000000);
    memory_bytes = total > 0xffffffffULL ? 0xffffffffu : (u32)total;
    serial_puts("E820 usable memory MiB: "); serial_put_u32(memory_bytes / 1048576); serial_puts("\n");
}

static void damage_rect(int x, int y, int w, int h)
{
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    int right = x + w, bottom = y + h;
    if (right > (int)screen_w) right = (int)screen_w;
    if (bottom > (int)screen_h) bottom = (int)screen_h;
    if (x < damage_x) damage_x = x;
    if (y < damage_y) damage_y = y;
    if (right > damage_right) damage_right = right;
    if (bottom > damage_bottom) damage_bottom = bottom;
}

static void damage_all(void)
{
    /* Replace old bounds when booting or resizing to a smaller scanout.
     * A GPU texture upload must fit the current resource exactly. */
    damage_x = damage_y = 0;
    damage_right = screen_w;
    damage_bottom = screen_h;
}

static void graphics_reset_clip(void)
{
    clip_x = paint_x; clip_y = paint_y;
    clip_right = paint_right < (int)screen_w ? paint_right : (int)screen_w;
    clip_bottom = paint_bottom < (int)screen_h ? paint_bottom : (int)screen_h;
}

static void graphics_set_clip(int x, int y, int w, int h)
{
    graphics_reset_clip();
    if (x > clip_x) clip_x = x;
    if (y > clip_y) clip_y = y;
    if (x + w < clip_right) clip_right = x + w;
    if (y + h < clip_bottom) clip_bottom = y + h;
}

static void graphics_init(void)
{
    struct BootInfo *boot = (struct BootInfo *)BOOTINFO_ADDR;
    framebuffer = (volatile u8 *)0xA0000;
    screen_w = 320;
    screen_h = 200;
    screen_pitch = 320;
    screen_bpp = 8;
    bytes_per_pixel = 1;
    backbuffer = (u32 *)BACKBUFFER_ADDR;

    if ((boot->magic == BOOTINFO_MAGIC_VBE || boot->magic == BOOTINFO_MAGIC_VGA) &&
        boot->framebuffer && boot->width && boot->height && boot->pitch && boot->bpp) {
        framebuffer = (volatile u8 *)boot->framebuffer;
        screen_w = boot->width;
        screen_h = boot->height;
        screen_pitch = boot->pitch;
        screen_bpp = boot->bpp;
        bytes_per_pixel = (screen_bpp + 7u) / 8u;
        if (bytes_per_pixel <= 0) {
            bytes_per_pixel = 1;
        }
    }
    if (screen_w > MAX_SCREEN_W) {
        screen_w = MAX_SCREEN_W;
    }
    if (screen_h > MAX_SCREEN_H) {
        screen_h = MAX_SCREEN_H;
    }

    graphics_reset_clip();
    mouse_x = (int)(screen_w / 2u);
    mouse_y = (int)(screen_h / 2u);
    drag_window = -1;

    serial_puts("Graphics ");
    serial_put_u32(screen_w);
    serial_putc('x');
    serial_put_u32(screen_h);
    serial_putc('x');
    serial_put_u32(screen_bpp);
    serial_puts(" buffered\n");
}

static int ata_wait_ready(void)
{
    int guard = 1000000;
    u8 status;
    do {
        status = inb(0x1F7);
        if (status & 0x01) {
            return 0;
        }
        if (!(status & 0x80) && (status & 0x08)) {
            return 1;
        }
    } while (guard--);
    return 0;
}

static int ata_wait_not_busy(void)
{
    int guard = 1000000;
    while ((inb(0x1F7) & 0x80) && guard--) {
    }
    return guard > 0;
}

static int ata_read_sectors(u32 lba, unsigned sectors, void *buffer)
{
    u16 *words = (u16 *)buffer;
    if (!sectors || sectors > 128 || !ata_wait_not_busy()) {
        return 0;
    }
    outb(0x1F6, (u8)(0xE0 | ((lba >> 24) & 0x0F)));
    io_wait();
    outb(0x1F2, (u8)sectors);
    outb(0x1F3, (u8)(lba & 0xFF));
    outb(0x1F4, (u8)((lba >> 8) & 0xFF));
    outb(0x1F5, (u8)((lba >> 16) & 0xFF));
    outb(0x1F7, 0x20);
    for (unsigned i = 0; i < sectors; i++) {
        if (!ata_wait_ready()) return 0;
        u32 count = 256;
        __asm__ volatile ("rep insw" : "+D"(words), "+c"(count) : "d"((u16)0x1f0) : "memory");
    }
    return 1;
}

static int ata_read_sector(u32 lba, void *buffer) { return ata_read_sectors(lba, 1, buffer); }

static int ata_write_data_sector(u32 lba, const void *buffer)
{
    const u16 *words = (const u16 *)buffer;
    if (!ata_wait_not_busy()) {
        return 0;
    }
    outb(0x1F6, (u8)(0xE0 | ((lba >> 24) & 0x0F)));
    io_wait();
    outb(0x1F2, 1);
    outb(0x1F3, (u8)(lba & 0xFF));
    outb(0x1F4, (u8)((lba >> 8) & 0xFF));
    outb(0x1F5, (u8)((lba >> 16) & 0xFF));
    outb(0x1F7, 0x30);
    if (!ata_wait_ready()) {
        return 0;
    }
    u32 count = 256;
    __asm__ volatile ("rep outsw" : "+S"(words), "+c"(count) : "d"((u16)0x1f0) : "memory");
    /* Wait out the transfer before issuing a subsequent command. */
    for (int i = 0; i < 4; i++) (void)inb(0x3f6);
    return ata_wait_not_busy() && !(inb(0x1f7) & 0x21);
}

static int ata_flush(void)
{
    if (!ata_wait_not_busy()) return 0;
    outb(0x1f7, 0xe7);
    for (int i = 0; i < 4; i++) (void)inb(0x3f6);
    return ata_wait_not_busy() && !(inb(0x1f7) & 0x21);
}

static int ata_write_sector(u32 lba, const void *buffer)
{
    return ata_write_data_sector(lba, buffer) && ata_flush();
}

static int fs_flush_dir(void)
{
    u8 *raw = (u8 *)fs_dir;
    for (u32 s = 0; s < FS_DIR_SECTORS; s++) {
        if (!ata_write_sector(FS_DIR_LBA + s, raw + s * 512)) {
            return 0;
        }
    }
    return 1;
}

static int fs_load_dir(void)
{
    u8 *raw = (u8 *)fs_dir;
    for (u32 s = 0; s < FS_DIR_SECTORS; s++) {
        if (!ata_read_sector(FS_DIR_LBA + s, raw + s * 512)) {
            return 0;
        }
    }
    return 1;
}

/* Only the sector containing this entry changes. Until this write, readers
 * and a cold boot see the previous metadata and its complete payload. */
static int fs_commit_entry(int slot, struct FsEntry previous)
{
    u32 sector = (u32)slot * sizeof(struct FsEntry) / 512;
    if (ata_write_sector(FS_DIR_LBA + sector, (const u8 *)fs_dir + sector * 512))
        return 1;
    fs_dir[slot] = previous;
    return 0;
}

static int fs_valid_name(const char *name)
{
    int n = k_strlen(name);
    if (n <= 0 || n > FS_NAME_MAX) {
        return 0;
    }
    if (str_eq_ci(name, ".") || str_eq_ci(name, "..")) {
        return 0;
    }
    for (int i = 0; i < n; i++) {
        char c = name[i];
        if (c == '/' || c == '\\' || c == ':' || c == '*') {
            return 0;
        }
    }
    return 1;
}

static int fs_find_child(int parent, const char *name)
{
    if (parent < 0 || parent >= FS_MAX_NODES || !fs_dir[parent].used ||
        fs_dir[parent].type != FS_TYPE_DIR) {
        return -1;
    }
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used && fs_dir[i].parent == (u16)parent && name_eq(fs_dir[i].name, name)) {
            return i;
        }
    }
    return -1;
}

static int fs_free_slot(void)
{
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used) {
            return i;
        }
    }
    return -1;
}

static int fs_is_dir(int node)
{
    return node >= 0 && node < FS_MAX_NODES && fs_dir[node].used &&
           fs_dir[node].type == FS_TYPE_DIR;
}

static int fs_is_file(int node)
{
    return node >= 0 && node < FS_MAX_NODES && fs_dir[node].used &&
           fs_dir[node].type == FS_TYPE_FILE;
}

static int fs_resolve_from(const char *path, int start)
{
    int node = path && path[0] == '/' ? FS_ROOT : start;
    const char *p = path;
    char part[FS_NAME_MAX + 1];

    if (!path || !*path) {
        return node;
    }
    while (*p == '/') {
        p++;
    }
    if (!*p) {
        return FS_ROOT;
    }
    while (*p) {
        int n = 0;
        while (*p && *p != '/') {
            if (n >= FS_NAME_MAX) return -1;
            part[n++] = *p;
            p++;
        }
        part[n] = 0;
        while (*p == '/') {
            p++;
        }
        if (!part[0] || str_eq_ci(part, ".")) {
            continue;
        }
        if (str_eq_ci(part, "..")) {
            node = fs_dir[node].parent;
            continue;
        }
        if (!fs_is_dir(node)) {
            return -1;
        }
        node = fs_find_child(node, part);
        if (node < 0) {
            return -1;
        }
    }
    return node;
}

static int fs_resolve(const char *path)
{
    return fs_resolve_from(path, cwd_node);
}

static int fs_parent_and_name(const char *path, int *parent_out, char *name_out, int name_max)
{
    int node = path && path[0] == '/' ? FS_ROOT : cwd_node;
    const char *p = path;
    char part[FS_NAME_MAX + 1];

    if (!path || !*path) {
        return 0;
    }
    while (*p == '/') {
        p++;
    }
    while (*p) {
        int n = 0;
        int last;
        while (*p && *p != '/') {
            if (n >= FS_NAME_MAX) return 0;
            part[n++] = *p;
            p++;
        }
        part[n] = 0;
        while (*p == '/') {
            p++;
        }
        last = *p == 0;
        if (!part[0] || str_eq_ci(part, ".")) {
            if (last) {
                return 0;
            }
            continue;
        }
        if (str_eq_ci(part, "..")) {
            if (last) {
                return 0;
            }
            node = fs_dir[node].parent;
            continue;
        }
        if (last) {
            if (!fs_valid_name(part) || !fs_is_dir(node)) {
                return 0;
            }
            *parent_out = node;
            str_copy(name_out, part, name_max);
            return 1;
        }
        node = fs_find_child(node, part);
        if (!fs_is_dir(node)) {
            return 0;
        }
    }
    return 0;
}

static int fs_create_node(int parent, const char *name, int type)
{
    int slot;
    if (!fs_is_dir(parent) || !fs_valid_name(name) || fs_find_child(parent, name) >= 0) {
        return -1;
    }
    slot = fs_free_slot();
    if (slot < 0) {
        return -1;
    }
    k_memset(&fs_dir[slot], 0, sizeof(struct FsEntry));
    fs_dir[slot].used = 1;
    fs_dir[slot].type = (u8)type;
    fs_dir[slot].parent = (u16)parent;
    str_copy(fs_dir[slot].name, name, sizeof(fs_dir[slot].name));
    fs_dir[slot].start_lba = FS_DATA_LBA + ((u32)slot * FS_LEGACY_SECTORS);
    fs_dir[slot].size = 0;
    return slot;
}

static int fs_mkdir_path(const char *path)
{
    int parent;
    char name[FS_NAME_MAX + 1];
    int slot;
    if (!fs_parent_and_name(path, &parent, name, sizeof(name))) {
        return 0;
    }
    slot = fs_create_node(parent, name, FS_TYPE_DIR);
    return slot >= 0 && fs_commit_entry(slot, (struct FsEntry){0});
}

static int fs_write_node(int slot, const u8 *data, u32 size)
{
    if (!fs_is_file(slot) || size > FS_FILE_MAX) {
        return 0;
    }
    struct FsEntry previous = fs_dir[slot];
    u32 bank = FS_USER_BANK + (u32)slot * FS_SLOT_SECTORS;
    if (bank == previous.start_lba) bank += FS_BANK_SECTORS;
    for (u32 offset = 0; offset < size; offset += 512) {
        const u8 *block = data + offset;
        if (size - offset < 512) {
            k_memset(sector_buf, 0, sizeof(sector_buf));
            k_memcpy(sector_buf, block, size - offset);
            block = sector_buf;
        }
        if (!ata_write_data_sector(bank + offset / 512, block)) return 0;
    }
    if (size && !ata_flush()) return 0;
    fs_write_ops++;
    if (fs_verify_writes && size) {
        for (u32 offset = 0; offset < size; offset += 512) {
            const u8 *block = data + offset;
            if (size - offset < 512) {
                k_memset(sector_buf, 0, sizeof(sector_buf));
                k_memcpy(sector_buf, block, size - offset);
                block = sector_buf;
            }
            if (!fs_verify_sector_written(bank + offset / 512, block)) return 0;
        }
    }
    fs_dir[slot].start_lba = bank;
    fs_dir[slot].size = size;
    return fs_commit_entry(slot, previous);
}

static int fs_write_file(const char *path, const u8 *data, u32 size)
{
    int parent;
    int slot;
    char name[FS_NAME_MAX + 1];
    if (size > FS_FILE_MAX || !fs_parent_and_name(path, &parent, name, sizeof(name))) {
        return 0;
    }
    slot = fs_find_child(parent, name);
    int created = slot < 0;
    if (created) {
        slot = fs_create_node(parent, name, FS_TYPE_FILE);
        if (slot < 0) {
            return 0;
        }
    }
    if (!fs_is_file(slot)) {
        return 0;
    }
    if (fs_write_node(slot, data, size)) return 1;
    if (created) fs_dir[slot] = (struct FsEntry){0};
    return 0;
}

static int fs_read_node(int slot, u8 *out, u32 max, u32 *size_out)
{
    u32 size;
    if (!fs_is_file(slot)) {
        return 0;
    }
    size = fs_dir[slot].size;
    if (size > max) {
        return 0;
    }
    for (u32 offset = 0; offset < size; offset += 512) {
        u32 chunk = size - offset < 512 ? size - offset : 512;
        if (!ata_read_sector(fs_dir[slot].start_lba + offset / 512, sector_buf)) return 0;
        k_memcpy(out + offset, sector_buf, chunk);
    }
    if (size_out) {
        *size_out = size;
    }
    return 1;
}

static int fs_read_file(const char *path, u8 *out, u32 max, u32 *size_out)
{
    return fs_read_node(fs_resolve(path), out, max, size_out);
}

static int fs_child_count(int dir)
{
    int count = 0;
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used && i != dir && fs_dir[i].parent == (u16)dir) {
            count++;
        }
    }
    return count;
}

static __attribute__((unused)) int fs_nth_child(int dir, int index)
{
    int count = 0;
    if (!fs_is_dir(dir)) {
        return -1;
    }
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used && i != dir && fs_dir[i].parent == (u16)dir) {
            if (count == index) {
                return i;
            }
            count++;
        }
    }
    return -1;
}

static int fs_parent_dir(int node)
{
    if (node <= FS_ROOT || node >= FS_MAX_NODES || !fs_dir[node].used) {
        return FS_ROOT;
    }
    return fs_dir[node].parent;
}

static int fs_touch_file(const char *path)
{
    int node = fs_resolve(path);
    if (fs_is_file(node)) {
        return 1;
    }
    return fs_write_file(path, (const u8 *)"", 0);
}

static int fs_delete(const char *path)
{
    int slot = fs_resolve(path);
    if (!fs_is_file(slot)) {
        return 0;
    }
    struct FsEntry previous = fs_dir[slot];
    fs_dir[slot] = (struct FsEntry){0};
    return fs_commit_entry(slot, previous);
}

static int fs_rmdir_path(const char *path)
{
    int slot = fs_resolve(path);
    if (slot <= FS_ROOT || !fs_is_dir(slot) || fs_child_count(slot) > 0) {
        return 0;
    }
    struct FsEntry previous = fs_dir[slot];
    fs_dir[slot] = (struct FsEntry){0};
    return fs_commit_entry(slot, previous);
}

static int fs_is_descendant(int node, int parent)
{
    while (node != FS_ROOT) {
        if (node == parent) {
            return 1;
        }
        node = fs_dir[node].parent;
    }
    return parent == FS_ROOT;
}

static int fs_rename(const char *old_path, const char *new_path)
{
    int slot = fs_resolve(old_path);
    int parent;
    char name[FS_NAME_MAX + 1];
    if (slot <= FS_ROOT || !fs_parent_and_name(new_path, &parent, name, sizeof(name)) ||
        fs_find_child(parent, name) >= 0) {
        return 0;
    }
    if (fs_is_dir(slot) && fs_is_descendant(parent, slot)) {
        return 0;
    }
    struct FsEntry previous = fs_dir[slot];
    fs_dir[slot].parent = (u16)parent;
    str_copy(fs_dir[slot].name, name, sizeof(fs_dir[slot].name));
    return fs_commit_entry(slot, previous);
}

static void fs_path_for_node(int node, char *out, int max)
{
    int stack[16];
    int count = 0;
    out[0] = 0;
    if (node <= FS_ROOT || !fs_dir[node].used) {
        str_copy(out, "/", max);
        return;
    }
    while (node != FS_ROOT && count < 16 && fs_dir[node].used) {
        stack[count++] = node;
        node = fs_dir[node].parent;
    }
    if (count == 0) {
        str_copy(out, "/", max);
        return;
    }
    for (int i = count - 1; i >= 0; i--) {
        append_str(out, max, "/");
        append_str(out, max, fs_dir[stack[i]].name);
    }
}

static int fs_seed_dir(int parent, const char *name)
{
    int slot = fs_find_child(parent, name);
    if (slot >= 0) {
        return slot;
    }
    slot = fs_create_node(parent, name, FS_TYPE_DIR);
    if (slot < 0 || !fs_commit_entry(slot, (struct FsEntry){0})) return -1;
    return slot;
}

static int fs_format(void)
{
    if (fs_account >= FS_VOLUME_COUNT) return 0;
    const char *readme = "VibeOS filesystem hierarchy. Try TREE, LS /, CD /home/user, EDIT /home/user/notes.txt.";
    const char *welcome = "Welcome to VibeOS. Press F1 for apps. Use Files and Editor for GUI work.";
    const char *notes = "This file lives in /home/user.\nUse EDIT /home/user/notes.txt or open it from Files.";
    const char *conf = "accent=blue\nwallpaper=teal\n";
    int bin;
    int home;
    int user;
    int etc;
    int apps;
    int docs;
    k_memset(fs_dir, 0, sizeof(fs_dir));
    fs_dir[FS_ROOT].used = 1;
    fs_dir[FS_ROOT].type = FS_TYPE_DIR;
    fs_dir[FS_ROOT].parent = FS_ROOT;
    str_copy(fs_dir[FS_ROOT].name, "", sizeof(fs_dir[FS_ROOT].name));
    fs_dir[FS_ROOT].start_lba = FS_DATA_LBA;
    if (!fs_flush_dir()) return 0;
    bin = fs_seed_dir(FS_ROOT, "bin");
    home = fs_seed_dir(FS_ROOT, "home");
    etc = fs_seed_dir(FS_ROOT, "etc");
    apps = fs_seed_dir(FS_ROOT, "apps");
    docs = fs_seed_dir(FS_ROOT, "docs");
    user = fs_seed_dir(home, "user");
    if (bin < 0 || home < 0 || etc < 0 || apps < 0 || docs < 0 || user < 0) return 0;
    if (!fs_write_file("/README.TXT", (const u8 *)readme, (u32)k_strlen(readme))) return 0;
    if (!fs_write_file("/WELCOME.TXT", (const u8 *)welcome, (u32)k_strlen(welcome))) return 0;
    if (!fs_write_file("/home/user/notes.txt", (const u8 *)notes, (u32)k_strlen(notes))) return 0;
    if (!fs_write_file("/etc/settings.conf", (const u8 *)conf, (u32)k_strlen(conf))) return 0;
    if (!fs_write_file("/apps/editor.app", (const u8 *)"Text Editor", 11)) return 0;
    if (!fs_write_file("/apps/files.app", (const u8 *)"Files", 5)) return 0;
    if (!fs_write_file("/apps/settings.app", (const u8 *)"Settings", 8)) return 0;
    k_memset(sector_buf, 0, sizeof(sector_buf));
    sector_buf[0] = 'V';
    sector_buf[1] = 'I';
    sector_buf[2] = 'B';
    sector_buf[3] = 'E';
    sector_buf[4] = 'F';
    sector_buf[5] = 'S';
    sector_buf[6] = '2';
    sector_buf[7] = 0;
    sector_buf[8] = 2;
    return ata_write_sector(FS_SUPER_LBA, sector_buf);
}

static int fs_directory_valid(void)
{
    if (!fs_is_dir(FS_ROOT) || fs_dir[FS_ROOT].parent != FS_ROOT) return 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        struct FsEntry *e = &fs_dir[i];
        if (!e->used) continue;
        if ((!fs_is_dir(i) && !fs_is_file(i)) || e->name[FS_NAME_MAX] ||
            !fs_valid_name(e->name) || !fs_is_dir(e->parent)) return 0;
        if (fs_is_file(i)) {
            u32 legacy = FS_DATA_LBA + (u32)i * FS_LEGACY_SECTORS;
            u32 bank = FS_USER_BANK + (u32)i * FS_SLOT_SECTORS;
            if (e->start_lba == legacy) {
                if ((fs_account && e->size) || e->size > FS_LEGACY_SECTORS * 512) return 0;
            } else if ((e->start_lba != bank && e->start_lba != bank + FS_BANK_SECTORS) ||
                       e->size > FS_FILE_MAX) return 0;
        }
        int parent = e->parent;
        for (int n = 0; parent != FS_ROOT; n++) {
            if (n >= FS_MAX_NODES || !fs_is_dir(parent)) return 0;
            parent = fs_dir[parent].parent;
        }
    }
    return 1;
}

static int fs_mount(void)
{
    k_memset(fs_dir, 0, sizeof(fs_dir));
    if (fs_account >= FS_VOLUME_COUNT) return 0;
    if (!ata_read_sector(FS_SUPER_LBA, sector_buf)) {
        return 0;
    }
    if (sector_buf[0] != 'V' || sector_buf[1] != 'I' || sector_buf[2] != 'B' ||
        sector_buf[3] != 'E' || sector_buf[4] != 'F' || sector_buf[5] != 'S' ||
        sector_buf[6] != '2') {
        /* Only initialize a blank volume. Preserve unknown or damaged data. */
        for (u32 i = 0; i < sizeof(sector_buf); i++) if (sector_buf[i]) return 0;
        for (u32 sec = 0; sec < FS_DIR_SECTORS; sec++) {
            if (!ata_read_sector(FS_DIR_LBA + sec, sector_buf)) return 0;
            for (u32 i = 0; i < sizeof(sector_buf); i++) if (sector_buf[i]) return 0;
        }
        if (!fs_format()) { k_memset(fs_dir, 0, sizeof(fs_dir)); return 0; }
    }
    if (!fs_load_dir() || !fs_directory_valid()) {
        k_memset(fs_dir, 0, sizeof(fs_dir));
        return 0;
    }
    cwd_node = FS_ROOT;
    files_dir = FS_ROOT;
    files_selection = 0;
    editor_node = -1;
    editor_len = 0;
    editor_cursor = 0;
    editor_dirty = 0;
    editor_path[0] = 0;
    editor_buf[0] = 0;
    return 1;
}

#include "storage_check.inc"

static void clipboard_set(const char *text, int length)
{
    if (length < 0) length = 0;
    if (length > (int)FS_FILE_MAX) length = FS_FILE_MAX;
    k_memcpy(desktop_clipboard, text, length);
    desktop_clipboard[length] = 0;
}

static void editor_snapshot(void)
{
    /* Drop the redo branch, then append the new state in a bounded ring. */
    edit_count = edit_position + 1;
    if (edit_count == EDIT_HISTORY) {
        edit_first = (edit_first + 1) % EDIT_HISTORY;
        edit_count--;
    }
    edit_position = edit_count++;
    struct EditSnapshot *s = &editor_history[(edit_first + edit_position) % EDIT_HISTORY];
    str_copy(s->text, editor_buf, sizeof(s->text));
    s->cursor = editor_cursor;
    s->anchor = editor_anchor;
}

static int editor_differs(void)
{
    for (int i = 0; i <= editor_len; i++) {
        if (editor_buf[i] != editor_saved_text[i]) return 1;
    }
    return 0;
}

static int editor_read_node(int node)
{
    char *staged = editor_disk_text;
    u32 size = 0;
    if (!fs_is_file(node) || !fs_read_node(node, (u8 *)staged, FS_FILE_MAX, &size)) {
        editor_status = "Could not read file. Your document is still open.";
        return 0;
    }
    for (u32 i = 0; i < size; i++) {
        u8 c = (u8)staged[i];
        if ((c < 32 && c != '\t' && c != '\n' && c != '\r') || c == 127) {
            editor_status = "Unsupported binary file. Choose a text document.";
            return 0;
        }
    }
    staged[size] = 0;
    str_copy(editor_buf, staged, sizeof(editor_buf));
    str_copy(editor_saved_text, staged, sizeof(editor_saved_text));
    editor_len = editor_cursor = (int)size;
    editor_dirty = 0;
    editor_anchor = -1;
    editor_status = NULL;
    editor_finding = 0;
    editor_preferred_col = -1;
    editor_scroll_row = 0;
    editor_follow_cursor = 1;
    editor_node = node;
    fs_path_for_node(node, editor_path, sizeof(editor_path));
    edit_first = edit_count = 0;
    edit_position = -1;
    editor_snapshot();
    return 1;
}

static void editor_load_node(int node)
{
    if (node < 0) {
        editor_node = -1;
        editor_len = editor_cursor = editor_dirty = 0;
        editor_anchor = -1;
        editor_path[0] = editor_buf[0] = editor_saved_text[0] = 0;
        editor_pending = EDITOR_NO_ACTION;
        edit_position = -1;
        edit_count = 0;
        return;
    }
    if (editor_dirty) {
        if (editor_node != node) {
            editor_pending = node;
            editor_choice = 0;
            editor_status = NULL;
        }
        return;
    }
    editor_pending = EDITOR_NO_ACTION;
    editor_read_node(node);
}

static int editor_open_path(const char *path)
{
    int node = fs_resolve(path);
    if (node < 0) {
        if (editor_dirty) {
            editor_status = "Save your edits before creating a new document.";
            return 0;
        }
        if (!fs_touch_file(path)) return 0;
        node = fs_resolve(path);
    }
    if (!fs_is_file(node)) return 0;
    editor_load_node(node);
    return editor_node == node || editor_pending == node;
}

static int editor_save(void)
{
    if (!fs_is_file(editor_node) || fs_resolve(editor_path) != editor_node) {
        editor_status = "File moved or removed. Use saveas PATH in Terminal.";
        return 0;
    }
    u32 disk_len = 0;
    if (!fs_read_node(editor_node, (u8 *)editor_disk_text, FS_FILE_MAX, &disk_len)) {
        editor_status = "Read failed. Retry or use saveas PATH in Terminal.";
        return 0;
    }
    int saved_len = k_strlen(editor_saved_text);
    int same = disk_len == (u32)saved_len;
    for (int i = 0; same && i < saved_len; i++) same = editor_disk_text[i] == editor_saved_text[i];
    if (!same) {
        editor_status = "File changed on disk. Use saveas PATH in Terminal.";
        return 0;
    }
    if (editor_dirty && !fs_write_node(editor_node, (const u8 *)editor_buf, (u32)editor_len)) {
        editor_status = "Save failed. Retry or use saveas PATH in Terminal.";
        return 0;
    }
    str_copy(editor_saved_text, editor_buf, sizeof(editor_saved_text));
    editor_dirty = 0;
    editor_status = "Document saved.";
    return 1;
}

static void editor_selection(int *start, int *end)
{
    int anchor = editor_anchor < 0 ? editor_cursor : editor_anchor;
    *start = anchor < editor_cursor ? anchor : editor_cursor;
    *end = anchor > editor_cursor ? anchor : editor_cursor;
}

static void editor_replace(const char *text, int length)
{
    int start, end;
    editor_selection(&start, &end);
    if (editor_node < 0 || (!length && start == end)) return;
    if (editor_len - (end - start) + length > (int)FS_FILE_MAX) {
        editor_status = "Document is full. Shorten the selection and retry.";
        return;
    }
    int destination = start + length;
    struct EditSnapshot *before = &editor_history[(edit_first + edit_position) % EDIT_HISTORY];
    before->cursor = editor_cursor;
    before->anchor = editor_anchor;
    if (destination > end) {
        for (int i = editor_len; i >= end; i--) editor_buf[destination + i - end] = editor_buf[i];
    } else {
        for (int i = end; i <= editor_len; i++) editor_buf[destination + i - end] = editor_buf[i];
    }
    k_memcpy(editor_buf + start, text, length);
    editor_len += destination - end;
    editor_cursor = destination;
    editor_anchor = -1;
    editor_preferred_col = -1;
    editor_follow_cursor = 1;
    editor_status = NULL;
    editor_dirty = editor_differs();
    editor_snapshot();
}

static u8 glyph_row(char c, int row)
{
    static const u8 digits[10][7] = {
        {14, 17, 19, 21, 25, 17, 14},
        {4, 12, 4, 4, 4, 4, 14},
        {14, 17, 1, 2, 4, 8, 31},
        {30, 1, 1, 14, 1, 1, 30},
        {2, 6, 10, 18, 31, 2, 2},
        {31, 16, 16, 30, 1, 1, 30},
        {6, 8, 16, 30, 17, 17, 14},
        {31, 1, 2, 4, 8, 8, 8},
        {14, 17, 17, 14, 17, 17, 14},
        {14, 17, 17, 15, 1, 2, 12}
    };
    if (c >= '0' && c <= '9') {
        return digits[c - '0'][row];
    }
    /* Lowercase: x-height forms with ascenders/descenders for readability. */
    switch (c) {
    case 'a': { static const u8 g[7] = {0,14,1,15,17,15,0}; return g[row]; }
    case 'b': { static const u8 g[7] = {16,16,30,17,17,17,30}; return g[row]; }
    case 'c': { static const u8 g[7] = {0,0,14,16,16,17,14}; return g[row]; }
    case 'd': { static const u8 g[7] = {1,1,15,17,17,17,15}; return g[row]; }
    case 'e': { static const u8 g[7] = {0,0,14,17,31,16,14}; return g[row]; }
    case 'f': { static const u8 g[7] = {6,8,8,30,8,8,8}; return g[row]; }
    case 'g': { static const u8 g[7] = {0,15,17,17,15,1,14}; return g[row]; }
    case 'h': { static const u8 g[7] = {16,16,30,17,17,17,17}; return g[row]; }
    case 'i': { static const u8 g[7] = {4,0,12,4,4,4,14}; return g[row]; }
    case 'j': { static const u8 g[7] = {2,0,6,2,2,18,12}; return g[row]; }
    case 'k': { static const u8 g[7] = {16,16,18,20,24,20,18}; return g[row]; }
    case 'l': { static const u8 g[7] = {12,4,4,4,4,4,14}; return g[row]; }
    case 'm': { static const u8 g[7] = {0,0,26,21,21,21,21}; return g[row]; }
    case 'n': { static const u8 g[7] = {0,0,30,17,17,17,17}; return g[row]; }
    case 'o': { static const u8 g[7] = {0,0,14,17,17,17,14}; return g[row]; }
    case 'p': { static const u8 g[7] = {0,30,17,17,30,16,16}; return g[row]; }
    case 'q': { static const u8 g[7] = {0,15,17,17,15,1,1}; return g[row]; }
    case 'r': { static const u8 g[7] = {0,0,22,24,16,16,16}; return g[row]; }
    case 's': { static const u8 g[7] = {0,0,15,16,14,1,30}; return g[row]; }
    case 't': { static const u8 g[7] = {8,8,30,8,8,9,6}; return g[row]; }
    case 'u': { static const u8 g[7] = {0,0,17,17,17,19,13}; return g[row]; }
    case 'v': { static const u8 g[7] = {0,0,17,17,17,10,4}; return g[row]; }
    case 'w': { static const u8 g[7] = {0,0,17,21,21,21,10}; return g[row]; }
    case 'x': { static const u8 g[7] = {0,0,17,10,4,10,17}; return g[row]; }
    case 'y': { static const u8 g[7] = {0,0,17,17,15,1,14}; return g[row]; }
    case 'z': { static const u8 g[7] = {0,0,31,2,4,8,31}; return g[row]; }
    }
    c = upper_char(c);
    switch (c) {
    case 'A': { static const u8 g[7] = {14,17,17,31,17,17,17}; return g[row]; }
    case 'B': { static const u8 g[7] = {30,17,17,30,17,17,30}; return g[row]; }
    case 'C': { static const u8 g[7] = {14,17,16,16,16,17,14}; return g[row]; }
    case 'D': { static const u8 g[7] = {30,17,17,17,17,17,30}; return g[row]; }
    case 'E': { static const u8 g[7] = {31,16,16,30,16,16,31}; return g[row]; }
    case 'F': { static const u8 g[7] = {31,16,16,30,16,16,16}; return g[row]; }
    case 'G': { static const u8 g[7] = {14,17,16,23,17,17,14}; return g[row]; }
    case 'H': { static const u8 g[7] = {17,17,17,31,17,17,17}; return g[row]; }
    case 'I': { static const u8 g[7] = {14,4,4,4,4,4,14}; return g[row]; }
    case 'J': { static const u8 g[7] = {7,2,2,2,18,18,12}; return g[row]; }
    case 'K': { static const u8 g[7] = {17,18,20,24,20,18,17}; return g[row]; }
    case 'L': { static const u8 g[7] = {16,16,16,16,16,16,31}; return g[row]; }
    case 'M': { static const u8 g[7] = {17,27,21,21,17,17,17}; return g[row]; }
    case 'N': { static const u8 g[7] = {17,25,21,19,17,17,17}; return g[row]; }
    case 'O': { static const u8 g[7] = {14,17,17,17,17,17,14}; return g[row]; }
    case 'P': { static const u8 g[7] = {30,17,17,30,16,16,16}; return g[row]; }
    case 'Q': { static const u8 g[7] = {14,17,17,17,21,18,13}; return g[row]; }
    case 'R': { static const u8 g[7] = {30,17,17,30,20,18,17}; return g[row]; }
    case 'S': { static const u8 g[7] = {15,16,16,14,1,1,30}; return g[row]; }
    case 'T': { static const u8 g[7] = {31,4,4,4,4,4,4}; return g[row]; }
    case 'U': { static const u8 g[7] = {17,17,17,17,17,17,14}; return g[row]; }
    case 'V': { static const u8 g[7] = {17,17,17,17,17,10,4}; return g[row]; }
    case 'W': { static const u8 g[7] = {17,17,17,21,21,21,10}; return g[row]; }
    case 'X': { static const u8 g[7] = {17,17,10,4,10,17,17}; return g[row]; }
    case 'Y': { static const u8 g[7] = {17,17,10,4,4,4,4}; return g[row]; }
    case 'Z': { static const u8 g[7] = {31,1,2,4,8,16,31}; return g[row]; }
    case '.': return row == 6 ? 4 : 0;
    case ',': return row == 5 ? 4 : (row == 6 ? 8 : 0);
    case ':': return (row == 1 || row == 5) ? 4 : 0;
    case ';': return row == 1 ? 4 : (row == 5 ? 4 : (row == 6 ? 8 : 0));
    case '!': return row < 5 ? 4 : (row == 6 ? 4 : 0);
    case '?': { static const u8 g[7] = {14,17,1,2,4,0,4}; return g[row]; }
    case '-': return row == 3 ? 31 : 0;
    case '_': return row == 6 ? 31 : 0;
    case '+': return row == 3 ? 31 : ((row == 1 || row == 2 || row == 4 || row == 5) ? 4 : 0);
    case '=': return (row == 2 || row == 4) ? 31 : 0;
    case '/': { static const u8 g[7] = {1,2,2,4,8,8,16}; return g[row]; }
    case '\\': { static const u8 g[7] = {16,8,8,4,2,2,1}; return g[row]; }
    case '>': { static const u8 g[7] = {16,8,4,2,4,8,16}; return g[row]; }
    case '<': { static const u8 g[7] = {1,2,4,8,4,2,1}; return g[row]; }
    case '[': return (row == 0 || row == 6) ? 14 : 8;
    case ']': return (row == 0 || row == 6) ? 14 : 2;
    case '(': return row == 0 ? 2 : (row == 6 ? 2 : 4);
    case ')': return row == 0 ? 8 : (row == 6 ? 8 : 4);
    case '\'': return row < 2 ? 4 : 0;
    case '"': return row < 2 ? 10 : 0;
    case '*': return row == 1 ? 21 : (row == 2 ? 14 : (row == 3 ? 31 : (row == 4 ? 14 : 0)));
    case '|': return 4;
    case '@': { static const u8 g[7] = {14,17,23,21,21,16,14}; return g[row]; }
    case '#': { static const u8 g[7] = {10,10,31,10,31,10,10}; return g[row]; }
    case '$': { static const u8 g[7] = {4,15,20,12,5,30,4}; return g[row]; }
    case '%': { static const u8 g[7] = {25,26,2,4,8,11,19}; return g[row]; }
    case '^': { static const u8 g[7] = {4,10,17,0,0,0,0}; return g[row]; }
    case '&': { static const u8 g[7] = {12,18,20,8,21,18,13}; return g[row]; }
    case '{': return (row == 0 || row == 6) ? 3 : 4;
    case '}': return (row == 0 || row == 6) ? 24 : 4;
    case '~': return row == 2 ? 21 : (row == 3 ? 10 : 0);
    case '`': return row == 0 ? 12 : 0;
    case ' ': return 0;
    default: return 0;
    }
}

static u8 vga_color_index(u32 color)
{
    u8 r = (u8)((color >> 16) & 0xff);
    u8 g = (u8)((color >> 8) & 0xff);
    u8 b = (u8)(color & 0xff);
    if (r > 220 && g > 220 && b > 220) return 15;
    if (r < 40 && g < 40 && b < 40) return 0;
    if (r > 180 && g > 180 && b < 120) return 14;
    if (r > 180 && g < 120 && b < 120) return 12;
    if (r < 120 && g > 180 && b < 120) return 10;
    if (r < 120 && g > 180 && b > 180) return 11;
    if (r < 120 && g < 120 && b > 180) return 9;
    if (r > 180 && g < 120 && b > 180) return 13;
    if (r > 120 && g > 120 && b > 120) return 7;
    if (g >= r && g >= b) return 2;
    if (b >= r && b >= g) return 1;
    return 4;
}

static u16 rgb_to_565(u32 color)
{
    u32 r = (color >> 16) & 0xff;
    u32 g = (color >> 8) & 0xff;
    u32 b = color & 0xff;
    return (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3));
}

static u16 rgb_to_555(u32 color)
{
    u32 r = (color >> 16) & 0xff;
    u32 g = (color >> 8) & 0xff;
    u32 b = color & 0xff;
    return (u16)(((r >> 3) << 10) | ((g >> 3) << 5) | (b >> 3));
}

static void put_pixel(int x, int y, u32 color)
{
    if (x < clip_x || y < clip_y || x >= clip_right || y >= clip_bottom) {
        return;
    }
    backbuffer[(u32)y * screen_w + (u32)x] = color;
}

#include "gpu/desktop.inc"
static int svga_blit(int x, int y, int w, int h);
static void svga_flush(void);

static void fb_put_pixel(int x, int y, u32 color)
{
    if (desktop_gpu) {
        gpu_pointer_pixel(x, y, color);
        return;
    }
    volatile u8 *p;
    if (x < 0 || y < 0 || x >= (int)screen_w || y >= (int)screen_h) {
        return;
    }
    p = framebuffer + (u32)y * screen_pitch + (u32)x * (u32)bytes_per_pixel;
    if (screen_bpp == 32) {
        *((volatile u32 *)p) = color;
    } else if (screen_bpp == 24) {
        p[0] = (u8)(color & 0xff);
        p[1] = (u8)((color >> 8) & 0xff);
        p[2] = (u8)((color >> 16) & 0xff);
    } else if (screen_bpp == 16) {
        *((volatile u16 *)p) = rgb_to_565(color);
    } else if (screen_bpp == 15) {
        *((volatile u16 *)p) = rgb_to_555(color);
    } else {
        *p = vga_color_index(color);
    }
}

static void present_rect(int x, int y, int w, int h)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (x < 0) {
        w += x;
        x = 0;
    }
    if (y < 0) {
        h += y;
        y = 0;
    }
    if (x + w > (int)screen_w) {
        w = (int)screen_w - x;
    }
    if (y + h > (int)screen_h) {
        h = (int)screen_h - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    if (svga_blit(x, y, w, h)) return;
    for (int yy = 0; yy < h; yy++) {
        volatile u8 *dst = framebuffer + (u32)(y + yy) * screen_pitch + (u32)x * (u32)bytes_per_pixel;
        u32 *src = backbuffer + (u32)(y + yy) * screen_w + (u32)x;
        if (screen_bpp == 32) {
            u32 count = (u32)w;
            __asm__ volatile ("rep movsl" : "+D"(dst), "+S"(src), "+c"(count) : : "memory");
        } else if (screen_bpp == 24) {
            for (int xx = 0; xx < w; xx++) {
                u32 color = src[xx];
                dst[(u32)xx * 3u + 0u] = (u8)(color & 0xff);
                dst[(u32)xx * 3u + 1u] = (u8)((color >> 8) & 0xff);
                dst[(u32)xx * 3u + 2u] = (u8)((color >> 16) & 0xff);
            }
        } else if (screen_bpp == 16) {
            volatile u16 *out = (volatile u16 *)dst;
            for (int xx = 0; xx < w; xx++) {
                out[xx] = rgb_to_565(src[xx]);
            }
        } else if (screen_bpp == 15) {
            volatile u16 *out = (volatile u16 *)dst;
            for (int xx = 0; xx < w; xx++) {
                out[xx] = rgb_to_555(src[xx]);
            }
        } else {
            for (int xx = 0; xx < w; xx++) {
                dst[xx] = vga_color_index(src[xx]);
            }
        }
    }
}

static void present_frame(void)
{
    /* Compare exact 32x32 tiles against the last composed frame. Cursor pixels
       never enter either buffer. Unchanged screen areas never touch VRAM. */
    u32 *shadow = (u32 *)SHADOWBUFFER_ADDR;
    for (int y = (paint_y / 32) * 32; y < paint_bottom && y < (int)screen_h; y += 32) {
        int h = (int)screen_h - y; if (h > 32) h = 32;
        for (int x = (paint_x / 32) * 32; x < paint_right && x < (int)screen_w; x += 32) {
            int w = (int)screen_w - x; if (w > 32) w = 32;
            int changed = frame_invalid;
            for (int yy = 0; yy < h && !changed; yy++) {
                u32 *src = backbuffer + (y + yy) * screen_w + x;
                u32 *old = shadow + (y + yy) * screen_w + x;
                u32 count = (u32)w;
                unsigned char same;
                __asm__ volatile ("repe cmpsl; sete %0" : "=qm"(same), "+S"(src), "+D"(old), "+c"(count) : : "cc", "memory");
                if (!same) changed = 1;
            }
            if (!changed) continue;
            present_rect(x, y, w, h);
            presented_kib += (u32)(w * h * bytes_per_pixel) / 1024;
            for (int yy = 0; yy < h; yy++) {
                u32 *src = backbuffer + (y + yy) * screen_w + x;
                u32 *old = shadow + (y + yy) * screen_w + x;
                u32 count = (u32)w;
                __asm__ volatile ("rep movsl" : "+D"(old), "+S"(src), "+c"(count) : : "memory");
            }
        }
    }
    frame_invalid = 0;
}

static void fill_rect(int x, int y, int w, int h, u32 color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    if (x < clip_x) {
        w -= clip_x - x;
        x = clip_x;
    }
    if (y < clip_y) {
        h -= clip_y - y;
        y = clip_y;
    }
    if (x + w > clip_right) {
        w = clip_right - x;
    }
    if (y + h > clip_bottom) {
        h = clip_bottom - y;
    }
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int yy = 0; yy < h; yy++) {
        u32 *row = backbuffer + (u32)(y + yy) * screen_w + (u32)x;
        u32 count = (u32)w;
        __asm__ volatile ("rep stosl" : "+D"(row), "+c"(count) : "a"(color) : "memory");
    }
}

static void draw_rect(int x, int y, int w, int h, u32 color)
{
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int xx = 0; xx < w; xx++) {
        put_pixel(x + xx, y, color);
        put_pixel(x + xx, y + h - 1, color);
    }
    for (int yy = 0; yy < h; yy++) {
        put_pixel(x, y + yy, color);
        put_pixel(x + w - 1, y + yy, color);
    }
}

#include "font.inc"
#include "fonts.inc"
#include "glass.inc"

#define GLASS_TEXT 0xffffffffu

/* At 2x, each sample center is 1/4 texel from its nearest source center in
   both axes. Interpolate coverage before tinting, with a slight contrast
   increase so one-pixel strokes remain legible. Samples outside are clear. */
static unsigned zoomed_coverage(u32 row, u32 neighbor, int col)
{
    int shift = 28 - (col >> 1) * 4;
    u32 side = col & 1 ? row << 4 : row >> 4;
    u32 corner = col & 1 ? neighbor << 4 : neighbor >> 4;
    int weight = 9 * ((row >> shift) & 15) + 3 * ((side >> shift) & 15) +
                 3 * ((neighbor >> shift) & 15) + ((corner >> shift) & 15);
    int ink = (weight * 3 - 90) >> 5;
    return ink < 0 ? 0 : ink > 15 ? 15 : ink;
}

/* Keep identical glyph widths for editing, selection and Browser zoom.
   Antialiased ink clears the blur tag on flattened panels. On an isolated
   layer, blend the edge into both the tint and its remaining transparency. */
static void draw_scaled_char(int x, int y, char c, u32 color, u32 bg, int doubled)
{
    int w = FONT_W << doubled, h = FONT_H << doubled;
    if (x + w <= clip_x || x >= clip_right || y + h <= clip_y || y >= clip_bottom) return;
    unsigned code = (u8)c;
    if (code < ' ') code = ' ';
    if (code > '~') code = '?';
    const u32 *glyph = system_font_glyph(code);
    int left = x < clip_x ? clip_x - x : 0;
    int top = y < clip_y ? clip_y - y : 0;
    if (x + w > clip_right) w = clip_right - x;
    if (y + h > clip_bottom) h = clip_bottom - y;
    if (left >= w || top >= h) return;
    for (int row = top; row < h; ++row) {
        u32 ink = glyph[row >> doubled];
        if (a11y_bold_text && !doubled) ink |= (ink >> 4);
        u32 neighbor = 0;
        if (doubled) {
            int adj = (row >> 1) + (row & 1 ? 1 : -1);
            if (adj >= 0 && adj < FONT_H) neighbor = glyph[adj];
        }
        if (!(ink | neighbor) && bg == GLASS_TEXT) continue;
        u32 *dst = backbuffer + (u32)(y + row) * screen_w + (x + left);
        for (int col = left; col < w; ++col, ++dst) {
            unsigned coverage = doubled ? zoomed_coverage(ink, neighbor, col)
                                        : (ink >> (28 - 4 * col)) & 15;
            if (coverage == 15) *dst = color;
            else if (coverage) *dst = glass_over(bg == GLASS_TEXT ? *dst : bg, color, coverage * 17);
            else if (bg != GLASS_TEXT) *dst = bg;
        }
    }
}

static void draw_char(int x, int y, char c, u32 color, u32 bg)
{
    draw_scaled_char(x, y, c, color, bg, 0);
}

static void draw_text(int x, int y, const char *s, u32 color, u32 bg)
{
    while (*s && x < clip_right) {
        draw_char(x, y, *s++, color, bg);
        x += FONT_W;
    }
}

/* =====================================================================
 * VibeUI: consistent widget framework for all desktop apps.
 * Every app uses the same panel/button/toggle/scrollbar/header/status
 * primitives so the desktop feels like one coherent system.
 * ===================================================================== */
#define UI_RADIUS 0
#define UI_SCROLL_W 12
#define UI_TOOLBAR_H 26
#define UI_STATUS_H 18

/* Forward declarations for helpers defined later in the file. */
static void wm_text_fit(int x, int y, int width, const char *text, u32 fg, u32 bg);
static u32 accent_color(void);

static u32 ui_shade(u32 color, int delta)
{
    int r = (int)((color >> 16) & 0xff) + delta;
    int g = (int)((color >> 8) & 0xff) + delta;
    int b = (int)(color & 0xff) + delta;
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    return RGB(r, g, b);
}

static void ui_hline(int x, int y, int w, u32 color)
{
    fill_rect(x, y, w, 1, color);
}

static void ui_panel(int x, int y, int w, int h, u32 bg, u32 border)
{
    fill_rect(x, y, w, h, bg);
    draw_rect(x, y, w, h, border);
    /* Top highlight for a raised, modern feel. */
    ui_hline(x + 1, y + 1, w - 2, ui_shade(bg, 18));
}

static void ui_card(int x, int y, int w, int h)
{
#ifdef SYSTEM_THEME_COUNT
    const struct SystemTheme *th = theme_active();
    u32 bg = th->is_dark ? th->surface_alt : RGB(255, 255, 255);
    u32 bdr = th->border_inactive;
    u32 hi = th->is_dark ? ui_shade(bg, 14) : RGB(255, 255, 255);
    u32 sh = th->is_dark ? ui_shade(bg, -12) : RGB(228, 234, 238);
#else
    u32 bg = RGB(255, 255, 255), bdr = RGB(185, 195, 202);
    u32 hi = RGB(255, 255, 255), sh = RGB(228, 234, 238);
#endif
    fill_rect(x, y, w, h, bg);
    draw_rect(x, y, w, h, bdr);
    ui_hline(x + 1, y + 1, w - 2, hi);
    fill_rect(x + 1, y + h - 2, w - 2, 1, sh);
}

static void ui_header_bar(int x, int y, int w, const char *title, u32 accent)
{
#ifdef SYSTEM_THEME_COUNT
    const struct SystemTheme *th = theme_active();
    u32 bg = th->surface_alt, bdr = th->border_inactive, fg = th->text;
#else
    u32 bg = RGB(232, 238, 241), bdr = RGB(200, 210, 216), fg = RGB(28, 42, 52);
#endif
    fill_rect(x, y, w, 22, bg);
    fill_rect(x, y + 21, w, 1, bdr);
    fill_rect(x, y, 3, 22, accent);
    wm_text_fit(x + 8, y + 7, w - 16, title, fg, bg);
}

static __attribute__((unused)) void ui_toolbar(int x, int y, int w)
{
#ifdef SYSTEM_THEME_COUNT
    const struct SystemTheme *th = theme_active();
    fill_rect(x, y, w, UI_TOOLBAR_H, th->surface_alt);
    fill_rect(x, y + UI_TOOLBAR_H - 1, w, 1, th->border_inactive);
#else
    fill_rect(x, y, w, UI_TOOLBAR_H, RGB(240, 244, 246));
    fill_rect(x, y + UI_TOOLBAR_H - 1, w, 1, RGB(207, 216, 222));
#endif
}

static void ui_statusbar(int x, int y, int w, const char *left, const char *right)
{
#ifdef SYSTEM_THEME_COUNT
    const struct SystemTheme *th = theme_active();
    u32 bg = th->surface_alt, bdr = th->border_inactive, fg = th->muted;
#else
    u32 bg = RGB(232, 238, 241), bdr = RGB(207, 216, 222), fg = RGB(86, 98, 106);
#endif
    fill_rect(x, y, w, UI_STATUS_H, bg);
    fill_rect(x, y, w, 1, bdr);
    if (left) wm_text_fit(x + 6, y + 5, w / 2, left, fg, bg);
    if (right) {
        int len = k_strlen(right);
        draw_text(x + w - len * FONT_W - 6, y + 5, right, fg, bg);
    }
}

static __attribute__((unused)) void ui_separator(int x, int y, int w)
{
    ui_hline(x, y, w, RGB(200, 210, 216));
    ui_hline(x, y + 1, w, RGB(255, 255, 255));
}

static int ui_button(int x, int y, int w, int h, const char *label, int active, int hovered)
{
#ifdef SYSTEM_THEME_COUNT
    const struct SystemTheme *th = theme_active();
    u32 acc = accent_color();
    u32 bg = active ? acc : hovered ? glass_mix(th->surface_alt, acc, 40) : th->surface_alt;
    u32 fg = active ? ((((acc >> 16) & 255) * 77 + ((acc >> 8) & 255) * 150 + (acc & 255) * 29) > 38400
                       ? RGB(12, 18, 26) : RGB(255, 255, 255))
                    : th->text;
    u32 border = active ? ui_shade(acc, -30) : th->border_inactive;
#else
    u32 acc = accent_color();
    u32 bg = active ? acc : hovered ? RGB(225, 234, 240) : RGB(243, 246, 247);
    u32 fg = active ? RGB(255, 255, 255) : RGB(20, 42, 58);
    u32 border = active ? ui_shade(acc, -30) : RGB(170, 182, 190);
#endif
    (void)hovered;
    ui_panel(x, y, w, h, bg, border);
    if (active) {
        fill_rect(x + 1, y + 1, w - 2, 2, ui_shade(acc, 25));
    }
    int tw = k_strlen(label) * FONT_W;
    draw_text(x + (w - tw) / 2, y + (h - FONT_H) / 2, label, fg, bg);
    return 0;
}

static void glass_choice(int x, int y, int w, int h, const char *label, int selected)
{
    int pad = (w - FONT_W * k_strlen(label)) / 2;
    if (pad < 2) pad = 2;
    glass_button(x, y, w, h, 7, selected ? accent_color() : 0xcde1f8, selected ? 230 : 48);
    wm_text_fit(x + pad, y + (h - FONT_H) / 2, w - 2 * pad, label, 0xffffff, GLASS_TEXT);
}

static void ui_toggle(int x, int y, int on, u32 accent)
{
    /* iOS-style switch: 34x16 pill. */
    u32 track = on ? accent : RGB(180, 190, 196);
    u32 knob = RGB(255, 255, 255);
    fill_rect(x, y + 2, 34, 12, track);
    draw_rect(x, y + 2, 34, 12, ui_shade(track, -25));
    if (on) {
        fill_rect(x + 20, y, 14, 16, knob);
        draw_rect(x + 20, y, 14, 16, RGB(120, 135, 145));
    } else {
        fill_rect(x, y, 14, 16, knob);
        draw_rect(x, y, 14, 16, RGB(120, 135, 145));
    }
}

static __attribute__((unused)) void ui_swatch(int x, int y, u32 color, int selected)
{
    fill_rect(x, y, 26, 20, color);
    draw_rect(x, y, 26, 20, selected ? RGB(20, 30, 38) : RGB(150, 162, 170));
    if (selected) {
        draw_rect(x + 1, y + 1, 24, 18, RGB(255, 255, 255));
        draw_text(x + 8, y + 6, "*", RGB(255, 255, 255), color);
    }
}

static void ui_scrollbar(int x, int y, int h, int total, int visible, int offset)
{
    if (h < 20) return;
    fill_rect(x, y, UI_SCROLL_W, h, RGB(232, 238, 241));
    draw_rect(x, y, UI_SCROLL_W, h, RGB(200, 210, 216));
    if (total <= visible || total <= 0) {
        fill_rect(x + 2, y + 2, UI_SCROLL_W - 4, h - 4, RGB(200, 210, 216));
        return;
    }
    int track = h - 4;
    int thumb_h = track * visible / total;
    if (thumb_h < 14) thumb_h = 14;
    if (thumb_h > track) thumb_h = track;
    int max_off = total - visible;
    int thumb_y = y + 2;
    if (max_off > 0) {
        thumb_y += (track - thumb_h) * offset / max_off;
    }
    fill_rect(x + 2, thumb_y, UI_SCROLL_W - 4, thumb_h, RGB(140, 155, 165));
    fill_rect(x + 2, thumb_y, UI_SCROLL_W - 4, 2, RGB(175, 188, 197));
    /* Up/down chevrons. */
    draw_text(x + 2, y + 2, "^", RGB(120, 135, 145), RGB(232, 238, 241));
}

static void ui_progress(int x, int y, int w, int pct, u32 accent)
{
    if (pct < 0) pct = 0;
    if (pct > 100) pct = 100;
    fill_rect(x, y, w, 10, RGB(225, 231, 235));
    draw_rect(x, y, w, 10, RGB(170, 182, 190));
    fill_rect(x + 1, y + 1, (w - 2) * pct / 100, 8, accent);
}

static void ui_badge(int x, int y, const char *text, u32 bg, u32 fg)
{
    int w = k_strlen(text) * FONT_W + 12;
    fill_rect(x, y, w, 16, bg);
    draw_rect(x, y, w, 16, ui_shade(bg, -25));
    draw_text(x + 6, y + 4, text, fg, bg);
}

static void ui_file_icon(int x, int y, int is_dir, u32 accent)
{
    if (is_dir) {
        fill_rect(x, y + 3, 14, 9, RGB(232, 185, 80));
        fill_rect(x, y + 1, 7, 4, RGB(232, 185, 80));
        draw_rect(x, y + 1, 7, 4, RGB(160, 120, 40));
        draw_rect(x, y + 3, 14, 9, RGB(160, 120, 40));
        fill_rect(x + 1, y + 4, 12, 1, RGB(245, 220, 150));
    } else {
        fill_rect(x + 2, y, 10, 13, RGB(255, 255, 255));
        draw_rect(x + 2, y, 10, 13, RGB(130, 145, 155));
        fill_rect(x + 2, y, 10, 3, accent);
        fill_rect(x + 4, y + 5, 6, 1, RGB(170, 182, 190));
        fill_rect(x + 4, y + 7, 6, 1, RGB(170, 182, 190));
        fill_rect(x + 4, y + 9, 4, 1, RGB(170, 182, 190));
    }
}

static void ui_list_header(int x, int y, int w)
{
    fill_rect(x, y, w, 20, RGB(232, 238, 241));
    fill_rect(x, y + 19, w, 1, RGB(180, 190, 196));
}

static u8 wall_hour = 0xff, wall_minute;
static u8 rtc_read(u8 reg) { outb(0x70, reg); return inb(0x71); }
static u8 rtc_bcd(u8 value) { return (value >> 4) * 10 + (value & 15); }

static int wall_clock_refresh(void)
{
    if (rtc_read(0x0a) & 0x80) return 0;
    u8 sec = rtc_read(0), m = rtc_read(2), h = rtc_read(4), mode = rtc_read(0x0b);
    if (rtc_read(0x0a) & 0x80 || sec != rtc_read(0)) return 0;
    u8 pm = h & 0x80;
    h &= 0x7f;
    if (!(mode & 4)) { h = rtc_bcd(h); m = rtc_bcd(m); }
    if (!(mode & 2)) h = h % 12 + (pm ? 12 : 0);
    if (h > 23 || m > 59 || (h == wall_hour && m == wall_minute)) return 0;
    wall_hour = h; wall_minute = m;
    return 1;
}

static void format_clock(char *out, int max)
{
    if (wall_hour == 0xff) { str_copy(out, "--:--", max); return; }
    out[0] = 0;
    if (wall_hour < 10) append_str(out, max, "0");
    append_u32(out, max, wall_hour);
    append_str(out, max, ":");
    if (wall_minute < 10) append_str(out, max, "0");
    append_u32(out, max, wall_minute);
}

static void term_clear(void)
{
    for (int r = 0; r < TERM_ROWS; r++) {
        for (int c = 0; c < TERM_COLS; c++) {
            term[r][c] = ' ';
        }
        term[r][TERM_COLS] = 0;
    }
    term_row = 0;
    term_col = 0;
    term_origin = term_scroll_rows = 0;
}

static char *term_line(int row)
{
    return term[(term_origin + row) % TERM_ROWS];
}

static void term_scroll(void)
{
    term_origin = (term_origin + 1) % TERM_ROWS;
    k_memset(term_line(TERM_ROWS - 1), ' ', TERM_COLS);
    term_row = TERM_ROWS - 1;
    term_col = 0;
}

static void term_newline(void)
{
    term_col = 0;
    term_row++;
    if (term_row >= TERM_ROWS) {
        term_scroll();
    }
}

static void term_putc(char c)
{
    if (shell_output_capture) {
        if (shell_output_size < FS_FILE_MAX) {
            shell_output_capture[shell_output_size++] = c;
        } else {
            shell_output_overflow = 1;
        }
        return;
    }
    if (c == '\r') return;
    if (c == '\t') {
        for (int i = 0; i < 4; i++) term_putc(' ');
        return;
    }
    if (c != '\n' && (c < 32 || c > 126)) c = '.';
    if (c == '\n') serial_putc('\r');
    serial_putc(c);
    if (c == '\n') {
        term_newline();
        return;
    }
    if (term_col >= TERM_COLS) {
        term_newline();
    }
    term_line(term_row)[term_col++] = c;
}

static void term_print(const char *s)
{
    while (*s) {
        term_putc(*s++);
    }
}

static void term_println(const char *s)
{
    term_print(s);
    term_putc('\n');
}

#include "rtc.inc"

static int point_in_rect(int px, int py, int x, int y, int w, int h)
{
    return px >= x && py >= y && px < x + w && py < y + h;
}

static const char *menu_label(int index)
{
    switch (index) {
    case 0: return "Terminal";
    case 1: return "Files";
    case 2: return "Editor";
    case 3: return "Settings";
    case 4: return "System";
    case 5: return "Help";
    case 6: return "DOOM";
    case 7: return "Browser";
    case 8: return "Power...";
    case 9: return "Calculator";
    case 10: return "Calendar";
    case 11: return "Draw";
    case 12: return "Clock & Timer";
    case 13: return "Tasks";
    case 14: return "Utilities";
    case 15: return "Search";
    default: return "";
    }
}

static int menu_matches(int item)
{
    const char *name = menu_label(item);
    for (int i = 0; menu_search[i]; i++) {
        if (!name[i] || upper_char(name[i]) != upper_char(menu_search[i])) return 0;
    }
    return 1;
}

static int wm_menu_row_height(void);
static int wm_menu_first_row(void);

static int wm_menu_visible_rows(void)
{
    int pad = screen_h < 400 ? 6 : 20;
    int avail = (int)screen_h - TASKBAR_H - 4 - wm_menu_first_row() - pad;
    int rh = wm_menu_row_height();
    int rows = rh > 0 ? avail / rh : 1;
    if (rows < 1) rows = 1;
    if (rows > MENU_ITEMS) rows = MENU_ITEMS;
    return rows;
}

static int menu_item_in_row(int row)
{
    int visible = wm_menu_visible_rows();
    if (row < 0 || row >= visible) return -1;
    int target = menu_scroll + row;
    for (int i = 0; i < MENU_ITEMS; i++) if (menu_matches(i) && target-- == 0) return i;
    return -1;
}

static void toggle_app_menu(void)
{
    tray_open = 0;
    app_menu_open = !app_menu_open;
    menu_search[0] = 0;
    menu_index = 0;
    menu_scroll = 0;
}

static void bring_to_front(int index)
{
    if (index < 0 || index >= MAX_WINDOWS || !windows[index].used) {
        return;
    }
    /* Keep ranks dense: render cost must not grow with every focus change. */
    int old_z = windows[index].z;
    int highest = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (!windows[i].used || i == index) continue;
        if (windows[i].z > old_z) windows[i].z--;
        if (windows[i].z > highest) highest = windows[i].z;
    }
    windows[index].z = highest + 1;
    next_z = highest + 1;
    current_workspace = windows[index].workspace;
    wm_desktop_mask &= ~(1 << index);
    active_window = index;
    windows[index].minimized = 0;
    windows[index].closed = 0;
}

static int window_visible(const struct Window *w)
{
    return w->used && !w->closed && !w->minimized && w->workspace == current_workspace;
}

static void wm_focus_top(void)
{
    active_window = -1;
    int best_z = -1;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (window_visible(&windows[i]) && windows[i].z > best_z) {
            active_window = i;
            best_z = windows[i].z;
        }
    }
}

static void wm_change_workspace(int move_active)
{
    int target = 1 - current_workspace;
    if (desktop_gpu && !a11y_reduced_motion) {
        gpu_turn = target ? 1 : -1;
        gpu_turn_start = platform_ticks_ms();
    }
    if (move_active && active_window >= 0) windows[active_window].workspace = target;
    current_workspace = target;
    tray_open = 0;
    app_menu_open = 0;
    drag_window = -1;
    drag_mode = 0;
    snap_preview = 0;
    wm_focus_top();
    damage_all();
}

static void wm_text_fit(int x, int y, int width, const char *text, u32 fg, u32 bg)
{
    for (int col = 0; *text && col + FONT_W <= width; col += FONT_W) {
        draw_char(x + col, y, *text++, fg, bg);
    }
}

static int window_for_app(int app)
{
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].used && windows[i].app == app) {
            return i;
        }
    }
    return -1;
}

static void editor_reveal_decision(struct Window *w);

static void open_app(int app)
{
    tray_open = 0;
    if (app == APP_ABOUT && !studio_opening) studio_reset_to_help();
    int index = window_for_app(app);
    if (index >= 0) {
        if (windows[index].closed) windows[index].workspace = current_workspace;
        if (app == APP_EDITOR) editor_reveal_decision(&windows[index]);
        bring_to_front(index);
    }
}

static void power_open(void);
static void help_open(void);

static void open_menu_item(int index)
{
    menu_search[0] = 0;
    if (index == 0) {
        open_app(APP_TERMINAL);
    } else if (index == 1) {
        open_app(APP_FILES);
    } else if (index == 2) {
        if (editor_node < 0) {
            editor_open_path("/home/user/notes.txt");
        }
        open_app(APP_EDITOR);
    } else if (index == 3) {
        open_app(APP_SETTINGS);
    } else if (index == 4) {
        open_app(APP_SYSTEM);
    } else if (index == 5) {
        help_open();
    } else if (index == 6) {
        doom_launch();
    } else if (index == 7) {
        open_app(APP_BROWSER);
    } else if (index == 8) {
        power_open();
    } else if (index >= 9 && index < MENU_ITEMS) {
        studio_open(1 + (index - 9));
    }
    app_menu_open = 0;
}

static int top_window_at(int x, int y)
{
    int best = -1;
    int best_z = -1;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        struct Window *w = &windows[i];
        if (window_visible(w) && point_in_rect(x, y, w->x, w->y, w->w, w->h) &&
            w->z > best_z) {
            best = i;
            best_z = w->z;
        }
    }
    return best;
}

static int window_control_at(struct Window *w, int x, int y)
{
    int by = w->y + 4;
    if (!point_in_rect(x, y, w->x, w->y, w->w, TITLEBAR_H)) {
        return 0;
    }
    if (point_in_rect(x, y, w->x + w->w - 28, by, 20, 16)) {
        return 3;
    }
    if (point_in_rect(x, y, w->x + w->w - 52, by, 20, 16)) {
        return 2;
    }
    if (point_in_rect(x, y, w->x + w->w - 78, by, 20, 16)) {
        return 1;
    }
    return 0;
}

static int window_resize_edges(struct Window *w, int x, int y)
{
    if (w->maximized || window_control_at(w, x, y)) return 0;
    int edges = 0;
    if (x < w->x + 7) edges |= WM_RESIZE_LEFT;
    if (x >= w->x + w->w - 7) edges |= WM_RESIZE_RIGHT;
    if (y < w->y + 6) edges |= WM_RESIZE_TOP;
    if (y >= w->y + w->h - 7) edges |= WM_RESIZE_BOTTOM;
    if (point_in_rect(x, y, w->x + w->w - 16, w->y + w->h - 16, 16, 16))
        edges = WM_RESIZE_RIGHT | WM_RESIZE_BOTTOM;
    return edges;
}

static void constrain_window(struct Window *w)
{
    int bottom = (int)screen_h - TASKBAR_H;
    int top = WM_TOP;
    if (bottom < top + 100) top = 0;
    if (w->w < w->min_w) w->w = w->min_w;
    if (w->h < w->min_h) w->h = w->min_h;
    if (w->w > (int)screen_w) w->w = (int)screen_w;
    if (w->h > bottom - top) w->h = bottom - top;
    if (w->x < 0) w->x = 0;
    if (w->y < top) w->y = top;
    if (w->x + w->w > (int)screen_w) w->x = (int)screen_w - w->w;
    if (w->y + w->h > bottom) w->y = bottom - w->h;
}

static void wm_save_geometry(struct Window *w)
{
    if (w->maximized || w->snapped) return;
    w->restore_x = w->x;
    w->restore_y = w->y;
    w->restore_w = w->w;
    w->restore_h = w->h;
}

static void wm_restore_geometry(struct Window *w)
{
    w->x = w->restore_x;
    w->y = w->restore_y;
    w->w = w->restore_w;
    w->h = w->restore_h;
    w->maximized = 0;
    w->snapped = 0;
    constrain_window(w);
}

static void editor_reveal_decision(struct Window *w)
{
    if (editor_pending != EDITOR_NO_ACTION && (w->w < 235 || w->h < TITLEBAR_H + 84)) {
        wm_restore_geometry(w);
        constrain_window(w);
    }
}

static void toggle_maximize(int index)
{
    struct Window *w;
    if (index < 0 || index >= MAX_WINDOWS) {
        return;
    }
    w = &windows[index];
    if (!w->used) {
        return;
    }
    if (!w->maximized && !w->snapped) {
        wm_save_geometry(w);
        w->x = WM_GAP;
        w->y = WM_TOP;
        w->w = (int)screen_w - WM_GAP * 2;
        w->h = (int)screen_h - TASKBAR_H - WM_TOP - WM_GAP;
        w->maximized = 1;
        w->snapped = 0;
    } else {
        wm_restore_geometry(w);
    }
    bring_to_front(index);
}

static void minimize_window(int index)
{
    if (index >= 0 && index < MAX_WINDOWS && windows[index].used) {
        windows[index].minimized = 1;
        if (active_window == index) {
            wm_focus_top();
        }
    }
}

static void browser_window_closed(void);

static void sound_media_stop(void);
static int sound_file_open(int node);

#include "x64/canvas.inc"
static void files_closed(void);

static void close_window(int index)
{
    if (index < 0 || index >= MAX_WINDOWS || !windows[index].used) return;
    if (windows[index].app == APP_EDITOR) editor_finding = 0;
    if (windows[index].app == APP_DOOM && doom_has_session()) {
        doom_windowed = 1;
        bring_to_front(index);
        doom_request_quit();
        return;
    }
    if (windows[index].app == APP_EDITOR && editor_dirty) {
        editor_pending = EDITOR_CLOSE;
        editor_choice = 0;
        editor_status = NULL;
        editor_reveal_decision(&windows[index]);
        bring_to_front(index);
        return;
    }
    if (windows[index].app == APP_TERMINAL && canvas.active) canvas.stop = 1;
    if (windows[index].app == APP_BROWSER) browser_window_closed();
    if (windows[index].app == APP_FILES) files_closed();
    if (windows[index].app == APP_SETTINGS) sound_media_stop();
    windows[index].closed = 1;
    minimize_window(index);
    /* App buffers remain intact so reopening never discards an unsaved edit. */
}

static void editor_decide(int choice)
{
    int action = editor_pending;
    if (choice == 2) {
        editor_pending = EDITOR_NO_ACTION;
        editor_status = NULL;
        return;
    }
    if (choice == 0 && !editor_save()) return;
    if (action == EDITOR_CLOSE) {
        if (choice == 1) {
            str_copy(editor_buf, editor_saved_text, sizeof(editor_buf));
            editor_cursor = editor_len = k_strlen(editor_buf);
            editor_anchor = -1;
            editor_dirty = 0;
            edit_first = edit_count = 0;
            edit_position = -1;
            editor_snapshot();
        }
        close_window(window_for_app(APP_EDITOR));
    } else if (action >= 0) {
        editor_read_node(action);
    }
    editor_pending = EDITOR_NO_ACTION;
}

static void wm_snap_active(int direction)
{
    if (active_window < 0 || active_window >= MAX_WINDOWS) return;
    struct Window *w = &windows[active_window];
    if (!w->used || w->closed || w->minimized) return;
    if (!direction) {
        if (w->snapped || w->maximized) wm_restore_geometry(w);
        return;
    }
    wm_save_geometry(w);
    w->maximized = 0;
    w->snapped = direction < 0 ? 1 : 2;
    int half = ((int)screen_w - WM_GAP * 3) / 2;
    w->x = direction < 0 ? WM_GAP : WM_GAP * 2 + half;
    w->y = WM_TOP;
    w->w = direction < 0 ? half : (int)screen_w - WM_GAP - w->x;
    w->h = (int)screen_h - TASKBAR_H - WM_TOP - WM_GAP;
    /* Tiled cells may be smaller than the manual resizing minimum. */
}

static void wm_tile(void)
{
    int list[MAX_WINDOWS];
    int count = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (window_visible(&windows[i])) list[count++] = i;
    }
    if (!count) return;
    int cols = count == 1 ? 1 : count > 4 && screen_w >= 960 ? 3 : 2;
    int work_h = (int)screen_h - TASKBAR_H - WM_TOP;
    int max_rows = work_h / (TITLEBAR_H + WM_GAP + 1);
    if (max_rows < 1) max_rows = 1;
    int minimum_cols = (count + max_rows - 1) / max_rows;
    if (cols < minimum_cols) cols = minimum_cols;
    int rows = (count + cols - 1) / cols;
    for (int n = 0; n < count; n++) {
        struct Window *w = &windows[list[n]];
        int row = n / cols;
        int col = n % cols;
        int row_cols = count - row * cols;
        if (row_cols > cols) row_cols = cols;
        int cell_w = ((int)screen_w - WM_GAP) / row_cols;
        int cell_h = work_h / rows;
        wm_save_geometry(w);
        w->maximized = 0;
        w->snapped = 3;
        w->x = WM_GAP + col * cell_w;
        w->y = WM_TOP + row * cell_h;
        w->w = cell_w - WM_GAP;
        w->h = cell_h - WM_GAP;
    }
}

static void wm_cascade(void)
{
    int count = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        struct Window *w = &windows[i];
        if (!window_visible(w)) continue;
        wm_save_geometry(w);
        w->maximized = 0;
        w->snapped = 3;
        w->x = 28 + count * 30;
        w->y = WM_TOP + 12 + count * 28;
        w->w = (int)screen_w * 2 / 3;
        w->h = ((int)screen_h - TASKBAR_H - WM_TOP) * 2 / 3;
        constrain_window(w);
        count++;
    }
}

static void wm_show_desktop(void)
{
    int local_mask = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].workspace == current_workspace) local_mask |= 1 << i;
    }
    if (wm_desktop_mask & local_mask) {
        for (int i = 0; i < MAX_WINDOWS; i++) {
            if ((local_mask & wm_desktop_mask & (1 << i)) && !windows[i].closed) windows[i].minimized = 0;
        }
        wm_desktop_mask &= ~local_mask;
        wm_focus_top();
    } else {
        for (int i = 0; i < MAX_WINDOWS; i++) {
            if (window_visible(&windows[i])) {
                wm_desktop_mask |= 1 << i;
                windows[i].minimized = 1;
            }
        }
        wm_focus_top();
    }
}

static void focus_window_step(int direction)
{
    int start = active_window;
    if (start < 0) {
        start = direction > 0 ? -1 : 0;
    }
    for (int step = 1; step <= MAX_WINDOWS; step++) {
        int i = (start + direction * step + MAX_WINDOWS * 2) % MAX_WINDOWS;
        if (window_visible(&windows[i])) {
            bring_to_front(i);
            return;
        }
    }
}

static void wm_alt_tab(int backwards)
{
    if (!switch_count) {
        for (int i = 0; i < MAX_WINDOWS; i++) {
            if (windows[i].closed || !windows[i].used || windows[i].workspace != current_workspace) continue;
            int p = switch_count++;
            while (p && windows[switch_order[p - 1]].z < windows[i].z) {
                switch_order[p] = switch_order[p - 1];
                p--;
            }
            switch_order[p] = i;
        }
        switch_position = backwards ? 0 : switch_count - 1;
        for (int i = 0; i < switch_count; i++) {
            if (switch_order[i] == active_window) switch_position = i;
        }
    }
    if (switch_count) {
        switch_position = (switch_position + switch_count + (backwards ? -1 : 1)) % switch_count;
        bring_to_front(switch_order[switch_position]);
    }
}

static void init_window(int index, int app, const char *title, int x, int y, int w, int h)
{
    struct Window *win = &windows[index];
    k_memset(win, 0, sizeof(*win));
    win->used = 1;
    win->app = (u8)app;
    win->x = x;
    win->y = y;
    win->w = w;
    win->h = h;
    win->restore_x = x;
    win->restore_y = y;
    win->restore_w = w;
    win->restore_h = h;
    win->min_w = 220;
    win->min_h = 130;
    win->z = ++next_z;
    str_copy(win->title, title, sizeof(win->title));
}

static void wm_init(void)
{
    int sw = (int)screen_w;
    int work_h = (int)screen_h - TASKBAR_H - WM_TOP;
    int margin = sw >= 1000 ? 96 : 24;
    int right_w = sw / 3;
    int term_w = sw - right_w - margin - 36;
    int term_h = work_h - (work_h >= 620 ? work_h / 4 : 48);
    next_z = 0;
    current_workspace = wm_desktop_mask = 0;
    init_window(0, APP_TERMINAL, "Terminal", margin, WM_TOP + 16, term_w, term_h);
    init_window(1, APP_FILES, "Files", sw - right_w - 20, WM_TOP + 16, right_w, work_h / 2 - 12);
    init_window(2, APP_EDITOR, "Editor", sw / 6, WM_TOP + 40, sw * 2 / 3, work_h - 72);
    init_window(3, APP_SETTINGS, "Settings", sw / 2 - 200, WM_TOP + 48, 400, 328);
    init_window(4, APP_SYSTEM, "System", sw - right_w - 20, WM_TOP + work_h / 2 + 16, right_w, work_h / 2 - 48);
    int help_w = sw >= 976 ? 960 : sw - 16;
    int help_h = work_h >= 696 ? 680 : work_h - 16;
    init_window(5, APP_ABOUT, "Help", (sw - help_w) / 2, WM_TOP + (work_h - help_h) / 2, help_w, help_h);
    init_window(6, APP_BROWSER, "Browser", sw / 7, WM_TOP + 26, sw * 2 / 3, work_h - 70);
    init_window(7, APP_DOOM, "DOOM", sw / 7, WM_TOP + 18, 650, 450);
    windows[7].closed = windows[7].minimized = 1;
    windows[7].min_w = 220;
    windows[7].min_h = 130;
    windows[6].closed = windows[6].minimized = 1;
    windows[6].min_w = 320;
    windows[6].min_h = 170;
    windows[2].minimized = 1;
    windows[3].minimized = 1;
    windows[4].minimized = 0;
    windows[5].minimized = 1;
    windows[2].closed = windows[3].closed = windows[5].closed = 1;
    windows[2].min_w = 360;
    windows[1].min_w = 312;
    windows[1].min_h = 152;
    windows[2].min_h = 240;
    windows[3].min_w = 290;
    windows[3].min_h = 300;
    windows[5].min_w = 340;
    windows[5].min_h = 190;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        constrain_window(&windows[i]);
        wm_save_geometry(&windows[i]);
    }
    if (sw < 800) { windows[1].minimized = 1; windows[4].minimized = 1; }
    bring_to_front(0);
}

#include "accounts.inc"
#include "session.inc"
#include "workstation.inc"

#include "themes.inc"
#include "wallpaper.inc"

static u32 accent_color(void)
{
    if (!a11y_high_contrast && theme_current() == 0 && (setting_accent % 4) != 0) {
        switch (setting_accent % 4) {
        case 1: return RGB(42, 142, 94);
        case 2: return RGB(156, 94, 42);
        case 3: return RGB(118, 84, 172);
        default: break;
        }
    }
    return theme_active()->accent;
}

#include "tray.inc"
#include "a11y.inc"
#include "notify.inc"
#include "ui/core.inc"
#include "ui/widgets.inc"

static void draw_desktop(void)
{
    const struct SystemTheme *th = theme_active();
    draw_wallpaper();
    glass_panel(0, 0, screen_w, 30, 0, 0, a11y_high_contrast ? RGB(0, 0, 0) : th->bar_bg, a11y_high_contrast ? 255 : 158);
    glass_span(0, 29, screen_w, a11y_high_contrast ? 0xffffff : glass_mix(th->accent, 0xffffff, 150), a11y_high_contrast ? 200 : 62);
    /* Five bars form the same waveform as the launcher button. */
    u32 wave_col = glass_mix(th->accent, 0xffffff, 130);
    for (int i = 0; i < 5; i++) {
        static const int heights[] = {6, 12, 18, 10, 6};
        fill_rect(14 + i * 3, 15 - heights[i] / 2, 2, heights[i], wave_col);
    }
    draw_text(36, 9, "vibeOS", th->bar_fg, GLASS_TEXT);
    static const char *const key_hints[] = {
        "F1 Apps", "F2 Next", "F5 Max", "F7/F8 Snap", "F9 Tile", "F11 Desktop"
    };
    int right_edge = tray_left() - 8;
    int hints_limit = right_edge - (notify_active_idx >= 0 ? 230 : 120);
    int sx = 110;
    for (unsigned i = 0; i < sizeof(key_hints) / sizeof(key_hints[0]); i++) {
        int width = k_strlen(key_hints[i]) * FONT_W;
        if (sx + width > hints_limit) break;
        draw_text(sx, 9, key_hints[i], 0xd7e5fa, GLASS_TEXT);
        sx += width + 4 * FONT_W;
    }
    a11y_draw_top_indicators(right_edge);
    int pill_right = right_edge;
    if (a11y_high_contrast || a11y_loupe || a11y_sticky_shift || a11y_sticky_ctrl || a11y_sticky_alt)
        pill_right -= 74;
    if (pill_right > sx + 56) {
        int pw = pill_right - sx - 6;
        if (pw > 250) pw = 250;
        notify_draw_topbar(pill_right - pw, pw);
    } else if (notify_active_idx >= 0 && pill_right > 190) {
        int tx = pill_right - 220;
        if (tx < 110) tx = 110;
        notify_draw_topbar(tx, pill_right - tx);
    }
    tray_draw_bar();
    for (int i = 0; i < shortcut_count(); ++i) draw_desktop_icon(i);
}

static void draw_window_frame(struct Window *w, int active)
{
    int x = w->x, y = w->y, width = w->w;
    int body = y + TITLEBAR_H, bh = w->h - TITLEBAR_H;
    const struct SystemTheme *th = theme_active();
    u32 accent = accent_color();
    glass_shadow(x, y, width, w->h);
    u32 tint = active ? glass_mix(th->title_active, accent, 56) : th->title_inactive;
    glass_panel(x, y, width, TITLEBAR_H, 9, 0, tint, active ? 172 : 186);
    glass_span(x + 1, body - 1, width - 2, active ? th->border_active : th->border_inactive, active ? 124 : 46);
    if (w->app == APP_TERMINAL) {
        glass_panel(x, body, width, bh, 0, 7, th->term_bg, 204);
    } else {
        /* Keep app content opaque. A four-pixel lower radius fits around
         * the rectangular client clip two pixels inside the frame. */
        u32 border = active ? th->border_active : th->border_inactive;
        fill_rect(x, body, 1, bh - 3, border);
        fill_rect(x + width - 1, body, 1, bh - 3, border);
        fill_rect(x + 1, body, width - 2, bh - 1, th->surface);
        for (int j = 0; j < 3; j++) {
            int inset = glass_inset(j, 4);
            int py = y + w->h - 1 - j;
            if (!j) fill_rect(x + inset, py, width - 2 * inset, 1, border);
            else {
                put_pixel(x + inset, py, border);
                put_pixel(x + width - inset - 1, py, border);
            }
        }
    }
    u32 ink = active ? th->title_fg : glass_mix(th->title_fg, th->title_inactive, 72);
    glass_button(x + 10, y + 8, 8, 8, 4, active ? glass_mix(accent, 0xffffff, 138) : 0xc1cfe2, 240);
    wm_text_fit(x + 25, y + 6, width - 110, w->title, ink, GLASS_TEXT);

    int by = y + 4;
    int bx_min = x + width - 78, bx_max = x + width - 52, bx_close = x + width - 28;
    int control = !app_menu_open && !tray_open && !session_dialog && top_window_at(ui_hover_x, ui_hover_y) == (w - windows)
                  ? window_control_at(w, ui_hover_x, ui_hover_y) : 0;
    glass_button(bx_min, by, 20, 16, 6, 0xe6f2ff, control == 1 ? 76 : 24);
    glass_button(bx_max, by, 20, 16, 6, 0xe6f2ff, control == 2 ? 76 : 24);
    glass_button(bx_close, by, 20, 16, 6, control == 3 ? 0xff555e : 0xff7d84, control == 3 ? 230 : 78);
    fill_rect(bx_min + 6, by + 10, 8, 1, ink);
    if (w->maximized || w->snapped) {
        draw_rect(bx_max + 8, by + 4, 7, 6, ink);
        draw_rect(bx_max + 5, by + 6, 7, 6, ink);
    } else {
        draw_rect(bx_max + 6, by + 4, 8, 8, ink);
    }
    for (int i = 0; i < 7; i++) {
        put_pixel(bx_close + 7 + i, by + 5 + i, 0xffffff);
        put_pixel(bx_close + 13 - i, by + 5 + i, 0xffffff);
    }
}

static void draw_terminal_content(struct Window *w)
{
    if (canvas.visible) { canvas_draw(w); return; }
    int x = w->x + 10;
    int y = w->y + TITLEBAR_H + 6;
    int content_w = w->w - 20;
    int content_h = w->h - TITLEBAR_H - 12;
    int status_h = content_h >= 120 ? UI_STATUS_H : 0;
    int view_h = content_h - status_h - 34;
    int view_y = y;
    int rows = (view_h - 8) / FONT_H;
    int columns = (content_w - 42) / FONT_W;
    int vx = x, vw = content_w - UI_SCROLL_W;
    int output_columns = (vw - 8) / FONT_W;
    if (columns < 1) columns = 1;
    if (output_columns < 1) output_columns = 1;
    if (rows < 0) rows = 0;
    int input_start = input_cursor >= columns ? input_cursor - columns + 1 : 0;
    if (input_start < 0) input_start = 0;
    int lengths[TERM_ROWS];
    int total_rows = 0;
    for (int r = 0; r <= term_row; r++) {
        int length = TERM_COLS;
        while (length > 0 && term_line(r)[length - 1] == ' ') length--;
        lengths[r] = length;
        total_rows += length ? (length + output_columns - 1) / output_columns : 1;
    }
    int last = total_rows > rows ? total_rows - rows : 0;
    if (term_scroll_rows > last) term_scroll_rows = last;
    if (term_scroll_rows < 0) term_scroll_rows = 0;
    int start = last - term_scroll_rows;
    int visual_row = 0;
    for (int r = 0; r <= term_row; r++) {
        int segments = lengths[r] ? (lengths[r] + output_columns - 1) / output_columns : 1;
        int cols = output_columns;
        for (int segment = 0; segment < segments; segment++, visual_row++) {
            if (visual_row < start || visual_row >= start + rows) continue;
            char tmp[128];
            int off = segment * cols;
            int n = 0;
            while (n < cols && off + n < lengths[r] && n < 120) {
                tmp[n] = term_line(r)[off + n];
                n++;
            }
            tmp[n] = 0;
            draw_text(vx + 5, view_y + 5 + (visual_row - start) * FONT_H, tmp, theme_active()->term_fg, GLASS_TEXT);
        }
    }
    if (last > 0 && view_h >= 16) {
        int thumb = view_h * rows / total_rows;
        if (thumb < 12) thumb = 12;
        glass_button(vx + vw + 5, view_y + (view_h - thumb) * start / last, 4, thumb, 2, theme_active()->term_prompt, 118);
    }
    int iy = y + content_h - status_h - 26;
    if (iy < y - 6) iy = y - 6;
    glass_button(x, iy, content_w, 24, 7, theme_active()->accent, 42);
    draw_text(x + 9, iy + 6, "/>", theme_active()->term_prompt, GLASS_TEXT);
    wm_text_fit(x + 32, iy + 6, content_w - 40, input + input_start, theme_active()->term_fg, GLASS_TEXT);
    if (active_window == (int)(w - windows)) {
        int cx = x + 32 + (input_cursor - input_start) * FONT_W;
        if (cx < x + content_w - 5) fill_rect(cx, iy + 6, 2, 12, theme_active()->term_prompt);
    }
    if (status_h) {
        char stat[64] = "History ";
        append_u32(stat, sizeof(stat), (u32)shell_history_count);
        append_str(stat, sizeof(stat), "   Tab complete   Ctrl+L clear");
        int hints = content_w >= 480;
        wm_text_fit(x + 4, iy + 30, content_w - (hints ? 150 : 8), stat, 0xbbcce5, GLASS_TEXT);
        if (hints) draw_text(x + content_w - 138, iy + 30, "PgUp/PgDn scroll", 0xbbcce5, GLASS_TEXT);
    }
}

#include "jobs.inc"
#include "files.inc"

static const char *accent_name(void)
{
    switch (setting_accent % 4) {
    case 1: return "GREEN";
    case 2: return "AMBER";
    case 3: return "PURPLE";
    default: return "BLUE";
    }
}

static const char *wallpaper_name(void)
{
    switch (setting_wallpaper % 3) {
    case 1: return "FOREST";
    case 2: return "PLUM";
    default: return "OCEAN";
    }
}

#include "editor_extra.inc"

static int editor_columns(const struct Window *w)
{
    int columns = (w->w - 56 - editor_gutter_w()) / FONT_W;
    return columns > 0 ? columns : 1;
}

static int editor_rows(const struct Window *w)
{
    int rows = (w->h - TITLEBAR_H - 86) / FONT_H;
    return rows > 0 ? rows : 1;
}

/* The renderer, caret, and pointer use the same soft-wrap boundary. */
static void editor_cell(int index, int columns, int *row, int *col)
{
    int r = 0, c = 0;
    for (int i = 0; i <= index; i++) {
        if (c >= columns && editor_buf[i] != '\n') { r++; c = 0; }
        if (i == index) break;
        if (editor_buf[i] == '\n') { r++; c = 0; } else c++;
    }
    *row = r;
    *col = c;
}

static int editor_position(struct Window *w, int x, int y)
{
    int row_target = (y - w->y - TITLEBAR_H - 52) / FONT_H + editor_scroll_row;
    int col_target = (x - w->x - 28 - editor_gutter_w() + FONT_W / 2) / FONT_W;
    int columns = editor_columns(w);
    int r = 0, c = 0;
    for (int i = 0; i < editor_len; i++) {
        if (c >= columns && editor_buf[i] != '\n') { r++; c = 0; }
        if (r > row_target || (r == row_target && (c >= col_target || editor_buf[i] == '\n'))) return i;
        if (editor_buf[i] == '\n') { r++; c = 0; } else c++;
    }
    return editor_len;
}

static int editor_text_area(struct Window *w, int x, int y)
{
    return point_in_rect(x, y, w->x + 22, w->y + TITLEBAR_H + 46, w->w - 44, w->h - TITLEBAR_H - 74);
}

static void editor_dialog_geometry(struct Window *w, int *x, int *y, int *width)
{
    *width = w->w < 332 ? w->w - 12 : 320;
    *x = w->x + (w->w - *width) / 2;
    *y = w->y + TITLEBAR_H + (w->h - TITLEBAR_H - 80) / 2;
    if (*y < w->y + TITLEBAR_H) *y = w->y + TITLEBAR_H;
}

static void draw_editor_dialog(struct Window *w)
{
    int x, y, width;
    editor_dialog_geometry(w, &x, &y, &width);
    glass_dialog(x, y, width, 80);
    wm_text_fit(x + 10, y + 8, width - 20, "Save changes?", 0xffffff, GLASS_TEXT);
    wm_text_fit(x + 10, y + 27, width - 20, editor_status ? editor_status : editor_path, 0xd3e6ff, GLASS_TEXT);
    const char *labels[] = {"Save", "Discard", "Cancel"};
    int bw = (width - 16) / 3;
    for (int i = 0; i < 3; i++)
        glass_choice(x + 6 + i * bw, y + 48, bw - 3, 24, labels[i], i == editor_choice);
}

static void draw_editor_content(struct Window *w)
{
    const struct SystemTheme *th = theme_active();
    u32 sbg = th->surface, sbar = th->surface_alt;
    u32 ebg = th->editor_bg, bdr = th->border_inactive;
    u32 tfg = th->text, mfg = th->muted;
    int x = w->x + 14, y = w->y + TITLEBAR_H + 12;
    int text_x = x + 8, text_y = y + 34;
    int text_w = w->w - 44, text_h = w->h - TITLEBAR_H - 74;
    fill_rect(x, y, w->w - 28, w->h - TITLEBAR_H - 24, sbg);
    fill_rect(x, y, w->w - 28, 22, sbar);
    if (editor_finding) {
        char label[80] = "Find: ";
        append_str(label, sizeof(label), editor_find);
        if (!find_selected) append_str(label, sizeof(label), "_");
        u32 fbg = find_selected ? glass_mix(ebg, accent_color(), 80) : ebg;
        wm_text_fit(x + 6, y + 7, w->w - 148, label, tfg, fbg);
    } else wm_text_fit(x + 6, y + 7, w->w - 148, editor_node >= 0 ? editor_path : "No file open", tfg, sbar);
    if (editor_node >= 0)
        draw_text(x + w->w - 118, y + 7, editor_dirty ? "MODIFIED" : "SAVED",
                  editor_dirty ? (th->is_dark ? RGB(255, 178, 92) : RGB(156, 84, 30))
                               : (th->is_dark ? RGB(92, 224, 148) : RGB(42, 110, 70)), sbar);
    fill_rect(text_x, text_y, text_w, text_h, ebg);
    draw_rect(text_x, text_y, text_w, text_h, bdr);
    int rows = editor_rows(w), columns = editor_columns(w);
    int caret_row, caret_col, last_row, last_col;
    editor_cell(editor_cursor, columns, &caret_row, &caret_col);
    editor_cell(editor_len, columns, &last_row, &last_col);
    if (editor_follow_cursor) {
        if (caret_row < editor_scroll_row) editor_scroll_row = caret_row;
        if (caret_row >= editor_scroll_row + rows) editor_scroll_row = caret_row - rows + 1;
    }
    if (editor_scroll_row > last_row - rows + 1) editor_scroll_row = last_row - rows + 1;
    if (editor_scroll_row < 0) editor_scroll_row = 0;

    int gw = editor_gutter_w();
    editor_draw_gutter(w, text_x, text_y, text_h, rows, columns);
    int start, end, row = 0, col = 0;
    editor_selection(&start, &end);
    for (int i = 0; i < editor_len; i++) {
        char c = editor_buf[i];
        if (col >= columns && c != '\n') { row++; col = 0; }
        if (row >= editor_scroll_row + rows) break;
        if (row >= editor_scroll_row && c != '\r') {
            int selected = i >= start && i < end;
            char glyph = c == '\n' || c == '\t' ? ' ' : c;
            draw_char(text_x + gw + 6 + col * FONT_W, text_y + 6 + (row - editor_scroll_row) * FONT_H, glyph,
                      editor_char_color(i, selected), selected ? accent_color() : ebg);
        }
        if (c == '\n') { row++; col = 0; } else col++;
    }
    if (editor_node < 0) wm_text_fit(text_x + gw + 6, text_y + 6, text_w - gw - 12, "Open a document in Files.", mfg, ebg);
    else if ((w - windows) == active_window && caret_row >= editor_scroll_row && caret_row < editor_scroll_row + rows) {
        fill_rect(text_x + gw + 6 + caret_col * FONT_W, text_y + 5 + (caret_row - editor_scroll_row) * FONT_H, 2, FONT_H, accent_color());
    }
    if (editor_node >= 0 && w->w >= 480) {
        char stats[64];
        editor_format_stats(stats, sizeof(stats));
        int sw_px = k_strlen(stats) * FONT_W;
        wm_text_fit(x + 6, w->y + w->h - 20, w->w - 52 - sw_px, editor_status ? editor_status :
                    editor_finding ? "Enter next  Shift+Enter prev  Esc edit" : "Ctrl+S save  Ctrl+F/H find/repl  Ctrl+L goto  Alt+L lines",
                    mfg, sbg);
        draw_text(w->x + w->w - 20 - sw_px, w->y + w->h - 20, stats, tfg, sbg);
    } else {
        wm_text_fit(x + 6, w->y + w->h - 20, w->w - 40, editor_status ? editor_status :
                    editor_finding ? "Enter next   Shift+Enter previous   Esc edit" : "Ctrl+S save   Ctrl+F find   Ctrl+C/V clipboard   Ctrl+Z undo",
                    mfg, sbg);
    }
    editor_extra_draw_overlay(w);
    if (editor_pending != EDITOR_NO_ACTION) draw_editor_dialog(w);
}

static void display_label(char *out, int max);
static void display_choose(void);
static int desktop_prefs_save(void);
static int sound_prefs_error;
#include "player.inc"
#include "pacing.inc"
#include "mixer.inc"
#include "vpkg.inc"
#include "snapshot.inc"
#include "installer.inc"
#include "x64/process.inc"
#include "help.inc"
#include "studio.inc"
#include "codex.inc"
#include "activity.inc"
#include "diag.inc"
#include "telemetry.inc"
#include "settings_extra.inc"

static int wm_settings_first(struct Window *w)
{
    int rows = (w->h - TITLEBAR_H - 92) / 28;
    if (rows < 1) rows = 1;
    return settings_selection >= rows ? settings_selection - rows + 1 : 0;
}

static void draw_settings_content(struct Window *w)
{
    if (settings_extra_draw(w)) return;
    u32 page_bg = settings_page_bg();
    u32 text_fg = settings_text_fg();
    u32 muted_fg = settings_muted_fg();
    u32 acc = settings_accent_col();
    u32 on_acc = settings_on_accent(acc);
    int x = w->x + 18;
    int y = settings_content_top(w);
    const char *labels[WM_SETTINGS_COUNT] = {
        "ACCENT",
        "WALLPAPER",
        "SHADOWS",
        "EDGE SNAP",
        "TILE WINDOWS",
        "CASCADE WINDOWS",
        "MASTER VOLUME",
        "MUTE OUTPUT",
        "TEST SOUND",
        "DISPLAY SIZE",
        "MUSIC PLAYER",
        "DESKTOP TARGET"
    };
    char values[WM_SETTINGS_COUNT][32];
    str_copy(values[0], accent_name(), sizeof(values[0]));
    str_copy(values[1], wallpaper_name(), sizeof(values[1]));
    str_copy(values[2], setting_shadows ? "ON" : "OFF", sizeof(values[2]));
    str_copy(values[3], setting_edge_snap ? "ON" : "OFF", sizeof(values[3]));
    str_copy(values[4], "F9", sizeof(values[4]));
    str_copy(values[5], "F10", sizeof(values[5]));
    values[6][0] = 0;
    append_str(values[6], sizeof(values[6]), "- ");
    append_u32(values[6], sizeof(values[6]), audio_volume());
    append_str(values[6], sizeof(values[6]), "% +");
    str_copy(values[7], audio_muted() ? "ON" : "OFF", sizeof(values[7]));
    str_copy(values[8], !audio_available() ? "NO OUTPUT" :
        audio_muted() || !audio_volume() ? "SILENT" : "PLAY", sizeof(values[8]));
    display_label(values[9], sizeof(values[9]));
    str_copy(values[10], media_playing ? "STOP" : media_message && media_name[0] ? "RETRY" :
             media_size ? "REPLAY" : "PLAY DEMO", sizeof(values[10]));
    str_copy(values[11], desktop_hz == 120 ? "120 Hz" : "60 Hz", sizeof(values[11]));
    draw_text(x, y, "SETTINGS", text_fg, page_bg);
    wm_text_fit(x, y + 18, w->w - 36,
        settings_selection == 11 ? (refresh_save_error ? "SAVE FAILED. SESSION ONLY." :
            "ENTER TO SWITCH BETWEEN 60 AND 120 HZ") :
        sound_prefs_error ? "AUDIO CHANGED FOR THIS SESSION. SAVE FAILED." :
        settings_selection == 10 ? (media_message ? media_message :
            media_name[0] ? media_name : "Blue Hour / MIDI demo") :
        settings_selection == 6 ? "LEFT/RIGHT CHANGE VOLUME" : "UP/DOWN OR WHEEL SELECT  ENTER CHANGE", muted_fg, page_bg);
    int first = wm_settings_first(w);
    for (int i = first; i < WM_SETTINGS_COUNT; i++) {
        int row_y = y + 44 + (i - first) * 28;
        if (row_y + 22 > w->y + w->h - 8) break;
        u32 bg = i == settings_selection ? acc : page_bg;
        u32 fg = i == settings_selection ? on_acc : text_fg;
        fill_rect(x, row_y, w->w - 36, 22, bg);
        wm_text_fit(x + 8, row_y + 7, w->w - 120, labels[i], fg, bg);
        wm_text_fit(x + w->w - 106, row_y + 7, 82, values[i], fg, bg);
    }
}

#include "net/preferences.inc"
static void scroll_cancel(void);
#include "net/browser.inc"
#include "ui/clients.inc"

static void draw_window(struct Window *w)
{
    int active = (w - windows) == active_window;
    if (!window_visible(w)) {
        return;
    }
    if (w->x - GLASS_SHADOW >= paint_right || w->y - GLASS_SHADOW >= paint_bottom ||
        w->x + w->w + GLASS_SHADOW <= paint_x ||
        w->y + w->h + GLASS_SHADOW + GLASS_DROP <= paint_y) return;
    draw_window_frame(w, active);
    vibe_ui_draw_window_client(w);
    if (!w->maximized) {
        u32 grip = active ? accent_color() : RGB(125, 143, 153);
        for (int i = 0; i < 3; i++) {
            fill_rect(w->x + w->w - 5 - i * 4, w->y + w->h - 4, 2, 2, grip);
            fill_rect(w->x + w->w - 4, w->y + w->h - 5 - i * 4, 2, 2, grip);
        }
    }
}

#define TASKBAR_START_X 118
#define WORKSPACE_BUTTON_W 64
static int task_workspace_x(void)
{
    return (int)screen_w - WORKSPACE_BUTTON_W - 34;
}

static int wm_taskbar_width(void)
{
    int count = 0;
    for (int i = 0; i < MAX_WINDOWS; i++)
        if (windows[i].used && !windows[i].closed && windows[i].workspace == current_workspace) count++;
    if (!count) return 130;
    int width = (task_workspace_x() - TASKBAR_START_X) / count - 4;
    return width > 144 ? 144 : width;
}

static void draw_taskbar(void)
{
    int y = (int)screen_h - TASKBAR_H;
    int x = TASKBAR_START_X;
    int button_w = wm_taskbar_width();
    glass_panel(0, y, screen_w, TASKBAR_H, 0, 0, theme_active()->bar_bg, 174);
    glass_span(0, y, screen_w, glass_mix(accent_color(), 0xffffff, 150), 80);
    int start_hover = point_in_rect(ui_hover_x, ui_hover_y, 8, y + 7, 96, 24);
    glass_button(8, y + 7, 96, 24, 8, accent_color(), app_menu_open ? 245 : start_hover ? 215 : 166);
    for (int i = 0; i < 5; i++) {
        static const int heights[] = {5, 9, 15, 9, 5};
        fill_rect(19 + i * 3, y + 19 - heights[i] / 2, 2, heights[i], 0x9fefff);
    }
    draw_text(42, y + 13, "vibeOS", 0xffffff, GLASS_TEXT);
    for (int i = 0; i < MAX_WINDOWS; i++) {
        struct Window *w = &windows[i];
        if (!w->used || w->closed || w->workspace != current_workspace) continue;
        int active = i == active_window && !w->minimized;
        int hovered = point_in_rect(ui_hover_x, ui_hover_y, x, y + 7, button_w, 24);
        u32 bg = active ? glass_mix(accent_color(), 0xc1e1ff, 66) : 0xc4daf6;
        glass_button(x, y + 7, button_w, 24, button_w < 16 ? 2 : 7, bg,
                     active ? 154 : hovered ? 74 : w->minimized ? 12 : 30);
        int compact = button_w < 40;
        int tx = compact ? x + (button_w - FONT_W) / 2 : x + 20;
        if (!compact)
            glass_button(x + 8, y + 16, 6, 6, 3, w->minimized ? 0xa9b8ce : 0x88f3df, 240);
        wm_text_fit(tx, y + 13, compact ? (button_w >= FONT_W ? FONT_W : 0) : button_w - 24,
                    w->title, w->minimized ? 0xc0cddd : 0xffffff, GLASS_TEXT);
        if (active) fill_rect(x + button_w / 4, y + 30, button_w / 2, 2, 0x95edff);
        x += button_w + 4;
    }
    int desk_x = task_workspace_x();
    glass_button(desk_x, y + 7, WORKSPACE_BUTTON_W, 24, 7, 0xcedeef, 33);
    draw_text(desk_x + 8, y + 13, current_workspace ? "Desk 2" : "Desk 1", 0xf1f6ff, GLASS_TEXT);
    draw_rect((int)screen_w - 22, y + 13, 13, 10, 0xbdd7f8);
    fill_rect((int)screen_w - 19, y + 24, 7, 1, 0xbdd7f8);
}

static int wm_menu_row_height(void) { return screen_h < 400 ? 13 : 24; }
static int wm_menu_first_row(void) { return screen_h < 400 ? 20 : 38; }
static int wm_menu_height(void)
{
    return wm_menu_first_row() + wm_menu_visible_rows() * wm_menu_row_height() + (screen_h < 400 ? 6 : 20);
}

static void draw_app_menu(void)
{
    int x = 8;
    int menu_h = wm_menu_height();
    int row_h = wm_menu_row_height();
    int first_row = wm_menu_first_row();
    int visible = wm_menu_visible_rows();
    int y = (int)screen_h - TASKBAR_H - menu_h - 4;
    u32 accent = accent_color();
    glass_shadow(x, y, MENU_W, menu_h);
    glass_panel(x, y, MENU_W, menu_h, 12, 12, 0x0b1a39, 171);
    int compact = screen_h < 400;
    if (!compact) glass_button(x + 12, y + 8, MENU_W - 24, 23, 6, 0xe4f4ff, 26);
    wm_text_fit(x + 19, y + (first_row - FONT_H) / 2, MENU_W - 36,
                menu_search[0] ? menu_search : "Applications", 0xffffff, GLASS_TEXT);
    static const u32 colors[MENU_ITEMS] = {
        0x8be5fc, 0x90efd7, 0xcfb1ff, 0xfcc27b, 0x92b7ff, 0x91e0f8, 0xff837c, 0x8fcafa, 0xfaa7a6,
        0x72e8b0, 0x9fd0ff, 0xff9ec7, 0xffd27a, 0x88f09c, 0xb8b2ff, 0x7beeff
    };
    int matched = 0, shown = 0;
    for (int i = 0; i < MENU_ITEMS; i++) {
        if (!menu_matches(i)) continue;
        int idx = matched++;
        if (idx < menu_scroll || shown >= visible) continue;
        int ry = y + first_row + shown++ * row_h;
        int hovered = point_in_rect(ui_hover_x, ui_hover_y, x + 12, ry, MENU_W - 24, row_h - 2);
        int selected = i == menu_index;
        if (selected || hovered)
            glass_button(x + 12, ry, MENU_W - 24, row_h - 1, compact ? 3 : 6,
                         selected ? accent : 0xe1edff, selected ? 198 : 45);
        glass_button(x + 19, ry + (row_h - 9) / 2, 8, 8, 4, colors[i], 230);
        draw_text(x + 36, ry + (row_h - 1 - FONT_H) / 2, menu_label(i), 0xf4f8ff, GLASS_TEXT);
        if (selected) draw_text(x + MENU_W - 28, ry + (row_h - 1 - FONT_H) / 2, ">", 0xb4eeff, GLASS_TEXT);
    }
    if (!shown) draw_text(x + 14, y + first_row + 4, "No matching application", 0xe5f3ff, GLASS_TEXT);
    if (!compact) draw_text(x + 16, y + menu_h - 17, "Type a name to search", 0xc3d9ef, GLASS_TEXT);
}

static void draw_cursor(void)
{
    int index = drag_mode == 2 ? drag_window : top_window_at(mouse_x, mouse_y);
    int edges = 0, text = 0;
    if (!app_menu_open && !tray_open && !session_dialog && index >= 0 && index < MAX_WINDOWS) {
        struct Window *w = &windows[index];
        edges = drag_mode == 2 ? drag_edges : window_resize_edges(w, mouse_x, mouse_y);
        text = !edges && w->app == APP_EDITOR && editor_pending == EDITOR_NO_ACTION &&
               editor_text_area(w, mouse_x, mouse_y);
    }
    cursor_drawn_x = mouse_x; cursor_drawn_y = mouse_y;
    if (!edges && !text && a11y_draw_large_cursor()) return;
    if (edges || text) {
        int horizontal = !!(edges & (WM_RESIZE_LEFT | WM_RESIZE_RIGHT));
        int vertical = !!(edges & (WM_RESIZE_TOP | WM_RESIZE_BOTTOM));
        int slope = !!(edges & WM_RESIZE_LEFT) == !!(edges & WM_RESIZE_TOP) ? 1 : -1;
        for (int pass = 0; pass < 2; pass++) {
            u32 color = pass ? RGB(255,255,255) : RGB(10,18,22);
            for (int y = -7; y <= 7; y++) for (int x = -7; x <= 7; x++) {
                int u = horizontal ? x : y;
                int v = horizontal ? y : x;
                if (horizontal && vertical) { u = (x + slope*y)/2; v = (y - slope*x); }
                int au = u < 0 ? -u : u, av = v < 0 ? -v : v;
                int ink = text ? x == 0 || ((y == -7 || y == 7) && x >= -3 && x <= 3)
                               : v == 0 || (au >= 3 && au <= 7 && av == 7 - au);
                if (!ink) continue;
                if (!pass) {
                    fb_put_pixel(mouse_x + x - 1, mouse_y + y, color);
                    fb_put_pixel(mouse_x + x + 1, mouse_y + y, color);
                    fb_put_pixel(mouse_x + x, mouse_y + y - 1, color);
                    fb_put_pixel(mouse_x + x, mouse_y + y + 1, color);
                } else fb_put_pixel(mouse_x + x, mouse_y + y, color);
            }
        }
        return;
    }
    static const char *shape[16] = {
        "X...........",
        "XX..........",
        "XOX.........",
        "XOOX........",
        "XOOOX.......",
        "XOOOOX......",
        "XOOOOOX.....",
        "XOOOOOOX....",
        "XOOOOOOOX...",
        "XOOOOXXXX...",
        "XOOXOX......",
        "XOX.XOX.....",
        "XX..XOX.....",
        "X....XOX....",
        ".....XOX....",
        "......X....."
    };
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 12; x++) {
            char c = shape[y][x];
            if (c == 'X') {
                fb_put_pixel(mouse_x + x, mouse_y + y, RGB(0, 0, 0));
            } else if (c == 'O') {
                fb_put_pixel(mouse_x + x, mouse_y + y, RGB(255, 255, 255));
            }
        }
    }
}

static void update_cursor_only(void)
{
    if (desktop_gpu) {
        if (gpu_desktop_frame(0)) return;
        damage_all();
        return;
    }
    present_rect(cursor_drawn_x - 9, cursor_drawn_y - 9, 22, 26);
    draw_cursor();
    svga_flush();
}

static int snap_target(int x, int y)
{
    if (!setting_edge_snap || drag_mode != 1 || drag_window < 0) return 0;
    if (x == drag_origin_x && y == drag_origin_y) return 0;
    if (x < 12) return 1;
    if (x >= (int)screen_w - 12) return 2;
    if (y <= WM_TOP) return 3;
    return 0;
}

static void draw_snap_preview(void)
{
    if (!snap_preview || drag_mode != 1 || drag_window < 0) return;
    int half = ((int)screen_w - 3 * WM_GAP) / 2;
    int x = snap_preview == 2 ? 2 * WM_GAP + half : WM_GAP;
    int w = snap_preview == 1 ? half : (int)screen_w - WM_GAP - x;
    int h = (int)screen_h - TASKBAR_H - WM_TOP - WM_GAP;
    draw_rect(x, WM_TOP, w, h, RGB(255,255,255));
    draw_rect(x + 1, WM_TOP + 1, w - 2, h - 2, accent_color());
    const char *label = snap_preview == 1 ? "Snap left" : snap_preview == 2 ? "Snap right" : "Maximize";
    ui_badge(x + 8, WM_TOP + 8, label, accent_color(), RGB(255,255,255));
}

/* Rebuild a pane's entire backdrop before a software blur. Two overlapping
 * panes may expose one another, so grow damage until its bounds stabilize.
 * The GPU path samples the finished texture and needs no extra repaint. */
static void glass_damage_panel(int x, int y, int width, int height)
{
    if (x < damage_right && x + width > damage_x &&
        y < damage_bottom && y + height > damage_y)
        damage_rect(x, y, width, height);
}

static void glass_damage(void)
{
    if (damage_right <= damage_x || damage_bottom <= damage_y) return;
    if (setting_shadows && drag_window >= 0 && drag_mode)
        damage_rect(damage_x - GLASS_SHADOW, damage_y - GLASS_SHADOW,
                    damage_right - damage_x + GLASS_SHADOW * 2,
                    damage_bottom - damage_y + GLASS_SHADOW * 2 + GLASS_DROP);
    if (desktop_gpu) return;
    int left, top, right, bottom;
    do {
        left = damage_x; top = damage_y; right = damage_right; bottom = damage_bottom;
        if (!left && !top && right >= (int)screen_w && bottom >= (int)screen_h) break;
        glass_damage_panel(0, 0, screen_w, 30);
        if (tray_open) glass_damage_panel(tray_x(), TRAY_Y, TRAY_W, TRAY_H);
        glass_damage_panel(0, screen_h - TASKBAR_H, screen_w, TASKBAR_H);
        if (app_menu_open)
            glass_damage_panel(8, screen_h - TASKBAR_H - wm_menu_height() - 4, MENU_W, wm_menu_height());
        if (session_dialog)
            glass_damage_panel(((int)screen_w - dialog_width()) / 2, ((int)screen_h - 106) / 2,
                               dialog_width(), 106);
        for (int i = 0; i < MAX_WINDOWS; i++) {
            struct Window *w = &windows[i];
            if (!window_visible(w)) continue;
            glass_damage_panel(w->x, w->y, w->w, TITLEBAR_H);
            if (w->app == APP_TERMINAL)
                glass_damage_panel(w->x, w->y + TITLEBAR_H, w->w, w->h - TITLEBAR_H);
            if (w->app == APP_EDITOR && editor_pending != EDITOR_NO_ACTION) {
                int x, y, width;
                editor_dialog_geometry(w, &x, &y, &width);
                glass_damage_panel(x, y, width, 80);
            }
            if (w->app == APP_FILES && files_action != FILES_BROWSE) {
                int x, y, width;
                files_dialog_rect(w, &x, &y, &width);
                glass_damage_panel(x, y, width, 84);
            }
        }
    } while (left != damage_x || top != damage_y || right != damage_right || bottom != damage_bottom);
}

static void draw_overlays(void)
{
    graphics_reset_clip();
    draw_snap_preview();
    if (app_menu_open) draw_app_menu();
    draw_taskbar();
    tray_draw_panel();
    session_draw();
    notify_draw_overlay();
    a11y_draw_loupe();
}

#include "gpu/layers.inc"

static void render(int motion_only)
{
    u32 started = platform_ticks_ms();
    int order[MAX_WINDOWS], count = 0;
    if (motion_only && gpu_stack_count && !frame_invalid) {
        gpu_place_windows(started);
        if (gpu_desktop_frame(2)) goto complete;
    }
    if (frame_invalid || gpu_layered) damage_all();
    else glass_damage();
    paint_x = damage_x; paint_y = damage_y;
    paint_right = damage_right; paint_bottom = damage_bottom;
    graphics_reset_clip();
    draw_desktop();
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (!windows[i].used) continue;
        int j = count++;
        while (j > 0 && windows[order[j-1]].z > windows[i].z) {
            order[j] = order[j-1]; j--;
        }
        order[j] = i;
    }
    if (gpu_layered && gpu_upload_windows(order, count)) {
        gpu_place_windows(started);
        if (gpu_desktop_frame(1)) goto complete;
    }
    for (int i = 0; i < count; i++) {
        struct Window *w = &windows[order[i]];
        int x = w->x;
        if (pacing_bench_active() && order[i] == active_window &&
            !w->maximized && !w->snapped && drag_window < 0 && !session_dialog)
            w->x = bench_position(w, started);
        draw_window(w);
        w->x = x;
    }
    draw_overlays();
    if (!desktop_gpu || !gpu_desktop_frame(1)) {
        if (frame_invalid) {
            paint_x = paint_y = 0;
            paint_right = screen_w;
            paint_bottom = screen_h;
        }
        present_frame();
        update_cursor_only();
    }
complete:
    if (!frame_count && desktop_gpu) serial_puts("GPU: VirGL active\n");
    frame_invalid = 0;
    cursor_dirty_x = mouse_x; cursor_dirty_y = mouse_y;
    u32 finished = platform_ticks_ms();
    pacing_rendered(finished, finished - started);
    telem_frame(finished - started);
    paint_x = paint_y = 0; paint_right = screen_w; paint_bottom = screen_h;
    damage_x = screen_w; damage_y = screen_h; damage_right = damage_bottom = 0;
    graphics_reset_clip();
}

static int ps2_wait_input_clear(void)
{
    int guard = 100000;
    while ((inb(0x64) & 0x02) && guard--) {
    }
    return guard > 0;
}

static int ps2_wait_output_full(void)
{
    int guard = 100000;
    while (!(inb(0x64) & 0x01) && guard--) {
    }
    return guard > 0;
}

static int mouse_write(u8 value)
{
    if (!ps2_wait_input_clear()) return 0;
    outb(0x64, 0xD4);
    if (!ps2_wait_input_clear()) return 0;
    outb(0x60, value);
    if (!ps2_wait_output_full()) return 0;
    return inb(0x60) == 0xFA;
}

static void mouse_set_rate(u8 rate)
{
    mouse_write(0xF3);
    mouse_write(rate);
}

static void mouse_init(void)
{
    mouse_buttons = 0;
    mouse_prev_buttons = 0;
    mouse_packet_index = 0;
    mouse_has_wheel = 0;
    if (!ps2_wait_input_clear()) return;
    outb(0x64, 0xA8);
    if (!ps2_wait_input_clear()) return;
    outb(0x64, 0x20);
    if (!ps2_wait_output_full()) return;
    u8 status = inb(0x60);
    status = (u8)((status | 0x02) & ~0x20);
    if (!ps2_wait_input_clear()) return;
    outb(0x64, 0x60);
    if (!ps2_wait_input_clear()) return;
    outb(0x60, status);
    mouse_write(0xF6);
    /* Try Intellimouse magic sequence for wheel: 200,100,80 then ID. */
    mouse_set_rate(200);
    mouse_set_rate(100);
    mouse_set_rate(80);
    if (ps2_wait_input_clear()) {
        outb(0x64, 0xD4);
        if (ps2_wait_input_clear()) {
            outb(0x60, 0xF2);
            if (ps2_wait_output_full()) {
                u8 ack = inb(0x60);
                if (ack == 0xFA && ps2_wait_output_full()) {
                    u8 id = inb(0x60);
                    if (id == 3 || id == 4) mouse_has_wheel = 1;
                }
            }
        }
    }
    mouse_write(0xF4);
    serial_puts("PS/2 mouse enabled");
    if (mouse_has_wheel) serial_puts(" with wheel\n");
    else serial_puts("\n");
    vmmouse_init();
}

static int taskbar_window_at(int x, int y)
{
    int bar_y = (int)screen_h - TASKBAR_H;
    int bx = TASKBAR_START_X;
    int button_w = wm_taskbar_width();
    if (!point_in_rect(x, y, 0, bar_y, (int)screen_w, TASKBAR_H)) {
        return -1;
    }
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].used && !windows[i].closed && windows[i].workspace == current_workspace) {
            if (point_in_rect(x, y, bx, bar_y + 7, button_w, 24)) {
                return i;
            }
            bx += button_w + 4;
        }
    }
    return -1;
}

static int files_click(struct Window *w, int x, int y);
static int settings_click(struct Window *w, int x, int y);

struct HoverArea { int id, x, y, w, h; };
static struct HoverArea hover_area(int x, int y)
{
    int tray = tray_hover(x, y);
    if (tray) {
        int left = tray_damage_left();
        return (struct HoverArea){300+tray, left, 0, (int)screen_w-left, tray_open ? TRAY_Y+TRAY_H : WM_TOP};
    }
    if (tray_open) return (struct HoverArea){0};
    int bar = (int)screen_h - TASKBAR_H;
    if (app_menu_open) {
        int first = bar - wm_menu_height() - 4 + wm_menu_first_row(), rh = wm_menu_row_height();
        if (x >= 20 && x < MENU_W - 4 && y >= first) {
            int row = (y - first) / rh;
            if (menu_item_in_row(row) >= 0)
                return (struct HoverArea){100 + row, 20, first + row*rh, MENU_W - 24, rh};
        }
    }
    if (point_in_rect(x, y, 8, bar + 7, 96, 24)) return (struct HoverArea){1,8,bar+7,96,24};
    int task = taskbar_window_at(x, y);
    if (task >= 0) return (struct HoverArea){10+task,TASKBAR_START_X,bar,task_workspace_x()-TASKBAR_START_X,TASKBAR_H};
    int index = top_window_at(x, y);
    if (index >= 0) {
        struct Window *w = &windows[index];
        int control = window_control_at(w, x, y);
        { int hc = vibe_ui_client_hover(w, x, y); if (hc) return (struct HoverArea){100+hc,w->x,w->y,w->w,w->h}; }
        if (control) return (struct HoverArea){30+index*3+control,w->x+w->w-80,w->y,78,TITLEBAR_H};
    } else {
        for (int i = 0; i < shortcut_count(); ++i) {
            int iy = shortcut_y(i);
            if (point_in_rect(x, y, 22, iy, 68, 62)) return (struct HoverArea){70+i,22,iy,68,62};
        }
    }
    return (struct HoverArea){0};
}

static void mouse_press(int x, int y)
{
    telem_inc_wm_click();
    if (session_dialog) { session_click(x, y); return; }
    if (tray_click(x, y)) return;
    if (notify_topbar_click(x, y)) return;
    int bar_y = (int)screen_h - TASKBAR_H;
    int menu_x = 8;
    int menu_h = wm_menu_height();
    int menu_y = (int)screen_h - TASKBAR_H - menu_h - 4;
    int first_row = wm_menu_first_row();
    if (app_menu_open && point_in_rect(x, y, menu_x, menu_y, MENU_W, menu_h)) {
        int row = y >= menu_y + first_row ? (y - menu_y - first_row) / wm_menu_row_height() : -1;
        int item = row >= 0 && x >= menu_x + 12 && x < menu_x + MENU_W - 12 ? menu_item_in_row(row) : -1;
        if (item >= 0 && item < MENU_ITEMS) {
            menu_index = item;
            open_menu_item(item);
        }
        return;
    }
    if (app_menu_open) {
        toggle_app_menu();
        return;
    }
    if (point_in_rect(x, y, 8, bar_y + 7, 96, 24)) {
        toggle_app_menu();
        return;
    }
    if (point_in_rect(x, y, task_workspace_x(), bar_y + 7, WORKSPACE_BUTTON_W, 24)) {
        wm_change_workspace(0);
        return;
    }
    if (point_in_rect(x, y, (int)screen_w - 24, bar_y, 24, TASKBAR_H)) {
        wm_show_desktop();
        app_menu_open = 0;
        return;
    }
    int task = taskbar_window_at(x, y);
    if (task >= 0) {
        if (active_window == task && !windows[task].minimized) {
            minimize_window(task);
        } else {
            bring_to_front(task);
        }
        app_menu_open = 0;
        return;
    }
    if (y >= bar_y) return;
    app_menu_open = 0;
    int index = top_window_at(x, y);
    if (index < 0) {
        active_window = -1;
        for (int icon = 0; icon < shortcut_count(); ++icon) {
            if (point_in_rect(x, y, 22, shortcut_y(icon), 72, 58)) {
                open_menu_item(shortcuts[icon].menu_id);
                break;
            }
        }
        return;
    }
    bring_to_front(index);
    struct Window *w = &windows[index];
    int control = window_control_at(w, x, y);
    if (control == 1) {
        minimize_window(index);
        return;
    }
    if (control == 2) {
        toggle_maximize(index);
        return;
    }
    if (control == 3) {
        close_window(index);
        return;
    }
    drag_edges = window_resize_edges(w, x, y);
    if (drag_edges) {
        drag_window = index;
        drag_mode = 2;
    } else if (point_in_rect(x, y, w->x, w->y, w->w, TITLEBAR_H)) {
        u32 now = platform_ticks_ms();
        if (wm_last_title_window == index && now - wm_last_title_time < 350 &&
            x >= wm_last_title_x - 5 && x <= wm_last_title_x + 5 &&
            y >= wm_last_title_y - 5 && y <= wm_last_title_y + 5) {
            toggle_maximize(index);
            wm_last_title_window = -1;
            drag_window = -1;
            drag_mode = 0;
            return;
        }
        wm_last_title_window = index;
        wm_last_title_time = now;
        wm_last_title_x = x;
        wm_last_title_y = y;
        drag_window = index;
        drag_mode = 1;
    } else {
        drag_window = -1;
        drag_mode = 0;
        if (vibe_ui_client_click(w, x, y)) return;
    }
    drag_origin_x = x;
    drag_origin_y = y;
    drag_start_x = w->x;
    drag_start_y = w->y;
    drag_start_w = w->w;
    drag_start_h = w->h;
}

static void mouse_drag(int x, int y)
{
    if (drag_window < 0 || drag_window >= MAX_WINDOWS) {
        return;
    }
    struct Window *w = &windows[drag_window];
    if (drag_mode == 3) {
        editor_cursor = editor_position(w, x, y);
        editor_follow_cursor = 1;
        return;
    }
    if (drag_mode == 4) {
        studio_drag(w, x, y);
        return;
    }
    int dx = x - drag_origin_x;
    int dy = y - drag_origin_y;
    if (dx > 4 || dx < -4 || dy > 4 || dy < -4) wm_last_title_window = -1;
    if (drag_mode == 1) {
        int target = snap_target(x, y);
        if (target != snap_preview) damage_all();
        snap_preview = target;
        if (w->maximized || w->snapped) {
            int grab_x = (drag_origin_x - drag_start_x) * w->restore_w / drag_start_w;
            wm_restore_geometry(w);
            drag_start_x = x - grab_x;
            drag_start_y = y - TITLEBAR_H / 2;
            drag_origin_x = x;
            drag_origin_y = y;
            dx = dy = 0;
        }
        w->x = drag_start_x + dx;
        w->y = drag_start_y + dy;
    } else if (drag_mode == 2) {
        w->snapped = 0;
        w->x = drag_start_x;
        w->y = drag_start_y;
        w->w = drag_start_w;
        w->h = drag_start_h;
        if (drag_edges & WM_RESIZE_LEFT) {
            w->w = drag_start_w - dx;
            if (w->w < w->min_w) w->w = w->min_w;
            w->x = drag_start_x + drag_start_w - w->w;
        }
        if (drag_edges & WM_RESIZE_RIGHT) w->w = drag_start_w + dx;
        if (drag_edges & WM_RESIZE_TOP) {
            w->h = drag_start_h - dy;
            if (w->h < w->min_h) w->h = w->min_h;
            w->y = drag_start_y + drag_start_h - w->h;
        }
        if (drag_edges & WM_RESIZE_BOTTOM) w->h = drag_start_h + dy;
    }
    constrain_window(w);
}

static void wm_finish_drag(int x, int y)
{
    if (drag_mode == 4 && drag_window >= 0 && drag_window < MAX_WINDOWS) {
        studio_release(&windows[drag_window], x, y);
        return;
    }
    if (snap_preview) damage_all();
    snap_preview = 0;
    int target = snap_target(x, y);
    if (!target || drag_window >= MAX_WINDOWS) return;
    active_window = drag_window;
    if (target == 1) wm_snap_active(-1);
    else if (target == 2) wm_snap_active(1);
    else if (!windows[drag_window].maximized) toggle_maximize(drag_window);
}

#include "scroll.inc"

static int mouse_event(int x, int y, int buttons, int wheel)
{
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x >= (int)screen_w) x = screen_w - 1;
    if (y >= (int)screen_h) y = screen_h - 1;
    int moved = mouse_x != x || mouse_y != y;
    int changed = moved ? DIRTY_CURSOR : 0;
    if (moved && tray_open && tray_focus && tray_hover(x,y)) {
        tray_focus = TRAY_NONE;
        changed |= DIRTY_FULL;
    }
    mouse_x = ui_hover_x = x; mouse_y = ui_hover_y = y;
    int previous = mouse_buttons;
    mouse_prev_buttons = mouse_buttons = buttons;
    if (login_active) {
        if (login_pointer(x, y, (buttons & 1) && !(previous & 1))) changed |= DIRTY_FULL;
        return changed;
    }
    if (lock_requested) return 0;
    if (wheel_motion.remaining && (buttons != previous || (moved && !scroll_target_valid())))
        scroll_cancel();
    /* A benchmark temporarily transforms the scene. Consume the click
     * instead of activating a control at its untransformed coordinates. */
    if (pacing_bench_active() && (buttons || wheel)) {
        bench_stop();
        return DIRTY_FULL;
    }
    if ((buttons & 1) && !(previous & 1)) {
        mouse_press(x, y);
        changed |= DIRTY_FULL;
    } else if ((previous & 1) && tray_drag(x, buttons & 1)) {
        changed |= DIRTY_FULL;
    } else if (!(buttons & 1) && (previous & 1)) {
        if (canvas.visible && canvas_ui_active()) canvas_pointer(&windows[0], x, y, 0);
        wm_finish_drag(x, y);
        drag_window = -1; drag_mode = 0;
        changed |= DIRTY_FULL;
    } else if (moved && (buttons & 1) && drag_window >= 0) {
        mouse_drag(x, y);
        changed |= DIRTY_FULL;
    } else if (moved && canvas.visible && canvas_ui_active() &&
               !app_menu_open && !tray_open && !session_dialog &&
               top_window_at(x, y) == 0) {
        canvas_pointer(&windows[0], x, y, buttons & 1);
        if (buttons & 1) changed |= DIRTY_FULL;
    }
    if ((buttons & 2) && !(previous & 2) && !session_dialog) {
        toggle_app_menu(); changed |= DIRTY_FULL;
    }
    if (wheel && mouse_scroll(wheel)) changed |= DIRTY_FULL;
    return changed;
}

static int mouse_poll(void)
{
    int changed = 0;
    u8 ps2 = inb(0x64);
    /* VMMouse sends an auxiliary PS/2 interrupt to announce queue data.
       Discard those notification bytes before processing the absolute events. */
    if (vmmouse_present) {
        if ((ps2 & 0x21) != 0x21) return 0;
        for (int n = 0; n < 192 && (inb(0x64) & 0x21) == 0x21; n++) (void)inb(0x60);
        u32 status = vmware_call(VMMOUSE_CMD_STATUS, 0, NULL, NULL, NULL);
        unsigned count = status & 0xffff;
        if ((status & VMMOUSE_ERROR) == VMMOUSE_ERROR || (count % 4)) {
            vmware_call(VMMOUSE_CMD_COMMAND, VMMOUSE_SUB_DISABLE, NULL, NULL, NULL);
            mouse_buttons = mouse_prev_buttons = mouse_packet_index = 0;
            drag_window = -1; drag_mode = 0;
            vmmouse_init();
            return DIRTY_FULL;
        }
        for (unsigned n = 0; n < count; n += 4) {
            u32 bx, cx, dz;
            u32 event = vmware_call(VMMOUSE_CMD_DATA, 4, &bx, &cx, &dz);
            int relative = (event & VMMOUSE_REL_FLAG) != 0;
            int x = relative ? mouse_x + (int)bx : (int)((bx & 65535u) * (screen_w - 1) / 65535u);
            int y = relative ? mouse_y - (int)cx : (int)((cx & 65535u) * (screen_h - 1) / 65535u);
            int buttons = ((event & 0x20) != 0) | (((event & 0x10) != 0) << 1) | (((event & 8) != 0) << 2);
            changed |= mouse_event(x, y, buttons, (signed char)dz);
        }
        return changed;
    }
    int want = mouse_has_wheel ? 4 : 3;
    for (int n = 0; n < 192 && (inb(0x64) & 0x21) == 0x21; n++) {
        u8 byte = inb(0x60);
        if (!mouse_packet_index && !(byte & 8)) continue;
        mouse_packet[mouse_packet_index++] = byte;
        if (mouse_packet_index != want) continue;
        mouse_packet_index = 0;
        u8 flags = mouse_packet[0];
        int dx = flags & 0xc0 ? 0 : (int)mouse_packet[1] - ((flags & 16) ? 256 : 0);
        int dy = flags & 0xc0 ? 0 : (int)mouse_packet[2] - ((flags & 32) ? 256 : 0);
        int wheel = mouse_has_wheel ? (mouse_packet[3] & 15) : 0;
        if (wheel & 8) wheel -= 16;
        changed |= mouse_event(mouse_x + dx, mouse_y - dy, flags & 7, wheel);
    }
    return changed;
}

static int keyboard_decode(u8 sc)
{
    if ((sc & 0x7f) == 0x1d || (sc & 0x7f) == 0x38) {
        int *modifier = (sc & 0x7f) == 0x1d ? &keyboard_ctrl : &keyboard_alt;
        int side = keyboard_extended ? 2 : 1;
        if (sc & 0x80) *modifier &= ~side;
        else { *modifier |= side; a11y_handle_modifier((sc & 0x7f) == 0x1d ? 1 : 2, 1); }
        if (!keyboard_alt) switch_count = 0;
        keyboard_extended = 0;
        return KEY_NONE;
    }
    if (sc == 0x3a) { keyboard_caps ^= 1; return KEY_NONE; }
    if (sc == 0xE0) {
        keyboard_extended = 1;
        return KEY_NONE;
    }
    if (sc & 0x80) {
        u8 released = sc & 0x7F;
        if (released == 0x2A || released == 0x36) {
            keyboard_shift &= ~(released == 0x2a ? 1 : 2);
        }
        keyboard_extended = 0;
        return KEY_NONE;
    }
    if (keyboard_extended) {
        keyboard_extended = 0;
        if (sc == 0x47) return KEY_HOME;
        if (sc == 0x4f) return KEY_END;
        if (sc == 0x53) return KEY_DELETE;
        if (sc == 0x49) return KEY_PGUP;
        if (sc == 0x51) return KEY_PGDOWN;
        if (sc == 0x48) {
            return KEY_UP;
        }
        if (sc == 0x50) {
            return KEY_DOWN;
        }
        if (sc == 0x4B) {
            return KEY_LEFT;
        }
        if (sc == 0x4D) {
            return KEY_RIGHT;
        }
        return KEY_NONE;
    }
    if (sc == 0x2A || sc == 0x36) {
        keyboard_shift |= sc == 0x2a ? 1 : 2;
        a11y_handle_modifier(0, 1);
        return KEY_NONE;
    }
    if (sc == 0x1C) {
        return KEY_ENTER;
    }
    if (sc == 0x0E) {
        return KEY_BACKSPACE;
    }
    if (sc == 0x01) {
        return KEY_ESC;
    }
    if (sc == 0x3B) {
        return KEY_F1;
    }
    if (sc == 0x3C) {
        return KEY_F2;
    }
    if (sc == 0x3D) {
        return KEY_F3;
    }
    if (sc == 0x3E) {
        return keyboard_alt ? KEY_CLOSE : KEY_F4;
    }
    if (sc == 0x3F) {
        return KEY_F5;
    }
    if (sc == 0x40) {
        return KEY_F6;
    }
    if (sc >= 0x41 && sc <= 0x44) return KEY_F7 + sc - 0x41;
    if (sc == 0x57) return KEY_F11;
    if (sc == 0x0F) {
        return KEY_TAB;
    }

    static const char normal[128] = {
        [0x02] = '1', [0x03] = '2', [0x04] = '3', [0x05] = '4',
        [0x06] = '5', [0x07] = '6', [0x08] = '7', [0x09] = '8',
        [0x0A] = '9', [0x0B] = '0', [0x0C] = '-', [0x0D] = '=',
        [0x10] = 'q', [0x11] = 'w', [0x12] = 'e', [0x13] = 'r',
        [0x14] = 't', [0x15] = 'y', [0x16] = 'u', [0x17] = 'i',
        [0x18] = 'o', [0x19] = 'p', [0x1A] = '[', [0x1B] = ']',
        [0x1E] = 'a', [0x1F] = 's', [0x20] = 'd', [0x21] = 'f',
        [0x22] = 'g', [0x23] = 'h', [0x24] = 'j', [0x25] = 'k',
        [0x26] = 'l', [0x27] = ';', [0x28] = '\'', [0x29] = '`',
        [0x2B] = '\\', [0x2C] = 'z', [0x2D] = 'x', [0x2E] = 'c',
        [0x2F] = 'v', [0x30] = 'b', [0x31] = 'n', [0x32] = 'm',
        [0x33] = ',', [0x34] = '.', [0x35] = '/', [0x39] = ' '
    };
    static const char shifted[128] = {
        [0x02] = '!', [0x03] = '@', [0x04] = '#', [0x05] = '$',
        [0x06] = '%', [0x07] = '^', [0x08] = '&', [0x09] = '*',
        [0x0A] = '(', [0x0B] = ')', [0x0C] = '_', [0x0D] = '+',
        [0x10] = 'Q', [0x11] = 'W', [0x12] = 'E', [0x13] = 'R',
        [0x14] = 'T', [0x15] = 'Y', [0x16] = 'U', [0x17] = 'I',
        [0x18] = 'O', [0x19] = 'P', [0x1A] = '{', [0x1B] = '}',
        [0x1E] = 'A', [0x1F] = 'S', [0x20] = 'D', [0x21] = 'F',
        [0x22] = 'G', [0x23] = 'H', [0x24] = 'J', [0x25] = 'K',
        [0x26] = 'L', [0x27] = ':', [0x28] = '"', [0x29] = '~',
        [0x2B] = '|', [0x2C] = 'Z', [0x2D] = 'X', [0x2E] = 'C',
        [0x2F] = 'V', [0x30] = 'B', [0x31] = 'N', [0x32] = 'M',
        [0x33] = '<', [0x34] = '>', [0x35] = '?', [0x39] = ' '
    };
    int eff_ctrl = keyboard_ctrl || a11y_sticky_ctrl;
    int eff_shift = keyboard_shift || a11y_sticky_shift;
    int decoded = 0;
    if (eff_ctrl && normal[sc] >= 'a' && normal[sc] <= 'z') decoded = normal[sc] - 'a' + 1;
    else if (keyboard_caps && normal[sc] >= 'a' && normal[sc] <= 'z')
        decoded = eff_shift ? normal[sc] : normal[sc] - 'a' + 'A';
    else decoded = eff_shift && shifted[sc] ? shifted[sc] : normal[sc];
    if (decoded && a11y_sticky_keys) a11y_consume_sticky();
    return decoded;
}

unsigned doom_platform_ticks_ms(void) { return platform_ticks_ms(); }
void doom_platform_log(const char *message) { serial_puts(message); }
int doom_platform_read_sectors(unsigned lba, unsigned count, void *out) { return ata_read_sectors(lba, count, out); }
int doom_platform_read_sector(unsigned lba, void *sector) { return ata_read_sector(lba, sector); }
int doom_platform_write_sector(unsigned lba, const void *sector) { return ata_write_sector(lba, sector); }

#include "game-window.inc"

void doom_platform_pump(void)
{
    /* The desktop owns PS/2 while the windowed engine is ticking. It
     * delivers raw game keys once per frame and keeps mouse packet framing. */
    if (doom_windowed || doom_suspended) return;
    for (int i = 0; i < 128 && (inb(0x64) & 1); i++) {
        u8 status = inb(0x64);
        u8 sc = inb(0x60);
        if (status & 0x20) continue;
        int key = keyboard_decode(sc);
        if (sc == 0x58) { game_suspend_to_desktop(); break; }
        if (sc == 0x57 || (keyboard_alt && key == KEY_TAB)) {
            game_set_windowed(1);
            if (key == KEY_TAB) { wm_alt_tab(0); doom_stop(); doom_suspended = 1; }
            break;
        }
        doom_key(sc);
    }
}

static void doom_present(void)
{
    gpu_stack_count = 0;
    const u32 *src = doom_framebuffer();
    if (!src) return;
    int scale = (int)screen_w / DOOM_WIDTH;
    if (scale > ((int)screen_h - 26) / DOOM_HEIGHT) scale = ((int)screen_h - 26) / DOOM_HEIGHT;
    if (scale < 1) scale = 1;
    int width = DOOM_WIDTH * scale, height = DOOM_HEIGHT * scale;
    int left = ((int)screen_w - width) / 2;
    int top = ((int)screen_h - height) / 2;
    graphics_reset_clip();
    if (frame_invalid) {
        fill_rect(0, 0, screen_w, screen_h, RGB(6, 10, 16));
        draw_text(12, 10, "DOOM   F11 WINDOW   F12 DESKTOP   ARROWS MOVE   CTRL FIRE   SPACE USE", RGB(174, 196, 213), RGB(6, 10, 16));
    }
    for (int y = 0; y < DOOM_HEIGHT; y++) {
        int py = top + y * scale;
        if (py < 0 || py >= (int)screen_h) continue;
        u32 *dst = backbuffer + py * screen_w + left;
        for (int x = 0; x < DOOM_WIDTH; x++) {
            u32 pixel = src[y * DOOM_WIDTH + x];
            for (int dx = 0; dx < scale; dx++) *dst++ = pixel;
        }
        for (int dy = 1; dy < scale && py + dy < (int)screen_h; dy++) {
            u32 *row = backbuffer + (py + dy) * screen_w + left;
            u32 *first = backbuffer + py * screen_w + left;
            u32 count = (u32)width;
            __asm__ volatile ("rep movsl" : "+D"(row), "+S"(first), "+c"(count) : : "memory");
        }
    }
    game_count_frame();
    if (screen_w >= 800) {
        char fps[24] = "FPS "; append_u32(fps, sizeof(fps), doom_fps);
        fill_rect((int)screen_w - 88, 8, 88, FONT_H, RGB(6, 10, 16));
        draw_text((int)screen_w - 88, 8, fps, RGB(174, 196, 213), RGB(6, 10, 16));
    }
    /* Every gameplay frame changes most of this viewport. A contiguous blit
       is cheaper than scanning a full desktop of damage tiles at 35 Hz. */
    if (desktop_gpu) {
        if (gpu_cursor_visible) {
            vgpu_cursor(mouse_x, mouse_y, 0, NULL);
            gpu_cursor_visible = 0;
        }
        if (gpu_flip(0, 0, screen_w, screen_h, 0.f)) {
            frame_invalid = 0;
            return;
        }
    }
    if (frame_invalid) present_frame();
    else {
        present_rect(left, top, width, height);
        if (screen_w >= 800) present_rect((int)screen_w - 88, 8, 88, FONT_H);
        presented_kib += (u32)(width * height * bytes_per_pixel) / 1024;
    }
    svga_flush();
}

static void doom_launch(void)
{
    if (!doom_memory_ready) {
        app_menu_open = 0; open_app(APP_TERMINAL);
        term_println("DOOM needs 128 MiB VM memory (contiguous RAM through 96 MiB).");
        return;
    }
    app_menu_open = 0;
    sound_media_stop();
    if (gpu_stack_count) {
        if (gpu_readback((u32 *)SHADOWBUFFER_ADDR, screen_w * screen_h))
            k_memcpy(backbuffer, (u32 *)SHADOWBUFFER_ADDR, screen_w * screen_h * 4);
        else if (!gpu_active()) gpu_fallback();
        gpu_stack_count = 0;
    }
    graphics_reset_clip();
    int panel_w = screen_w < 320 ? (int)screen_w - 12 : 280;
    int panel_x = ((int)screen_w - panel_w) / 2, panel_y = (int)screen_h / 2 - 25;
    ui_panel(panel_x, panel_y, panel_w, 50, RGB(28, 47, 64), accent_color());
    wm_text_fit(panel_x + 14, panel_y + 19, panel_w - 28,
                doom_suspended ? "RESUMING DOOM..." : "STARTING DOOM...", RGB(244, 247, 249), RGB(28, 47, 64));
    if (!desktop_gpu || !gpu_flip(0, 0, screen_w, screen_h, 0.f)) {
        present_rect(panel_x, panel_y, panel_w, 50);
        svga_flush();
    }
    doom_suspended = 0;
    switch_count = keyboard_shift = keyboard_ctrl = keyboard_extended = keyboard_alt = 0;
    mouse_packet_index = 0;
    drag_window = -1;
    if (!doom_start()) {
        frame_invalid = 1; open_app(APP_TERMINAL);
        activity_note(doom_status());
        term_println(doom_status());
        if (!doom_has_wad()) term_println("On host: make doom-image (Freedoom), or make doom-image WAD=/path/doom.wad");
        return;
    }
    struct Window *game = &windows[window_for_app(APP_DOOM)];
    game->closed = 0;
    game->workspace = current_workspace;
    if (doom_windowed) bring_to_front(window_for_app(APP_DOOM));
    else minimize_window(window_for_app(APP_DOOM));
    app_menu_open = 0;
    frame_invalid = doom_view_transition = 1;
    doom_sample_ms = platform_ticks_ms(); doom_sample_frames = doom_frame_count;
    serial_puts("DOOM active; F12 returns to desktop\n");
}

static void cmd_video(void)
{
    char line[128] = "VIDEO ";
    append_u32(line, sizeof(line), screen_w); append_str(line, sizeof(line), "x");
    append_u32(line, sizeof(line), screen_h); append_str(line, sizeof(line), "x");
    append_u32(line, sizeof(line), screen_bpp); append_str(line, sizeof(line), ", pitch ");
    append_u32(line, sizeof(line), screen_pitch); term_println(line);
    if (desktop_gpu) {
        term_println("VirtIO GPU / VirGL 3D compositor, glass and perspective.");
        if (gpu_layered) term_println("GPU window layers and cached motion.");
        term_println(gpu_cursor_soft ? "Composited pointer" : "Hardware pointer");
    } else if (display_device == DISPLAY_VMWARE) svga_describe();
    else term_println("Software compositor, 32x32 damage tiles.");
    pacing_status();
    term_println("DISPLAY opens the live resolution picker.");
}

static void cmd_perf(void)
{
    char line[128] = "Desktop frames: ";
    append_u32(line, sizeof(line), frame_count); append_str(line, sizeof(line), "; last composition ms: ");
    append_u32(line, sizeof(line), frame_time_ms); term_println(line);
    pacing_stats();
    str_copy(line, "Presented KiB: ", sizeof(line)); append_u32(line, sizeof(line), presented_kib);
    append_str(line, sizeof(line), "; DOOM frames: "); append_u32(line, sizeof(line), doom_frame_count);
    term_println(line);
    str_copy(line, "Last DOOM FPS: ", sizeof(line)); append_u32(line, sizeof(line), doom_fps); term_println(line);
    term_println("PIT: 1000 Hz; CPU halts while idle. DOOM simulation: 35 tics/sec.");
}

static void cmd_free(void)
{
    char line[128] = "E820 usable RAM KiB: ";
    append_u32(line, sizeof(line), memory_bytes / 1024); term_println(line);
    str_copy(line, "DOOM heap used / reserved KiB: ", sizeof(line));
    append_u32(line, sizeof(line), doom_heap_used() / 1024); append_str(line, sizeof(line), " / 65536");
    term_println(line);
    term_println("Fixed memory regions; no process allocator or virtual memory yet.");
}

static void print_prompted_command(const char *line)
{
    term_print("/> ");
    term_println(line);
}

static void print_node_listing_line(int node)
{
    char line[96];
    line[0] = 0;
    if (fs_is_dir(node)) {
        append_str(line, sizeof(line), "DIR  ");
        append_str(line, sizeof(line), fs_dir[node].name);
        append_str(line, sizeof(line), "/");
    } else {
        append_str(line, sizeof(line), "FILE ");
        append_str(line, sizeof(line), fs_dir[node].name);
        append_str(line, sizeof(line), "  ");
        append_u32(line, sizeof(line), fs_dir[node].size);
        append_str(line, sizeof(line), "B");
    }
    term_println(line);
}

static void cmd_ls(const char *path)
{
#if !__STDC_HOSTED__
    if (path && (str_eq_ci(path, "/proc") || str_eq_ci(path, "/proc/"))) {
        static const char *const proc_names[] = {
            "sysinfo", "files", "apps", "windows", "events",
            "klog", "telemetry", "mixer", "snapshots", "vpkg", "disks"
        };
        term_println("DIR  ../");
        for (unsigned i = 0; i < sizeof(proc_names) / sizeof(proc_names[0]); i++) {
            term_print("PROC ");
            term_println(proc_names[i]);
        }
        return;
    }
#endif
    int node = path && *path ? fs_resolve(path) : cwd_node;
    int any = 0;
#if !__STDC_HOSTED__
    char abs_dir[128];
    abs_dir[0] = 0;
    if (node >= 0) {
        if (fs_is_file(node)) {
            print_node_listing_line(node);
            return;
        }
        fs_path_for_node(node, abs_dir, sizeof(abs_dir));
    } else if (path && path[0] == '/') {
        str_copy(abs_dir, path, sizeof(abs_dir));
    } else {
        term_println("NOT FOUND");
        return;
    }
    if (node != FS_ROOT) {
        term_println("DIR  ../");
    }
    if (node >= 0) {
        for (int i = 0; i < FS_MAX_NODES; i++) {
            if (fs_dir[i].used && i != node && fs_dir[i].parent == (u16)node) {
                print_node_listing_line(i);
                any = 1;
            }
        }
    }
    /* Overlay read-only AppFS entries when listing /bin or /share subdirs. */
    {
        char pfx[128];
        str_copy(pfx, abs_dir, sizeof(pfx));
        int plen = k_strlen(pfx);
        while (plen > 1 && pfx[plen - 1] == '/') pfx[--plen] = 0;
        if (str_eq_ci(pfx, "/bin") || str_eq_ci(pfx, "/share") ||
            (plen > 7 && pfx[0] == '/' &&
             upper_char(pfx[1]) == 'S' && upper_char(pfx[2]) == 'H' &&
             upper_char(pfx[3]) == 'A' && upper_char(pfx[4]) == 'R' &&
             upper_char(pfx[5]) == 'E' && pfx[6] == '/')) {
            append_str(pfx, sizeof(pfx), "/");
            plen = k_strlen(pfx);
            unsigned total = appfs_count();
            for (unsigned i = 0; i < total; i++) {
                AppFile af;
                if (!appfs_entry(i, &af)) break;
                int match = 1;
                for (int k = 0; k < plen; k++) {
                    if (upper_char(af.path[k]) != upper_char(pfx[k])) { match = 0; break; }
                }
                if (!match) continue;
                const char *rest = af.path + plen;
                int has_slash = 0;
                for (int k = 0; rest[k]; k++) if (rest[k] == '/') { has_slash = 1; break; }
                if (has_slash || !rest[0]) continue;
                char line[96];
                line[0] = 0;
                append_str(line, sizeof(line), "FILE ");
                append_str(line, sizeof(line), rest);
                append_str(line, sizeof(line), "  ");
                append_u32(line, sizeof(line), af.size);
                append_str(line, sizeof(line), "B");
                term_println(line);
                any = 1;
            }
            if (node < 0 && !any) {
                term_println("NOT FOUND");
                return;
            }
        } else if (node < 0) {
            term_println("NOT FOUND");
            return;
        }
    }
#else
    if (node < 0) {
        term_println("NOT FOUND");
        return;
    }
    if (fs_is_file(node)) {
        print_node_listing_line(node);
        return;
    }
    if (node != FS_ROOT) {
        term_println("DIR  ../");
    }
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used && i != node && fs_dir[i].parent == (u16)node) {
            print_node_listing_line(i);
            any = 1;
        }
    }
#endif
    if (!any) {
        term_println("EMPTY");
    }
}

static void cmd_pwd(void)
{
    char path[128];
    fs_path_for_node(cwd_node, path, sizeof(path));
    term_println(path);
}

static void cmd_tree_node(int node, int depth)
{
    char line[96];
    if (depth > 6 || node < 0 || !fs_dir[node].used) {
        return;
    }
    line[0] = 0;
    for (int i = 0; i < depth; i++) {
        append_str(line, sizeof(line), "  ");
    }
    if (node == FS_ROOT) {
        append_str(line, sizeof(line), "/");
    } else {
        append_str(line, sizeof(line), fs_dir[node].name);
        if (fs_is_dir(node)) {
            append_str(line, sizeof(line), "/");
        }
    }
    term_println(line);
    if (fs_is_dir(node)) {
        for (int i = 0; i < FS_MAX_NODES; i++) {
            if (fs_dir[i].used && i != node && fs_dir[i].parent == (u16)node) {
                cmd_tree_node(i, depth + 1);
            }
        }
    }
}

static void cmd_tree(const char *path)
{
    int node = path && *path ? fs_resolve(path) : cwd_node;
    if (node < 0) {
        term_println("NOT FOUND");
        return;
    }
    cmd_tree_node(node, 0);
}

static void cmd_stat(const char *path)
{
    int node = fs_resolve(path);
    char line[128];
    char full[128];
    if (node < 0) {
        term_println("NOT FOUND");
        return;
    }
    fs_path_for_node(node, full, sizeof(full));
    line[0] = 0;
    append_str(line, sizeof(line), fs_is_dir(node) ? "DIR  " : "FILE ");
    append_str(line, sizeof(line), full);
    term_println(line);
    line[0] = 0;
    append_str(line, sizeof(line), "SIZE ");
    append_u32(line, sizeof(line), fs_dir[node].size);
    append_str(line, sizeof(line), "B");
    term_println(line);
}

static void cmd_nodes(void)
{
    int used = 0;
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used) {
            used++;
        }
    }
    char line[64];
    line[0] = 0;
    append_str(line, sizeof(line), "NODES ");
    append_u32(line, sizeof(line), (u32)used);
    append_str(line, sizeof(line), "/");
    append_u32(line, sizeof(line), FS_MAX_NODES);
    term_println(line);
}

static char *skip_spaces(char *p)
{
    while (*p == ' ' || *p == '\t' || *p == '\r') p++;
    return p;
}

/* Compact in place, preserving quoted metacharacters as ordinary arguments. */
static int split_args(char *line, char **argv, u8 *kinds, int max)
{
    char *read = line;
    char *write = line;
    int argc = 0;
    while (*(read = skip_spaces(read))) {
        if (*read == '#') break;
        if (argc == max) return -1;
        argv[argc] = write;
        kinds[argc] = 0;
        if (*read == '>') {
            kinds[argc] = 1;
            read++;
            if (*read == '>') { kinds[argc] = 2; read++; }
            argc++;
            continue;
        }
        int quote = 0;
        while (*read) {
            char c = *read;
            if (!quote && (c == ' ' || c == '\t' || c == '\r' || c == '>')) break;
            read++;
            if (c == '\\' && quote != '\'') {
                if (!*read) return -2;
                c = *read++;
                if (quote == '"') {
                    if (c == 'n') c = '\n';
                    else if (c == 't') c = '\t';
                    else if (c == 'r') c = '\r';
                }
            } else if (c == '\'' || c == '"') {
                if (!quote) { quote = c; continue; }
                if (quote == c) { quote = 0; continue; }
            } else if (!quote && (c == '|' || c == '&' || c == '<')) {
                return -3;
            }
            *write++ = c;
        }
        if (quote) return -2;
        /* Consume a delimiter before terminating: read and write may coincide. */
        if (*read == '>') {
            int kind = 1;
            read++;
            if (*read == '>') { kind = 2; read++; }
            *write++ = 0;
            argc++;
            if (argc == max) return -1;
            argv[argc] = write;
            kinds[argc] = (u8)kind;
            argc++;
        } else {
            if (*read) read++;
            *write++ = 0;
            argc++;
        }
    }
    return argc;
}

static void cmd_identity(int argc, char **argv)
{
    if (argc != 1) { term_println("This command takes no arguments."); return; }
    if (str_eq_ci(argv[0], "whoami")) term_println(account_name(account_current()));
    else if (str_eq_ci(argv[0], "helpapp")) help_open();
    else if (shell_script_depth) term_println("Use an interactive Terminal for account changes.");
    else if (str_eq_ci(argv[0], "lock")) session_lock();
    else if (account_current() != 0) term_println("Only the administrator can add accounts.");
    else if (account_count() >= ACCOUNT_LIMIT) term_println("All account slots are in use.");
    else lock_requested = 2;
}

static void shell_execute(char *line);

static void shell_join(char *out, int max, int argc, char **argv, int first)
{
    out[0] = 0;
    for (int i = first; i < argc; i++) {
        if (i > first) append_str(out, max, " ");
        append_str(out, max, argv[i]);
    }
}

static void shell_number(const char *label, u32 value, const char *suffix)
{
    char text[96];
    str_copy(text, label, sizeof(text));
    append_u32(text, sizeof(text), value);
    append_str(text, sizeof(text), suffix);
    term_println(text);
}

static int shell_parse_count(const char *text, u32 *value)
{
    u32 n = 0;
    if (!*text) return 0;
    while (*text) {
        if (*text < '0' || *text > '9' || n > 100000) return 0;
        n = n * 10 + (u32)(*text++ - '0');
    }
    *value = n;
    return 1;
}

/* Independent versioned record. One preference change cannot reset others. */
static void sound_prefs_load(void)
{
    u8 record[3]; u32 size;
    if (fs_read_file("/etc/audio.cfg", record, sizeof(record), &size) &&
        size == sizeof(record) && record[0] == 1 && record[1] <= 100 && record[2] <= 1)
        audio_set_master(record[1], record[2]);
}

static void sound_change(int volume, int mute)
{
    audio_set_master(volume, mute);
    u8 record[] = {1, (u8)audio_volume(), (u8)audio_muted()};
    sound_prefs_error = !fs_write_file("/etc/audio.cfg", record, sizeof(record));
    if (sound_prefs_error) term_println("Audio changed for this session. Saving preferences failed.");
}

static void cmd_sound(int argc, char **argv)
{
    u32 level;
    if (argc == 2 && str_eq_ci(argv[1], "stop")) {
        sound_media_stop(); term_println("Playback stopped."); return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "demo")) {
        media_size = 0; media_name[0] = 0; sound_play_selected();
        term_println(media_message ? media_message : "Playing Blue Hour"); return;
    }
    if (argc == 3 && str_eq_ci(argv[1], "play")) {
        if (!sound_load_node(fs_resolve(argv[2]))) term_println("Choose a .mid, .midi or .wav file.");
        else term_println(media_message ? media_message : media_name);
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "test")) {
        if (!audio_available()) term_println(audio_output());
        else if (audio_muted() || !audio_volume()) term_println("Silent. Unmute or increase master volume.");
        else { audio_test(); term_println("Playing test tone"); }
        return;
    }
    if (argc == 2 && str_eq_ci(argv[1], "mute")) sound_change(audio_volume(), 1);
    else if (argc == 2 && str_eq_ci(argv[1], "unmute")) sound_change(audio_volume(), 0);
    else if (argc == 2 && shell_parse_count(argv[1], &level) && level <= 100)
        sound_change((int)level, audio_muted());
    else if (argc != 1) { term_println("Usage: sound [0-100 | mute | unmute | test | demo | play FILE | stop]"); return; }
    term_println(audio_output());
    shell_number("Master volume: ", (u32)audio_volume(), audio_muted() ? "% (muted)" : "%");
}

static int shell_read(const char *path, u32 *size)
{
    if (fs_read_file(path, file_buf, FS_FILE_MAX, size)) {
        file_buf[*size] = 0;
        return 1;
    }
#if !__STDC_HOSTED__
    AppFile app;
    if (appfs_open(path, &app) && app.size <= FS_FILE_MAX &&
        appfs_load(&app, file_buf, FS_FILE_MAX)) {
        *size = app.size;
        file_buf[*size] = 0;
        return 1;
    }
    unsigned psize = 0;
    if (x64_proc_generate(path, &psize) && psize <= FS_FILE_MAX) {
        if (psize) k_memcpy(file_buf, x64_proc_buf, psize);
        *size = psize;
        file_buf[*size] = 0;
        return 1;
    }
#endif
    term_println("ERROR: FILE NOT FOUND OR UNREADABLE");
    return 0;
}

static void shell_print_bytes(const u8 *data, u32 size)
{
    for (u32 i = 0; i < size; i++) term_putc((char)data[i]);
}

static int shell_contains(const char *text, u32 len, const char *needle, int insensitive)
{
    u32 count = (u32)k_strlen(needle);
    if (count > len) return 0;
    for (u32 i = 0; i + count <= len; i++) {
        u32 j;
        for (j = 0; j < count; j++) {
            char a = text[i + j], b = needle[j];
            if (insensitive) { a = upper_char(a); b = upper_char(b); }
            if (a != b) break;
        }
        if (j == count) return 1;
    }
    return 0;
}

static void cmd_df(void)
{
    u32 nodes = 0, files = 0, bytes = 0;
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used) continue;
        nodes++;
        if (fs_is_file(i)) { files++; bytes += fs_dir[i].size; }
    }
    term_println("VIBEFS2 FIXED FILE SLOTS");
    shell_number("DATA BYTES USED: ", bytes, " B");
    shell_number("FILE SLOTS USED: ", files, "");
    shell_number("FREE NODE SLOTS: ", FS_MAX_NODES - 1 - nodes, "");
    shell_number("FREE SLOT CAPACITY: ", (FS_MAX_NODES - 1 - nodes) * FS_FILE_MAX, " B");
    shell_number("MAXIMUM FILE SIZE: ", FS_FILE_MAX, " B");
}

static void cmd_du(const char *path)
{
    int node = *path ? fs_resolve(path) : cwd_node;
    u32 bytes = 0, files = 0;
    if (node < 0) { term_println("NOT FOUND"); return; }
    for (int i = 1; i < FS_MAX_NODES; i++) {
        if (fs_is_file(i) && (i == node || fs_is_descendant(i, node))) {
            bytes += fs_dir[i].size;
            files++;
        }
    }
    shell_number("BYTES: ", bytes, "");
    shell_number("FILES: ", files, "");
}

static void cmd_find(const char *path, const char *pattern)
{
    int root = *path ? fs_resolve(path) : cwd_node;
    char full[512];
    if (root < 0) { term_println("NOT FOUND"); return; }
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (!fs_dir[i].used || (i != root && !fs_is_descendant(i, root))) continue;
        if (!shell_contains(fs_dir[i].name, (u32)k_strlen(fs_dir[i].name), pattern, 1)) continue;
        fs_path_for_node(i, full, sizeof(full));
        term_println(full);
    }
}

static void cmd_grep(int argc, char **argv)
{
    int first = 1, insensitive = 0, matches = 0;
    u32 size;
    if (argc > 1 && str_eq_ci(argv[1], "-i")) { insensitive = 1; first++; }
    if (argc != first + 2) { term_println("USAGE: GREP [-I] PATTERN FILE"); return; }
    if (!shell_read(argv[first + 1], &size)) return;
    for (u32 start = 0, end = 0; start < size; start = end) {
        end = start;
        while (end < size && file_buf[end] != '\n') end++;
        if (shell_contains((char *)file_buf + start, end - start, argv[first], insensitive)) {
            shell_print_bytes(file_buf + start, end - start);
            term_putc('\n');
            matches++;
        }
        if (end < size) end++;
    }
    if (!matches) term_println("NO MATCHES");
}

static void cmd_wc(const char *path)
{
    u32 size, lines = 0, words = 0;
    int in_word = 0;
    if (!shell_read(path, &size)) return;
    for (u32 i = 0; i < size; i++) {
        u8 c = file_buf[i];
        if (c == '\n') lines++;
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') in_word = 0;
        else if (!in_word) { words++; in_word = 1; }
    }
    shell_number("NEWLINES: ", lines, "");
    shell_number("WORDS: ", words, "");
    shell_number("BYTES: ", size, "");
}

static void cmd_head_tail(int argc, char **argv, int tail)
{
    u32 size, count = 10;
    if (argc < 2 || argc > 3 || (argc == 3 && !shell_parse_count(argv[2], &count))) {
        term_println("USAGE: HEAD FILE [LINES] / TAIL FILE [LINES]");
        return;
    }
    if (!shell_read(argv[1], &size) || !count) return;
    if (!tail) {
        u32 end = 0, lines = 0;
        while (end < size) {
            if (file_buf[end++] == '\n' && ++lines == count) break;
        }
        shell_print_bytes(file_buf, end);
    } else {
        u32 start = size, lines = 0;
        if (start && file_buf[start - 1] == '\n') start--;
        while (start) {
            if (file_buf[start - 1] == '\n' && ++lines == count) break;
            start--;
        }
        shell_print_bytes(file_buf + start, size - start);
    }
}

static void cmd_hexdump(const char *path)
{
    static const char digits[] = "0123456789ABCDEF";
    u32 size;
    if (!shell_read(path, &size)) return;
    for (u32 off = 0; off < size; off += 16) {
        char text[80];
        int n = 0;
        for (int shift = 12; shift >= 0; shift -= 4) text[n++] = digits[(off >> shift) & 15];
        text[n++] = ' '; text[n++] = ' ';
        for (u32 i = 0; i < 16; i++) {
            text[n++] = off + i < size ? digits[file_buf[off + i] >> 4] : ' ';
            text[n++] = off + i < size ? digits[file_buf[off + i] & 15] : ' ';
            text[n++] = ' ';
        }
        text[n++] = ' ';
        for (u32 i = 0; i < 16 && off + i < size; i++) {
            u8 c = file_buf[off + i];
            text[n++] = c >= 32 && c < 127 ? (char)c : '.';
        }
        text[n] = 0;
        term_println(text);
    }
}

static void cmd_source(const char *path)
{
    u32 size;
    if (shell_script_depth >= SHELL_SCRIPT_MAX) {
        term_println("ERROR: SCRIPT RECURSION LIMIT (4)");
        return;
    }
    char *script = shell_scripts[shell_script_depth++];
    if (!fs_read_file(path, (u8 *)script, FS_FILE_MAX, &size)) {
        term_println("ERROR: SCRIPT NOT FOUND OR UNREADABLE");
        shell_script_depth--;
        return;
    }
    script[size] = 0;
    char *p = script;
    while (*p) {
        char line[INPUT_MAX];
        int n = 0, overflow = 0;
        while (*p && *p != '\n') {
            if (*p != '\r') {
                if (n < INPUT_MAX - 1) line[n++] = *p;
                else overflow = 1;
            }
            p++;
        }
        if (*p) p++;
        line[n] = 0;
        if (overflow) { term_println("ERROR: SCRIPT LINE TOO LONG"); break; }
        shell_execute(line);
    }
    shell_script_depth--;
}

#include "shell_extra.inc"
#if !__STDC_HOSTED__
#include "sshd.inc"
#endif

static void shell_dispatch(int argc, char **argv)
{
    char text[INPUT_MAX];
    if (str_eq_ci(argv[0], "help")) {
        term_println("SESSION: WHOAMI LOCK ADDUSER HELPAPP");
        term_println("FILES: PWD CD LS TREE STAT NODES DF DU FIND");
        term_println("PROGRAMS: PROGRAMS, RUN NAME [ARGS], STOP");
        term_println("DEVELOPMENT: CC SOURCE.C /HOME/USER/PROGRAM, CODEX HELP");
        term_println("TEXT: CAT WRITE APPEND ECHO GREP WC HEAD TAIL HEXDUMP");
        term_println("EDIT: TOUCH CP MV RM MKDIR RMDIR EDIT OPEN");
        term_println("SYSTEM: UNAME UPTIME FREE VIDEO DISPLAY PERF SYNC REBOOT SHUTDOWN");
        term_println("GRAPHICS: REFRESH [60|120]  BENCH [FULL] [60|120]  BENCH STOP");
        term_println("DESKTOP: APPS FILES SETTINGS SYSTEM ABOUT DOOM SOUND SCREENSHOT");
        term_println("EDITOR: EDIT PATH, SAVEAS NEW-PATH. JOBS: ANALYZE PATH.");
        term_println("WINDOWS: SNAP LEFT|RIGHT|RESTORE, TILE, CASCADE");
        term_println("SHELL: CLEAR HISTORY SOURCE FILE, FORMAT CONFIRM");
        term_println("QUOTES: 'LITERAL' OR \"TEXT WITH \\n ESCAPES\"");
        term_println("CHAIN: CMD; CMD  REDIRECT: CMD > FILE / >> FILE");
        term_println("UP/DOWN HISTORY, LEFT/RIGHT EDIT, TAB COMPLETES");
        term_println("CTRL+A/E HOME/END, CTRL+U CLEAR, CTRL+L SCREEN");
    } else if (str_eq_ci(argv[0], "sound")) {
        cmd_sound(argc, argv);
    } else if (str_eq_ci(argv[0], "clear")) {
        term_clear();
    } else if (str_eq_ci(argv[0], "pwd")) {
        cmd_pwd();
    } else if (str_eq_ci(argv[0], "cd")) {
        int node = argc < 2 ? FS_ROOT : fs_resolve(argv[1]);
        if (fs_is_dir(node)) { cwd_node = node; cmd_pwd(); }
        else term_println("NOT A DIRECTORY");
    } else if (str_eq_ci(argv[0], "ls")) {
        cmd_ls(argc >= 2 ? argv[1] : "");
    } else if (str_eq_ci(argv[0], "tree")) {
        cmd_tree(argc >= 2 ? argv[1] : "");
    } else if (str_eq_ci(argv[0], "stat")) {
        if (argc < 2) term_println("USAGE: STAT PATH");
        else cmd_stat(argv[1]);
    } else if (str_eq_ci(argv[0], "nodes")) {
        cmd_nodes();
    } else if (str_eq_ci(argv[0], "df")) {
        cmd_df();
    } else if (str_eq_ci(argv[0], "du")) {
        cmd_du(argc >= 2 ? argv[1] : "");
    } else if (str_eq_ci(argv[0], "find")) {
        cmd_find(argc >= 2 ? argv[1] : "", argc >= 3 ? argv[2] : "");
    } else if (str_eq_ci(argv[0], "grep")) {
        cmd_grep(argc, argv);
    } else if (str_eq_ci(argv[0], "wc")) {
        if (argc != 2) term_println("USAGE: WC FILE");
        else cmd_wc(argv[1]);
    } else if (str_eq_ci(argv[0], "head") || str_eq_ci(argv[0], "tail")) {
        cmd_head_tail(argc, argv, str_eq_ci(argv[0], "tail"));
    } else if (str_eq_ci(argv[0], "hexdump")) {
        if (argc != 2) term_println("USAGE: HEXDUMP FILE");
        else cmd_hexdump(argv[1]);
    } else if (str_eq_ci(argv[0], "cat")) {
        u32 size;
        if (argc < 2) term_println("USAGE: CAT FILE [FILE...]");
        for (int i = 1; i < argc; i++) if (shell_read(argv[i], &size)) shell_print_bytes(file_buf, size);
    } else if (str_eq_ci(argv[0], "touch")) {
        if (argc < 2) term_println("USAGE: TOUCH FILE [FILE...]");
        else {
            int ok = 1;
            for (int i = 1; i < argc; i++) if (!fs_touch_file(argv[i])) ok = 0;
            term_println(ok ? "OK" : "FAILED");
        }
    } else if (str_eq_ci(argv[0], "write") || str_eq_ci(argv[0], "append")) {
        u32 size = 0;
        if (argc < 2) { term_println("USAGE: WRITE/APPEND FILE [TEXT]"); return; }
        shell_join(text, sizeof(text), argc, argv, 2);
        if (str_eq_ci(argv[0], "append") && fs_resolve(argv[1]) >= 0 &&
            !fs_read_file(argv[1], file_buf, FS_FILE_MAX, &size)) {
            term_println("FAILED"); return;
        }
        u32 extra = (u32)k_strlen(text);
        if (size + extra > FS_FILE_MAX) { term_println("ERROR: FILE SIZE LIMIT"); return; }
        k_memcpy(file_buf + size, text, extra);
        term_println(fs_write_file(argv[1], file_buf, size + extra) ? "OK" : "FAILED");
    } else if (str_eq_ci(argv[0], "mkdir")) {
        if (argc < 2) term_println("USAGE: MKDIR PATH");
        else term_println(fs_mkdir_path(argv[1]) ? "OK" : "FAILED");
    } else if (str_eq_ci(argv[0], "rmdir")) {
        if (argc < 2) term_println("USAGE: RMDIR PATH");
        else {
            int node = fs_resolve(argv[1]);
            if (node >= 0 && (node == cwd_node || fs_is_descendant(cwd_node, node)))
                term_println("ERROR: DIRECTORY IS IN USE");
            else if (fs_rmdir_path(argv[1])) {
                if (files_dir == node) { files_dir = cwd_node; files_selection = 0; }
                term_println("OK");
            } else term_println("FAILED");
        }
    } else if (str_eq_ci(argv[0], "cp")) {
        u32 size;
        if (argc != 3) term_println("USAGE: CP SRC DST");
        else term_println(fs_read_file(argv[1], file_buf, FS_FILE_MAX, &size) &&
                         fs_write_file(argv[2], file_buf, size) ? "OK" : "FAILED");
    } else if (str_eq_ci(argv[0], "mv")) {
        if (argc != 3) term_println("USAGE: MV OLD NEW");
        else term_println(fs_rename(argv[1], argv[2]) ? "OK" : "FAILED");
    } else if (str_eq_ci(argv[0], "rm")) {
        if (argc < 2) term_println("USAGE: RM FILE [FILE...]");
        else {
            int ok = 1;
            for (int i = 1; i < argc; i++) if (!fs_delete(argv[i])) ok = 0;
            term_println(ok ? "OK" : "FAILED");
        }
    } else if (str_eq_ci(argv[0], "echo")) {
        shell_join(text, sizeof(text), argc, argv, 1);
        term_println(text);
    } else if (str_eq_ci(argv[0], "uname")) {
        build_label(text, sizeof(text));
        term_println(text);
    } else if (str_eq_ci(argv[0], "uptime")) {
        u32 seconds = platform_ticks_ms() / 1000u;
        shell_number("UPTIME SECONDS: ", seconds, "");
    } else if (str_eq_ci(argv[0], "free")) {
        cmd_free();
    } else if (str_eq_ci(argv[0], "programs") || str_eq_ci(argv[0], "run") || str_eq_ci(argv[0], "stop")) {
        cmd_native(argc, argv);
    } else if (str_eq_ci(argv[0], "cc")) {
        argv[0] = "cc";
        const char *err = native_start(argc, (const char *const *)argv, &x64_services, NULL);
        if (err) term_println(err);
    } else if (str_eq_ci(argv[0], "vibe")) {
        argv[0] = "vibe";
        const char *err = native_start(argc, (const char *const *)argv, &x64_services, NULL);
        if (err) term_println(err);
    } else if (str_eq_ci(argv[0], "git")) {
        argv[0] = "git";
        const char *err = native_start(argc, (const char *const *)argv, &x64_services, NULL);
        if (err) term_println(err);
    } else if (str_eq_ci(argv[0], "codex")) {
        cmd_codex(argc, argv);
    } else if (str_eq_ci(argv[0], "lock") || str_eq_ci(argv[0], "whoami") ||
               str_eq_ci(argv[0], "adduser") || str_eq_ci(argv[0], "helpapp")) {
        cmd_identity(argc, argv);
    } else if (str_eq_ci(argv[0], "video")) {
        cmd_video();
    } else if (str_eq_ci(argv[0], "readback")) {
        gpu_snapshot();
    } else if (str_eq_ci(argv[0], "perf")) {
        cmd_perf();
    } else if (str_eq_ci(argv[0], "refresh") || str_eq_ci(argv[0], "bench")) {
        cmd_pacing(argc, argv);
    } else if (str_eq_ci(argv[0], "sync")) {
        term_println(ata_flush() ? "SYNCED (WRITES ARE IMMEDIATE)" : "DISK ERROR");
    } else if (str_eq_ci(argv[0], "history")) {
        for (int i = 0; i < shell_history_count; i++) {
            text[0] = 0;
            append_u32(text, sizeof(text), (u32)i + 1);
            append_str(text, sizeof(text), " ");
            term_print(text); term_println(shell_history[i]);
        }
    } else if (str_eq_ci(argv[0], "source") || str_eq_ci(argv[0], ".")) {
        if (argc != 2) term_println("USAGE: SOURCE FILE");
        else cmd_source(argv[1]);
    } else if (str_eq_ci(argv[0], "snap")) {
        if (argc == 2 && str_eq_ci(argv[1], "left")) wm_snap_active(-1);
        else if (argc == 2 && str_eq_ci(argv[1], "right")) wm_snap_active(1);
        else if (argc == 2 && str_eq_ci(argv[1], "restore")) wm_snap_active(0);
        else term_println("USAGE: SNAP LEFT|RIGHT|RESTORE");
    } else if (str_eq_ci(argv[0], "tile")) {
        wm_tile();
    } else if (str_eq_ci(argv[0], "cascade")) {
        wm_cascade();
    } else if (str_eq_ci(argv[0], "doom")) {
        if (argc == 2 && str_eq_ci(argv[1], "window")) doom_windowed = 1;
        else if (argc == 2 && str_eq_ci(argv[1], "fullscreen")) doom_windowed = 0;
        else if (argc != 1) { term_println("Usage: doom [window | fullscreen]"); return; }
        doom_launch();
    } else if (str_eq_ci(argv[0], "net")) {
        cmd_network(argc, argv);
    } else if (str_eq_ci(argv[0], "browser")) {
        if (argc > 2) term_println("Usage: browser [URL]");
        else {
            open_app(APP_BROWSER);
            if (argc == 2) browser_go(argv[1]);
        }
    } else if (str_eq_ci(argv[0], "gui") || str_eq_ci(argv[0], "apps")) {
        app_menu_open = 1;
    } else if (str_eq_ci(argv[0], "analyze")) {
        if (argc != 2) term_println("Usage: analyze PATH");
        else job_start(fs_resolve(argv[1]), NULL);
    } else if (str_eq_ci(argv[0], "jobcheck")) {
        if (argc != 2) term_println("Usage: jobcheck fault | bounds | loop");
        else job_start(-1, argv[1]);
    } else if (str_eq_ci(argv[0], "screenshot")) {
        files_screenshot(0);
    } else if (str_eq_ci(argv[0], "files")) {
        open_app(APP_FILES);
    } else if (str_eq_ci(argv[0], "settings")) {
        open_app(APP_SETTINGS);
    } else if (str_eq_ci(argv[0], "system")) {
        open_app(APP_SYSTEM);
    } else if (str_eq_ci(argv[0], "about")) {
        help_open();
    } else if (str_eq_ci(argv[0], "edit")) {
        if (argc != 2) term_println("USAGE: EDIT FILE");
        else if (editor_open_path(argv[1])) open_app(APP_EDITOR);
        else term_println(editor_status ? editor_status : "Could not open document.");
    } else if (str_eq_ci(argv[0], "saveas")) {
        if (argc != 2) term_println("USAGE: SAVEAS NEW-PATH");
        else if (editor_node < 0) term_println("No open document.");
        else if (fs_resolve(argv[1]) >= 0) term_println("Name in use. Choose a new filename.");
        else if (!fs_write_file(argv[1], (const u8 *)editor_buf, editor_len))
            term_println("Save failed. Your edits are still in Editor.");
        else {
            editor_pending = EDITOR_NO_ACTION;
            editor_node = fs_resolve(argv[1]);
            fs_path_for_node(editor_node, editor_path, sizeof(editor_path));
            str_copy(editor_saved_text, editor_buf, sizeof(editor_saved_text));
            editor_dirty = 0;
            editor_status = "Document saved.";
            term_println("DOCUMENT SAVED");
        }
    } else if (str_eq_ci(argv[0], "open")) {
        if (argc != 2) term_println("USAGE: OPEN PATH");
        else {
            int node = fs_resolve(argv[1]);
            if (fs_is_dir(node)) { files_show_folder(node, -1); open_app(APP_FILES); }
            else if (fs_is_file(node)) files_open_item(node);
            else term_println("NOT FOUND");
        }
    } else if (str_eq_ci(argv[0], "format")) {
        if (argc != 2 || !str_eq_ci(argv[1], "confirm")) {
            term_println("ERASES ALL VIBEFS FILES. TYPE FORMAT CONFIRM.");
        } else {
            if (!fs_format() || !fs_mount()) { term_println("FORMAT FAILED"); return; }
            cwd_node = FS_ROOT; files_dir = FS_ROOT;
            files_selection = 0; editor_load_node(-1); term_println("FORMATTED");
        }
    } else if (str_eq_ci(argv[0], "hostclip")) {
        host_clipboard(argc == 2 ? argv[1] : "");
    } else if (str_eq_ci(argv[0], "display")) {
        display_choose();
    } else if (str_eq_ci(argv[0], "reboot") || str_eq_ci(argv[0], "shutdown")) {
        power_request(str_eq_ci(argv[0], "reboot"));
    } else if (shell_dispatch_extra(argc, argv)) {
#if !__STDC_HOSTED__
    } else if (vpkg_exists(argv[0])) {
        const char *err = native_start(argc, (const char *const *)argv, &x64_services, NULL);
        if (err) term_println(err);
#endif
    } else {
        term_print("UNKNOWN COMMAND: "); term_println(argv[0]);
    }
}

static void shell_execute_segment(char *line)
{
    char expanded[INPUT_MAX];
    shell_expand_vars(line, expanded, sizeof(expanded));
    line = expanded;
    char *argv[SHELL_ARG_MAX];
    u8 kinds[SHELL_ARG_MAX];
    int argc = split_args(line, argv, kinds, SHELL_ARG_MAX);
    if (argc < 0) {
        term_println(argc == -1 ? "ERROR: TOO MANY ARGUMENTS" : argc == -2 ?
                     "ERROR: UNTERMINATED QUOTE OR ESCAPE" : "ERROR: PIPES, & AND INPUT REDIRECTION ARE NOT SUPPORTED");
        return;
    }
    if (!argc) return;
    int redirect = -1, append = 0;
    char *target = NULL;
    for (int i = 0; i < argc; i++) {
        if (!kinds[i]) continue;
        if (redirect >= 0 || !i || i + 2 != argc || kinds[i + 1]) {
            term_println("USAGE: COMMAND > FILE OR COMMAND >> FILE"); return;
        }
        redirect = i; append = kinds[i] == 2; target = argv[i + 1];
    }
    if (redirect < 0) {
        if (shell_run_alias(argc, argv)) return;
        shell_dispatch(argc, argv);
        return;
    }
    if (str_eq_ci(argv[0], "run") || str_eq_ci(argv[0], "cc") ||
        str_eq_ci(argv[0], "vibe") || str_eq_ci(argv[0], "git")) {
        term_println("Native programs run asynchronously. Output goes to Terminal.");
        return;
    }
    if (str_eq_ci(argv[0], "codex")) {
        term_println("Codex requires an interactive Terminal command.");
        return;
    }
    int parent;
    char name[FS_NAME_MAX + 1];
    if (!fs_parent_and_name(target, &parent, name, sizeof(name)) || fs_is_dir(fs_resolve(target))) {
        term_println("ERROR: INVALID OUTPUT FILE"); return;
    }
    if (shell_capture_depth >= SHELL_SCRIPT_MAX + 1) {
        term_println("ERROR: REDIRECTION NESTING LIMIT"); return;
    }
    char *saved_capture = shell_output_capture;
    u32 saved_size = shell_output_size;
    int saved_overflow = shell_output_overflow;
    char *capture = shell_captures[shell_capture_depth++];
    u32 initial_size = 0;
    if (append && fs_resolve(target) >= 0 &&
        !fs_read_file(target, (u8 *)capture, FS_FILE_MAX, &initial_size)) {
        shell_capture_depth--; term_println("ERROR: CANNOT READ OUTPUT FILE"); return;
    }
    shell_output_capture = capture;
    shell_output_size = initial_size;
    shell_output_overflow = 0;
    shell_dispatch(redirect, argv);
    u32 size = shell_output_size;
    int overflow = shell_output_overflow;
    shell_output_capture = saved_capture;
    shell_output_size = saved_size;
    shell_output_overflow = saved_overflow;
    shell_capture_depth--;
    if (overflow) term_println("ERROR: OUTPUT EXCEEDS FILE LIMIT; FILE UNCHANGED");
    else if (!fs_write_file(target, (u8 *)capture, size)) term_println("ERROR: OUTPUT WRITE FAILED");
}

static void shell_execute(char *line)
{
    /* Validate syntax before running any command in a chain. */
    int quote = 0, escaped = 0;
    for (char *p = line; *p; p++) {
        if (escaped) { escaped = 0; continue; }
        if (*p == '\\' && quote != '\'') { escaped = 1; continue; }
        if (*p == '\'' || *p == '"') {
            if (!quote) quote = *p;
            else if (quote == *p) quote = 0;
        } else if (!quote && *p == '#' && (p == line || p[-1] == ' ' || p[-1] == '\t' || p[-1] == ';')) {
            *p = 0; break;
        } else if (!quote && (*p == '|' || *p == '&' || *p == '<')) {
            term_println("ERROR: USE SEMICOLONS AND OUTPUT REDIRECTION; PIPES/&/< ARE UNSUPPORTED"); return;
        }
    }
    if (quote || escaped) { term_println("ERROR: UNTERMINATED QUOTE OR ESCAPE"); return; }
    char *start = line;
    quote = 0; escaped = 0;
    for (char *p = line;; p++) {
        char c = *p;
        if (!c || (!quote && !escaped && c == ';')) {
            *p = 0;
            shell_execute_segment(start);
            if (!c) break;
            start = p + 1;
        } else if (escaped) escaped = 0;
        else if (c == '\\' && quote != '\'') escaped = 1;
        else if (c == '\'' || c == '"') {
            if (!quote) quote = c;
            else if (quote == c) quote = 0;
        }
    }
}

static void shell_history_add(const char *line)
{
    if (!*line) return;
    if (shell_history_count == SHELL_HISTORY_MAX) {
        for (int i = 1; i < SHELL_HISTORY_MAX; i++)
            str_copy(shell_history[i - 1], shell_history[i], INPUT_MAX);
        shell_history_count--;
    }
    str_copy(shell_history[shell_history_count++], line, INPUT_MAX);
    shell_history_position = shell_history_count;
    shell_history_draft[0] = 0;
}

static int shell_prefix(const char *value, const char *prefix)
{
    while (*prefix) if (upper_char(*value++) != upper_char(*prefix++)) return 0;
    return 1;
}

static void shell_completion_match(const char *candidate, const char *prefix, char *common, int *matches)
{
    if (!shell_prefix(candidate, prefix)) return;
    if (!*matches) str_copy(common, candidate, INPUT_MAX);
    else {
        int i = 0;
        while (common[i] && candidate[i] && upper_char(common[i]) == upper_char(candidate[i])) i++;
        common[i] = 0;
    }
    (*matches)++;
}

static void shell_complete(void)
{
    static const char *commands[] = {
        "help", "clear", "pwd", "cd", "ls", "tree", "stat", "nodes", "df", "du", "find",
        "cat", "touch", "write", "append", "cp", "mv", "rm", "mkdir", "rmdir", "echo", "grep",
        "wc", "head", "tail", "hexdump", "uname", "uptime", "free", "video", "perf", "refresh", "bench", "sync",
        "programs", "run", "stop", "cc", "vibe", "git", "codex", "readback", "whoami", "lock", "adduser", "helpapp",
        "theme", "font", "wallpaper", "mixer", "log", "telemetry", "debug", "vpkg", "sshd", "snapshot", "sysupdate", "install",
        "history", "source", "sound", "browser", "net", "snap", "tile", "cascade", "doom", "apps", "files", "settings",
        "system", "about", "edit", "saveas", "screenshot", "analyze", "jobcheck", "open", "format", "reboot", "shutdown", "display"
    };
    if (input_cursor != input_len) return;
    int start = input_len;
    while (start && input[start - 1] != ' ' && input[start - 1] != ';' && input[start - 1] != '>') start--;
    /* Quoted names can still be entered manually; completion handles unquoted paths. */
    for (int i = start; i < input_len; i++)
        if (input[i] == '\'' || input[i] == '"' || input[i] == '\\') return;
    char prefix[INPUT_MAX], common[INPUT_MAX];
    str_copy(prefix, input + start, sizeof(prefix));
    common[0] = 0;
    int matches = 0, command_word = 1;
    for (int i = start - 1; i >= 0 && input[i] != ';'; i--)
        if (input[i] != ' ') { command_word = 0; break; }
    int dir = cwd_node, leaf = 0;
    if (command_word) {
        for (u32 i = 0; i < sizeof(commands) / sizeof(commands[0]); i++)
            shell_completion_match(commands[i], prefix, common, &matches);
        for (u32 i = 0; i < sizeof(shell_extra_commands) / sizeof(shell_extra_commands[0]); i++)
            shell_completion_match(shell_extra_commands[i], prefix, common, &matches);
    } else {
        for (int i = 0; prefix[i]; i++) if (prefix[i] == '/') leaf = i + 1;
        if (leaf) {
            char parent[INPUT_MAX];
            str_copy(parent, prefix, sizeof(parent));
            parent[leaf] = 0;
            dir = fs_resolve(parent);
        }
        if (!fs_is_dir(dir)) return;
        for (int i = 1; i < FS_MAX_NODES; i++) {
            if (!fs_dir[i].used || fs_dir[i].parent != dir) continue;
            char name[INPUT_MAX];
            str_copy(name, fs_dir[i].name, sizeof(name));
            if (fs_is_dir(i)) append_str(name, sizeof(name), "/");
            shell_completion_match(name, prefix + leaf, common, &matches);
        }
    }
    if (!matches) return;
    int insert = start + (command_word ? 0 : leaf);
    char replacement[INPUT_MAX];
    int n = 0;
    for (int i = 0; common[i]; i++) {
        if (common[i] == ' ' || common[i] == ';' || common[i] == '>' || common[i] == '#' ||
            common[i] == '&' || common[i] == '|' || common[i] == '<' || common[i] == '"' || common[i] == '\'') {
            if (n >= INPUT_MAX - 2) return;
            replacement[n++] = '\\';
        }
        if (n >= INPUT_MAX - 1) return;
        replacement[n++] = common[i];
    }
    if (matches == 1 && n && replacement[n - 1] != '/') {
        if (n >= INPUT_MAX - 1) return;
        replacement[n++] = ' ';
    }
    if (insert + n >= INPUT_MAX) return;
    replacement[n] = 0;
    str_copy(input + insert, replacement, INPUT_MAX - insert);
    input_len = input_cursor = insert + n;
    if (matches > 1) {
        term_println("COMPLETIONS:");
        if (command_word) {
            for (u32 i = 0; i < sizeof(commands) / sizeof(commands[0]); i++)
                if (shell_prefix(commands[i], prefix)) { term_print(commands[i]); term_print("  "); }
            for (u32 i = 0; i < sizeof(shell_extra_commands) / sizeof(shell_extra_commands[0]); i++)
                if (shell_prefix(shell_extra_commands[i], prefix)) { term_print(shell_extra_commands[i]); term_print("  "); }
            term_putc('\n');
        } else {
            for (int i = 1; i < FS_MAX_NODES; i++) {
                if (fs_dir[i].used && fs_dir[i].parent == dir && shell_prefix(fs_dir[i].name, prefix + leaf)) {
                    term_print(fs_dir[i].name); term_print(fs_is_dir(i) ? "/  " : "  ");
                }
            }
            term_putc('\n');
        }
    }
}

static int shell_handle_input(int key)
{
    if (key == KEY_PGUP || key == KEY_PGDOWN) {
        term_scroll_rows += key == KEY_PGUP ? 8 : -8;
    } else if (key == 22) {
        int n = k_strlen(desktop_clipboard);
        if (n >= INPUT_MAX - input_len) {
            term_println("Paste exceeds command length.");
        } else {
            for (int i = input_len; i >= input_cursor; i--) input[i + n] = input[i];
            for (int i = 0; i < n; i++) {
                char c = desktop_clipboard[i];
                input[input_cursor++] = c >= 32 && c <= 126 ? c : ' ';
            }
            input_len += n;
        }
    } else if (key == 3 && keyboard_shift) {
        if (input_len) clipboard_set(input, input_len);
        else {
            int pos = 0;
            for (int row = 0; row <= term_row; row++) {
                char *line = term_line(row);
                int n = TERM_COLS;
                while (n && line[n-1] == ' ') n--;
                if (pos + n + 1 > (int)FS_FILE_MAX) break;
                k_memcpy(desktop_clipboard + pos, line, n);
                pos += n;
                desktop_clipboard[pos++] = '\n';
            }
            desktop_clipboard[pos] = 0;
        }
    } else if (key == KEY_ENTER) {
        term_scroll_rows = 0;
        char line[INPUT_MAX];
        str_copy(line, input, sizeof(line));
        print_prompted_command(line);
        shell_history_add(line);
        shell_history_position = shell_history_count;
        shell_history_draft[0] = 0;
        input_len = input_cursor = 0;
        input[0] = 0;
        shell_execute(line);
    } else if (key == KEY_UP || key == KEY_DOWN) {
        if (!shell_history_count || (key == KEY_DOWN && shell_history_position == shell_history_count)) return 1;
        if (key == KEY_UP && shell_history_position > 0) {
            if (shell_history_position == shell_history_count)
                str_copy(shell_history_draft, input, sizeof(shell_history_draft));
            shell_history_position--;
        } else if (key == KEY_DOWN && shell_history_position < shell_history_count) shell_history_position++;
        str_copy(input, shell_history_position == shell_history_count ? shell_history_draft :
                 shell_history[shell_history_position], INPUT_MAX);
        input_len = input_cursor = k_strlen(input);
    } else if (key == KEY_TAB) {
        shell_complete();
    } else if (key == KEY_LEFT) {
        if (input_cursor) input_cursor--;
    } else if (key == KEY_RIGHT) {
        if (input_cursor < input_len) input_cursor++;
    } else if (key == 1 || key == KEY_HOME) {
        input_cursor = 0;
    } else if (key == 5 || key == KEY_END) {
        input_cursor = input_len;
    } else if (key == 12) {
        term_clear();
    } else if (key == 21 || key == 3) {
        input_len = input_cursor = 0; input[0] = 0;
        shell_history_position = shell_history_count; shell_history_draft[0] = 0;
    } else if (key == KEY_BACKSPACE) {
        if (input_cursor) {
            for (int i = input_cursor; i <= input_len; i++) input[i - 1] = input[i];
            input_cursor--; input_len--;
        }
    } else if (key >= 32 && key <= 126) {
        if (input_len < INPUT_MAX - 1) {
            for (int i = input_len; i >= input_cursor; i--) input[i + 1] = input[i];
            input[input_cursor++] = (char)key; input_len++;
        }
    } else return 0;
    return 1;
}

static void handle_menu_key(int key)
{
    if (key == KEY_ESC) {
        toggle_app_menu();
    } else if (key == KEY_UP || key == KEY_DOWN) {
        int direction = key == KEY_UP ? -1 : 1;
        for (int n = 0; n < MENU_ITEMS; n++) {
            menu_index = (menu_index + direction + MENU_ITEMS) % MENU_ITEMS;
            if (menu_matches(menu_index)) break;
        }
        int pos = 0;
        for (int i = 0; i < menu_index; i++) if (menu_matches(i)) pos++;
        int visible = wm_menu_visible_rows();
        if (pos < menu_scroll) menu_scroll = pos;
        if (pos >= menu_scroll + visible) menu_scroll = pos - visible + 1;
    } else if (key == KEY_ENTER && menu_index >= 0 && menu_matches(menu_index)) {
        open_menu_item(menu_index);
    } else {
        int n = k_strlen(menu_search);
        if (key == KEY_BACKSPACE && n) menu_search[n - 1] = 0;
        else if (key >= 32 && key <= 126 && n + 1 < (int)sizeof(menu_search)) {
            menu_search[n] = (char)key;
            menu_search[n + 1] = 0;
        } else return;
        menu_scroll = 0;
        menu_index = menu_item_in_row(0);
    }
}



static void editor_move_vertical(int direction)
{
    int start = editor_cursor;
    while (start > 0 && editor_buf[start - 1] != '\n') start--;
    if (editor_preferred_col < 0) editor_preferred_col = editor_cursor - start;
    int end;
    if (direction < 0) {
        if (!start) return;
        end = start - 1;
        start = end;
        while (start > 0 && editor_buf[start - 1] != '\n') start--;
    } else {
        end = editor_cursor;
        while (end < editor_len && editor_buf[end] != '\n') end++;
        if (end == editor_len) return;
        start = ++end;
        while (end < editor_len && editor_buf[end] != '\n') end++;
    }
    editor_cursor = start + editor_preferred_col;
    if (editor_cursor > end) editor_cursor = end;
}

static int handle_editor_key(int key)
{
#if !__STDC_HOSTED__
    if (editor_extra_key(key)) return 1;
#endif
    int start, end;
    editor_selection(&start, &end);
    if (key == 6) {
        if (end > start && end - start < (int)sizeof(editor_find)) {
            k_memcpy(editor_find, editor_buf + start, end - start);
            editor_find[end - start] = 0;
        }
        editor_finding = find_selected = 1;
        editor_status = NULL;
        return 1;
    }
    if (editor_finding) {
        int n = k_strlen(editor_find);
        if (key == KEY_ESC) { editor_finding = 0; editor_status = NULL; }
        else if (key == 1) find_selected = 1;
        else if (key == KEY_ENTER && n) {
            int pos = keyboard_shift ? start - 1 : end;
            editor_status = "No match in this document.";
            for (int k = 0; k <= editor_len; k++, pos += keyboard_shift ? -1 : 1) {
                if (pos < 0) pos = editor_len;
                if (pos > editor_len) pos = 0;
                if (n > editor_len - pos) continue;
                int j = 0;
                while (j < n && upper_char(editor_buf[pos + j]) == upper_char(editor_find[j])) j++;
                if (j == n) {
                    editor_anchor = pos; editor_cursor = pos + n;
                    editor_follow_cursor = 1; editor_status = NULL;
                    break;
                }
            }
            find_selected = 0;
        } else if (key == KEY_BACKSPACE) {
            if (find_selected) editor_find[0] = 0;
            else if (n) editor_find[n - 1] = 0;
            find_selected = 0; editor_status = NULL;
        } else if (key >= 32 && key <= 126) {
            if (find_selected) n = 0;
            if (n + 1 < (int)sizeof(editor_find)) { editor_find[n] = (char)key; editor_find[n + 1] = 0; }
            find_selected = 0; editor_status = NULL;
        } else return 0;
        return 1;
    }
    if (key == KEY_F4 || key == 19) {
        term_println(editor_save() ? "EDITOR SAVED" : "EDITOR SAVE FAILED");
    } else if (key == 1) {
        editor_anchor = 0;
        editor_cursor = editor_len;
        editor_follow_cursor = 1;
    } else if (key == 3 || key == 24) {
        if (start != end) {
            clipboard_set(editor_buf + start, end - start);
            if (key == 24) editor_replace("", 0);
            else editor_status = "Selection copied.";
        }
    } else if (key == 22) {
        if (desktop_clipboard[0]) editor_replace(desktop_clipboard, k_strlen(desktop_clipboard));
    } else if (key == 26 || key == 25) {
        int position = edit_position + ((key == 25 || keyboard_shift) ? 1 : -1);
        if (position >= 0 && position < edit_count) {
            edit_position = position;
            struct EditSnapshot *s = &editor_history[(edit_first + position) % EDIT_HISTORY];
            str_copy(editor_buf, s->text, sizeof(editor_buf));
            editor_len = k_strlen(editor_buf);
            editor_cursor = s->cursor;
            editor_anchor = s->anchor;
            editor_dirty = editor_differs();
            editor_preferred_col = -1;
            editor_follow_cursor = 1;
            editor_status = NULL;
        }
    } else if (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_UP || key == KEY_DOWN ||
               key == KEY_HOME || key == KEY_END) {
        if (keyboard_shift && editor_anchor < 0) editor_anchor = editor_cursor;
        if (!keyboard_shift) editor_anchor = -1;
        if (key == KEY_UP || key == KEY_DOWN) editor_move_vertical(key == KEY_UP ? -1 : 1);
        else {
            editor_preferred_col = -1;
            if (key == KEY_LEFT) editor_cursor = !keyboard_shift && start != end ? start : editor_cursor - (editor_cursor > 0);
            if (key == KEY_RIGHT) editor_cursor = !keyboard_shift && start != end ? end : editor_cursor + (editor_cursor < editor_len);
            if (key == KEY_HOME) while (editor_cursor > 0 && (keyboard_ctrl || editor_buf[editor_cursor - 1] != '\n')) editor_cursor--;
            if (key == KEY_END) while (editor_cursor < editor_len && (keyboard_ctrl || editor_buf[editor_cursor] != '\n')) editor_cursor++;
        }
        editor_follow_cursor = 1;
    } else if (key == KEY_TAB) editor_replace("    ", 4);
    else if (key == KEY_BACKSPACE || key == KEY_DELETE) {
        if (start == end) {
            if (key == KEY_BACKSPACE && editor_cursor > 0) editor_anchor = editor_cursor - 1;
            if (key == KEY_DELETE && editor_cursor < editor_len) editor_anchor = editor_cursor + 1;
        }
        editor_replace("", 0);
    } else if (key == KEY_ENTER) editor_replace("\n", 1);
    else if (key >= 32 && key <= 126) {
        char c = (char)key;
        editor_replace(&c, 1);
    } else return 0;
    return 1;
}

static void settings_activate(int direction)
{
    if (settings_selection == 0) {
        setting_accent = (setting_accent + 1) % 4;
    } else if (settings_selection == 1) {
        setting_wallpaper = (setting_wallpaper + 1) % 3;
    } else if (settings_selection == 2) {
        setting_shadows = !setting_shadows;
    } else if (settings_selection == 3) {
        setting_edge_snap = !setting_edge_snap;
    } else if (settings_selection == 4) {
        wm_tile();
    } else if (settings_selection == 5) {
        wm_cascade();
    } else if (settings_selection == 6) {
        sound_change(audio_volume() + direction * 10, audio_muted());
    } else if (settings_selection == 7) {
        sound_change(audio_volume(), !audio_muted());
    } else if (settings_selection == 8) {
        if (audio_available() && !audio_muted() && audio_volume()) audio_test();
    } else if (settings_selection == 9) {
        display_choose();
    } else if (settings_selection == 10) {
        sound_play_or_stop();
    } else if (settings_selection == 11) {
        if (pacing_bench_active()) bench_stop();
        pacing_set_rate(desktop_hz == 60 ? 120 : 60);
    }
    if (settings_selection < 4) desktop_prefs_save();
}

static int settings_click(struct Window *w, int x, int y)
{
    if (settings_extra_click(w, x, y)) return 1;
    int sx = w->x + 18;
    int sy = settings_content_top(w);
    int first = wm_settings_first(w);
    for (int i = first; i < WM_SETTINGS_COUNT; i++) {
        int row_y = sy + 44 + (i - first) * 28;
        if (row_y + 22 > w->y + w->h - 8) break;
        if (point_in_rect(x, y, sx, row_y, w->w - 36, 22)) {
            settings_selection = i;
            settings_activate(i == 6 && x < sx + w->w - 65 ? -1 : 1);
            return 1;
        }
    }
    return 0;
}

static int handle_settings_key(int key)
{
    if (settings_extra_key(key)) return 1;
    if (key == KEY_UP) {
        settings_selection = (settings_selection + WM_SETTINGS_COUNT - 1) % WM_SETTINGS_COUNT;
        return 1;
    }
    if (key == KEY_DOWN) {
        settings_selection = (settings_selection + 1) % WM_SETTINGS_COUNT;
        return 1;
    }
    if (key == KEY_ENTER || key == ' ' || key == KEY_LEFT || key == KEY_RIGHT) {
        settings_activate(key == KEY_LEFT ? -1 : 1);
        return 1;
    }
    return 0;
}

static void handle_key(int key)
{
    telem_inc_wm_key();
    if (key == KEY_ESC && pacing_bench_active()) { bench_stop(); return; }
    if (session_dialog) { session_key(key); return; }
    if (keyboard_ctrl && (keyboard_alt || keyboard_shift) && key == 12) { session_lock(); return; }
    if (keyboard_ctrl && (keyboard_alt || keyboard_shift) && key == 8) { help_open(); return; }
    if (keyboard_ctrl && keyboard_alt && key == 6) { studio_open(STUDIO_SEARCH); return; }
    if (keyboard_ctrl && keyboard_alt && key == 13) { a11y_toggle_loupe(); return; }
    if (keyboard_ctrl && keyboard_alt && key == 19) { files_screenshot(1); return; }
    if (keyboard_ctrl && keyboard_alt && key == 20) {
        theme_apply((theme_current() + 1) % SYSTEM_THEME_COUNT, 1);
        telem_inc_theme_switch();
        damage_all();
        return;
    }
    if (key == KEY_NONE) {
        return;
    }
    if (tray_key(key)) return;
    if (key == KEY_F1) { toggle_app_menu(); return; }
    if (app_menu_open) { handle_menu_key(key); return; }
    if (keyboard_ctrl && keyboard_alt && (key == KEY_LEFT || key == KEY_RIGHT)) {
        wm_change_workspace(keyboard_shift);
        return;
    }
    if (keyboard_alt && key == KEY_TAB) { wm_alt_tab(keyboard_shift); damage_all(); return; }
    if (key == KEY_F7) { wm_snap_active(-1); return; }
    if (key == KEY_F8) { wm_snap_active(1); return; }
    if (key == KEY_F9) { wm_tile(); return; }
    if (key == KEY_F10) { wm_cascade(); return; }
    if (key == KEY_F11) { wm_show_desktop(); return; }
    if (key == KEY_CLOSE) { close_window(active_window); return; }
    if (active_window >= 0 && active_window < MAX_WINDOWS &&
        !windows[active_window].closed && !windows[active_window].minimized) {
        if (vibe_ui_client_key(&windows[active_window], key)) return;
    }
    if (key == KEY_F2 || key == KEY_TAB) {
        focus_window_step(1);
        return;
    }
    if (key == KEY_F3) {
        focus_window_step(-1);
        return;
    }
    if (key == KEY_F5) {
        toggle_maximize(active_window);
        return;
    }
    if (key == KEY_F6) {
        minimize_window(active_window);
        return;
    }
    if (key == KEY_ESC) {
        open_app(APP_TERMINAL);
        return;
    }
    if (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_UP || key == KEY_DOWN) {
        if (active_window >= 0 && active_window < MAX_WINDOWS &&
            !windows[active_window].closed && !windows[active_window].minimized &&
            !windows[active_window].maximized) {
            struct Window *w = &windows[active_window];
            int step = 14;
            if (key == KEY_LEFT) w->x -= step;
            if (key == KEY_RIGHT) w->x += step;
            if (key == KEY_UP) w->y -= step;
            if (key == KEY_DOWN) w->y += step;
            constrain_window(w);
        }
        return;
    }
}

#include "signin.inc"

void kmain(void)
{
    (void)glyph_row;
    serial_init();
    serial_puts("VibeOS kernel online\n");
    memory_init();
    doom_prepare();
    graphics_init();
    term_clear();
    wm_init();
    display_detect();
    power_detect();
    mouse_init();
    tray_refresh();
    interrupts_init();
    native_init();
    vpkg_init();
    installer_init();
    if (display_device != DISPLAY_VMWARE) gpu_start();
    accounts_init();
    login_loop(0);
    fs_account = (unsigned)account_current();
    if (fs_mount()) {
        serial_puts("VibeFS mounted\n");
        activity_note("Persistent storage mounted");
        klog_emit(KLOG_INFO, KLOG_BOOT, "VibeFS mounted and user session started");
        sound_prefs_load();
        mixer_load_cfg();
        theme_load_cfg();
        term_println("Welcome to VibeOS");
        term_newline();
        term_println("F1  Apps    Alt+Q  Quick settings    Ctrl+Shift+H  Help");
        term_println("Type help for commands or helpapp for the full guide.");
    } else {
        serial_puts("VibeFS mount failed\n");
        activity_note("Storage unavailable. Check the IDE disk or restore a backup.");
        term_println("STORAGE UNAVAILABLE. CHECK IDE DISK OR RESTORE A BACKUP.");
    }
    editor_open_path("/home/user/notes.txt");
    desktop_prefs_load();
    pacing_load();
    rtc_refresh();
    a11y_load();
    snapshot_boot_check();
    if (boot_flags() & SNAP_BOOT_FLAG_HICONTRAST) a11y_high_contrast = 1;
    if (boot_flags() & SNAP_BOOT_FLAG_VERBOSE) klog_set_serial_level(KLOG_DEBUG);
    notify_init();
    studio_init();
    studio_load_persistent();
    dmesg_log("Desktop services and apps initialized");
    browser_init();
    net_init();
    net_prefs_load();
    sshd_kernel_init();
    audio_init();
    activity_note(audio_output());
    serial_puts("Audio: "); serial_puts(audio_output()); serial_puts("\n");
    if (native_ready) term_println("Type programs to list installed 64-bit applications.");
    if (libweb_installed) term_println("Open Browser and press Ctrl+H for the LibWeb guide.");
    if (desktop_gpu) {
        term_newline();
        term_println("VirGL enabled. Try bench 120 to test the compositor.");
    }
    render(0);
    int pending = 0;
    int was_doom = 0;
    serial_puts("Desktop ready\n");
    u32 last_clock = platform_ticks_ms();
    pace_stamp = last_clock;
    u32 last_doom = 0xffffffffu;
    for (;;) {
        if (lock_requested) {
            scroll_cancel();
            login_loop(lock_requested);
            pending |= DIRTY_FULL;
        }
        if (workstation_poll()) pending |= DIRTY_FULL;
        if (job_poll()) { damage_all(); pending |= DIRTY_FULL; }
        if (native_poll()) { damage_all(); pending |= DIRTY_FULL; }
        if (codex_poll()) { damage_all(); pending |= DIRTY_FULL; }
        net_poll();
        sshd_poll();
        if (browser_update() && (doom_windowed || !doom_is_running())) {
            damage_all();
            pending |= DIRTY_FULL;
        }
        if (doom_is_running() && !doom_windowed) {
            scroll_cancel();
            if (pacing_bench_active()) bench_stop();
            was_doom = 1;
            doom_platform_pump();
            if (!doom_is_running() || doom_windowed) continue;
            doom_tick();
            if (doom_is_running() && !doom_windowed && doom_frame_number() != last_doom) {
                last_doom = doom_frame_number();
                doom_present();
            }
            continue;
        }
        if (was_doom) {
            was_doom = 0;
            if (!doom_has_session()) game_closed();
            switch_count = keyboard_shift = keyboard_ctrl = keyboard_extended = keyboard_alt = 0;
            mouse_packet_index = 0;
            mouse_buttons = mouse_prev_buttons = 0;
            frame_invalid = 1;
            pending |= DIRTY_FULL;
        }
        int old_drag = drag_window;
        int old_preview = snap_preview;
        struct Window before_drag = {0};
        if (old_drag >= 0) before_drag = windows[old_drag];
        int previous_x = mouse_x, previous_y = mouse_y;
        int mouse_changed = mouse_poll();
        if (gpu_stack_count && old_drag >= 0 && drag_window == old_drag && drag_mode == 1 &&
            mouse_changed == DIRTY_FULL && old_preview == snap_preview &&
            before_drag.w == windows[old_drag].w && before_drag.h == windows[old_drag].h)
            pending |= DIRTY_MOTION;
        else pending |= mouse_changed;
        if (lock_requested) continue;
        if (mouse_changed == DIRTY_CURSOR && !session_dialog) {
            struct HoverArea from = hover_area(previous_x, previous_y);
            struct HoverArea to = hover_area(mouse_x, mouse_y);
            if (from.id != to.id) {
                if (from.id) damage_rect(from.x, from.y, from.w, from.h);
                if (to.id) damage_rect(to.x, to.y, to.w, to.h);
                pending |= DIRTY_FULL;
            }
        }
        if (mouse_changed & DIRTY_FULL) {
            if (old_drag >= 0 && drag_window == old_drag) {
                struct Window *w = &windows[old_drag];
                damage_rect(before_drag.x, before_drag.y, before_drag.w + 7, before_drag.h + 8);
                damage_rect(w->x, w->y, w->w + 7, w->h + 8);
            } else damage_all();
        }
        for (int i = 0; i < 64; i++) {
            u8 status = inb(0x64);
            if (!(status & 0x01) || (status & 0x20)) break;
            u8 scan = inb(0x60);
            int key = keyboard_decode(scan);
            if (game_receives_keys()) {
                if (scan == 0x57) { game_set_windowed(0); break; }
                if (scan == 0x58) { game_suspend_to_desktop(); break; }
                if (!game_desktop_shortcut(key)) { doom_key(scan); continue; }
            }
            if (key != KEY_NONE) {
                scroll_cancel();
                /* Ordinary typing only invalidates its window; commands and
                   window/menu changes can affect any part of the desktop. */
                if (!app_menu_open && !tray_open && !keyboard_alt &&
                    active_window >= 0 && active_window < MAX_WINDOWS && key != KEY_ENTER &&
                    ((key >= 32 && key <= 126) || key == KEY_BACKSPACE ||
                     key == KEY_LEFT || key == KEY_RIGHT || key == KEY_UP ||
                     key == KEY_DOWN || key == KEY_TAB || key < 32) &&
                    (windows[active_window].app == APP_TERMINAL || windows[active_window].app == APP_EDITOR)) {
                    struct Window *w = &windows[active_window];
                    damage_rect(w->x, w->y, w->w + 6, w->h + 6);
                } else damage_all();
                handle_key(key);
                if (lock_requested) break;
                pending |= DIRTY_FULL;
                if (doom_is_running() && !doom_windowed) break;
            }
        }
        if (doom_is_running() && !doom_windowed) continue;
        if (lock_requested) continue;
        if (doom_view_transition) {
            doom_view_transition = 0; damage_all(); pending |= DIRTY_FULL;
        }
        game_window_tick(&pending, &last_doom);
        u32 now = platform_ticks_ms();
        if (media_playing && sound_media_finished()) {
            damage_all();
            pending |= DIRTY_FULL;
        }
        if (studio_tick(now)) {
            damage_all();
            pending |= DIRTY_FULL;
        }
        if (settings_extra_tick(now)) {
            damage_rect(windows[3].x, windows[3].y, windows[3].w, windows[3].h);
            pending |= DIRTY_FULL;
        }
        if (notify_tick(now)) {
            damage_rect(0, 0, screen_w, WM_TOP);
            pending |= DIRTY_FULL;
        }
        if (now - last_clock >= 1000) {
            last_clock = now;
            rtc_refresh();
            if (tray_refresh()) {
                int left = tray_damage_left();
                damage_rect(left, 0, (int)screen_w-left, tray_open ? TRAY_Y+TRAY_H : WM_TOP);
                pending |= DIRTY_FULL;
            }
        }
        if (session_dialog == SESSION_PREVIEW && now - preview_started >= 12000) {
            display_revert();
            pending |= DIRTY_FULL;
        }
        now = platform_ticks_ms();
        if (pacing_bench_active()) {
            bench_poll(now);
            damage_all();
            pending |= bench_damage(gpu_stack_count);
        }
        if (frame_invalid) pending |= DIRTY_FULL;
        if (gpu_turn) pending |= DIRTY_CURSOR;
        if ((pending || wheel_motion.remaining) && pacing_due(now)) {
            if (scroll_tick(now)) pending |= DIRTY_FULL;
            if (!pending) continue;
            if (pending & (DIRTY_FULL | DIRTY_MOTION)) render(!(pending & DIRTY_FULL));
            else if (gpu_turn) {
                /* The GPU redraws the last texture with a new transform. */
                update_cursor_only();
                u32 finished = platform_ticks_ms();
                pacing_rendered(finished, finished - now);
            } else { update_cursor_only(); cursor_updates++; }
            pending = 0;
            /* Poll input immediately after a long draw instead of adding
             * another timer tick to an already missed deadline. */
            continue;
        }
        __asm__ volatile ("hlt");
    }
}
