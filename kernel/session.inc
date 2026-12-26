/* Desktop lifecycle, display preview and preferences. BIOS VBE still boots
 * machines without a supported live mode-setting device. */
#include "pci.h"

enum SessionDialog { SESSION_NONE, SESSION_POWER, SESSION_SAVE_POWER, SESSION_DISPLAY, SESSION_PREVIEW, SESSION_MESSAGE };
static enum SessionDialog session_dialog;
static const char *session_message;
static int session_choice, requested_restart;
static const struct DisplayMode { u16 width, height; } display_modes[] = {
    {640, 480}, {800, 600}, {1024, 768}, {1280, 720}, {1280, 800}, {1600, 900}, {1920, 1080}
};
#define DISPLAY_CHOICES ((int)(sizeof(display_modes) / sizeof(display_modes[0])))
static int display_index, confirmed_mode = -1;
static unsigned previous_w, previous_h, preview_started;
static struct Window previous_windows[MAX_WINDOWS];
static enum { DISPLAY_BIOS, DISPLAY_BOCHS, DISPLAY_VMWARE } display_device;
static u16 svga_port;
static u32 display_base;
static u16 acpi_control_a, acpi_control_b, acpi_type_a, acpi_type_b;
static u16 acpi_smi;
static u8 acpi_enable_value;

static void session_notice(const char *message)
{
    activity_note(message);
    session_message = message;
    session_dialog = SESSION_MESSAGE;
    session_choice = 0;
    serial_puts(message);
    serial_puts("\n");
    damage_all();
}

static int display_match(unsigned id, unsigned class_code)
{
    return class_code == 0x0300 && (id == 0x11111234 || id == 0x040515ad || id == 0x10501af4);
}

static u32 svga_read(u32 reg)
{
    outl(svga_port, reg);
    return inl(svga_port + 1);
}

static void svga_write(u32 reg, u32 value)
{
    outl(svga_port, reg);
    outl(svga_port + 1, value);
}

#include "svga.inc"

static void display_detect(void)
{
    int bdf = pci_find_device(display_match);
    if (bdf < 0 || screen_bpp != 32) return;
    if (pci_read32(bdf, 0) != 0x040515ad) {
        display_base = pci_read32(bdf, 0x10) & ~15u;
        outw(0x1ce, 0);
        u16 id = inw(0x1cf);
        if (display_base && id >= 0xb0c0 && id <= 0xb0c5) display_device = DISPLAY_BOCHS;
    } else {
        svga_detect(bdf);
    }
}

static void bochs_write(u16 reg, u16 value)
{
    outw(0x1ce, reg);
    outw(0x1cf, value);
}

static int display_apply(unsigned width, unsigned height)
{
    u32 pitch = width * 4, offset = 0;
    if (width > MAX_SCREEN_W || height > MAX_SCREEN_H || width < 320 || height < 200) return 0;
    if (display_device == DISPLAY_VMWARE) {
        if (!svga_mode(width, height, &pitch, &offset)) return 0;
    } else if (display_device == DISPLAY_BOCHS) {
        bochs_write(4, 0);
        bochs_write(1, width);
        bochs_write(2, height);
        bochs_write(3, 32);
        bochs_write(6, width);
        bochs_write(8, 0);
        bochs_write(9, 0);
        bochs_write(4, 0x41);
    } else return 0;
    unsigned old_w = screen_w, old_h = screen_h;
    screen_w = width; screen_h = height; screen_pitch = pitch;
    framebuffer = (volatile u8 *)(display_base + offset);
    if (desktop_gpu) gpu_start();
    mouse_x = (u32)mouse_x * width / old_w;
    mouse_y = (u32)mouse_y * height / old_h;
    drag_window = -1; drag_mode = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
        struct Window *w = &windows[i];
        if (!w->used) continue;
        if (w->maximized || w->snapped) {
            w->y = WM_TOP;
            w->h = height - WM_TOP - TASKBAR_H - WM_GAP;
            w->w = w->snapped ? (int)(width - 3 * WM_GAP) / 2 : (int)width - WM_GAP * 2;
            w->x = w->snapped == 2 ? (int)width - WM_GAP - w->w : WM_GAP;
        }
        constrain_window(w);
    }
    frame_invalid = 1;
    damage_all();
    serial_puts("Display mode "); serial_put_u32(width); serial_putc('x'); serial_put_u32(height); serial_puts("\n");
    return 1;
}

static void mode_label(char *out, int n, u32 w, u32 h)
{
    out[0] = 0; append_u32(out, n, w); append_str(out, n, "x"); append_u32(out, n, h);
}

static void display_label(char *out, int n) { mode_label(out, n, screen_w, screen_h); }

/* Versioned record independent of sound, browser and network preferences. */
static int desktop_prefs_save(void)
{
    u8 record[] = {'V','D','P',1, setting_accent, setting_wallpaper, setting_shadows, setting_edge_snap, confirmed_mode + 1};
    if (fs_write_file("/etc/desktop.prefs", record, sizeof(record))) return 1;
    session_notice("Storage error. Preference lasts this session.");
    return 0;
}

static void desktop_prefs_load(void)
{
    u8 r[9]; u32 size;
    if (!fs_read_file("/etc/desktop.prefs", r, sizeof(r), &size) || size != sizeof(r) ||
        r[0] != 'V' || r[1] != 'D' || r[2] != 'P' || r[3] != 1) return;
    if (r[4] < 4) setting_accent = r[4];
    if (r[5] < 3) setting_wallpaper = r[5];
    if (r[6] < 2) setting_shadows = r[6];
    if (r[7] < 2) setting_edge_snap = r[7];
    if (r[8] && r[8] <= DISPLAY_CHOICES) {
        int i = r[8] - 1;
        if (display_apply(display_modes[i].width, display_modes[i].height)) confirmed_mode = i;
    }
}

static void display_choose(void)
{
    if (!display_device) { session_notice("This adapter uses the BIOS boot resolution."); return; }
    display_index = 0;
    for (int i = 0; i < DISPLAY_CHOICES; i++)
        if (display_modes[i].width == screen_w && display_modes[i].height == screen_h) display_index = i;
    session_dialog = SESSION_DISPLAY; session_choice = 1;
    drag_window = -1; drag_mode = 0;
}

static void display_revert(void)
{
    if (display_apply(previous_w, previous_h))
        k_memcpy(windows, previous_windows, sizeof(windows));
    session_dialog = SESSION_NONE;
    damage_all();
}

static void display_preview(void)
{
    previous_w = screen_w; previous_h = screen_h;
    k_memcpy(previous_windows, windows, sizeof(windows));
    if (!display_apply(display_modes[display_index].width, display_modes[display_index].height)) {
        display_revert();
        session_notice("Display adapter rejected this size.");
        return;
    }
    session_dialog = SESSION_PREVIEW; session_choice = 0; preview_started = platform_ticks_ms();
}

/* These BIOS VMs expose the ACPI 1.0 RSDT and a static _S5_ package. */
static int fw_equal(const u8 *p, const char *sig, int len)
{
    for (int i = 0; i < len; i++) if (p[i] != (u8)sig[i]) return 0;
    return 1;
}

static int fw_checksum(const u8 *p, u32 len)
{
    u8 sum = 0;
    for (u32 i = 0; i < len; i++) sum += p[i];
    return sum == 0;
}

static const u8 *find_rsdp(u32 lo, u32 hi)
{
    for (u32 a = lo; a + 20 <= hi; a += 16) {
        const u8 *p = (const u8 *)a;
        if (fw_equal(p, "RSD PTR ", 8) && fw_checksum(p, 20)) return p;
    }
    return NULL;
}

static u32 fw_u32(const u8 *p) { u32 v; k_memcpy(&v, p, 4); return v; }

static int valid_table(const u8 *p, const char *signature, u32 min)
{
    if (!p || !fw_equal(p, signature, 4)) return 0;
    u32 length = fw_u32(p + 4);
    return length >= min && length <= 1024 * 1024 && fw_checksum(p, length);
}

static int aml_sleep_value(const u8 **cursor, const u8 *end)
{
    const u8 *p = *cursor;
    if (p >= end) return -1;
    int value = *p++;
    if (value == 0x0a && p < end) value = *p++;
    else if (value != 0 && value != 1) return -1;
    *cursor = p;
    return value <= 7 ? value : -1;
}

static void power_detect(void)
{
    u16 segment;
    __asm__ volatile ("movw 0x40e, %0" : "=r"(segment));
    u32 ebda = (u32)segment << 4;
    const u8 *rsdp = ebda >= 0x80000 && ebda <= 0x9fc00 ? find_rsdp(ebda, ebda + 1024) : NULL;
    if (!rsdp) rsdp = find_rsdp(0xe0000, 0x100000);
    if (!rsdp) return;
    const u8 *rsdt = (const u8 *)fw_u32(rsdp + 16);
    if (!valid_table(rsdt, "RSDT", 36)) return;
    for (u32 off = 36; off + 4 <= fw_u32(rsdt + 4); off += 4) {
        const u8 *fadt = (const u8 *)fw_u32(rsdt + off);
        if (!valid_table(fadt, "FACP", 90)) continue;
        u32 a = fw_u32(fadt + 64), b = fw_u32(fadt + 68);
        if (!a || a > 0xffff || b > 0xffff || fadt[89] < 2) return;
        const u8 *dsdt = (const u8 *)fw_u32(fadt + 40);
        if (!valid_table(dsdt, "DSDT", 36)) return;
        const u8 *end = dsdt + fw_u32(dsdt + 4);
        for (const u8 *p = dsdt + 38; p + 9 < end; p++) {
            if (!fw_equal(p, "_S5_", 4) || p[4] != 0x12 ||
                !(p[-1] == 8 || (p[-1] == 0x5c && p[-2] == 8))) continue;
            const u8 *args = p + 6 + (p[5] >> 6);
            if (args >= end || *args++ < 2) continue;
            int va = aml_sleep_value(&args, end), vb = aml_sleep_value(&args, end);
            if (va < 0 || vb < 0) continue;
            acpi_control_a = a; acpi_control_b = b;
            acpi_type_a = va; acpi_type_b = vb;
            acpi_smi = fw_u32(fadt + 48); acpi_enable_value = fadt[52];
            serial_puts("ACPI power off available\n");
            return;
        }
    }
}

static void power_execute(int restart)
{
    if (!ata_flush()) { session_notice("Disk flush failed. Power request cancelled."); return; }
    if (restart) {
        serial_puts("Restarting VibeOS\n");
        outb(0x64, 0xfe);
    } else if (acpi_control_a) {
        if (!(inw(acpi_control_a) & 1) && acpi_smi && acpi_enable_value) {
            outb(acpi_smi, acpi_enable_value);
            for (int tries = 0; tries < 10000 && !(inw(acpi_control_a) & 1); tries++) io_wait();
        }
        serial_puts("Powering off VibeOS\n");
        if (acpi_control_b)
            outw(acpi_control_b, (inw(acpi_control_b) & ~0x3c00) | acpi_type_b << 10 | 0x2000);
        outw(acpi_control_a, (inw(acpi_control_a) & ~0x3c00) | acpi_type_a << 10 | 0x2000);
    }
    session_notice("Power request unavailable. Use the VM controls.");
}

static void power_request(int restart)
{
    if (editor_dirty) {
        requested_restart = restart;
        session_choice = 0;
        session_dialog = SESSION_SAVE_POWER;
        damage_all();
    } else power_execute(restart);
}

static void power_open(void)
{
    session_dialog = SESSION_POWER; session_choice = 0;
    drag_window = -1; drag_mode = 0;
}

static int session_buttons(void)
{
    if (session_dialog == SESSION_DISPLAY) return 4;
    if (session_dialog == SESSION_POWER || session_dialog == SESSION_SAVE_POWER) return 3;
    if (session_dialog == SESSION_PREVIEW) return 2;
    return 1;
}

static int dialog_width(void) { return screen_w < 448 ? screen_w - 12 : 436; }

static void session_draw(void)
{
    if (!session_dialog) return;
    int w = dialog_width(), x = ((int)screen_w - w) / 2, y = ((int)screen_h - 106) / 2;
    const char *title = "VibeOS", *body = session_message, *labels[4] = {"Close"};
    char mode[32];
    if (session_dialog == SESSION_POWER) {
        title = "Power"; body = "Restart or end this session.";
        labels[0] = "Cancel"; labels[1] = "Restart"; labels[2] = "Shut down";
    } else if (session_dialog == SESSION_SAVE_POWER) {
        title = requested_restart ? "Save before restart?" : "Save before shutdown?";
        body = editor_path[0] ? editor_path : "Editor has unsaved changes.";
        labels[0] = "Cancel"; labels[1] = "Save"; labels[2] = "Discard";
    } else if (session_dialog == SESSION_DISPLAY) {
        title = "Display size";
        mode_label(mode, sizeof(mode), display_modes[display_index].width, display_modes[display_index].height);
        body = mode;
        labels[0] = "Smaller"; labels[1] = "Larger"; labels[2] = "Try"; labels[3] = "Cancel";
    } else if (session_dialog == SESSION_PREVIEW) {
        title = "Keep this display size?"; body = "Reverts after 12 seconds.";
        labels[0] = "Keep"; labels[1] = "Revert";
    }
    glass_dialog(x, y, w, 106);
    wm_text_fit(x + 12, y + 12, w - 24, title, 0xffffff, GLASS_TEXT);
    glass_span(x + 12, y + 30, w - 24, 0xc0dcff, 60);
    wm_text_fit(x + 12, y + 41, w - 24, body, 0xd3e6ff, GLASS_TEXT);
    int n = session_buttons(), bw = (w - 16) / n;
    for (int i = 0; i < n; i++)
        glass_choice(x + 8 + i * bw, y + 69, bw - 4, 26, labels[i], session_choice == i);
}

static void session_activate(void)
{
    int c = session_choice;
    if (session_dialog == SESSION_POWER && c) power_request(c == 1);
    else if (session_dialog == SESSION_SAVE_POWER && c) {
        if (c == 1 && !editor_save()) {
            session_dialog = SESSION_NONE;
            open_app(APP_EDITOR);
            activity_note(editor_status ? editor_status : "Save failed. Power request cancelled.");
        } else power_execute(requested_restart);
    }
    else if (session_dialog == SESSION_DISPLAY && c <= 1)
        display_index = (display_index + (c ? 1 : DISPLAY_CHOICES - 1)) % DISPLAY_CHOICES;
    else if (session_dialog == SESSION_DISPLAY && c == 2) display_preview();
    else if (session_dialog == SESSION_PREVIEW && !c) {
        confirmed_mode = display_index;
        session_dialog = SESSION_NONE;
        desktop_prefs_save();
    } else if (session_dialog == SESSION_PREVIEW) display_revert();
    else session_dialog = SESSION_NONE;
    damage_all();
}

static void session_key(int key)
{
    int n = session_buttons();
    if (key == KEY_ESC) {
        if (session_dialog == SESSION_PREVIEW) display_revert();
        else session_dialog = SESSION_NONE;
    } else if (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_TAB)
        session_choice = (session_choice + (key == KEY_LEFT ? n - 1 : 1)) % n;
    else if (key == KEY_ENTER || key == ' ') session_activate();
    damage_all();
}

static void session_click(int mx, int my)
{
    int w = dialog_width(), x = ((int)screen_w - w) / 2, y = ((int)screen_h - 106) / 2;
    int n = session_buttons(), bw = (w - 16) / n;
    for (int i = 0; i < n; i++)
        if (point_in_rect(mx, my, x + 8 + i * bw, y + 69, bw - 4, 26)) {
            session_choice = i;
            session_activate();
            break;
        }
}
