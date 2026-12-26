/* The PIT is the guest clock. One frame costs 1000 units, each millisecond
 * earns Hz units. Keep the fractional remainder across draws. A late wakeup
 * can present one frame, never a burst of queued frames. */
#define BENCH_MS 5000u
static u32 desktop_hz = 60, pace_stamp, pace_credit;
static int refresh_save_error;
static u32 frame_history[128], cursor_updates, slow_frames;
static struct BenchSample {
    u32 hz, start, frames, work, peak, elapsed, kib;
    int full;
} bench, last_bench;

static int pacing_bench_active(void) { return bench.hz != 0; }
static u32 pacing_rate(void) { return bench.hz ? bench.hz : desktop_hz; }

/* The normal animation can translate cached textures on the GPU. Full mode
 * deliberately exercises window rasterization and uploads on every frame.
 * Always repaint once at the end to restore the original geometry. */
static int bench_damage(int cached)
{
    return cached && bench.hz && !bench.full ? DIRTY_MOTION : DIRTY_FULL;
}

/* A separate record keeps existing display preferences readable in both
 * directions. A missing or unsupported value leaves the boot default intact. */
static void pacing_load(void)
{
    u8 data[5];
    u32 size;
    if (fs_read_file("/etc/refresh.cfg", data, sizeof(data), &size) &&
        size == sizeof(data) && data[0] == 'V' && data[1] == 'H' &&
        data[2] == 'Z' && data[3] == 1 && (data[4] == 60 || data[4] == 120))
        desktop_hz = data[4];
}

static void pacing_set_rate(u32 hz)
{
    u8 data[] = {'V', 'H', 'Z', 1, hz};
    desktop_hz = hz;
    refresh_save_error = !fs_write_file("/etc/refresh.cfg", data, sizeof(data));
    pace_stamp = platform_ticks_ms();
    pace_credit = 1000;
}

static int pacing_due(u32 now)
{
    u32 elapsed = now - pace_stamp;
    pace_stamp = now;
    pace_credit += (elapsed > 1000 ? 1000 : elapsed) * pacing_rate();
    if (pace_credit < 1000) return 0;
    /* Re-anchor when waking from idle. Continuous animation keeps phase. */
    if (!bench.hz && pace_credit >= 2000) pace_credit = 0;
    else pace_credit %= 1000;
    return 1;
}

static void pacing_rendered(u32 now, u32 work)
{
    frame_history[frame_count & 127] = now;
    frame_count++;
    frame_time_ms = work;
    if (work > 1000 / pacing_rate()) slow_frames++;
    if (!bench.hz) return;
    bench.frames++;
    bench.work += work;
    if (work > bench.peak) bench.peak = work;
}

static u32 pacing_fps(u32 now)
{
    u32 count = 0;
    while (count < frame_count && count < 128 &&
           now - frame_history[(frame_count - count - 1) & 127] < 1000) count++;
    return count;
}

static void pacing_status(void)
{
    char line[96] = "Desktop target ";
    append_u32(line, sizeof(line), pacing_rate());
    append_str(line, sizeof(line), bench.hz ? " Hz during benchmark. Saved target " :
               " Hz. Change with refresh 60 or refresh 120.");
    if (bench.hz) {
        append_u32(line, sizeof(line), desktop_hz);
        append_str(line, sizeof(line), " Hz.");
    }
    term_println(line);
    if (refresh_save_error) term_println("Save failed. Refresh target lasts this session.");
}

/* Count skipped presentation slots, excluding idle time outside the run.
 * The final frame can complete after the five-second boundary. */
static u32 bench_missed(void)
{
    u32 ms = last_bench.elapsed;
    u32 slots = (ms / 1000) * last_bench.hz + (ms % 1000) * last_bench.hz / 1000;
    return slots > last_bench.frames ? slots - last_bench.frames : 0;
}

static u32 bench_fps_x10(void)
{
    return (last_bench.frames * 10000 + last_bench.elapsed / 2) / last_bench.elapsed;
}

static void bench_summary(void)
{
    if (!last_bench.elapsed) return;
    char line[96] = "Last bench at ";
    u32 fps = bench_fps_x10();
    if (last_bench.full) str_copy(line, "Last full redraw at ", sizeof(line));
    append_u32(line, sizeof(line), last_bench.hz);
    append_str(line, sizeof(line), " Hz   ");
    append_u32(line, sizeof(line), fps / 10);
    append_str(line, sizeof(line), ".");
    append_u32(line, sizeof(line), fps % 10);
    append_str(line, sizeof(line), " FPS   Missed ");
    append_u32(line, sizeof(line), bench_missed());
    append_str(line, sizeof(line), "   Peak ");
    append_u32(line, sizeof(line), last_bench.peak);
    append_str(line, sizeof(line), " ms");
    term_println(line);
}

static void pacing_stats(void)
{
    char line[96] = "Redraws in last second ";
    append_u32(line, sizeof(line), pacing_fps(platform_ticks_ms()));
    append_str(line, sizeof(line), "   Over budget ");
    append_u32(line, sizeof(line), slow_frames);
    append_str(line, sizeof(line), "   Cursor updates ");
    append_u32(line, sizeof(line), cursor_updates);
    term_println(line);
    pacing_status();
    bench_summary();
}

static void bench_stop(void)
{
    bench.hz = 0;
    term_println("BENCH STOPPED");
}

static void cmd_pacing(int argc, char **argv)
{
    int measure = str_eq_ci(argv[0], "bench");
    u32 hz = desktop_hz;
    if (measure && argc == 2 && str_eq_ci(argv[1], "stop")) {
        if (bench.hz) bench_stop();
        else term_println("No benchmark running.");
        return;
    }
    if (argc == 1 && !measure) { pacing_status(); return; }
    int full = measure && argc > 1 && str_eq_ci(argv[1], "full");
    int rate_arg = full ? 2 : 1;
    if (argc == rate_arg + 1 && str_eq_ci(argv[rate_arg], "60")) hz = 60;
    else if (argc == rate_arg + 1 && str_eq_ci(argv[rate_arg], "120")) hz = 120;
    else if (argc != rate_arg) {
        term_println(measure ? "Usage: bench [full] [60|120] or bench stop" : "Usage: refresh [60|120]");
        return;
    }
    if (bench.hz) { term_println("Benchmark running. Use bench stop first."); return; }
    if (measure) {
        term_print(hz == 120 ? "120 Hz" : "60 Hz");
        if (full) term_print(" full");
        term_println(" redraw test for five seconds. Press Esc or click to stop.");
        serial_puts(hz == 120 ? "BENCH START hz=120" : "BENCH START hz=60");
        serial_puts(full ? " full=1\n" : "\n");
        bench = (struct BenchSample){.hz = hz, .start = platform_ticks_ms(),
                                     .full = full, .kib = presented_kib};
        pace_stamp = bench.start;
        pace_credit = 1000;
    } else {
        pacing_set_rate(hz);
        pacing_status();
    }
}

static void bench_poll(u32 now)
{
    if (!bench.hz || now - bench.start < BENCH_MS) return;
    last_bench = bench;
    last_bench.elapsed = now - bench.start;
    last_bench.kib = presented_kib - bench.kib;
    bench.hz = 0;
    /* A single stable line on serial for scripts/test-graphics.py. */
    char line[192] = "BENCH DONE hz=";
    append_u32(line, sizeof(line), last_bench.hz);
    append_str(line, sizeof(line), " frames=");
    append_u32(line, sizeof(line), last_bench.frames);
    append_str(line, sizeof(line), " elapsed_ms=");
    append_u32(line, sizeof(line), last_bench.elapsed);
    append_str(line, sizeof(line), " work_ms=");
    append_u32(line, sizeof(line), last_bench.work);
    append_str(line, sizeof(line), " max_ms=");
    append_u32(line, sizeof(line), last_bench.peak);
    append_str(line, sizeof(line), " missed=");
    append_u32(line, sizeof(line), bench_missed());
    append_str(line, sizeof(line), " fps_x10=");
    append_u32(line, sizeof(line), bench_fps_x10());
    if (last_bench.full) {
        append_str(line, sizeof(line), " full=1 presented_kib=");
        append_u32(line, sizeof(line), last_bench.kib);
    }
    serial_puts(line);
    serial_puts("\n");
    bench_summary();
}

/* Two sweeps across the work area, easing in and out using smoothstep.
 * This only changes the position used during painting. */
static int bench_position(struct Window *w, u32 now)
{
    u32 t = (now - bench.start) % 2500;
    if (t > 1250) t = 2500 - t;
    t = t * 1024 / 1250;
    int progress = (int)((t * t * (3072 - 2 * t)) >> 20);
    int right = (int)screen_w - w->w - w->x;
    int distance = right > w->x ? right : -w->x;
    return w->x + distance * progress / 1024;
}
