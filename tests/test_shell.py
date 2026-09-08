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
static u8 test_disk[FS_DATA_LBA + FS_MAX_NODES * FS_SLOT_SECTORS][512];
static char test_output[65536];
static unsigned test_output_len;
static int test_checks;
#define CHECK(c) do { test_checks++; if (!(c)) { fprintf(stderr, "FAIL line %d: %s\nOutput: %s\n", __LINE__, #c, test_output); exit(1); } } while (0)
static int ata_read_sector(u32 lba, void *buf) {
    if (lba >= sizeof(test_disk) / 512) return 0;
    memcpy(buf, test_disk[lba], 512); return 1;
}
static int ata_write_sector(u32 lba, const void *buf) {
    if (lba >= sizeof(test_disk) / 512) return 0;
    memcpy(test_disk[lba], buf, 512); return 1;
}
static void serial_putc(char c) {
    if (c != '\r' && test_output_len < sizeof(test_output) - 1) {
        test_output[test_output_len++] = c; test_output[test_output_len] = 0;
    }
}
static void outb(u16 p, u8 v) { (void)p; (void)v; }
static void open_app(int app) { (void)app; }
static void wm_snap_active(int dir) { (void)dir; }
static void wm_tile(void) { }
static void wm_cascade(void) { }
static void doom_launch(void) { }
static void cmd_video(void) { }
static void cmd_perf(void) { }
static void cmd_free(void) { }
'''
code += region("static int fs_flush_dir(", "static void editor_load_node(")
# Include editor accessors because OPEN/EDIT/FORMAT invoke them.
code += region("static void editor_load_node(", "static u8 glyph_row(")
code += region("static void term_clear(", "static int point_in_rect(")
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
int main(void) {
    fs_format(); term_clear();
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
    run("df"); output_has("MAXIMUM FILE SIZE: 4096 B");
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
                    "-fno-pie", "-no-pie", "-Werror=implicit-function-declaration", str(c_path), "-o", str(exe)], check=True)
    test_env = os.environ.copy()
    test_env.pop("LD_PRELOAD", None)
    subprocess.run([str(exe)], check=True, env=test_env)
