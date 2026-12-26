/* Include after VibeFS, the terminal, and the platform clock in kernel.c. */
#include "../appfs.h"
#if !__STDC_HOSTED__ || defined(AUDIO_HOST_TEST)
#include "../audio.h"
#endif
#include "syscall.h"

/* VibeFS sectors contain data only up to the node size. Copy the requested
 * subrange so a short or unaligned read cannot expose the tail of a sector. */
static int x64_vibefs_pread(int node, u8 *dst, unsigned bytes, unsigned offset)
{
    unsigned copied = 0;
    while (copied < bytes) {
        unsigned skip = offset % 512;
        unsigned chunk = 512 - skip;
        if (chunk > bytes - copied) chunk = bytes - copied;
        if (!ata_read_sector(fs_dir[node].start_lba + offset / 512, sector_buf))
            return -VIBE_EIO;
        k_memcpy(dst + copied, sector_buf + skip, chunk);
        offset += chunk;
        copied += chunk;
    }
    return (int)copied;
}

/* Virtual read-only /proc/ snapshots for Terminal ELF64 programs.
 * The Browser HTML worker uses its own libweb_read callback and never sees
 * these paths. Real VibeFS/AppFS files take priority if present. */
static char x64_proc_buf[8192];

static int x64_proc_generate(const char *path, unsigned *size_out)
{
    char *b = x64_proc_buf;
    int cap = (int)sizeof(x64_proc_buf);
    b[0] = 0;

    if (str_eq_ci(path, "/proc/sysinfo")) {
        u32 used_nodes = 0, used_files = 0, total_bytes = 0;
        for (int i = 1; i < FS_MAX_NODES; ++i) {
            if (!fs_dir[i].used) continue;
            used_nodes++;
            if (fs_is_file(i)) { used_files++; total_bytes += fs_dir[i].size; }
        }
        append_str(b, cap, "os=VibeOS 0.3\n");
        append_str(b, cap, "uptime_ms="); append_u32(b, cap, platform_ticks_ms()); append_str(b, cap, "\n");
        append_str(b, cap, "fs_used_nodes="); append_u32(b, cap, used_nodes); append_str(b, cap, "\n");
        append_str(b, cap, "fs_max_nodes="); append_u32(b, cap, FS_MAX_NODES - 1); append_str(b, cap, "\n");
        append_str(b, cap, "fs_files="); append_u32(b, cap, used_files); append_str(b, cap, "\n");
        append_str(b, cap, "fs_bytes="); append_u32(b, cap, total_bytes); append_str(b, cap, "\n");
        append_str(b, cap, "appfs_count="); append_u32(b, cap, appfs_count()); append_str(b, cap, "\n");
#if !__STDC_HOSTED__
        append_str(b, cap, "memory_mib="); append_u32(b, cap, memory_bytes / 1048576u); append_str(b, cap, "\n");
        append_str(b, cap, "screen="); append_u32(b, cap, screen_w);
        append_str(b, cap, "x"); append_u32(b, cap, screen_h); append_str(b, cap, "\n");
        append_str(b, cap, "refresh_hz="); append_u32(b, cap, pacing_rate()); append_str(b, cap, "\n");
        append_str(b, cap, "frames="); append_u32(b, cap, frame_count); append_str(b, cap, "\n");
        append_str(b, cap, "frame_ms="); append_u32(b, cap, frame_time_ms); append_str(b, cap, "\n");
        append_str(b, cap, "gpu="); append_str(b, cap, desktop_gpu ? "virgl\n" : "vga\n");
        append_str(b, cap, "audio_vol="); append_u32(b, cap, (u32)audio_volume()); append_str(b, cap, "\n");
        append_str(b, cap, "audio_muted="); append_u32(b, cap, (u32)audio_muted()); append_str(b, cap, "\n");
        {
            char d[16], t[16];
            rtc_refresh();
            if (rtc_now.valid) {
                rtc_format_date(d, sizeof(d), rtc_now.year, rtc_now.month, rtc_now.day);
                rtc_format_time(t, sizeof(t), rtc_now.hour, rtc_now.minute, rtc_now.second);
            } else {
                str_copy(d, "2026-12-25", sizeof(d));
                str_copy(t, "00:00:00", sizeof(t));
            }
            append_str(b, cap, "rtc_date="); append_str(b, cap, d); append_str(b, cap, "\n");
            append_str(b, cap, "rtc_time="); append_str(b, cap, t); append_str(b, cap, "\n");
        }
#endif
        *size_out = (unsigned)k_strlen(b);
        return 1;
    }

    if (str_eq_ci(path, "/proc/files")) {
        char full[192];
        for (int i = 1; i < FS_MAX_NODES; ++i) {
            if (!fs_dir[i].used) continue;
            fs_path_for_node(i, full, sizeof(full));
            append_str(b, cap, fs_is_dir(i) ? "D " : "F ");
            append_u32(b, cap, fs_is_file(i) ? fs_dir[i].size : 0u);
            append_str(b, cap, " ");
            append_str(b, cap, full);
            append_str(b, cap, "\n");
        }
        *size_out = (unsigned)k_strlen(b);
        return 1;
    }

    if (str_eq_ci(path, "/proc/apps")) {
        unsigned n = appfs_count();
        for (unsigned i = 0; i < n && i < 256; ++i) {
            AppFile entry;
            if (!appfs_entry(i, &entry)) break;
            append_u32(b, cap, entry.size);
            append_str(b, cap, " ");
            append_str(b, cap, entry.path);
            append_str(b, cap, "\n");
        }
        *size_out = (unsigned)k_strlen(b);
        return 1;
    }

    if (str_eq_ci(path, "/proc/windows")) {
#if !__STDC_HOSTED__
        for (int i = 0; i < MAX_WINDOWS; ++i) {
            if (!windows[i].used || windows[i].closed) continue;
            append_u32(b, cap, (u32)i);
            append_str(b, cap, " desk=");
            append_u32(b, cap, (u32)(windows[i].workspace + 1));
            append_str(b, cap, windows[i].minimized ? " min " : " open ");
            append_str(b, cap, windows[i].title);
            append_str(b, cap, "\n");
        }
#endif
        *size_out = (unsigned)k_strlen(b);
        return 1;
    }

    if (str_eq_ci(path, "/proc/events")) {
#if !__STDC_HOSTED__
        for (int r = 0; r < notify_count && r < NOTIFY_MAX; ++r) {
            struct Notification n;
            if (!notify_get(r, &n)) break;
            append_u32(b, cap, n.time_s);
            append_str(b, cap, "s [");
            append_str(b, cap, n.title);
            append_str(b, cap, "] ");
            append_str(b, cap, n.body);
            append_str(b, cap, "\n");
        }
#endif
        *size_out = (unsigned)k_strlen(b);
        return 1;
    }

#if !__STDC_HOSTED__
    if (str_eq_ci(path, "/proc/klog")) {
        *size_out = (unsigned)klog_format_proc(b, cap, 0, -1);
        return 1;
    }

    if (str_eq_ci(path, "/proc/telemetry")) {
        *size_out = (unsigned)telem_format_proc(b, cap);
        return 1;
    }

    if (str_eq_ci(path, "/proc/mixer")) {
        *size_out = (unsigned)mixer_proc_format(b, cap);
        return 1;
    }

    if (str_eq_ci(path, "/proc/vpkg")) {
        *size_out = (unsigned)vpkg_proc_format(b, cap);
        return 1;
    }

#ifdef SNAP_SLOTS
    if (str_eq_ci(path, "/proc/snapshots")) {
        *size_out = (unsigned)snapshot_proc_format(b, cap);
        return 1;
    }
#endif

#ifdef INSTALLER_MAX_DRIVES
    if (str_eq_ci(path, "/proc/disks")) {
        *size_out = (unsigned)installer_proc_format(b, cap);
        return 1;
    }
#endif
#endif

    return 0;
}

static long long x64_read_file(unsigned op, const char *path, u8 *dst,
                               unsigned capacity, unsigned offset)
{
    int node = fs_resolve(path);
    AppFile app;
    unsigned size;
    int is_proc = 0;
    if (node >= 0) {
        if (!fs_is_file(node)) return -VIBE_EISDIR;
        size = fs_dir[node].size;
    } else if (appfs_open(path, &app)) {
        size = app.size;
    } else if (x64_proc_generate(path, &size)) {
        is_proc = 1;
    } else {
        return -VIBE_ENOENT;
    }
    if (op == VIBE_FILE_SIZE) return size;
    if (op == VIBE_READ_FILE) {
        if (capacity < size) return -VIBE_ENOSPC;
        if (is_proc) {
            if (size) k_memcpy(dst, x64_proc_buf, size);
            return (int)size;
        }
        int ok = node >= 0 ? fs_read_node(node, dst, capacity, 0)
                           : appfs_load(&app, dst, capacity);
        return ok ? (int)size : -VIBE_EIO;
    }
    if (offset >= size || !capacity) return 0;
    unsigned bytes = size - offset;
    if (bytes > capacity) bytes = capacity;
    if (is_proc) {
        k_memcpy(dst, x64_proc_buf + offset, bytes);
        return (int)bytes;
    }
    if (node >= 0) return x64_vibefs_pread(node, dst, bytes, offset);
    return appfs_read(&app, offset, dst, bytes) ? (int)bytes : -VIBE_EIO;
}

static int x64_save_file(const char *path, const u8 *src, unsigned len)
{
    /* Check the actual resolved directory, including any ".." components.
     * Create the node directly so no error path can replace an old file. */
    int home = fs_resolve("/home/user"), parent;
    char name[FS_NAME_MAX + 1];
    if (!fs_is_dir(home)) return -VIBE_EACCES;
    if (!fs_parent_and_name(path, &parent, name, sizeof(name))) return -VIBE_EINVAL;
    if (!fs_is_descendant(parent, home)) return -VIBE_EACCES;
    for (unsigned i = 0; name[i]; ++i)
        if (name[i] < 32 || name[i] > 126) return -VIBE_EINVAL;
    if (fs_find_child(parent, name) >= 0) return -VIBE_EEXIST;
    int slot = fs_create_node(parent, name, FS_TYPE_FILE);
    if (slot < 0) return -VIBE_ENOSPC;
    if (!fs_write_node(slot, src, len)) {
        fs_dir[slot] = (struct FsEntry){0};
        return -VIBE_EIO;
    }
    return (int)len;
}

/* native_poll drains this buffer before resuming the process, so a single
 * maximum-sized WRITE always fits. Console mirroring can be much slower
 * than memory copies. Bound both the bytes and timer ticks per flush. */
#define X64_OUTPUT_CHUNK 128u
static char x64_output[VIBE_IO_MAX];
static unsigned x64_output_pos, x64_output_size;

static void x64_queue_char(char ch)
{
    if (x64_output_size < sizeof(x64_output))
        x64_output[x64_output_size++] = ch;
}

static void x64_discard_output(void)
{
    x64_output_pos = x64_output_size = 0;
}

static int x64_flush_output(void)
{
    if (!x64_output_size) return 0;
    unsigned start = platform_ticks_ms();
    for (unsigned i = 0; i < X64_OUTPUT_CHUNK; ++i) {
        term_putc(x64_output[x64_output_pos++]);
        if (x64_output_pos == x64_output_size) {
            x64_discard_output();
            return 0;
        }
        if (platform_ticks_ms() != start) break;
    }
    return 1;
}

static int x64_audio_call(unsigned op, unsigned a, unsigned b, unsigned c, const void *ptr)
{
#if !__STDC_HOSTED__ || defined(AUDIO_HOST_TEST)
    switch (op) {
    case VIBE_AUDIO_INFO: {
        unsigned avail = audio_available() ? 1u : 0u;
        unsigned muted = audio_muted() ? 1u : 0u;
        int vol_i = audio_volume();
        unsigned vol = vol_i < 0 ? 0u : (vol_i > 100 ? 100u : (unsigned)vol_i);
        int trk = audio_active_tracks();
        unsigned tracks = trk < 0 ? 0u : (trk > 255 ? 255u : (unsigned)trk);
        return (int)(avail | (muted << 1) | (vol << 8) | (tracks << 16));
    }
    case VIBE_AUDIO_MASTER:
        audio_set_master((int)a, (int)b);
        return 0;
    case VIBE_AUDIO_BUS_GET: {
        int vol = 0, muted = 0, solo = 0, pan = 0;
        audio_bus_get((int)a, &vol, &muted, &solo, &pan);
        if (vol < 0) vol = 0;
        if (vol > 100) vol = 100;
        if (pan < -100) pan = -100;
        if (pan > 100) pan = 100;
        return (int)((unsigned)vol | (muted ? (1u << 8) : 0u) |
                     (solo ? (1u << 9) : 0u) | ((unsigned)(pan + 100) << 16));
    }
    case VIBE_AUDIO_BUS_SET: {
        int vol = (int)(b & 0xffu);
        int muted = (int)((b >> 8) & 1u);
        int solo = (int)((b >> 9) & 1u);
        int pan = (int)c - 100;
        audio_bus_set((int)a, vol, muted, solo, pan);
        return 0;
    }
    case VIBE_AUDIO_BUS_PEAK: {
        int left = 0, right = 0;
        if (a == 255u) audio_master_peak(&left, &right);
        else audio_bus_peak((int)a, &left, &right);
        if (left < 0) left = 0;
        if (left > 255) left = 255;
        if (right < 0) right = 0;
        if (right > 255) right = 255;
        return (int)((unsigned)left | ((unsigned)right << 8));
    }
    case VIBE_AUDIO_SYNTH: {
        unsigned voice = a & 0xffu;
        unsigned bus = (a >> 8) & 0xffu;
        unsigned wave = (a >> 16) & 0xffu;
        unsigned freq = b & 0xffffu;
        unsigned vol = (b >> 16) & 0xffffu;
        if (!freq || !c) {
            audio_synth_stop((int)voice);
            return 0;
        }
        if (freq < 20u) return -VIBE_EINVAL;
        int rc = audio_synth_play((int)voice, (int)bus, freq, (int)wave, (int)vol, c);
        return rc < 0 ? -VIBE_EIO : rc;
    }
    case VIBE_AUDIO_PCM_PUSH: {
        if (!ptr) return -VIBE_EFAULT;
        unsigned rate = c & 0xffffffu;
        int stereo = (int)((c >> 24) & 1u);
        return audio_native_push((const short *)ptr, b, rate, stereo);
    }
    case VIBE_AUDIO_STOP:
        if (a == 0u) {
            audio_track_stop_all();
            audio_synth_stop_all();
            audio_native_clear();
            audio_stop_effects();
        } else if (a == 1u) {
            audio_track_stop_all();
        } else if (a == 2u) {
            audio_synth_stop_all();
        } else if (a == 3u) {
            audio_native_clear();
        } else {
            return -VIBE_EINVAL;
        }
        return 0;
    default:
        return -VIBE_EINVAL;
    }
#else
    (void)op; (void)a; (void)b; (void)c; (void)ptr;
    return -VIBE_ENOSYS;
#endif
}

static const struct X64Services x64_services = {
    x64_queue_char, platform_ticks_ms, x64_read_file, x64_save_file, canvas_call, x64_audio_call
};
