#!/usr/bin/env python3
"""Exercise the real kernel shell and VibeFS code with RAM-backed ATA sectors.

No privileged hardware runs on the host. UI/platform callbacks are inert stubs;
parsing, text commands, filesystem reads/writes, scripts, redirection, history,
and editing are taken directly from kernel.c. ASan/UBSan check memory bounds.
"""
from pathlib import Path
import os
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
source = (ROOT / "kernel/kernel.c").read_text()


def region(start, end):
    return source[source.index(start):source.index(end, source.index(start))]


prefix = region("typedef unsigned char u8;", "static inline void outb(")
prefix = prefix.replace("#define NULL ((void *)0)", "")
code = '#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n' + prefix
code += region("static void k_memset(", "static void serial_init(")
code += r'''
static u8 test_disk[FS_BANK_LBA + FS_VOLUME_COUNT * 2 * FS_BANK_SECTORS][512];
static char test_output[65536];
static unsigned test_output_len;
static int test_checks;
#define CHECK(c) do { test_checks++; if (!(c)) { fprintf(stderr, "FAIL line %d: %s\nOutput: %s\n", __LINE__, #c, test_output); exit(1); } } while (0)
static int ata_read_sector(u32 lba, void *buf) {
    if (lba >= sizeof(test_disk) / 512) return 0;
    memcpy(buf, test_disk[lba], 512); return 1;
}
static int fail_write_lba = -1;
static int ata_write_data_sector(u32 lba, const void *buf) {
    if ((int)lba == fail_write_lba) return 0;
    if (lba >= sizeof(test_disk) / 512) return 0;
    memcpy(test_disk[lba], buf, 512); return 1;
}
static int ata_flush(void) { return 1; }
static int ata_write_sector(u32 lba, const void *buf) { return ata_write_data_sector(lba, buf); }
static unsigned serial_tick_cost;
static void serial_putc(char c) {
    timer_ms += serial_tick_cost;
    if (c != '\r' && test_output_len < sizeof(test_output) - 1) {
        test_output[test_output_len++] = c; test_output[test_output_len] = 0;
    }
}
static void serial_puts(const char *s) { while (*s) serial_putc(*s++); }
static void outb(u16 p, u8 v) { (void)p; (void)v; }
static const char *uart_reply = "";
static u8 inb(u16 p) {
    if (p == 0x2fd) return 0x20 | !!*uart_reply;
    if (p == 0x2fa) return 0xc0;
    if (p == 0x2f8 && *uart_reply) return *uart_reply++;
    return 0;
}
static void open_app(int app) { (void)app; }
static void files_show_folder(int dir, int select_node) { (void)select_node; files_dir = dir; files_selection = 0; }
static void files_open_item(int node) { (void)node; }
static void files_screenshot(int reveal) { (void)reveal; }
static int job_start(int node, const char *diagnostic) { (void)node; (void)diagnostic; return 0; }
static void build_label(char *out, int cap) { snprintf(out, cap, "VibeOS test build"); }
static void browser_go(const char *url) { (void)url; }
static void cmd_network(int argc, char **argv) { (void)argc; (void)argv; }
static void wm_snap_active(int dir) { (void)dir; }
static void wm_tile(void) { }
static void wm_cascade(void) { }
static void doom_launch(void) { }
static int sound_prefs_error, fake_volume = 70, fake_mute;
static int audio_available(void) { return 0; }
static const char *audio_output(void) { return "No HD Audio controller"; }
static int audio_volume(void) { return fake_volume; }
static int audio_muted(void) { return fake_mute; }
static void audio_set_master(int level, int mute) { fake_volume = level; fake_mute = mute; }
static void audio_test(void) { }
static int audio_wav_play(const u8 *data, unsigned length) { return 0; }
static int audio_wav_active(void) { return 0; }
static void audio_wav_stop(void) {}
static int desktop_midi_play(const u8 *data, unsigned length) { return 0; }
static int desktop_midi_active(void) { return 0; }
static void desktop_midi_stop(void) {}
static void host_clipboard(const char *direction) { (void)direction; }
static void display_choose(void) { }
#define ACCOUNT_LIMIT 3
static int fake_users = 2, help_opened;
static int account_current(void) { return (int)fs_account; }
static int account_count(void) { return fake_users; }
static const char *account_name(int i) { return i ? "Reader" : "Admin"; }
static void session_lock(void) { lock_requested = 1; }
static void help_open(void) { ++help_opened; }
static void power_request(int restart) { (void)restart; }
static void cmd_video(void) { }
static void gpu_snapshot(void) { }
static void cmd_native(int argc, char **argv) { (void)argc; (void)argv; }
static void cmd_perf(void) { }
static void cmd_free(void) { }
'''
code += region("static int fs_flush_dir(", "static void editor_load_node(")
# Include editor accessors because OPEN/EDIT/FORMAT invoke them.
code += region("static void editor_load_node(", "static u8 glyph_row(")
code += region("static void term_clear(", "static int point_in_rect(")
code += '#define canvas_call 0\n'
code += '#include "x64/services.inc"\n'
code += '#include "codex.inc"\n'
code += r'''
static const char *native_start(unsigned argc, const char *const argv[],
                                const struct X64Services *services, void (*finish)(int)) {
    CHECK(argc == 3 && !strcmp(argv[0], "cc") && !strcmp(argv[1], "a.c"));
    CHECK(!strcmp(argv[2], "/home/user/a") && services == &x64_services && !finish);
    return "cc launched";
}
static void codex_reply(const char *body) {
    char line[128];
    int n = snprintf(line, sizeof(line), "%s%s\n", cx.header, body);
    CHECK(n > 0 && n < (int)sizeof(line));
    uart_reply = line;
    codex_poll();
    CHECK(!*uart_reply);
    uart_reply = "";
}
'''
code += (ROOT / "kernel/player.inc").read_text()
code += (ROOT / "kernel/pacing.inc").read_text()
code += region("static void print_prompted_command(", "static void handle_menu_key(")
code += region("static void editor_move_vertical(", "static void settings_activate(")
code += r'''
static void run(const char *command) {
    char line[INPUT_MAX];
    CHECK(strlen(command) < sizeof(line));
    str_copy(line, command, sizeof(line));
    test_output_len = 0; test_output[0] = 0;
    shell_execute(line);
}
static void file_is(const char *path, const char *contents) {
    u8 actual[FS_FILE_MAX + 1]; u32 size;
    CHECK(fs_read_file(path, actual, FS_FILE_MAX, &size));
    CHECK(size == strlen(contents));
    CHECK(memcmp(actual, contents, size) == 0);
}
static void output_has(const char *text) { CHECK(strstr(test_output, text) != NULL); }
static void type(const char *text) { while (*text) CHECK(shell_handle_input((u8)*text++)); }
static void check_account_volumes(void) {
    const char *path = "/home/user/notes.txt";
    const char *contents[] = {"one", "two", "three"};
    CHECK(FS_VOLUME_COUNT == ACCOUNT_LIMIT);
    CHECK(FS_DATA_LBA + FS_MAX_NODES * FS_LEGACY_SECTORS <= FS_EXTRA_LBA);
    CHECK(FS_EXTRA_LBA + (FS_VOLUME_COUNT - 1) * (FS_DIR_SECTORS + 1) <= 3584);
    CHECK(FS_BANK_LBA + FS_VOLUME_COUNT * 2 * FS_BANK_SECTORS <= APPFS_LBA);
    for (fs_account = 0; fs_account < FS_VOLUME_COUNT; ++fs_account) {
        CHECK(FS_SUPER_LBA == (fs_account ? 2600 + 9 * (fs_account - 1) : 2048));
        CHECK(FS_DATA_LBA == 2057 && fs_mount());
        int slot = fs_resolve(path);
        CHECK(slot >= 0);
        u32 bank = FS_USER_BANK + slot * FS_SLOT_SECTORS;
        CHECK(fs_dir[slot].start_lba == bank);
        CHECK(fs_write_file(path, (const u8 *)contents[fs_account], strlen(contents[fs_account])));
        CHECK(fs_dir[slot].start_lba == bank + FS_BANK_SECTORS);
        CHECK(fs_mount());
        file_is(path, contents[fs_account]);
        run("whoami"); output_has(fs_account ? "Reader" : "Admin");
        run("adduser");
        if (fs_account) { output_has("administrator"); CHECK(!lock_requested); }
        else { CHECK(lock_requested == 2); lock_requested = 0; }
    }
    CHECK(!fs_mount() && !fs_format() && !fs_is_dir(FS_ROOT));
    for (fs_account = 0; fs_account < FS_VOLUME_COUNT; ++fs_account) {
        CHECK(fs_mount());
        file_is(path, contents[fs_account]);
        int slot = fs_resolve(path);
        struct FsEntry valid = fs_dir[slot];
        /* A forged directory entry must not alias either bank of another
         * account or the original volume's legacy 4 KiB data. */
        for (unsigned other = 0; other < FS_VOLUME_COUNT; ++other) {
            if (other == fs_account) continue;
            for (unsigned side = 0; side < 2; ++side) {
                fs_dir[slot].start_lba = FS_BANK_LBA + (other * 2 + side) * FS_BANK_SECTORS
                    + slot * FS_SLOT_SECTORS;
                CHECK(!fs_directory_valid());
            }
        }
        fs_dir[slot].start_lba = FS_DATA_LBA + slot * FS_LEGACY_SECTORS;
        CHECK(fs_directory_valid() == !fs_account);
        fs_dir[slot] = valid;
        CHECK(fs_directory_valid());
    }
    fs_account = 0;
    CHECK(fs_mount());
    fake_users = ACCOUNT_LIMIT;
    run("adduser"); output_has("slots"); CHECK(!lock_requested);
    fake_users = 2;
    run("lock"); CHECK(lock_requested == 1); lock_requested = 0;
    run("lock foo"); CHECK(!lock_requested);
    run("helpapp"); CHECK(help_opened == 1);
    run("write id-script 'adduser'; source id-script"); output_has("interactive"); CHECK(!lock_requested);
}
int main(void) {
    check_account_volumes();
    fs_format(); term_clear();
    {
        run("CC a.c /home/user/a"); output_has("cc launched");
        run("cc a.c /home/user/a > capture"); output_has("asynchronously");
        run("codex status > capture"); output_has("interactive");
        CHECK(fs_resolve("capture") < 0 && cx.state == CX_IDLE);
        run("write cx-script 'codex ask secret'; source cx-script");
        output_has("interactive"); CHECK(cx.state == CX_IDLE);
        run("rm cx-script; codex status");
        CHECK(cx.state == CX_ACK && !memcmp(cx.tx + 17, "P \n", 3));
        codex_reply("ACK"); codex_reply("OK 706f6e67"); output_has("online");
        run("codex ask 'one two'");
        CHECK(!memcmp(cx.tx + 17, "Q 6f6e652074776f\n", 17));
        codex_reply("ACK"); codex_reply("MORE 48656c");
        CHECK(cx.state == CX_MORE && !memcmp(cx.tx + 17, "NEXT\n", 5));
        codex_reply("OK 6c6f"); CHECK(codex_poll()); output_has("Hello");
        run("codex new /etc/no.c test"); CHECK(cx.state == CX_IDLE);
        run("codex new ../no.c test"); CHECK(cx.state == CX_IDLE);
        run("codex new a.c test"); CHECK(cx.state == CX_ACK && cx.mode == 'C');
        codex_reply("ACK"); codex_reply("OK 782b2b3b0a");
        file_is("/home/user/a.c", "x++;\n");
        run("codex new a.c test"); output_has("file exists");
        run("codex new bad.rs test"); CHECK(cx.state == CX_IDLE);
        run("codex new ../bad.vibe test"); CHECK(cx.state == CX_IDLE);
        fs_account = 1;
        run("codex new app.vibe test"); output_has("administrator"); CHECK(cx.state == CX_IDLE);
        fs_account = 0;
        run("codex new app.vibe test");
        CHECK(cx.state == CX_ACK && !memcmp(cx.tx + 17, "V 74657374\n", 11));
        codex_reply("ACK"); codex_reply("OK 666e206d61696e2829207b7d0a");
        file_is("/home/user/app.vibe", "fn main() {}\n"); output_has("vibe check");
        run("codex new /home/user/APP.VIBE test"); output_has("file exists");
        run("rm /home/user/app.vibe");
        run("codex review /home/user/a.c"); CHECK(cx.state == CX_ACK && cx.mode == 'Q');
        CHECK(strstr(cx.tx, "782b2b3b0a\n") != NULL);
        run("codex cancel"); CHECK(cx.state == CX_CANCEL && cx.text[1] == 0);
        codex_poll(); CHECK(cx.state == CX_IDLE);
        run("codex new b.c test"); codex_reply("ACK"); codex_reply("OK 78zz");
        output_has("invalid bridge"); CHECK(fs_resolve("/home/user/b.c") < 0);
        run("codex new b.c test"); codex_reply("ACK");
        run("write /home/user/b.c keep"); codex_reply("OK 612b2b3b0a");
        file_is("/home/user/b.c", "keep");
        codex_reset(); CHECK(cx.state == CX_IDLE);
        run("rm /home/user/a.c /home/user/b.c");
        timer_ms = 0xfffffff0u;
        run("codex status"); codex_poll(); timer_ms += 6001;
        CHECK(codex_poll() && cx.state == CX_IDLE); output_has("no reply");
        timer_ms = 0;
        term_clear(); test_output_len = 0; test_output[0] = 0;
    }
    /* A maximum-size native write drains in bounded chunks in byte order.
     * Use the shell's capture mode to observe raw bytes before formatting. */
    {
        shell_output_capture = shell_captures[0];
        shell_output_size = shell_output_overflow = 0;
        CHECK(!x64_flush_output());
        for (unsigned i = 0; i < VIBE_IO_MAX; ++i)
            x64_services.putc((char)(i % 251));
        CHECK(!shell_output_size && x64_flush_output());
        CHECK(shell_output_size == X64_OUTPUT_CHUNK);
        for (unsigned i = 0; i < VIBE_IO_MAX && x64_flush_output(); ++i) {}
        CHECK(shell_output_size == VIBE_IO_MAX && !shell_output_overflow);
        for (unsigned i = 0; i < VIBE_IO_MAX; ++i)
            if ((u8)shell_output_capture[i] != i % 251) CHECK(0);
        shell_output_size = 0;
        x64_services.putc('!');
        x64_discard_output();
        x64_services.putc('a'); x64_services.putc('b');
        CHECK(!x64_flush_output());
        CHECK(shell_output_size == 2 && !memcmp(shell_output_capture, "ab", 2));
        shell_output_capture = NULL;
        shell_output_size = 0;
        serial_tick_cost = 1;
        x64_services.putc('c'); x64_services.putc('d');
        CHECK(x64_flush_output() && !strcmp(test_output, "c"));
        CHECK(!x64_flush_output() && !strcmp(test_output, "cd"));
        serial_tick_cost = 0;
        timer_ms = 0;
        term_clear();
    }
    /* The native application callbacks use the same VibeFS as the shell. */
    {
        const char *path = "/home/user/syscall.bin";
        u8 payload[1030], out[1030];
        for (unsigned i = 0; i < sizeof(payload); ++i) payload[i] = (u8)(i % 251);
        CHECK(x64_services.save_file("/home/user/../../etc/escape", payload, 1) == -VIBE_EACCES);
        CHECK(x64_services.save_file("/home/user/NOTES.TXT", payload, 1) == -VIBE_EEXIST);
        CHECK(x64_services.save_file(path, payload, sizeof(payload)) == sizeof(payload));
        CHECK(x64_services.save_file(path, payload, 1) == -VIBE_EEXIST);
        CHECK(x64_services.read_file(VIBE_FILE_SIZE, path, 0, 0, 0) == sizeof(payload));
        CHECK(x64_services.read_file(VIBE_READ_FILE, path, out, 100, 0) == -VIBE_ENOSPC);
        CHECK(x64_services.read_file(VIBE_READ_FILE, path, out, sizeof(out), 0) == sizeof(out));
        CHECK(!memcmp(payload, out, sizeof(out)));
        memset(out, 0xff, sizeof(out));
        CHECK(x64_services.read_file(VIBE_PREAD_FILE, path, out, sizeof(out), 509) == 521);
        CHECK(!memcmp(payload + 509, out, 521) && out[521] == 0xff);
        CHECK(x64_services.read_file(VIBE_PREAD_FILE, path, out, sizeof(out), ~0u) == 0);
        CHECK(fs_delete(path));
        CHECK(x64_services.read_file(VIBE_FILE_SIZE, path, 0, 0, 0) == -VIBE_ENOENT);
        fail_write_lba = FS_BANK_LBA + fs_free_slot() * FS_SLOT_SECTORS;
        CHECK(x64_services.save_file(path, payload, 1) == -VIBE_EIO);
        fail_write_lba = -1;
        CHECK(fs_resolve(path) < 0);
    }
    pacing_load();
    run("refresh"); output_has("Desktop target 60 Hz");
    CHECK(fs_resolve("/etc/refresh.cfg") < 0);
    u8 bad_rate[] = {'V', 'H', 'Z', 1, 0};
    CHECK(fs_write_file("/etc/refresh.cfg", bad_rate, sizeof(bad_rate)));
    pacing_load(); CHECK(desktop_hz == 60);
    run("refresh 144"); output_has("Usage:"); CHECK(desktop_hz == 60);
    run("refresh 120"); output_has("Desktop target 120 Hz");
    desktop_hz = 60; pacing_load(); CHECK(desktop_hz == 120);
    fail_write_lba = FS_DIR_LBA + fs_resolve("/etc/refresh.cfg") / 8;
    run("refresh 60"); output_has("Save failed"); CHECK(desktop_hz == 60);
    fail_write_lba = -1;
    pacing_load(); CHECK(desktop_hz == 120);
    run("refresh 120"); CHECK(!refresh_save_error);
    run("bench 90"); output_has("Usage:"); CHECK(!pacing_bench_active());
    run("bench full 90"); output_has("Usage:"); CHECK(!pacing_bench_active());
    run("refresh full 60"); output_has("Usage:"); CHECK(desktop_hz == 120);
    run("bench full"); output_has("BENCH START hz=120 full=1");
    CHECK(bench_damage(1) == DIRTY_FULL);
    run("bench stop"); CHECK(!pacing_bench_active());
    // Exercise exact 60/120 Hz intervals and a wrapping PIT clock.
    for (u32 hz = 60; hz <= 120; hz += 60) {
        timer_ms = 0xfffff800u;
        run(hz == 60 ? "bench 60" : "bench 120");
        output_has("BENCH START");
        CHECK(pacing_rate() == hz);
        CHECK(bench_damage(1) == DIRTY_MOTION && bench_damage(0) == DIRTY_FULL);
        run("refresh 60"); output_has("running");
        u32 previous = timer_ms;
        for (u32 elapsed = 0; elapsed < BENCH_MS; elapsed++, timer_ms++) {
            if (!pacing_due(timer_ms)) continue;
            u32 delta = timer_ms - previous;
            CHECK(!elapsed || delta == 1000 / hz || delta == 1000 / hz + 1);
            previous = timer_ms;
            pacing_rendered(timer_ms, 2);
            CHECK(!pacing_due(timer_ms));
        }
        bench_poll(timer_ms);
        output_has("BENCH DONE");
        CHECK(!strstr(test_output, "full=1") && bench_damage(1) == DIRTY_FULL);
        CHECK(!pacing_bench_active() && pacing_rate() == 120);
        desktop_hz = 60; pacing_load(); CHECK(desktop_hz == 120);
        CHECK(last_bench.frames == 5 * hz && last_bench.work == 10 * hz);
        CHECK(pacing_fps(timer_ms - 1) == hz);
        CHECK(bench_missed() == 0 && bench_fps_x10() == hz * 10);
    }
    run("bench"); output_has("hz=120");
    run("bench stop"); output_has("BENCH STOPPED"); CHECK(!pacing_bench_active());
    presented_kib = 0xfffffff0u;
    run("bench full 60"); output_has("BENCH START hz=60 full=1");
    for (u32 i = 0; i < 100; i++) {
        CHECK(pacing_due(timer_ms) && !pacing_due(timer_ms));
        timer_ms += 50;
        presented_kib += 4000;
        pacing_rendered(timer_ms, 50);
    }
    bench_poll(timer_ms);
    output_has("work_ms=5000 max_ms=50 missed=200 fps_x10=200 full=1 presented_kib=400000");
    output_has("Last full redraw at 60 Hz");
    CHECK(pacing_rate() == 120);
    run("refresh 60"); output_has("Desktop target 60 Hz");
    run("sound test"); output_has("No HD Audio controller");
    run("sound 111"); output_has("Usage:");
    run("sound 37"); run("sound mute"); output_has("37% (muted)");
    audio_set_master(50, 0); sound_prefs_load(); CHECK(audio_volume() == 37 && audio_muted());
    run("mkdir /test; cd /test; write 'space name.txt' \"alpha beta\\nsecond line\\nthird\\n\"");
    CHECK(cwd_node == fs_resolve("/test"));
    file_is("space name.txt", "alpha beta\nsecond line\nthird\n");
    run("append 'space name.txt' 'last'");
    file_is("space name.txt", "alpha beta\nsecond line\nthird\nlast");
    run("write escaped\\ name literal\\;value"); file_is("escaped name", "literal;value");
    run("echo \"semi; 'quoted' > symbol\" > quoted");
    file_is("quoted", "semi; 'quoted' > symbol\n");
    run("echo 'one'>joined; echo two>>joined"); file_is("joined", "one\ntwo\n");
    run("echo three >>joined"); file_is("joined", "one\ntwo\nthree\n");
    run("echo \"\">empty"); file_is("empty", "\n");
    run("echo '>' \" >>\" > operators"); file_is("operators", ">  >>\n");
    run("echo 'a#b' > hash # ignore unterminated '"); file_is("hash", "a#b\n");
    run("echo x > comment;# unterminated '"); file_is("comment", "x\n");
    run("echo nope | cat"); output_has("UNSUPPORTED");
    run("write guard preserved; echo 'bad"); output_has("UNTERMINATED"); CHECK(fs_resolve("guard") < 0);
    run("echo x >"); output_has("USAGE:");
    run("echo x > a > b"); output_has("USAGE:"); CHECK(fs_resolve("a") < 0);
    run("echo x > /missing/output"); output_has("INVALID OUTPUT");
    run("write abcdefghijklmnopqrstuvwxyz1 original");
    run("write abcdefghijklmnopqrstuvwxyz12 replacement"); output_has("FAILED");
    file_is("abcdefghijklmnopqrstuvwxyz1", "original");
    CHECK(fs_resolve("abcdefghijklmnopqrstuvwxyz12") < 0);
    run("echo replacement > abcdefghijklmnopqrstuvwxyz12"); output_has("INVALID OUTPUT");
    file_is("abcdefghijklmnopqrstuvwxyz1", "original");
    run("wc 'space name.txt'"); output_has("NEWLINES: 3"); output_has("WORDS: 6"); output_has("BYTES: 33");
    run("head 'space name.txt' 2 > first"); file_is("first", "alpha beta\nsecond line\n");
    run("tail 'space name.txt' 2 > last"); file_is("last", "third\nlast");
    run("tail joined 2 > trailing"); file_is("trailing", "two\nthree\n");
    run("head joined 0 > zero"); file_is("zero", "");
    run("tail joined nonsense"); output_has("USAGE:");
    run("grep -i ALPHA 'space name.txt' > match"); file_is("match", "alpha beta\n");
    run("grep absent joined"); output_has("NO MATCHES");
    run("hexdump joined"); output_has("6F 6E 65 0A"); output_has("one.two.three.");
    run("find /test SPACE"); output_has("/test/space name.txt");
    run("cp joined copy; mv copy moved; cat moved"); output_has("one\ntwo\nthree\n");
    run("df"); output_has("MAXIMUM FILE SIZE: 65536 B");
    run("du /test"); output_has("FILES:");
    run("rmdir /test"); output_has("DIRECTORY IS IN USE"); CHECK(fs_is_dir(cwd_node));
    run("write script \"echo script one > result\\necho script two >> result\\n# ignored\\n\"");
    run("source script"); file_is("result", "script one\nscript two\n");
    run("write inner 'echo inner'; write outer \"echo before\\nsource inner > nested\\necho after\"");
    run("source outer > outer-output"); file_is("nested", "inner\n"); file_is("outer-output", "before\nafter\n");
    run("write recursive 'source recursive'; source recursive"); output_has("SCRIPT RECURSION LIMIT");
    CHECK(shell_script_depth == 0 && shell_capture_depth == 0 && shell_output_capture == NULL);
    u8 full[FS_FILE_MAX]; memset(full, 'x', sizeof(full));
    CHECK(fs_write_file("full", full, sizeof(full)));
    run("cat full > full-copy");
    CHECK(fs_dir[fs_resolve("full-copy")].size == FS_FILE_MAX);
    CHECK(fs_read_file("full-copy", file_buf, FS_FILE_MAX, NULL)); CHECK(memcmp(full, file_buf, sizeof(full)) == 0);
    const u8 binary[] = {0, 1, 9, 13, 10, 255};
    CHECK(fs_write_file("binary", binary, sizeof(binary)));
    run("cat binary > binary-copy");
    CHECK(fs_read_file("binary-copy", file_buf, FS_FILE_MAX, NULL)); CHECK(memcmp(binary, file_buf, sizeof(binary)) == 0);
    run("echo extra >> full"); output_has("FILE UNCHANGED");
    CHECK(fs_dir[fs_resolve("full")].size == FS_FILE_MAX);
    CHECK(fs_read_file("full", file_buf, FS_FILE_MAX, NULL)); CHECK(memcmp(full, file_buf, sizeof(full)) == 0);
    run("write scriptfull 'cat full; cat full'; source scriptfull > preserved");
    output_has("FILE UNCHANGED"); CHECK(fs_resolve("preserved") < 0);
    CHECK(shell_script_depth == 0 && shell_capture_depth == 0);
    run("format"); output_has("FORMAT CONFIRM"); CHECK(fs_resolve("joined") >= 0);
    CHECK(fs_write_file("valuable", (const u8 *)"original", 8));
    int valuable_slot = fs_resolve("valuable");
    u32 dst_lba = FS_BANK_LBA + valuable_slot * FS_SLOT_SECTORS + FS_BANK_SECTORS;
    fail_write_lba = dst_lba + 1;
    CHECK(!fs_write_file("valuable", full, 1500)); file_is("valuable", "original");
    fail_write_lba = FS_DIR_LBA + valuable_slot * sizeof(struct FsEntry) / 512;
    CHECK(!fs_write_file("valuable", full, 1500)); file_is("valuable", "original");
    fail_write_lba = -1; CHECK(fs_load_dir()); file_is("valuable", "original");
    run("touch a b c; rm a b c"); CHECK(fs_resolve("a") < 0 && fs_resolve("b") < 0 && fs_resolve("c") < 0);
    shell_history_count = shell_history_position = 0;
    input_len = input_cursor = 0; input[0] = 0;
    type("draft"); shell_handle_input(KEY_UP); CHECK(strcmp(input, "draft") == 0);
    shell_handle_input(21); type("echo abc"); shell_handle_input(KEY_ENTER);
    type("unsent"); shell_handle_input(KEY_UP); CHECK(strcmp(input, "echo abc") == 0);
    shell_handle_input(KEY_DOWN); CHECK(strcmp(input, "unsent") == 0);
    shell_handle_input(21); type("echo ac"); shell_handle_input(KEY_LEFT); type("b");
    CHECK(strcmp(input, "echo abc") == 0); shell_handle_input(KEY_BACKSPACE); CHECK(strcmp(input, "echo ac") == 0);
    shell_handle_input(1); CHECK(input_cursor == 0); shell_handle_input(5); CHECK(input_cursor == input_len);
    shell_handle_input(21); type("hex"); shell_handle_input(KEY_TAB); CHECK(strcmp(input, "hexdump ") == 0);
    shell_handle_input(21); type("cat /test/joi"); shell_handle_input(KEY_TAB); CHECK(strcmp(input, "cat /test/joined ") == 0);
    shell_handle_input(21); type("cat /test/spa"); shell_handle_input(KEY_TAB);
    CHECK(strcmp(input, "cat /test/space\\ name.txt ") == 0);
    for (int i = 0; i < 20; i++) { char h[24]; snprintf(h, sizeof(h), "echo %d", i); shell_history_add(h); }
    CHECK(shell_history_count == SHELL_HISTORY_MAX); CHECK(strcmp(shell_history[0], "echo 4") == 0);
    run("write editor-fixture \"abcdef\\nxy\\n\\n12345678\"");
    CHECK(editor_open_path("editor-fixture")); editor_cursor = 5;
    CHECK(handle_editor_key(KEY_DOWN)); CHECK(editor_cursor == 9);
    CHECK(handle_editor_key(KEY_DOWN)); CHECK(editor_cursor == 10);
    CHECK(handle_editor_key(KEY_DOWN)); CHECK(editor_cursor == 16);
    CHECK(handle_editor_key(KEY_DOWN)); CHECK(editor_cursor == 16);
    CHECK(handle_editor_key(KEY_UP)); CHECK(editor_cursor == 10);
    CHECK(handle_editor_key(KEY_UP)); CHECK(editor_cursor == 9);
    CHECK(handle_editor_key(KEY_UP)); CHECK(editor_cursor == 5);
    CHECK(handle_editor_key(KEY_UP)); CHECK(editor_cursor == 5);
    CHECK(!editor_dirty); // Cursor movement never marks the file modified.
    handle_editor_key(KEY_LEFT); CHECK(editor_cursor == 4);
    handle_editor_key(KEY_DOWN); CHECK(editor_cursor == 9);
    handle_editor_key(KEY_UP); CHECK(editor_cursor == 4); // Preferred column resets on horizontal edits.
    handle_editor_key(KEY_TAB); CHECK(editor_cursor == 8 && editor_len == 23 && editor_dirty);
    CHECK(strcmp(editor_buf, "abcd    ef\nxy\n\n12345678") == 0);
    CHECK(editor_save()); file_is("editor-fixture", "abcd    ef\nxy\n\n12345678");
    CHECK(fs_write_file("editor-fixture", (u8 *)"", 0)); CHECK(editor_open_path("editor-fixture"));
    handle_editor_key(KEY_UP); handle_editor_key(KEY_DOWN); CHECK(editor_cursor == 0);
    CHECK(handle_editor_key(KEY_TAB)); CHECK(editor_cursor == 4 && editor_len == 4);
    CHECK(editor_save()); // Switching fixtures only after saving the current draft.
    CHECK(fs_write_file("editor-fixture", (u8 *)"abc\n", 4)); CHECK(editor_open_path("editor-fixture"));
    CHECK(editor_cursor == 4); handle_editor_key(KEY_UP); CHECK(editor_cursor == 0);
    handle_editor_key(KEY_DOWN); CHECK(editor_cursor == 4); // Trailing empty line is navigable.
    CHECK(fs_write_file("editor-fixture", full, FS_FILE_MAX - 2)); CHECK(editor_open_path("editor-fixture"));
    handle_editor_key(KEY_TAB); CHECK(editor_cursor == FS_FILE_MAX - 2 && editor_len == FS_FILE_MAX - 2);
    CHECK(!editor_dirty); // Tab inserts all four spaces or none at the file limit.
    CHECK(fs_write_file("editor-fixture", full, FS_FILE_MAX - 4)); CHECK(editor_open_path("editor-fixture"));
    handle_editor_key(KEY_TAB); CHECK(editor_cursor == FS_FILE_MAX && editor_len == FS_FILE_MAX);
    CHECK(editor_buf[FS_FILE_MAX] == 0); handle_editor_key(KEY_UP); handle_editor_key(KEY_DOWN);
    CHECK(editor_cursor == FS_FILE_MAX);
    // Parsing fuzz checks memory safety, including crowded operators and quoting.
    unsigned random = 19;
    const char alphabet[] = "abc >;\\\"'\t#&|<";
    for (int round = 0; round < 3000; round++) {
        char line[INPUT_MAX]; char *args[SHELL_ARG_MAX]; u8 kinds[SHELL_ARG_MAX];
        unsigned length = (unsigned)round % (INPUT_MAX - 1);
        for (unsigned i = 0; i < length; i++) { random = random * 1103515245u + 12345u; line[i] = alphabet[(random >> 16) % (sizeof(alphabet) - 1)]; }
        line[length] = 0;
        int argc = split_args(line, args, kinds, SHELL_ARG_MAX);
        CHECK(argc <= SHELL_ARG_MAX);
        for (int i = 0; i < argc; i++) if (!kinds[i]) CHECK(memchr(args[i], 0, sizeof(line) - (args[i] - line)) != NULL);
    }
    printf("PASS: %d shell/FS assertions including 3000 parser fuzz cases\n", test_checks);
    return 0;
}
'''
with tempfile.TemporaryDirectory(prefix="vibeos-shell-test-") as temporary:
    c_path = Path(temporary) / "shell_test.c"
    exe = Path(temporary) / "shell_test"
    c_path.write_text(code)
    subprocess.run(["gcc", "-std=gnu99", "-O1", "-g", "-fsanitize=address,undefined", "-fno-omit-frame-pointer",
                    "-fno-pie", "-no-pie", "-Werror=implicit-function-declaration", "-I", str(ROOT / "kernel"),
                    str(c_path), str(ROOT / "kernel/appfs.c"), "-o", str(exe)], check=True)
    test_env = os.environ.copy()
    test_env.pop("LD_PRELOAD", None)
    subprocess.run([str(exe)], check=True, env=test_env)
