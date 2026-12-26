/* Terminal and Browser run independently on guests with enough physical RAM.
 * The loader reuses one staging area while both tasks are paused in kernel
 * mode. Only Terminal has an output queue and general file services. */
#include "elf.h"
#include "services.inc"

#define NATIVE_STAGING ((void *)X64_END)
#define NATIVE_MAX_IMAGE (16u * 1024 * 1024)
#define NATIVE_TICKS 2000u
#define LAUNCH_BASE 0x07e00000u
#define LAUNCH_CAPACITY 0x10000u

static struct NativeTask {
    const struct X64Services *services;
    void (*finish)(int ok);
    u32 started, ticks, calls, wake, slept_ms;
    int sleeping;
    char name[APPFS_PATH];
} processes[2];
static int native_ready, native_web_slot, libweb_installed;

/* A Vibe run can publish one executable. This buffer lies beyond the
 * canvas and below both x64 arenas, separate from the shared disk loader.
 * Browser starts can reuse NATIVE_STAGING while the compiler is running. */
static struct {
    struct X64Services services;
    unsigned size;
    char source[VIBE_PATH_MAX];
} native_launch;

static int native_exact(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static int native_publish(const char *path, const u8 *src, unsigned length)
{
    if (x64_offset || processes[0].services != &native_launch.services ||
        !native_exact(path, "/dev/launch")) return -VIBE_EACCES;
    if (!length || length > LAUNCH_CAPACITY) return -VIBE_EINVAL;
    if (native_launch.size) return -VIBE_EEXIST;
    k_memcpy((void *)LAUNCH_BASE, src, length);
    native_launch.size = length;
    return (int)length;
}

static void native_clear_launch(void)
{
    if (native_launch.size) k_memset((void *)LAUNCH_BASE, 0, native_launch.size);
    k_memset(&native_launch, 0, sizeof native_launch);
}

static void native_init(void)
{
    native_ready = memory_usable(X64_ARENA, X64_END + NATIVE_MAX_IMAGE) && x64_available();
    native_web_slot = native_ready &&
        memory_usable(X64_ARENA + X64_SLOT_STRIDE, X64_END + X64_SLOT_STRIDE);
    if (native_web_slot) serial_puts("ELF64: 2 slots\n");
    if (appfs_mount(ata_read_sectors)) {
        AppFile app;
        libweb_installed = native_ready && appfs_open("/bin/lady", &app);
        serial_puts("AppFS mounted, files: "); serial_put_u32(appfs_count()); serial_puts("\n");
    } else serial_puts("AppFS unavailable\n");
    serial_puts(native_ready ? "ELF64: ready\n" : "ELF64: requires x86-64 with NX and 256 MiB RAM\n");
}

static int native_home_path(const char *path)
{
    /* VibeFS names are case insensitive. A bare command still resolves in
     * AppFS, so a local file cannot shadow an installed application. */
    const char *prefix = "/home/user/";
    while (*prefix) {
        if (upper_char(*path++) != upper_char(*prefix++)) return 0;
    }
    return 1;
}

static const char *native_load(struct NativeTask *task, const void *data, unsigned size,
                               unsigned argc, const char *const argv[],
                               const struct X64Services *services, void (*finish)(int))
{
    x64_select((unsigned)(task - processes));
    struct elf64_image image;
    if (!elf64_load(&image, data, size, argc, argv)) return image.error;
    x64_heap_init(image.brk);
    task->sleeping = 0;
    task->slept_ms = 0;
    task->started = platform_ticks_ms();
    task->ticks = task->calls = 0;
    task->finish = finish;
    task->services = services;
    serial_puts("ELF64: started "); serial_puts(task->name); serial_puts("\n");
    return NULL;
}

static const char *native_start(unsigned argc, const char *const argv[],
                                const struct X64Services *services, void (*finish)(int))
{
    unsigned slot = finish ? native_web_slot : 0;
    struct NativeTask *task = &processes[slot];
    if (task->services) return "A program is running. Use stop to end it.";
    if (!native_ready) return "ELF64 requires x86-64 with NX and 256 MiB RAM.";
    if (!argc || !argv[0][0]) return "Usage: run NAME [ARGS]";
    if (k_strlen(argv[0]) >= (int)sizeof(task->name) - 5) return "Program name too long.";
    str_copy(task->name, argv[0][0] == '/' ? "" : "/bin/", sizeof(task->name));
    append_str(task->name, sizeof(task->name), argv[0]);
    u32 size;
    int compile_run = 0;
    if (!finish && native_home_path(argv[0])) {
        /* Resolve before checking ownership so ".." cannot leave home.
         * Browser workers always load from the read-only application volume. */
        int home = fs_resolve("/home/user");
        int node = fs_resolve(argv[0]);
        if (!fs_is_file(node)) return "VibeFS program not found or not a file.";
        if (!fs_is_dir(home) || !fs_is_descendant(fs_dir[node].parent, home))
            return "VibeFS programs must be under /home/user.";
        if (!fs_read_node(node, NATIVE_STAGING, FS_FILE_MAX, &size))
            return "VibeFS executable read failed.";
    } else {
        u32 vpkg_size = 0;
#ifdef VPKG_MAX_PKGS
        if (!finish && vpkg_exists(task->name)) {
            if (!vpkg_read_binary(task->name, NATIVE_STAGING, NATIVE_MAX_IMAGE, &vpkg_size))
                return "Package executable read or CRC failed.";
            size = vpkg_size;
        } else
#endif
        {
        AppFile file;
        if (!appfs_open(task->name, &file)) return "Program not found. Type programs to list.";
        if (file.size > NATIVE_MAX_IMAGE) return "Program exceeds the 16 MiB loader limit.";
        if (!appfs_load(&file, NATIVE_STAGING, NATIVE_MAX_IMAGE)) return "Executable read or CRC failed.";
        size = file.size;
        /* Trust the exact installed AppFS executable only. A writable
         * program with the same basename has ordinary terminal services. */
        compile_run = !finish && services == &x64_services && argc == 3 &&
            native_exact(file.path, "/bin/vibe") && native_exact(argv[1], "run");
        if (compile_run) {
            if (!argv[2][0] || k_strlen(argv[2]) >= (int)sizeof native_launch.source)
                return "Invalid Vibe source path.";
            if (!memory_usable(LAUNCH_BASE, LAUNCH_BASE + LAUNCH_CAPACITY))
                return "Vibe launch buffer unavailable.";
        }
        }
    }
    const char *error = native_load(task, NATIVE_STAGING, size, argc, argv, services, finish);
    if (!error && compile_run) {
        str_copy(native_launch.source, argv[2], sizeof native_launch.source);
        native_launch.services = x64_services;
        native_launch.services.save_file = native_publish;
        task->services = &native_launch.services;
    }
    return error;
}

static void native_end(struct NativeTask *task, const char *reason, long long number, int ok)
{
    if (!task->finish) { x64_discard_output(); canvas_reset(); }
    if (task->services == &native_launch.services) native_clear_launch();
    char line[100] = "ELF64: ";
    append_str(line, sizeof line, reason);
    if (number >= 0) append_u32(line, sizeof line, (unsigned)number);
    task->services = NULL;
    if (task->finish) {
        serial_puts(line); serial_puts("\n");
        task->finish(ok);
    } else {
        if (term_col) term_newline();
        term_println(line);
    }
    if (!ok) activity_note(line);
}

static void native_exit(struct NativeTask *task, u32 status)
{
    if (status || task->services != &native_launch.services) {
        native_end(task, "exit ", status, status == 0);
        return;
    }
    /* Only a normal compiler exit may launch the image. Revoke its service
     * before loading, then use the same ELF checks and new stack as run. */
    task->services = NULL;
    x64_discard_output();
    canvas_reset();
    const char *args[] = { native_launch.source };
    str_copy(task->name, args[0], sizeof task->name);
    const char *error = native_launch.size ?
        native_load(task, (const void *)LAUNCH_BASE, native_launch.size,
                    1, args, &x64_services, NULL) :
        "Vibe compiler did not produce an executable.";
    native_clear_launch();
    if (error) native_end(task, error, -1, 0);
}

/* CPU loops yield on the timer. Kernel services yield at least once per
 * millisecond or after 64 calls. Check cancellation and time limits even
 * when a slow serial console is draining the terminal's output queue. */
static int native_step(unsigned slot)
{
    struct NativeTask *task = &processes[slot];
    if (!task->services) return 0;
    u32 now = platform_ticks_ms();
    if (!task->finish && canvas.stop) {
        native_end(task, "cancelled", -1, 0);
        return 1;
    }
    if (task->sleeping) {
        if ((int)(now - task->wake) < 0) return 0;
        task->sleeping = 0;
    }
    /* Interactive graphics programs can remain open indefinitely if they
     * regularly sleep and stay below the same CPU and syscall budgets.
     * Refill after each actual ten-second interval, never on request. */
    if (!task->finish && canvas.visible && now - task->started >= 10000) {
        task->started = now;
        task->ticks = task->calls = 0;
    }
    x64_select(slot);
    int changed = 0;
    for (unsigned i = 0; i < 64; i++) {
        if (task->ticks >= NATIVE_TICKS || task->calls >= 100000 ||
            now - task->started >= 10000) {
            native_end(task, "timed out", -1, 0);
            return 1;
        }
        if (!task->finish && x64_output_size) {
            changed = 1;
            if (x64_flush_output() || platform_ticks_ms() != now) break;
        }
        unsigned vector = x64_enter();
        if (vector == X64_TIMER) {
            task->ticks++;
            break;
        }
        if (vector != X64_SYSCALL) {
            native_end(task, "fault ", vector, 0);
            return 1;
        }
        task->calls++;
        int sleep = x64_ctx.rax == VIBE_SLEEP;
        if (x64_dispatch(&x64_ctx, task->services)) {
            native_exit(task, (u32)x64_ctx.rax);
            return 1;
        }
        if (sleep && !x64_ctx.rax) {
            u32 delay = (u32)x64_ctx.rdi;
            task->wake = platform_ticks_ms() + delay;
            task->sleeping = 1;
            /* Exclude requested sleep from interactive time budget, capped at 30s
             * for non-canvas/background tasks so a stuck process still times out. */
            if (task->finish || !canvas.visible) {
                u32 credit = delay;
                if (task->slept_ms >= 30000u) credit = 0;
                else if (credit > 30000u - task->slept_ms) credit = 30000u - task->slept_ms;
                task->slept_ms += credit;
                task->started += credit;
            }
            break;
        }
        if (platform_ticks_ms() != now) break;
    }
    if (!task->finish && canvas.dirty) {
        canvas.dirty = 0;
        changed = 1;
    }
    return changed;
}

static int native_poll(void)
{
    int changed = native_step(0);
    if (native_web_slot) changed |= native_step(1);
    return changed;
}

static void cmd_native(int argc, char **argv)
{
    if (str_eq_ci(argv[0], "programs")) {
        unsigned n = appfs_count();
        if (!n) term_println("No application volume.");
        for (unsigned i = 0; i < n && i < 256; i++) {
            AppFile app;
            if (!appfs_entry(i, &app)) { term_println("AppFS read error."); break; }
            char line[32] = "    ";
            append_u32(line, sizeof(line), app.size);
            append_str(line, sizeof(line), " bytes");
            term_print(app.path); term_println(line);
        }
        if (n > 256) term_println("Only the first 256 entries are shown.");
        for (int i = 0; i <= native_web_slot; i++) if (processes[i].services) {
            term_print(processes[i].finish ? "Browser running " : "Running ");
            term_println(processes[i].name);
        }
        if (!native_ready) term_println("ELF64 requires x86-64 with NX and 256 MiB RAM.");
    } else if (str_eq_ci(argv[0], "stop")) {
        if (processes[0].services) native_end(&processes[0], "cancelled", -1, 0);
        else term_println("No program is running.");
    } else {
        const char *err = native_start(argc - 1, (const char *const *)(argv + 1), &x64_services, NULL);
        if (err) term_println(err);
    }
}
