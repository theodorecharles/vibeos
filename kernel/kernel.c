#include "doom/platform.h"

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
#define TERM_ROWS 46
#define INPUT_MAX 128

#define FS_START_LBA 2048u
#define FS_SUPER_LBA FS_START_LBA
#define FS_DIR_LBA (FS_START_LBA + 1u)
#define FS_DIR_SECTORS 8u
#define FS_MAX_NODES 64
#define FS_NAME_MAX 27
#define FS_SLOT_SECTORS 8u
#define FS_DATA_LBA (FS_DIR_LBA + FS_DIR_SECTORS)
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

#define MAX_WINDOWS 6
#define APP_TERMINAL 1
#define APP_FILES 2
#define APP_EDITOR 3
#define APP_SETTINGS 4
#define APP_SYSTEM 5
#define APP_ABOUT 6

#define TASKBAR_H 38
#define TITLEBAR_H 24
#define WM_TOP 38
#define WM_GAP 8
#define WM_SETTINGS_COUNT 6
#define WM_FILE_ROW 18
#define WM_RESIZE_LEFT 1
#define WM_RESIZE_RIGHT 2
#define WM_RESIZE_TOP 4
#define WM_RESIZE_BOTTOM 8
#define MENU_W 220
#define MENU_H 250
#define MENU_ITEMS 8
#define DIRTY_FULL 1
#define DIRTY_CURSOR 2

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
static int clip_x, clip_y, clip_right, clip_bottom;
static int paint_x, paint_y, paint_right = MAX_SCREEN_W, paint_bottom = MAX_SCREEN_H;
static int damage_x, damage_y, damage_right = MAX_SCREEN_W, damage_bottom = MAX_SCREEN_H;
static int doom_suspended;
static int keyboard_alt, keyboard_shift, keyboard_ctrl, keyboard_extended;
static void doom_launch(void);
static void cmd_video(void);
static void cmd_perf(void);
static void cmd_free(void);
unsigned int platform_ticks_ms(void) { return timer_ms; }

static char term[TERM_ROWS][TERM_COLS + 1];
static int term_row;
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
static int app_menu_open;
static int menu_index;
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
static int settings_selection;
static int setting_accent;
static int setting_wallpaper;
static int setting_shadows = 1;
static int setting_edge_snap = 1;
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
static u8 mouse_packet[3];
static int drag_window;
static int drag_mode;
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

static void io_wait(void)
{
    outb(0x80, 0);
}

static void k_memset(void *dst, u8 value, u32 count)
{
    u8 *p = (u8 *)dst;
    while (count--) {
        *p++ = value;
    }
}

static void k_memcpy(void *dst, const void *src, u32 count)
{
    u8 *d = (u8 *)dst;
    const u8 *s = (const u8 *)src;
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

void timer_interrupt(void)
{
    timer_ms++;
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

static void memory_init(void)
{
    struct BootInfo *boot = (struct BootInfo *)BOOTINFO_ADDR;
    struct MemoryRange *ranges = (struct MemoryRange *)0x6000;
    unsigned long long total = 0;
    for (u32 i = 0; i < boot->memory_map_count && i < 64; i++) {
        if (ranges[i].type != 1) continue;
        total += ranges[i].size;
        if (ranges[i].base <= 0x02000000 && ranges[i].base + ranges[i].size >= 0x06000000)
            doom_memory_ready = 1;
    }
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

static void damage_all(void) { damage_rect(0, 0, screen_w, screen_h); }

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

static int ata_read_sector(u32 lba, void *buffer)
{
    u16 *words = (u16 *)buffer;
    if (!ata_wait_not_busy()) {
        return 0;
    }
    outb(0x1F6, (u8)(0xE0 | ((lba >> 24) & 0x0F)));
    io_wait();
    outb(0x1F2, 1);
    outb(0x1F3, (u8)(lba & 0xFF));
    outb(0x1F4, (u8)((lba >> 8) & 0xFF));
    outb(0x1F5, (u8)((lba >> 16) & 0xFF));
    outb(0x1F7, 0x20);
    if (!ata_wait_ready()) {
        return 0;
    }
    u32 count = 256;
    __asm__ volatile ("rep insw" : "+D"(words), "+c"(count) : "d"((u16)0x1f0) : "memory");
    return 1;
}

static int ata_write_sector(u32 lba, const void *buffer)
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
    outb(0x1F7, 0xE7);
    ata_wait_not_busy();
    return 1;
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
    fs_dir[slot].start_lba = FS_DATA_LBA + ((u32)slot * FS_SLOT_SECTORS);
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
    return slot >= 0 && fs_flush_dir();
}

static int fs_write_node(int slot, const u8 *data, u32 size)
{
    if (!fs_is_file(slot) || size > FS_FILE_MAX) {
        return 0;
    }
    fs_dir[slot].size = size;
    for (u32 s = 0; s < FS_SLOT_SECTORS; s++) {
        u32 offset = s * 512u;
        u32 remain = size > offset ? size - offset : 0;
        u32 chunk = remain > 512u ? 512u : remain;
        k_memset(sector_buf, 0, sizeof(sector_buf));
        if (chunk) {
            k_memcpy(sector_buf, data + offset, chunk);
        }
        if (!ata_write_sector(fs_dir[slot].start_lba + s, sector_buf)) {
            return 0;
        }
    }
    return fs_flush_dir();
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
    if (slot < 0) {
        slot = fs_create_node(parent, name, FS_TYPE_FILE);
        if (slot < 0) {
            return 0;
        }
    }
    if (!fs_is_file(slot)) {
        return 0;
    }
    return fs_write_node(slot, data, size);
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
    for (u32 s = 0; s < FS_SLOT_SECTORS; s++) {
        u32 offset = s * 512u;
        if (!ata_read_sector(fs_dir[slot].start_lba + s, sector_buf)) {
            return 0;
        }
        if (offset < size) {
            u32 remain = size - offset;
            u32 chunk = remain > 512u ? 512u : remain;
            k_memcpy(out + offset, sector_buf, chunk);
        }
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

static int fs_nth_child(int dir, int index)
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
    k_memset(&fs_dir[slot], 0, sizeof(struct FsEntry));
    return fs_flush_dir();
}

static int fs_rmdir_path(const char *path)
{
    int slot = fs_resolve(path);
    if (slot <= FS_ROOT || !fs_is_dir(slot) || fs_child_count(slot) > 0) {
        return 0;
    }
    k_memset(&fs_dir[slot], 0, sizeof(struct FsEntry));
    return fs_flush_dir();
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
    fs_dir[slot].parent = (u16)parent;
    str_copy(fs_dir[slot].name, name, sizeof(fs_dir[slot].name));
    return fs_flush_dir();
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
    fs_flush_dir();
    return slot;
}

static void fs_format(void)
{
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
    ata_write_sector(FS_SUPER_LBA, sector_buf);
    k_memset(fs_dir, 0, sizeof(fs_dir));
    fs_dir[FS_ROOT].used = 1;
    fs_dir[FS_ROOT].type = FS_TYPE_DIR;
    fs_dir[FS_ROOT].parent = FS_ROOT;
    str_copy(fs_dir[FS_ROOT].name, "", sizeof(fs_dir[FS_ROOT].name));
    fs_dir[FS_ROOT].start_lba = FS_DATA_LBA;
    fs_flush_dir();
    bin = fs_seed_dir(FS_ROOT, "bin");
    home = fs_seed_dir(FS_ROOT, "home");
    etc = fs_seed_dir(FS_ROOT, "etc");
    apps = fs_seed_dir(FS_ROOT, "apps");
    docs = fs_seed_dir(FS_ROOT, "docs");
    user = fs_seed_dir(home, "user");
    (void)bin;
    (void)etc;
    (void)apps;
    (void)docs;
    (void)user;
    fs_write_file("/README.TXT", (const u8 *)readme, (u32)k_strlen(readme));
    fs_write_file("/WELCOME.TXT", (const u8 *)welcome, (u32)k_strlen(welcome));
    fs_write_file("/home/user/notes.txt", (const u8 *)notes, (u32)k_strlen(notes));
    fs_write_file("/etc/settings.conf", (const u8 *)conf, (u32)k_strlen(conf));
    fs_write_file("/apps/editor.app", (const u8 *)"Text Editor", 11);
    fs_write_file("/apps/files.app", (const u8 *)"Files", 5);
    fs_write_file("/apps/settings.app", (const u8 *)"Settings", 8);
}

static int fs_mount(void)
{
    if (!ata_read_sector(FS_SUPER_LBA, sector_buf)) {
        return 0;
    }
    if (sector_buf[0] != 'V' || sector_buf[1] != 'I' || sector_buf[2] != 'B' ||
        sector_buf[3] != 'E' || sector_buf[4] != 'F' || sector_buf[5] != 'S' ||
        sector_buf[6] != '2') {
        fs_format();
    }
    if (!fs_load_dir()) {
        return 0;
    }
    if (!fs_dir[FS_ROOT].used || fs_dir[FS_ROOT].type != FS_TYPE_DIR) {
        fs_format();
        fs_load_dir();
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

static void editor_load_node(int node)
{
    u32 size = 0;
    editor_preferred_col = -1;
    if (!fs_is_file(node)) {
        editor_node = -1;
        editor_len = 0;
        editor_cursor = 0;
        editor_dirty = 0;
        editor_path[0] = 0;
        editor_buf[0] = 0;
        return;
    }
    if (fs_read_node(node, (u8 *)editor_buf, FS_FILE_MAX, &size)) {
        editor_node = node;
        editor_len = (int)size;
        editor_cursor = editor_len;
        editor_dirty = 0;
        editor_buf[editor_len] = 0;
        fs_path_for_node(node, editor_path, sizeof(editor_path));
    }
}

static int editor_open_path(const char *path)
{
    int node = fs_resolve(path);
    if (node < 0) {
        if (!fs_touch_file(path)) {
            return 0;
        }
        node = fs_resolve(path);
    }
    if (!fs_is_file(node)) {
        return 0;
    }
    editor_load_node(node);
    return 1;
}

static int editor_save(void)
{
    if (!fs_is_file(editor_node)) {
        return 0;
    }
    if (!fs_write_node(editor_node, (const u8 *)editor_buf, (u32)editor_len)) {
        return 0;
    }
    editor_dirty = 0;
    return 1;
}

static void editor_insert_char(char c)
{
    editor_preferred_col = -1;
    if (!fs_is_file(editor_node) || editor_len >= (int)FS_FILE_MAX) {
        return;
    }
    for (int i = editor_len; i > editor_cursor; i--) {
        editor_buf[i] = editor_buf[i - 1];
    }
    editor_buf[editor_cursor++] = c;
    editor_len++;
    editor_buf[editor_len] = 0;
    editor_dirty = 1;
}

static void editor_backspace(void)
{
    editor_preferred_col = -1;
    if (!fs_is_file(editor_node) || editor_cursor <= 0) {
        return;
    }
    for (int i = editor_cursor - 1; i < editor_len; i++) {
        editor_buf[i] = editor_buf[i + 1];
    }
    editor_cursor--;
    editor_len--;
    if (editor_len < 0) {
        editor_len = 0;
    }
    editor_buf[editor_len] = 0;
    editor_dirty = 1;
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
    c = upper_char(c);
    if (c >= '0' && c <= '9') {
        return digits[c - '0'][row];
    }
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

static void fb_put_pixel(int x, int y, u32 color)
{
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

static void draw_char(int x, int y, char c, u32 color, u32 bg)
{
    if (x + FONT_W <= clip_x || x >= clip_right || y + FONT_H <= clip_y || y >= clip_bottom) return;
    for (int row = 0; row < FONT_H; row++) {
        int py = y + row;
        if (py < clip_y || py >= clip_bottom) continue;
        u8 bits = row < 10 ? glyph_row(c, row * 7 / 10) : 0;
        for (int col = 0; col < FONT_W; col++) {
            int px = x + col;
            if (px < clip_x || px >= clip_right) continue;
            u8 on = col < 7 ? (bits & (1 << (4 - col * 5 / 7))) : 0;
            backbuffer[(u32)py * screen_w + px] = on ? color : bg;
        }
    }
}

static void draw_text(int x, int y, const char *s, u32 color, u32 bg)
{
    while (*s && x < clip_right) {
        draw_char(x, y, *s++, color, bg);
        x += FONT_W;
    }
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
}

static void term_scroll(void)
{
    for (int r = 1; r < TERM_ROWS; r++) {
        for (int c = 0; c < TERM_COLS; c++) {
            term[r - 1][c] = term[r][c];
        }
    }
    for (int c = 0; c < TERM_COLS; c++) {
        term[TERM_ROWS - 1][c] = ' ';
    }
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
    term[term_row][term_col++] = c;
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

static int point_in_rect(int px, int py, int x, int y, int w, int h)
{
    return px >= x && py >= y && px < x + w && py < y + h;
}

static const char *menu_label(int index)
{
    switch (index) {
    case 0: return "TERMINAL";
    case 1: return "FILES";
    case 2: return "EDITOR";
    case 3: return "SETTINGS";
    case 4: return "SYSTEM";
    case 5: return "ABOUT";
    case 6: return "DOOM";
    case 7: return "REBOOT";
    default: return "";
    }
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
    active_window = index;
    windows[index].minimized = 0;
    windows[index].closed = 0;
}

static void wm_focus_top(void)
{
    active_window = -1;
    int best_z = -1;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].used && !windows[i].closed && !windows[i].minimized && windows[i].z > best_z) {
            active_window = i;
            best_z = windows[i].z;
        }
    }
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

static void open_app(int app)
{
    int index = window_for_app(app);
    if (index >= 0) {
        bring_to_front(index);
    }
}

static void open_menu_item(int index)
{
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
        open_app(APP_ABOUT);
    } else if (index == 6) {
        doom_launch();
    } else if (index == 7) {
        outb(0x64, 0xFE);
    }
    app_menu_open = 0;
}

static int top_window_at(int x, int y)
{
    int best = -1;
    int best_z = -1;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        struct Window *w = &windows[i];
        if (w->used && !w->closed && !w->minimized && point_in_rect(x, y, w->x, w->y, w->w, w->h) &&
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
    if (point_in_rect(x, y, w->x + w->w - 26, by, 18, 16)) {
        return 3;
    }
    if (point_in_rect(x, y, w->x + w->w - 50, by, 18, 16)) {
        return 2;
    }
    if (point_in_rect(x, y, w->x + w->w - 74, by, 18, 16)) {
        return 1;
    }
    return 0;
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

static void close_window(int index)
{
    if (index < 0 || index >= MAX_WINDOWS || !windows[index].used) return;
    windows[index].closed = 1;
    minimize_window(index);
    /* App buffers remain intact so reopening never discards an unsaved edit. */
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
        if (windows[i].used && !windows[i].closed && !windows[i].minimized) list[count++] = i;
    }
    if (!count) return;
    int cols = count == 1 ? 1 : count > 4 && screen_w >= 960 ? 3 : 2;
    int rows = (count + cols - 1) / cols;
    int work_h = (int)screen_h - TASKBAR_H - WM_TOP;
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
        if (!w->used || w->closed || w->minimized) continue;
        wm_save_geometry(w);
        w->maximized = 0;
        w->snapped = 3;
        w->x = 28 + count * 30;
        w->y = WM_TOP + 12 + count * 28;
        w->w = (int)screen_w * 2 / 3;
        w->h = ((int)screen_h - TASKBAR_H - WM_TOP) * 2 / 3;
        constrain_window(w);
        bring_to_front(i);
        count++;
    }
}

static void wm_show_desktop(void)
{
    if (wm_desktop_mask) {
        for (int i = 0; i < MAX_WINDOWS; i++) {
            if ((wm_desktop_mask & (1 << i)) && !windows[i].closed) windows[i].minimized = 0;
        }
        wm_desktop_mask = 0;
        wm_focus_top();
    } else {
        for (int i = 0; i < MAX_WINDOWS; i++) {
            if (windows[i].used && !windows[i].closed && !windows[i].minimized) {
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
        start = 0;
    }
    for (int step = 1; step <= MAX_WINDOWS; step++) {
        int i = (start + direction * step + MAX_WINDOWS * 2) % MAX_WINDOWS;
        if (windows[i].used && !windows[i].closed && !windows[i].minimized) {
            bring_to_front(i);
            return;
        }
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
    int term_h = work_h - 48;
    next_z = 0;
    init_window(0, APP_TERMINAL, "TERMINAL", margin, WM_TOP + 16, term_w, term_h);
    init_window(1, APP_FILES, "FILES", sw - right_w - 20, WM_TOP + 16, right_w, work_h / 2 - 12);
    init_window(2, APP_EDITOR, "EDITOR", sw / 6, WM_TOP + 40, sw * 2 / 3, work_h - 72);
    init_window(3, APP_SETTINGS, "SETTINGS", sw / 2 - 200, WM_TOP + 48, 400, 328);
    init_window(4, APP_SYSTEM, "SYSTEM", sw - right_w - 20, WM_TOP + work_h / 2 + 16, right_w, work_h / 2 - 48);
    init_window(5, APP_ABOUT, "ABOUT VIBEOS", sw / 2 - 260, WM_TOP + work_h / 2 - 150, 520, 300);
    windows[2].minimized = 1;
    windows[3].minimized = 1;
    windows[4].minimized = 0;
    windows[5].minimized = 1;
    windows[2].min_w = 360;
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

static void draw_desktop_icon(int x, int y, const char *label, u32 body, u32 text_bg)
{
    fill_rect(x + 12, y + 3, 34, 30, RGB(6, 18, 30));
    fill_rect(x + 10, y, 34, 30, body);
    fill_rect(x + 10, y, 34, 2, RGB(180, 217, 236));
    fill_rect(x + 17, y + 8, 7, 3, RGB(232, 245, 250));
    fill_rect(x + 17, y + 16, 20, 3, RGB(232, 245, 250));
    draw_text(x, y + 38, label, RGB(240, 246, 248), text_bg);
}

static u32 accent_color(void)
{
    switch (setting_accent % 4) {
    case 1: return RGB(42, 142, 94);
    case 2: return RGB(156, 94, 42);
    case 3: return RGB(118, 84, 172);
    default: return RGB(27, 103, 178);
    }
}

static void draw_desktop(void)
{
    int work_h = (int)screen_h - TASKBAR_H;
    for (int y = 0; y < work_h; y++) {
        u32 shade = (u32)(22 + (y * 28) / (work_h ? work_h : 1));
        if (setting_wallpaper % 3 == 1) {
            fill_rect(0, y, (int)screen_w, 1, RGB(18, shade + 8, 34));
        } else if (setting_wallpaper % 3 == 2) {
            fill_rect(0, y, (int)screen_w, 1, RGB(shade + 18, 28, 58));
        } else {
            fill_rect(0, y, (int)screen_w, 1, RGB(12, shade, 54));
        }
    }
    fill_rect((int)screen_w * 3 / 5, work_h * 3 / 5, (int)screen_w * 2 / 5, 1, RGB(45, 79, 103));
    fill_rect((int)screen_w * 4 / 5, work_h / 3, 1, work_h * 2 / 3, RGB(45, 79, 103));
    fill_rect(0, 0, (int)screen_w, 30, RGB(18, 32, 45));
    fill_rect(0, 29, (int)screen_w, 1, RGB(55, 79, 94));
    draw_text(14, 11, "VIBEOS", RGB(245, 248, 250), RGB(18, 32, 45));
    wm_text_fit(86, 11, (int)screen_w - 220, "F1 APPS  F2 NEXT  F5 MAX  F7/F8 SNAP  F9 TILE  F11 DESKTOP", RGB(185, 213, 220), RGB(18, 32, 45));
    char resolution[32];
    resolution[0] = 0;
    append_u32(resolution, sizeof(resolution), screen_w);
    append_str(resolution, sizeof(resolution), " X ");
    append_u32(resolution, sizeof(resolution), screen_h);
    draw_text((int)screen_w - k_strlen(resolution) * FONT_W - 14, 11, resolution, RGB(129, 180, 208), RGB(18, 32, 45));
    draw_desktop_icon(28, 70, "TERMINAL", RGB(27, 126, 196), RGB(12, 30, 54));
    draw_desktop_icon(28, 132, "FILES", RGB(65, 145, 95), RGB(12, 31, 56));
    draw_desktop_icon(28, 194, "EDITOR", RGB(126, 91, 186), RGB(13, 33, 59));
    draw_desktop_icon(28, 256, "SETTINGS", RGB(150, 115, 44), RGB(14, 36, 60));
    if (work_h > 382) draw_desktop_icon(28, 318, "DOOM", RGB(174, 55, 50), RGB(14, 36, 60));
}

static void draw_window_frame(struct Window *w, int active)
{
    u32 accent = accent_color();
    u32 border = active ? accent : RGB(92, 106, 116);
    u32 title = active ? RGB(33, 51, 68) : RGB(67, 79, 89);
    u32 title_text = active ? RGB(255, 255, 255) : RGB(225, 230, 232);
    if (setting_shadows) {
        fill_rect(w->x + 5, w->y + 6, w->w, w->h, RGB(8, 16, 24));
        fill_rect(w->x + 2, w->y + 3, w->w, w->h, RGB(13, 23, 33));
    }
    fill_rect(w->x, w->y, w->w, w->h, RGB(226, 231, 233));
    draw_rect(w->x, w->y, w->w, w->h, border);
    fill_rect(w->x + 1, w->y + 1, w->w - 2, TITLEBAR_H - 1, title);
    fill_rect(w->x + 1, w->y + 1, w->w - 2, 2, active ? accent : RGB(106, 125, 136));
    fill_rect(w->x + 9, w->y + 9, 7, 7, accent);
    wm_text_fit(w->x + 23, w->y + 8, w->w - 108, w->title, title_text, title);

    fill_rect(w->x + w->w - 74, w->y + 4, 18, 16, RGB(210, 218, 222));
    fill_rect(w->x + w->w - 50, w->y + 4, 18, 16, RGB(210, 218, 222));
    fill_rect(w->x + w->w - 26, w->y + 4, 18, 16, RGB(190, 72, 72));
    draw_rect(w->x + w->w - 74, w->y + 4, 18, 16, RGB(55, 64, 70));
    draw_rect(w->x + w->w - 50, w->y + 4, 18, 16, RGB(55, 64, 70));
    draw_rect(w->x + w->w - 26, w->y + 4, 18, 16, RGB(55, 64, 70));
    draw_text(w->x + w->w - 68, w->y + 8, "-", RGB(20, 24, 28), RGB(210, 218, 222));
    if (w->maximized || w->snapped) {
        draw_rect(w->x + w->w - 43, w->y + 8, 7, 6, RGB(20, 24, 28));
        draw_rect(w->x + w->w - 46, w->y + 11, 7, 6, RGB(20, 24, 28));
    } else {
        draw_rect(w->x + w->w - 46, w->y + 8, 10, 8, RGB(20, 24, 28));
    }
    draw_text(w->x + w->w - 20, w->y + 8, "X", RGB(255, 255, 255), RGB(190, 72, 72));
    fill_rect(w->x + 2, w->y + TITLEBAR_H, w->w - 4, w->h - TITLEBAR_H - 2, RGB(243, 246, 247));
}

static void draw_terminal_content(struct Window *w)
{
    int x = w->x + 10;
    int y = w->y + TITLEBAR_H + 10;
    int content_w = w->w - 20;
    int content_h = w->h - TITLEBAR_H - 44;
    int rows = (content_h - 12) / FONT_H;
    int columns = (content_w - 36) / FONT_W;
    int output_columns = (content_w - 12) / FONT_W;
    if (columns < 1) columns = 1;
    if (output_columns < 1) output_columns = 1;
    int input_start = input_cursor >= columns ? input_cursor - columns + 1 : 0;
    if (input_start < 0) input_start = 0;
    int lengths[TERM_ROWS];
    int total_rows = 0;
    for (int r = 0; r <= term_row; r++) {
        int length = TERM_COLS;
        while (length > 0 && term[r][length - 1] == ' ') length--;
        lengths[r] = length;
        total_rows += length ? (length + output_columns - 1) / output_columns : 1;
    }
    int start = total_rows > rows ? total_rows - rows : 0;
    fill_rect(x, y, content_w, content_h, RGB(5, 9, 12));
    draw_rect(x, y, content_w, content_h, RGB(50, 65, 74));
    int visual_row = 0;
    for (int r = 0; r <= term_row; r++) {
        int segments = lengths[r] ? (lengths[r] + output_columns - 1) / output_columns : 1;
        for (int segment = 0; segment < segments; segment++, visual_row++) {
            if (visual_row < start || visual_row >= start + rows) continue;
            wm_text_fit(x + 6, y + 6 + (visual_row - start) * FONT_H, output_columns * FONT_W,
                term[r] + segment * output_columns, RGB(132, 231, 178), RGB(5, 9, 12));
        }
    }
    fill_rect(x, w->y + w->h - 28, content_w, 18, RGB(12, 34, 88));
    draw_text(x + 6, w->y + w->h - 23, "/>", RGB(255, 255, 255), RGB(12, 34, 88));
    wm_text_fit(x + 28, w->y + w->h - 23, content_w - 36, input + input_start, RGB(255, 255, 255), RGB(12, 34, 88));
    if (active_window == (int)(w - windows)) {
        int cx = x + 28 + (input_cursor - input_start) * FONT_W;
        if (cx < x + content_w - 8) {
            fill_rect(cx, w->y + w->h - 23 + FONT_H - 2, FONT_W - 1, 2, RGB(255, 226, 74));
        }
    }
}

static void draw_files_content(struct Window *w)
{
    int x = w->x + 14;
    int y = w->y + TITLEBAR_H + 12;
    char path[128];
    int count = fs_child_count(files_dir);
    if (files_selection >= count) {
        files_selection = count - 1;
    }
    if (files_selection < 0) {
        files_selection = 0;
    }
    fs_path_for_node(files_dir, path, sizeof(path));
    fill_rect(x, y, w->w - 28, w->h - TITLEBAR_H - 24, RGB(250, 252, 252));
    fill_rect(x, y, w->w - 28, 20, RGB(232, 238, 241));
    wm_text_fit(x + 6, y + 7, w->w - 40, path, RGB(28, 42, 52), RGB(232, 238, 241));
    draw_text(x + 4, y + 30, "NAME", RGB(40, 48, 54), RGB(250, 252, 252));
    draw_text(x + w->w - 126, y + 30, "TYPE", RGB(40, 48, 54), RGB(250, 252, 252));
    draw_text(x + w->w - 72, y + 30, "SIZE", RGB(40, 48, 54), RGB(250, 252, 252));
    fill_rect(x + 4, y + 42, w->w - 36, 1, RGB(180, 190, 196));
    int row_y = y + 52;
    if (files_dir != FS_ROOT && row_y < w->y + w->h - 18) {
        draw_text(x + 4, row_y, "..", RGB(18, 38, 54), RGB(250, 252, 252));
        draw_text(x + w->w - 126, row_y, "DIR", RGB(18, 38, 54), RGB(250, 252, 252));
        row_y += WM_FILE_ROW;
    }
    int visible_rows = (w->y + w->h - 24 - row_y) / WM_FILE_ROW;
    if (visible_rows < 1) visible_rows = 1;
    if (files_selection < files_scroll) files_scroll = files_selection;
    if (files_selection >= files_scroll + visible_rows) files_scroll = files_selection - visible_rows + 1;
    if (files_scroll > count - visible_rows) files_scroll = count - visible_rows;
    if (files_scroll < 0) files_scroll = 0;
    for (int n = files_scroll; n < count && row_y + FONT_H < w->y + w->h - 18; n++) {
        int node = fs_nth_child(files_dir, n);
        char size[16];
        char name[40];
        u32 bg = n == files_selection ? RGB(31, 123, 190) : RGB(250, 252, 252);
        u32 fg = n == files_selection ? RGB(255, 255, 255) : RGB(18, 38, 54);
        if (node < 0) {
            continue;
        }
        fill_rect(x + 2, row_y - 2, w->w - 34, WM_FILE_ROW - 2, bg);
        name[0] = 0;
        append_str(name, sizeof(name), fs_dir[node].name);
        if (fs_is_dir(node)) {
            append_str(name, sizeof(name), "/");
        }
        size[0] = 0;
        if (fs_is_file(node)) {
            append_u32(size, sizeof(size), fs_dir[node].size);
            append_str(size, sizeof(size), "B");
        } else {
            append_str(size, sizeof(size), "-");
        }
        wm_text_fit(x + 4, row_y, w->w - 136, name, fg, bg);
        draw_text(x + w->w - 126, row_y, fs_is_dir(node) ? "DIR" : "FILE", fg, bg);
        draw_text(x + w->w - 72, row_y, size, fg, bg);
        row_y += WM_FILE_ROW;
    }
    if (count == 0) {
        draw_text(x + 4, row_y, "EMPTY", RGB(80, 90, 96), RGB(250, 252, 252));
    }
    wm_text_fit(x + 4, w->y + w->h - 16, w->w - 36, "UP/DOWN SELECT  ENTER OPEN  BACKSPACE UP", RGB(86, 98, 106), RGB(250, 252, 252));
}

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

static void draw_editor_content(struct Window *w)
{
    int x = w->x + 14;
    int y = w->y + TITLEBAR_H + 12;
    int text_x = x + 8;
    int text_y = y + 34;
    int text_w = w->w - 44;
    int text_h = w->h - TITLEBAR_H - 64;
    int max_cols = (text_w - 12) / FONT_W;
    int max_rows = (text_h - 12) / FONT_H;
    int row = 0;
    int col = 0;
    int cursor_row = -1;
    int cursor_col = -1;
    fill_rect(x, y, w->w - 28, w->h - TITLEBAR_H - 24, RGB(248, 250, 251));
    fill_rect(x, y, w->w - 28, 22, RGB(232, 238, 241));
    if (editor_node >= 0) {
        wm_text_fit(x + 6, y + 7, w->w - 148, editor_path, RGB(28, 42, 52), RGB(232, 238, 241));
    } else {
        draw_text(x + 6, y + 7, "NO FILE OPEN", RGB(28, 42, 52), RGB(232, 238, 241));
    }
    draw_text(x + w->w - 118, y + 7, editor_dirty ? "MODIFIED" : "SAVED", editor_dirty ? RGB(156, 84, 30) : RGB(42, 110, 70), RGB(232, 238, 241));
    fill_rect(text_x, text_y, text_w, text_h, RGB(255, 255, 255));
    draw_rect(text_x, text_y, text_w, text_h, RGB(185, 195, 202));
    if (editor_node < 0) {
        wm_text_fit(text_x + 8, text_y + 10, text_w - 16, "OPEN A TEXT FILE FROM FILES OR RUN EDIT PATH.", RGB(80, 90, 96), RGB(255, 255, 255));
        return;
    }
    if (max_cols < 1 || max_rows < 1) return;
    /* Locate the caret first so long documents follow editing below the fold. */
    for (int i = 0; i <= editor_cursor && i <= editor_len; i++) {
        char c = editor_buf[i];
        if (col >= max_cols && c != '\n') { row++; col = 0; }
        if (i == editor_cursor) {
            cursor_row = row;
            cursor_col = col;
        }
        if (c == '\n') { row++; col = 0; } else { col++; }
    }
    int scroll_row = cursor_row >= max_rows ? cursor_row - max_rows + 1 : 0;
    row = 0;
    col = 0;
    for (int i = 0; i < editor_len; i++) {
        char c = editor_buf[i];
        if (col >= max_cols && c != '\n') { row++; col = 0; }
        if (row >= scroll_row + max_rows) break;
        if (c == '\n') { row++; col = 0; continue; }
        if (row >= scroll_row && c >= 32 && c <= 126) {
            draw_char(text_x + 6 + col * FONT_W, text_y + 6 + (row - scroll_row) * FONT_H, c, RGB(22, 32, 38), RGB(255, 255, 255));
        }
        col++;
    }
    if ((w - windows) == active_window && cursor_row >= scroll_row && cursor_row < scroll_row + max_rows) {
        fill_rect(text_x + 6 + cursor_col * FONT_W, text_y + 6 + (cursor_row - scroll_row) * FONT_H + FONT_H - 2, FONT_W - 1, 2, RGB(31, 123, 190));
    }
    wm_text_fit(x + 6, w->y + w->h - 20, w->w - 40, "F4 SAVE  TYPE TO EDIT  BACKSPACE DELETE", RGB(86, 98, 106), RGB(248, 250, 251));
}

static int wm_settings_first(struct Window *w)
{
    int rows = (w->h - TITLEBAR_H - 76) / 28;
    if (rows < 1) rows = 1;
    return settings_selection >= rows ? settings_selection - rows + 1 : 0;
}

static void draw_settings_content(struct Window *w)
{
    int x = w->x + 18;
    int y = w->y + TITLEBAR_H + 18;
    const char *labels[WM_SETTINGS_COUNT] = {
        "ACCENT",
        "WALLPAPER",
        "SHADOWS",
        "EDGE SNAP",
        "TILE WINDOWS",
        "CASCADE WINDOWS"
    };
    char values[WM_SETTINGS_COUNT][32];
    str_copy(values[0], accent_name(), sizeof(values[0]));
    str_copy(values[1], wallpaper_name(), sizeof(values[1]));
    str_copy(values[2], setting_shadows ? "ON" : "OFF", sizeof(values[2]));
    str_copy(values[3], setting_edge_snap ? "ON" : "OFF", sizeof(values[3]));
    str_copy(values[4], "F9", sizeof(values[4]));
    str_copy(values[5], "F10", sizeof(values[5]));
    draw_text(x, y, "SETTINGS", RGB(20, 42, 58), RGB(243, 246, 247));
    wm_text_fit(x, y + 18, w->w - 36, "UP/DOWN SELECT  ENTER CHANGE", RGB(90, 102, 110), RGB(243, 246, 247));
    int first = wm_settings_first(w);
    for (int i = first; i < WM_SETTINGS_COUNT; i++) {
        int row_y = y + 44 + (i - first) * 28;
        if (row_y + 22 > w->y + w->h - 8) break;
        u32 bg = i == settings_selection ? accent_color() : RGB(243, 246, 247);
        u32 fg = i == settings_selection ? RGB(255, 255, 255) : RGB(20, 42, 58);
        fill_rect(x, row_y, w->w - 36, 22, bg);
        wm_text_fit(x + 8, row_y + 7, w->w - 120, labels[i], fg, bg);
        wm_text_fit(x + w->w - 106, row_y + 7, 64, values[i], fg, bg);
    }
}

static void draw_about_content(struct Window *w)
{
    int x = w->x + 24;
    int y = w->y + TITLEBAR_H + 26;
    draw_text(x, y, "VIBEOS", RGB(20, 42, 58), RGB(243, 246, 247));
    draw_text(x, y + 24, "FROM-SCRATCH X86 OPERATING SYSTEM", RGB(20, 42, 58), RGB(243, 246, 247));
    draw_text(x, y + 48, "HIGH RESOLUTION VBE FRAMEBUFFER", RGB(20, 42, 58), RGB(243, 246, 247));
    draw_text(x, y + 72, "WINDOW MANAGER, MOUSE, SHELL, VIBEFS2", RGB(20, 42, 58), RGB(243, 246, 247));
    draw_text(x, y + 96, "DIRECTORY HIERARCHY, FILES, EDITOR, SETTINGS", RGB(20, 42, 58), RGB(243, 246, 247));
    draw_text(x, y + 136, "DRAG TITLEBAR TO EDGES TO SNAP; RESIZE ANY EDGE", RGB(92, 104, 112), RGB(243, 246, 247));
    draw_text(x, y + 154, "F7/F8 SNAP  F9 TILE  F10 CASCADE  F11 DESKTOP", RGB(92, 104, 112), RGB(243, 246, 247));
    draw_text(x, y + 172, "CLOSE HIDES APP; REOPENING PRESERVES YOUR WORK", RGB(92, 104, 112), RGB(243, 246, 247));
}

static void draw_system_content(struct Window *w)
{
    char line[64];
    int x = w->x + 18;
    int y = w->y + TITLEBAR_H + 18;
    int used = 0;
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used) {
            used++;
        }
    }
    line[0] = 0;
    append_str(line, sizeof(line), "RESOLUTION ");
    append_u32(line, sizeof(line), screen_w);
    append_str(line, sizeof(line), "X");
    append_u32(line, sizeof(line), screen_h);
    append_str(line, sizeof(line), "X");
    append_u32(line, sizeof(line), screen_bpp);
    draw_text(x, y, line, RGB(20, 42, 58), RGB(243, 246, 247));
    line[0] = 0;
    append_str(line, sizeof(line), "FRAMEBUFFER ");
    append_u32(line, sizeof(line), screen_pitch);
    append_str(line, sizeof(line), " BYTE PITCH");
    draw_text(x, y + 18, line, RGB(20, 42, 58), RGB(243, 246, 247));
    draw_text(x, y + 48, "INPUT PS/2 KEYBOARD + MOUSE", RGB(20, 42, 58), RGB(243, 246, 247));
    draw_text(x, y + 66, "DISK ATA PIO IDE", RGB(20, 42, 58), RGB(243, 246, 247));
    line[0] = 0;
    append_str(line, sizeof(line), "VIBEFS2 NODES ");
    append_u32(line, sizeof(line), (u32)used);
    append_str(line, sizeof(line), "/");
    append_u32(line, sizeof(line), FS_MAX_NODES);
    draw_text(x, y + 96, line, RGB(20, 42, 58), RGB(243, 246, 247));
    draw_text(x, y + 126, "SHELL, FILES, EDITOR, SETTINGS", RGB(90, 102, 110), RGB(243, 246, 247));
}

static void draw_window(struct Window *w)
{
    int active = (w - windows) == active_window;
    if (!w->used || w->closed || w->minimized) {
        return;
    }
    draw_window_frame(w, active);
    graphics_set_clip(w->x + 2, w->y + TITLEBAR_H, w->w - 4, w->h - TITLEBAR_H - 2);
    if (w->app == APP_TERMINAL) {
        draw_terminal_content(w);
    } else if (w->app == APP_FILES) {
        draw_files_content(w);
    } else if (w->app == APP_EDITOR) {
        draw_editor_content(w);
    } else if (w->app == APP_SETTINGS) {
        draw_settings_content(w);
    } else if (w->app == APP_ABOUT) {
        draw_about_content(w);
    } else if (w->app == APP_SYSTEM) {
        draw_system_content(w);
    }
    graphics_reset_clip();
    if (!w->maximized) {
        u32 grip = active ? accent_color() : RGB(125, 143, 153);
        for (int i = 0; i < 3; i++) {
            fill_rect(w->x + w->w - 5 - i * 4, w->y + w->h - 4, 2, 2, grip);
            fill_rect(w->x + w->w - 4, w->y + w->h - 5 - i * 4, 2, 2, grip);
        }
    }
}

static int wm_taskbar_width(void)
{
    int count = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) if (windows[i].used && !windows[i].closed) count++;
    if (!count) return 130;
    int width = ((int)screen_w - 146) / count - 6;
    return width > 144 ? 144 : width;
}

static void draw_taskbar(void)
{
    int y = (int)screen_h - TASKBAR_H;
    int x = 112;
    int button_w = wm_taskbar_width();
    fill_rect(0, y, (int)screen_w, TASKBAR_H, RGB(31, 39, 47));
    fill_rect(0, y, (int)screen_w, 1, RGB(112, 128, 138));
    fill_rect(8, y + 7, 90, 24, app_menu_open ? RGB(28, 116, 184) : RGB(52, 68, 78));
    draw_rect(8, y + 7, 90, 24, RGB(180, 195, 202));
    draw_text(24, y + 15, "VIBEOS", RGB(255, 255, 255), app_menu_open ? RGB(28, 116, 184) : RGB(52, 68, 78));
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].used && !windows[i].closed) {
            u32 bg = i == active_window && !windows[i].minimized ? RGB(42, 104, 160) : RGB(66, 78, 88);
            fill_rect(x, y + 7, button_w, 24, bg);
            fill_rect(x + 1, y + 29, button_w - 2, 2, i == active_window ? accent_color() : windows[i].minimized ? RGB(75, 91, 104) : RGB(139, 163, 178));
            wm_text_fit(x + 8, y + 15, button_w - 16, windows[i].title, RGB(242, 246, 248), bg);
            x += button_w + 6;
        }
    }
    fill_rect((int)screen_w - 24, y + 7, 16, 24, RGB(52, 68, 78));
    draw_rect((int)screen_w - 21, y + 13, 10, 12, RGB(178, 201, 214));
}

static int wm_menu_row_height(void) { return screen_h < 400 ? 15 : 24; }
static int wm_menu_first_row(void) { return screen_h < 400 ? 28 : 38; }
static int wm_menu_height(void)
{
    return wm_menu_first_row() + MENU_ITEMS * wm_menu_row_height() + (screen_h < 400 ? 6 : 20);
}

static void draw_app_menu(void)
{
    int x = 8;
    int menu_h = wm_menu_height();
    int row_h = wm_menu_row_height();
    int first_row = wm_menu_first_row();
    int y = (int)screen_h - TASKBAR_H - menu_h - 4;
    fill_rect(x + 4, y + 4, MENU_W, menu_h, RGB(5, 12, 18));
    fill_rect(x, y, MENU_W, menu_h, RGB(238, 242, 244));
    draw_rect(x, y, MENU_W, menu_h, RGB(40, 92, 132));
    fill_rect(x + 1, y + 1, MENU_W - 2, first_row - 4, RGB(28, 72, 106));
    draw_text(x + 12, y + (first_row - 4 - FONT_H) / 2, "APPLICATIONS", RGB(255, 255, 255), RGB(28, 72, 106));
    for (int i = 0; i < MENU_ITEMS; i++) {
        u32 bg = i == menu_index ? RGB(31, 123, 190) : RGB(238, 242, 244);
        u32 fg = i == menu_index ? RGB(255, 255, 255) : RGB(30, 38, 44);
        fill_rect(x + 12, y + first_row + i * row_h, MENU_W - 24, row_h - 2, bg);
        draw_text(x + 24, y + first_row + i * row_h + (row_h - FONT_H) / 2, menu_label(i), fg, bg);
    }
}

static void draw_cursor(void)
{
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
    cursor_drawn_x = mouse_x; cursor_drawn_y = mouse_y;
}

static void update_cursor_only(void)
{
    present_rect(cursor_drawn_x - 1, cursor_drawn_y - 1, 15, 19);
    present_rect(mouse_x - 1, mouse_y - 1, 15, 19);
    draw_cursor();
}

static void render(void)
{
    u32 started = platform_ticks_ms();
    int order[MAX_WINDOWS], count = 0;
    if (frame_invalid) damage_all();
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
    for (int i = 0; i < count; i++) draw_window(&windows[order[i]]);
    graphics_reset_clip();
    if (app_menu_open) draw_app_menu();
    draw_taskbar();
    present_frame();
    /* Restore old cursor even when its tile was unchanged. */
    present_rect(cursor_drawn_x - 1, cursor_drawn_y - 1, 15, 19);
    present_rect(mouse_x - 1, mouse_y - 1, 15, 19);
    draw_cursor();
    cursor_dirty_x = mouse_x; cursor_dirty_y = mouse_y;
    frame_count++;
    frame_time_ms = platform_ticks_ms() - started;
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

static void mouse_init(void)
{
    mouse_buttons = 0;
    mouse_prev_buttons = 0;
    mouse_packet_index = 0;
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
    mouse_write(0xF4);
    serial_puts("PS/2 mouse enabled\n");
}

static int taskbar_window_at(int x, int y)
{
    int bar_y = (int)screen_h - TASKBAR_H;
    int bx = 112;
    int button_w = wm_taskbar_width();
    if (!point_in_rect(x, y, 0, bar_y, (int)screen_w, TASKBAR_H)) {
        return -1;
    }
    for (int i = 0; i < MAX_WINDOWS; i++) {
        if (windows[i].used && !windows[i].closed) {
            if (point_in_rect(x, y, bx, bar_y + 7, button_w, 24)) {
                return i;
            }
            bx += button_w + 6;
        }
    }
    return -1;
}

static int files_click(struct Window *w, int x, int y);
static int settings_click(struct Window *w, int x, int y);

static void mouse_press(int x, int y)
{
    int bar_y = (int)screen_h - TASKBAR_H;
    int menu_x = 8;
    int menu_h = wm_menu_height();
    int menu_y = (int)screen_h - TASKBAR_H - menu_h - 4;
    int first_row = wm_menu_first_row();
    if (app_menu_open && point_in_rect(x, y, menu_x, menu_y, MENU_W, menu_h)) {
        int item = y >= menu_y + first_row ? (y - menu_y - first_row) / wm_menu_row_height() : -1;
        if (item >= 0 && item < MENU_ITEMS) {
            menu_index = item;
            open_menu_item(item);
        }
        return;
    }
    if (point_in_rect(x, y, 8, bar_y + 7, 90, 24)) {
        app_menu_open = !app_menu_open;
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
    app_menu_open = 0;
    int index = top_window_at(x, y);
    if (index < 0) {
        active_window = -1;
        for (int icon = 0; icon < 5; icon++) {
            if (icon == 4 && (int)screen_h - TASKBAR_H <= 382) continue;
            if (point_in_rect(x, y, 22, 66 + icon * 62, 72, 58)) {
                if (icon == 4) doom_launch(); else open_menu_item(icon);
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
    drag_edges = 0;
    if (!w->maximized) {
        if (x < w->x + 5) drag_edges |= WM_RESIZE_LEFT;
        if (x >= w->x + w->w - 5) drag_edges |= WM_RESIZE_RIGHT;
        if (y < w->y + 4) drag_edges |= WM_RESIZE_TOP;
        if (y >= w->y + w->h - 5) drag_edges |= WM_RESIZE_BOTTOM;
        if (point_in_rect(x, y, w->x + w->w - 16, w->y + w->h - 16, 16, 16)) {
            drag_edges = WM_RESIZE_RIGHT | WM_RESIZE_BOTTOM;
        }
    }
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
        if (w->app == APP_FILES && files_click(w, x, y)) return;
        if (w->app == APP_SETTINGS && settings_click(w, x, y)) return;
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
    int dx = x - drag_origin_x;
    int dy = y - drag_origin_y;
    if (dx > 4 || dx < -4 || dy > 4 || dy < -4) wm_last_title_window = -1;
    if (drag_mode == 1) {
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
    if (!setting_edge_snap || drag_mode != 1 || drag_window < 0 || drag_window >= MAX_WINDOWS) return;
    if (x == drag_origin_x && y == drag_origin_y) return;
    active_window = drag_window;
    if (x < 12) wm_snap_active(-1);
    else if (x >= (int)screen_w - 12) wm_snap_active(1);
    else if (y <= WM_TOP && !windows[drag_window].maximized) toggle_maximize(drag_window);
}

static int mouse_poll(void)
{
    int changed = 0;
    while (inb(0x64) & 0x01) {
        u8 status = inb(0x64);
        if (!(status & 0x20)) {
            break;
        }
        u8 data = inb(0x60);
        if (mouse_packet_index == 0 && !(data & 0x08)) {
            continue;
        }
        mouse_packet[mouse_packet_index++] = data;
        if (mouse_packet_index == 3) {
            int dx = (int)mouse_packet[1];
            int dy = (int)mouse_packet[2];
            int old_x = mouse_x;
            int old_y = mouse_y;
            int moved;
            if (mouse_packet[0] & 0x10) dx -= 256;
            if (mouse_packet[0] & 0x20) dy -= 256;
            mouse_x += dx;
            mouse_y -= dy;
            if (mouse_x < 0) mouse_x = 0;
            if (mouse_y < 0) mouse_y = 0;
            if (mouse_x > (int)screen_w - 2) mouse_x = (int)screen_w - 2;
            if (mouse_y > (int)screen_h - 2) mouse_y = (int)screen_h - 2;
            mouse_buttons = mouse_packet[0] & 0x07;
            moved = old_x != mouse_x || old_y != mouse_y;
            if ((mouse_buttons & 1) && !(mouse_prev_buttons & 1)) {
                mouse_press(mouse_x, mouse_y);
                changed |= DIRTY_FULL;
            } else if ((mouse_buttons & 1) && (mouse_prev_buttons & 1)) {
                if (drag_window >= 0 && moved) {
                    mouse_drag(mouse_x, mouse_y);
                    changed |= DIRTY_FULL;
                } else if (moved) {
                    if (!(changed & DIRTY_CURSOR)) {
                        cursor_dirty_x = old_x;
                        cursor_dirty_y = old_y;
                    }
                    changed |= DIRTY_CURSOR;
                }
            } else if (!(mouse_buttons & 1) && (mouse_prev_buttons & 1)) {
                wm_finish_drag(mouse_x, mouse_y);
                drag_window = -1;
                drag_mode = 0;
                changed |= DIRTY_FULL;
            } else if (moved) {
                if (!(changed & DIRTY_CURSOR)) {
                    cursor_dirty_x = old_x;
                    cursor_dirty_y = old_y;
                }
                changed |= DIRTY_CURSOR;
            }
            mouse_prev_buttons = mouse_buttons;
            mouse_packet_index = 0;
        }
    }
    return changed;
}

static int keyboard_event(void)
{
    u8 sc;
    u8 status = inb(0x64);
    if (!(status & 1) || (status & 0x20)) {
        return KEY_NONE;
    }
    sc = inb(0x60);
    if (sc == 0x1d || sc == 0x9d) { keyboard_ctrl = sc == 0x1d; keyboard_extended = 0; return KEY_NONE; }
    if (sc == 0x38 || sc == 0xb8) { keyboard_alt = sc == 0x38; return KEY_NONE; }
    if (sc == 0xE0) {
        keyboard_extended = 1;
        return KEY_NONE;
    }
    if (sc & 0x80) {
        u8 released = sc & 0x7F;
        if (released == 0x2A || released == 0x36) {
            keyboard_shift = 0;
        }
        keyboard_extended = 0;
        return KEY_NONE;
    }
    if (keyboard_extended) {
        keyboard_extended = 0;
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
        keyboard_shift = 1;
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
    if (keyboard_ctrl && normal[sc] >= 'a' && normal[sc] <= 'z') return normal[sc] - 'a' + 1;
    return keyboard_shift && shifted[sc] ? shifted[sc] : normal[sc];
}

unsigned doom_platform_ticks_ms(void) { return platform_ticks_ms(); }
void doom_platform_log(const char *message) { serial_puts(message); }
int doom_platform_read_sector(unsigned lba, void *sector) { return ata_read_sector(lba, sector); }
int doom_platform_write_sector(unsigned lba, const void *sector) { return ata_write_sector(lba, sector); }

void doom_platform_pump(void)
{
    /* Preserve PS/2 make AND break events; DOOM needs held key state. */
    for (int i = 0; i < 128 && (inb(0x64) & 1); i++) {
        u8 status = inb(0x64);
        u8 sc = inb(0x60);
        if (status & 0x20) continue;
        if (sc == 0x58) {
            doom_stop();
            doom_suspended = 1;
            keyboard_alt = 0;
            frame_invalid = 1;
        } else if (!doom_suspended) {
            doom_key(sc);
        }
    }
}

static void doom_present(void)
{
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
        draw_text(12, 10, "DOOM / ORIGINAL ENGINE     F12: DESKTOP     ARROWS: MOVE  CTRL: FIRE  SPACE: USE", RGB(174, 196, 213), RGB(6, 10, 16));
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
    doom_frame_count++;
    u32 elapsed = platform_ticks_ms() - doom_sample_ms;
    if (elapsed >= 1000) {
        doom_fps = (doom_frame_count - doom_sample_frames) * 1000 / elapsed;
        doom_sample_ms = platform_ticks_ms(); doom_sample_frames = doom_frame_count;
    }
    if (screen_w >= 800) {
        char fps[24] = "FPS "; append_u32(fps, sizeof(fps), doom_fps);
        fill_rect((int)screen_w - 88, 8, 88, FONT_H, RGB(6, 10, 16));
        draw_text((int)screen_w - 88, 8, fps, RGB(174, 196, 213), RGB(6, 10, 16));
    }
    /* Every gameplay frame changes most of this viewport. A contiguous blit
       is cheaper than scanning a full desktop of damage tiles at 35 Hz. */
    if (frame_invalid) present_frame();
    else {
        present_rect(left, top, width, height);
        if (screen_w >= 800) present_rect((int)screen_w - 88, 8, 88, FONT_H);
        presented_kib += (u32)(width * height * bytes_per_pixel) / 1024;
    }
}

static void doom_launch(void)
{
    if (!doom_memory_ready) {
        term_println("DOOM needs 128 MiB VM memory (contiguous RAM through 96 MiB).");
        return;
    }
    doom_suspended = 0;
    keyboard_shift = keyboard_ctrl = keyboard_extended = keyboard_alt = 0;
    mouse_packet_index = 0;
    drag_window = -1;
    if (!doom_start()) {
        term_println(doom_status());
        term_println("On host: make doom-image (Freedoom), or make doom-image WAD=/path/doom.wad");
        return;
    }
    app_menu_open = 0;
    frame_invalid = 1;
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
    term_println("Software compositor, 32x32 damage tiles, 60 Hz desktop frame limit.");
    term_println("Host: make VIDEO_WIDTH=1920 VIDEO_HEIGHT=1080 (reboot to apply).");
}

static void cmd_perf(void)
{
    char line[128] = "Desktop frames: ";
    append_u32(line, sizeof(line), frame_count); append_str(line, sizeof(line), "; last composition ms: ");
    append_u32(line, sizeof(line), frame_time_ms); term_println(line);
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
    int node = path && *path ? fs_resolve(path) : cwd_node;
    if (node < 0) {
        term_println("NOT FOUND");
        return;
    }
    if (fs_is_file(node)) {
        print_node_listing_line(node);
        return;
    }
    int any = 0;
    if (node != FS_ROOT) {
        term_println("DIR  ../");
    }
    for (int i = 0; i < FS_MAX_NODES; i++) {
        if (fs_dir[i].used && i != node && fs_dir[i].parent == (u16)node) {
            print_node_listing_line(i);
            any = 1;
        }
    }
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

static int shell_read(const char *path, u32 *size)
{
    if (!fs_read_file(path, file_buf, FS_FILE_MAX, size)) {
        term_println("ERROR: FILE NOT FOUND OR UNREADABLE");
        return 0;
    }
    file_buf[*size] = 0;
    return 1;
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

static void shell_dispatch(int argc, char **argv)
{
    char text[INPUT_MAX];
    if (str_eq_ci(argv[0], "help")) {
        term_println("FILES: PWD CD LS TREE STAT NODES DF DU FIND");
        term_println("TEXT: CAT WRITE APPEND ECHO GREP WC HEAD TAIL HEXDUMP");
        term_println("EDIT: TOUCH CP MV RM MKDIR RMDIR EDIT OPEN");
        term_println("SYSTEM: UNAME UPTIME FREE VIDEO PERF SYNC REBOOT");
        term_println("DESKTOP: APPS FILES SETTINGS SYSTEM ABOUT DOOM");
        term_println("WINDOWS: SNAP LEFT|RIGHT|RESTORE, TILE, CASCADE");
        term_println("SHELL: CLEAR HISTORY SOURCE FILE, FORMAT CONFIRM");
        term_println("QUOTES: 'LITERAL' OR \"TEXT WITH \\n ESCAPES\"");
        term_println("CHAIN: CMD; CMD  REDIRECT: CMD > FILE / >> FILE");
        term_println("UP/DOWN HISTORY, LEFT/RIGHT EDIT, TAB COMPLETES");
        term_println("CTRL+A/E HOME/END, CTRL+U CLEAR, CTRL+L SCREEN");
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
        term_println("VibeOS 0.2 i386 - FREESTANDING 32-BIT KERNEL");
    } else if (str_eq_ci(argv[0], "uptime")) {
        u32 seconds = platform_ticks_ms() / 1000u;
        shell_number("UPTIME SECONDS: ", seconds, "");
    } else if (str_eq_ci(argv[0], "free")) {
        cmd_free();
    } else if (str_eq_ci(argv[0], "video")) {
        cmd_video();
    } else if (str_eq_ci(argv[0], "perf")) {
        cmd_perf();
    } else if (str_eq_ci(argv[0], "sync")) {
        term_println(fs_flush_dir() ? "SYNCED (WRITES ARE IMMEDIATE)" : "DISK ERROR");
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
        doom_launch();
    } else if (str_eq_ci(argv[0], "gui") || str_eq_ci(argv[0], "apps")) {
        app_menu_open = 1;
    } else if (str_eq_ci(argv[0], "files")) {
        open_app(APP_FILES);
    } else if (str_eq_ci(argv[0], "settings")) {
        open_app(APP_SETTINGS);
    } else if (str_eq_ci(argv[0], "system")) {
        open_app(APP_SYSTEM);
    } else if (str_eq_ci(argv[0], "about")) {
        open_app(APP_ABOUT);
    } else if (str_eq_ci(argv[0], "edit")) {
        if (argc != 2) term_println("USAGE: EDIT FILE");
        else if (editor_open_path(argv[1])) open_app(APP_EDITOR);
        else term_println("FAILED");
    } else if (str_eq_ci(argv[0], "open")) {
        if (argc != 2) term_println("USAGE: OPEN PATH");
        else {
            int node = fs_resolve(argv[1]);
            if (fs_is_dir(node)) { files_dir = node; files_selection = 0; open_app(APP_FILES); }
            else if (fs_is_file(node)) { editor_load_node(node); open_app(APP_EDITOR); }
            else term_println("NOT FOUND");
        }
    } else if (str_eq_ci(argv[0], "format")) {
        if (argc != 2 || !str_eq_ci(argv[1], "confirm")) {
            term_println("ERASES ALL VIBEFS FILES. TYPE FORMAT CONFIRM.");
        } else {
            fs_format(); fs_load_dir(); cwd_node = FS_ROOT; files_dir = FS_ROOT;
            files_selection = 0; editor_load_node(-1); term_println("FORMATTED");
        }
    } else if (str_eq_ci(argv[0], "reboot")) {
        outb(0x64, 0xFE);
    } else {
        term_print("UNKNOWN COMMAND: "); term_println(argv[0]);
    }
}

static void shell_execute_segment(char *line)
{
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
    if (redirect < 0) { shell_dispatch(argc, argv); return; }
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
        "wc", "head", "tail", "hexdump", "uname", "uptime", "free", "video", "perf", "sync",
        "history", "source", "snap", "tile", "cascade", "doom", "apps", "files", "settings",
        "system", "about", "edit", "open", "format", "reboot"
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
    if (key == KEY_ENTER) {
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
    } else if (key == 1) {
        input_cursor = 0;
    } else if (key == 5) {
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
        app_menu_open = 0;
    } else if (key == KEY_UP || key == 'w' || key == 'W') {
        menu_index = (menu_index + MENU_ITEMS - 1) % MENU_ITEMS;
    } else if (key == KEY_DOWN || key == 's' || key == 'S') {
        menu_index = (menu_index + 1) % MENU_ITEMS;
    } else if (key == KEY_ENTER) {
        open_menu_item(menu_index);
    }
}

static void files_open_selected(void)
{
    int node = fs_nth_child(files_dir, files_selection);
    if (node < 0) {
        return;
    }
    if (fs_is_dir(node)) {
        files_dir = node;
        files_selection = 0;
    } else if (fs_is_file(node)) {
        editor_load_node(node);
        open_app(APP_EDITOR);
    }
}

static int files_click(struct Window *w, int x, int y)
{
    int fx = w->x + 14;
    int fy = w->y + TITLEBAR_H + 12;
    int row_y = fy + 52;
    if (!point_in_rect(x, y, fx, fy, w->w - 28, w->h - TITLEBAR_H - 24)) {
        return 0;
    }
    if (files_dir != FS_ROOT) {
        if (point_in_rect(x, y, fx, row_y - 2, w->w - 34, WM_FILE_ROW - 2)) {
            files_dir = fs_parent_dir(files_dir);
            files_selection = 0;
            return 1;
        }
        row_y += WM_FILE_ROW;
    }
    if (y < row_y - 2 || y >= w->y + w->h - 18) return 1;
    int index = files_scroll + (y - row_y + 2) / WM_FILE_ROW;
    if (index >= 0 && index < fs_child_count(files_dir)) {
        files_selection = index;
        files_open_selected();
        return 1;
    }
    return 1;
}

static int handle_files_key(int key)
{
    int count = fs_child_count(files_dir);
    if (key == KEY_UP) {
        if (files_selection > 0) {
            files_selection--;
        }
        return 1;
    }
    if (key == KEY_DOWN) {
        if (files_selection < count - 1) {
            files_selection++;
        }
        return 1;
    }
    if (key == KEY_BACKSPACE || key == KEY_LEFT) {
        files_dir = fs_parent_dir(files_dir);
        files_selection = 0;
        return 1;
    }
    if (key == KEY_ENTER || key == KEY_RIGHT) {
        files_open_selected();
        return 1;
    }
    return 0;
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
    if (key == KEY_F4) {
        if (editor_save()) {
            term_println("EDITOR SAVED");
        } else {
            term_println("EDITOR SAVE FAILED");
        }
        return 1;
    }
    if (key == KEY_LEFT) {
        editor_preferred_col = -1;
        if (editor_cursor > 0) {
            editor_cursor--;
        }
        return 1;
    }
    if (key == KEY_RIGHT) {
        editor_preferred_col = -1;
        if (editor_cursor < editor_len) {
            editor_cursor++;
        }
        return 1;
    }
    if (key == KEY_UP || key == KEY_DOWN) {
        editor_move_vertical(key == KEY_UP ? -1 : 1);
        return 1;
    }
    if (key == KEY_TAB) {
        if (editor_len <= (int)FS_FILE_MAX - 4)
            for (int i = 0; i < 4; i++) editor_insert_char(' ');
        return 1;
    }
    if (key == KEY_BACKSPACE) {
        editor_backspace();
        return 1;
    }
    if (key == KEY_ENTER) {
        editor_insert_char('\n');
        return 1;
    }
    if (key >= 32 && key <= 126) {
        editor_insert_char((char)key);
        return 1;
    }
    return 0;
}

static void settings_activate(void)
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
    }
}

static int settings_click(struct Window *w, int x, int y)
{
    int sx = w->x + 18;
    int sy = w->y + TITLEBAR_H + 18;
    int first = wm_settings_first(w);
    for (int i = first; i < WM_SETTINGS_COUNT; i++) {
        int row_y = sy + 44 + (i - first) * 28;
        if (row_y + 22 > w->y + w->h - 8) break;
        if (point_in_rect(x, y, sx, row_y, w->w - 36, 22)) {
            settings_selection = i;
            settings_activate();
            return 1;
        }
    }
    return 0;
}

static int handle_settings_key(int key)
{
    if (key == KEY_UP) {
        settings_selection = (settings_selection + WM_SETTINGS_COUNT - 1) % WM_SETTINGS_COUNT;
        return 1;
    }
    if (key == KEY_DOWN) {
        settings_selection = (settings_selection + 1) % WM_SETTINGS_COUNT;
        return 1;
    }
    if (key == KEY_ENTER || key == ' ' || key == KEY_LEFT || key == KEY_RIGHT) {
        settings_activate();
        return 1;
    }
    return 0;
}

static void handle_key(int key)
{
    if (key == KEY_NONE) {
        return;
    }
    if (key == KEY_F7) { wm_snap_active(-1); return; }
    if (key == KEY_F8) { wm_snap_active(1); return; }
    if (key == KEY_F9) { wm_tile(); return; }
    if (key == KEY_F10) { wm_cascade(); return; }
    if (key == KEY_F11) { wm_show_desktop(); return; }
    if (key == KEY_CLOSE) { close_window(active_window); return; }
    if (key == KEY_F1) {
        app_menu_open = !app_menu_open;
        return;
    }
    if (app_menu_open) {
        handle_menu_key(key);
        return;
    }
    if (active_window >= 0 && active_window < MAX_WINDOWS &&
        !windows[active_window].closed && !windows[active_window].minimized) {
        int app = windows[active_window].app;
        if (app == APP_FILES && handle_files_key(key)) {
            return;
        }
        if (app == APP_EDITOR && handle_editor_key(key)) {
            return;
        }
        if (app == APP_SETTINGS && handle_settings_key(key)) {
            return;
        }
    }
    if (active_window >= 0 && active_window < MAX_WINDOWS &&
        windows[active_window].app == APP_TERMINAL && !windows[active_window].minimized &&
        !windows[active_window].closed &&
        shell_handle_input(key)) return;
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

void kmain(void)
{
    serial_init();
    serial_puts("VibeOS kernel online\n");
    memory_init();
    graphics_init();
    term_clear();
    if (fs_mount()) {
        serial_puts("VibeFS mounted\n");
        term_println("VIBEOS 0.2 - READY");
        term_println("TYPE HELP. F1: APPS. DOOM: PLAY. F12: RETURN TO DESKTOP.");
        term_println("UP/DOWN: HISTORY. TAB: COMPLETE. F7/F8: SNAP. F9: TILE.");
    } else {
        serial_puts("VibeFS mount failed\n");
        term_println("DISK ERROR");
    }
    editor_open_path("/home/user/notes.txt");
    wm_init();
    mouse_init();
    interrupts_init();
    render();
    int pending = 0;
    int was_doom = 0;
    u32 last_frame = platform_ticks_ms();
    u32 last_doom = 0xffffffffu;
    for (;;) {
        if (doom_is_running()) {
            was_doom = 1;
            doom_platform_pump();
            if (!doom_is_running()) continue;
            doom_tick();
            if (doom_is_running() && doom_frame_number() != last_doom) {
                last_doom = doom_frame_number();
                doom_present();
            }
            continue;
        }
        if (was_doom) {
            was_doom = 0;
            keyboard_shift = keyboard_ctrl = keyboard_extended = keyboard_alt = 0;
            mouse_packet_index = 0;
            mouse_buttons = mouse_prev_buttons = 0;
            frame_invalid = 1;
            pending |= DIRTY_FULL;
        }
        int old_drag = drag_window;
        struct Window before_drag;
        if (old_drag >= 0) before_drag = windows[old_drag];
        int mouse_changed = mouse_poll();
        pending |= mouse_changed;
        if (mouse_changed & DIRTY_FULL) {
            if (old_drag >= 0 && drag_window == old_drag) {
                struct Window *w = &windows[old_drag];
                damage_rect(before_drag.x, before_drag.y, before_drag.w + 6, before_drag.h + 6);
                damage_rect(w->x, w->y, w->w + 6, w->h + 6);
            } else damage_all();
        }
        for (int i = 0; i < 64; i++) {
            u8 status = inb(0x64);
            if (!(status & 0x01) || (status & 0x20)) break;
            int key = keyboard_event();
            if (key != KEY_NONE) {
                /* Ordinary typing only invalidates its window; commands and
                   window/menu changes can affect any part of the desktop. */
                if (!app_menu_open && active_window >= 0 && active_window < MAX_WINDOWS && key != KEY_ENTER &&
                    ((key >= 32 && key <= 126) || key == KEY_BACKSPACE ||
                     key == KEY_LEFT || key == KEY_RIGHT || key == KEY_UP ||
                     key == KEY_DOWN || key == KEY_TAB || key < 32) &&
                    (windows[active_window].app == APP_TERMINAL || windows[active_window].app == APP_EDITOR)) {
                    struct Window *w = &windows[active_window];
                    damage_rect(w->x, w->y, w->w + 6, w->h + 6);
                } else damage_all();
                handle_key(key);
                pending |= DIRTY_FULL;
                if (doom_is_running()) break;
            }
        }
        if (doom_is_running()) continue;
        u32 now = platform_ticks_ms();
        if (pending && now - last_frame >= 16) {
            if (pending & DIRTY_FULL) render();
            else update_cursor_only();
            pending = 0;
            last_frame = now;
        }
        __asm__ volatile ("hlt");
    }
}
