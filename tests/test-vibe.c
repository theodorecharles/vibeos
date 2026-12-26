/* Exercise the Vibe compiler with bounded, in-memory guest I/O. The host
 * inspects emitted ELF files but never executes their instructions. */
#define _POSIX_C_SOURCE 200809L
#include <assert.h>
#include <elf.h>
#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>
#include "../kernel/x64/abi.h"
#include "../kernel/x64/enter.h"

struct test {
    char *verb, *arg, *output;
    const char *program, *save_path, *message;
    unsigned bytes, diagnostic_line;
    int save_error, result;
};

static const struct test *current;
static jmp_buf aborted;
static char log_text[4096];
static unsigned saves, cases;

static void vibe_print(const char *s)
{
    assert(strlen(log_text) + strlen(s) < sizeof(log_text));
    strcat(log_text, s);
}

static void vibe_print_uint(unsigned long n)
{
    char digits[32];
    snprintf(digits, sizeof(digits), "%lu", n);
    vibe_print(digits);
}

static _Noreturn void vibe_exit(unsigned code)
{
    assert(code == 1);
    longjmp(aborted, 1);
}

static long vibe_read_file(const char *path, void *dst, unsigned capacity)
{
    assert(current->arg && !strcmp(current->arg, path));
    if (!current->program) return -VIBE_ENOENT;
    unsigned n = current->bytes ? current->bytes : strlen(current->program);
    if (n > capacity) return -VIBE_ENOSPC;
    memcpy(dst, current->program, n);
    return n;
}

static void check_elf(const unsigned char *data, unsigned size)
{
    Elf64_Ehdr h;
    Elf64_Phdr ph;
    assert(size > sizeof(h) + sizeof(ph) && size <= VIBE_IO_MAX);
    memcpy(&h, data, sizeof(h));
    assert(!memcmp(h.e_ident, ELFMAG, SELFMAG));
    assert(h.e_ident[EI_CLASS] == ELFCLASS64 && h.e_ident[EI_DATA] == ELFDATA2LSB);
    assert(h.e_ident[EI_VERSION] == EV_CURRENT && h.e_version == EV_CURRENT);
    assert(h.e_type == ET_EXEC && h.e_machine == EM_X86_64 && h.e_ehsize == sizeof(h));
    assert(h.e_phoff == sizeof(h) && h.e_phnum == 1 && h.e_phentsize == sizeof(ph));
    memcpy(&ph, data + h.e_phoff, sizeof(ph));
    assert(ph.p_type == PT_LOAD && ph.p_flags == (PF_R | PF_X));
    assert(!ph.p_offset && ph.p_vaddr == X64_BASE && ph.p_align == X64_PAGE);
    assert(ph.p_filesz == size && ph.p_memsz == size);
    assert(h.e_entry >= X64_BASE + sizeof(h) + sizeof(ph) && h.e_entry < X64_BASE + size);
}

static long vibe_save_file(const char *path, const void *data, unsigned size)
{
    assert(!saves && current->save_path && !strcmp(current->save_path, path));
    if (!strcmp(current->verb, "init")) {
        assert(size && size <= VIBE_IO_MAX && !memchr(data, 0, size));
    } else {
        check_elf(data, size);
    }
    saves++;
    if (current->save_error) return -current->save_error;
    return size;
}

#define VIBE_USER_H
#define link compiler_link  /* The backend's jump linker shares a POSIX name. */
#define main vibe_main
#include "../user/vibe.c"
#undef main
#undef link

/* Each guest invocation starts with fresh compiler globals, including the
 * assembler's runtime. Fork from the pristine parent for every command. */
static void run_test(struct test t)
{
    pid_t pid = fork();
    assert(pid >= 0);
    if (!pid) {
        alarm(5);
        current = &t;
        char *args[] = {"vibe", t.verb, t.arg, t.output, NULL};
        volatile int rc = 1;
        if (!setjmp(aborted)) rc = vibe_main(t.output ? 4 : t.arg ? 3 : 2, args);
        char prefix[64] = "";
        if (t.diagnostic_line)
            snprintf(prefix, sizeof(prefix), "vibe: line %u: ", t.diagnostic_line);
        if (rc != t.result || saves != (unsigned)(t.save_path != NULL) ||
            strncmp(log_text, prefix, strlen(prefix)) || !strstr(log_text, t.message)) {
            fprintf(stderr, "expected status %d and '%s%s', got status %d and '%s'\n",
                    t.result, prefix, t.message, rc, log_text);
            _exit(1);
        }
        _exit(0);
    }
    int status;
    if (waitpid(pid, &status, 0) != pid || !WIFEXITED(status) || WEXITSTATUS(status)) {
        fprintf(stderr, "failed vibe %s case: %.200s\n", t.verb, t.program ? t.program : "");
        exit(1);
    }
    ++cases;
}

static void valid(const char *program)
{
    run_test((struct test){.verb="build", .arg="/share/in.vibe", .output="/home/user/out",
                           .program=program, .save_path="/home/user/out",
                           .message="vibe: wrote /home/user/out"});
}

static void reject_at(unsigned lineno, const char *program, const char *message)
{
    run_test((struct test){.verb="build", .arg="/share/in.vibe", .output="/home/user/out",
                           .program=program, .diagnostic_line=lineno, .result=1, .message=message});
}

static void commands(void)
{
    const char *program = "fn main() { println!(\"Hello\"); }";
    run_test((struct test){.verb="help", .message="vibe build"});
    run_test((struct test){.verb="init", .arg="hello", .save_path="/home/user/hello.vibe",
                           .message="vibe: created /home/user/hello.vibe"});
    run_test((struct test){.verb="init", .arg="hello", .save_path="/home/user/hello.vibe",
                           .save_error=VIBE_EEXIST, .result=1, .message="exists"});
    run_test((struct test){.verb="check", .arg="/share/hello.vibe", .program=program,
                           .message="vibe: check passed"});
    run_test((struct test){.verb="run", .arg="/share/hello.vibe", .program=program,
                           .save_path="/dev/launch", .message="vibe: running"});
    run_test((struct test){.verb="build", .arg="/home/user/hello.vibe", .program=program,
                           .save_path="/home/user/hello", .message="vibe: wrote /home/user/hello"});
    run_test((struct test){.verb="build", .arg="/home/user/hello.vibe", .program=program,
                           .save_path="/home/user/hello", .save_error=VIBE_EEXIST,
                           .result=1, .message="exists"});
    run_test((struct test){.verb="check", .arg="/missing.vibe", .result=1, .message="read"});
}

static void language(void)
{
    valid("fn main() {}");
    valid("fn factorial(n: i32) -> i32 { if n < 2 { return 1; } n * factorial(n - 1) }"
          "fn main() -> i32 { factorial(5) - 120 }");
    valid("fn sum(a: i32, b: i32, c: i32, d: i32, e: i32, f: i32, g: i32, h: i32) -> i32 {"
          "a+b+c+d+e+f+g+h } fn main() { println!(\"{}\", sum(1,2,3,4,5,6,7,8)); }");
    valid("fn toggle(mut b: bool) -> bool { b = !b; b }"
          "fn main() { let mut i: i32 = 0; let keep = true; let b = toggle(keep);"
          "while i < 10 { i += 1; if i == 3 { continue; } else if i > 8 { break; } }"
          "loop { i -= 1; if i <= 2 || b && !keep { break; } }"
          "i *= 3; i /= 2; i %= 4; let x = (0x10 | 1) & (i ^ 4);"
          "print!(\"{{{}: {}}}\", x << 2 >> 1, b); println!(\"{}\", -i); }");
    valid("// comment\n fn main() { /* block */ let c = 'q'; { let c = false; "
          "println!(\"{}\", c); } if c != 0 { return; } }");
    valid("fn main() { canvas(); clear(0x102030); rect(0,0,640,360,0xabcdef);"
          "if click() { circle(mouse_x(), mouse_y(), 4, 0xffffff); }"
          "text(0,1,\"Hello\",0); show(); sleep(16); let t = clock_ms();"
          "if key() == 'q' { return; } let n = file_size(\"/bin/vibe\");"
          "let byte = read_byte(\"/bin/vibe\", n - 1); }");
    reject_at(2, "fn main() {\n let n = ; }", "expression");
    reject_at(2, "fn main() {\n /*", "comment");
    reject_at(1, "fn main(x: i32) {}", "main");
    reject_at(1, "fn other() {}", "main");
    reject_at(1, "fn main() { later(); } fn later() {}", "defined");
    reject_at(1, "fn f(x: i32) {} fn main() { f(); }", "argument");
    reject_at(1, "fn main() { break; }", "loop");
    reject_at(1, "fn main() { continue; }", "loop");
    reject_at(1, "fn main() { let n = 1; n += 1; }", "mut");
    reject_at(1, "fn main() { let x: bool = 1; }", "type");
    reject_at(1, "fn main() { let mut n = 1; n = false; }", "type");
    reject_at(1, "fn main() { let n = 1 }", ";");
    reject_at(1, "fn main() { let n = 1; let n = 2; }", "duplicate");
    reject_at(1, "fn main() { let x = true + 1; }", "i32");
    reject_at(1, "fn main() { if 1 {} }", "bool");
    reject_at(1, "fn main() -> i32 { false }", "type");
    reject_at(1, "fn main() { println!(\"{}\"); }", "format");
    reject_at(1, "fn main() { println!(\"x\", 1); }", "format");
    reject_at(1, "fn main() { text(0, 0, 1, 0); }", "literal");
    reject_at(1, "fn main() { text(0, 0, \"x\\n\", 0); }", "ASCII");
    reject_at(1, "fn main() { sleep(false); }", "i32");
}

static void ownership(void)
{
    valid("fn twice(x: i32) -> i32 { x * 2 }"
          "fn fill(b: &mut Buffer, i: i32) { b.set(i, twice(i)); }"
          "fn at(b: &Buffer, i: i32) -> i32 { b.get(i) }"
          "fn main() { let mut buf = Buffer::new(8);"
          "for i in 0..buf.len() { fill(&mut buf, i); }"
          "let n: i32 = at(&buf, 3); println!(\"{}: {}\", n, n == 6); }");
    valid("fn consume(data: Buffer) { println!(\"{}\", data.len()); }"
          "fn main() { let mut data: Buffer = Buffer::new(2);"
          "{ let x = &data; let y = &data; println!(\"{} {}\", x.len(), y.get(0)); }"
          "{ let z = &mut data; z.set(0, 1); } data.set(1, 3);"
          "let moved = data; consume(moved); }");
    valid("fn pair(a: &Buffer, b: &Buffer) -> i32 { a.len() + b.len() }"
          "fn main() { let mut a = Buffer::new(4); let n = pair(&a, &a); a.set(0, n); }");
    valid("fn main() { for i in 0..4 { let a = Buffer::new(4); let b = a;"
          "println!(\"{}\", b.get(i)); } }");
    reject_at(3, "fn main() {\n let a = Buffer::new(1); let b = a;\n let n = a.len(); }", "mov");
    reject_at(1, "fn consume(b: Buffer) {} fn main() { let a = Buffer::new(1);"
                 "consume(a); consume(a); }", "mov");
    reject_at(1, "fn main() { let a = Buffer::new(1); if true { let b = a; }"
                 "let n = a.len(); }", "mov");
    reject_at(1, "fn main() { let a = Buffer::new(1); loop { let b = a; break; } }", "loop");
    reject_at(1, "fn main() { let a = Buffer::new(1); a.set(0, 4); }", "mut");
    reject_at(1, "fn main() { let a = Buffer::new(1); let p = &mut a; }", "mut");
    reject_at(1, "fn main() { let mut a = Buffer::new(1); let p = &a; p.set(0, 1); }", "mut");
    reject_at(1, "fn main() { let mut a = Buffer::new(1); let p = &a; a.set(0, 1); }", "borrow");
    reject_at(1, "fn main() { let mut a = Buffer::new(1); let p = &mut a; let n = a.get(0); }", "borrow");
    reject_at(1, "fn main() { let mut a = Buffer::new(1); let p = &a; let b = a; }", "borrow");
    reject_at(1, "fn main() { let mut a = Buffer::new(1); let p = &mut a; let q = &a; }", "borrow");
    reject_at(1, "fn main() { let n = 1; let p = &n; }", "Buffer");
    reject_at(1, "fn main() { let p = &Buffer::new(1); }", "variable");
    reject_at(1, "fn f(x: &mut Buffer, y: &mut Buffer) {} fn main() {"
                 "let mut a = Buffer::new(1); f(&mut a, &mut a); }", "borrow");
    reject_at(1, "fn f(x: &Buffer, y: &mut Buffer) {} fn main() {"
                 "let mut a = Buffer::new(1); f(&a, &mut a); }", "borrow");
    reject_at(1, "fn bad() -> Buffer { Buffer::new(1) } fn main() {}", "return");
    reject_at(1, "fn bad(a: &Buffer) -> &Buffer { a } fn main() {}", "return");
}

static void limits(void)
{
    static char large[VIBE_IO_MAX + 2];
    const char *label = "0123456789012345678901234567890123456789"
                        "0123456789012345678901234567890123456789";
    sprintf(large, "fn main() { text(0, 0, \"%s\", 0); }", label);
    valid(large);
    sprintf(large, "fn main() { text(0, 0, \"%s!\", 0); }", label);
    reject_at(1, large, "80");
    memset(large, ' ', VIBE_IO_MAX + 1);
    memcpy(large, "fn main() {}", 12);
    run_test((struct test){.verb="check", .arg="/src", .program=large, .bytes=VIBE_IO_MAX,
                           .message="vibe: check passed"});
    run_test((struct test){.verb="check", .arg="/src", .program=large, .bytes=VIBE_IO_MAX+1,
                           .result=1, .message="64 KiB"});
    run_test((struct test){.verb="check", .arg="/src", .program="fn main() {}\0", .bytes=13,
                           .result=1, .message="NUL"});
    reject_at(1, "fn many(a:i32,b:i32,c:i32,d:i32,e:i32,f:i32,g:i32,h:i32,i:i32) {}"
                 "fn main() {}", "argument");
    char *p = large;
    for (int i = 0; i < 63; ++i) p += sprintf(p, "fn f%d() {}", i);
    strcpy(p, "fn main() {}");
    valid(large);
    strcpy(p, "fn extra() {} fn main() {}");
    reject_at(1, large, "function");
    strcpy(large, "fn main() { let x = ");
    p = large + strlen(large);
    memset(p, '!', 1024);
    strcpy(p + 1024, "true; }");
    reject_at(1, large, "nesting");
    strcpy(large, "fn main() { let mut i = 0; ");
    p = large + strlen(large);
    for (int i = 0; i < 7000; i++) {
        memcpy(p, "i+=1;", 5);
        p += 5;
    }
    strcpy(p, "}");
    reject_at(1, large, "64 KiB");
}

int main(void)
{
    commands();
    language();
    ownership();
    limits();
    printf("PASS: %u Vibe compiler, ownership, resource limit and ELF64 checks\n", cases);
    return 0;
}
