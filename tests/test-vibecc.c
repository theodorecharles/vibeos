/* Exercise the guest compiler against bounded in-memory I/O. Generated
 * instructions run only inside VibeOS, via scripts/test-vibecc.py. */
#include <assert.h>
#include <elf.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/x64/abi.h"
#include "../kernel/x64/enter.h"

static jmp_buf aborted;
static const char *input;
static unsigned input_bytes, saves;
static char log_text[256];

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
    assert(!strcmp(path, "/src"));
    if (input_bytes > capacity) return -VIBE_ENOSPC;
    memcpy(dst, input, input_bytes);
    return input_bytes;
}

static long vibe_save_file(const char *path, const void *data, unsigned size)
{
    assert(!strcmp(path, "/home/user/out"));
    assert(size <= VIBE_IO_MAX && size >= sizeof(Elf64_Ehdr) + sizeof(Elf64_Phdr));
    Elf64_Ehdr h;
    Elf64_Phdr ph;
    memcpy(&h, data, sizeof(h));
    assert(!memcmp(h.e_ident, ELFMAG, SELFMAG));
    assert(h.e_ident[EI_CLASS] == ELFCLASS64 && h.e_ident[EI_DATA] == ELFDATA2LSB);
    assert(h.e_type == ET_EXEC && h.e_machine == EM_X86_64);
    assert(h.e_phoff == sizeof(h) && h.e_phnum == 1 && h.e_phentsize == sizeof(ph));
    assert(h.e_entry >= X64_BASE + sizeof(h) + sizeof(ph) && h.e_entry < X64_BASE + size);
    memcpy(&ph, (const unsigned char *)data + h.e_phoff, sizeof(ph));
    assert(ph.p_type == PT_LOAD && ph.p_flags == (PF_R | PF_X));
    assert(!ph.p_offset && ph.p_vaddr == X64_BASE && ph.p_align == X64_PAGE);
    assert(ph.p_filesz == size && ph.p_memsz == size);
    saves++;
    return size;
}

#define VIBE_USER_H
#define main cc_main
#include "../user/cc.c"
#undef main

/* A guest launch always starts from a clean BSS and initialized cursor. */
static void check_bytes(const char *src, unsigned size, const char *diagnostic)
{
    input = src;
    input_bytes = size;
    saves = 0;
    log_text[0] = 0;
    memset(source, 0, sizeof(source));
    memset(image, 0, sizeof(image));
    cursor = source;
    pc = HEADER;
    line = 1;
    depth = nvars = scope = nfuncs = 0;
    loop = (struct loop){0};

    char *argv[] = {"cc", "/src", "/home/user/out"};
    volatile int result = 1;
    if (!setjmp(aborted)) result = cc_main(3, argv);
    if (diagnostic) {
        if (!strstr(log_text, diagnostic)) fprintf(stderr, "expected '%s', got '%s'\n", diagnostic, log_text);
        assert(result == 1 && !saves && strstr(log_text, diagnostic));
    } else {
        assert(!result && saves == 1 && strstr(log_text, "cc: wrote /home/user/out"));
    }
}

static void check(const char *src, const char *diagnostic)
{
    check_bytes(src, strlen(src), diagnostic);
}

int main(void)
{
    check("int main(){}", NULL);
    check("#include <stdio.h>\nint f(int x){if(x<2)return 1;return x*f(x-1);}"
          "int main(void){int x=0;for(int i=1;i<=5;i++) x+=f(i);"
          "while(x){if(--x==3)continue;else if(x<3)break;}"
          "printf(\"%s%d %i %x %u %c %%\\n\",\"x=\",x,-1,0xff,-1,'a');"
          "return read_byte(\"/bin/cc\",0)!=127;}", NULL);
    check("int main(){int i=1;{int i=2;print(i);}return i;}", NULL);
    check("int twice(int x){x*=2;return x;} int main(){"
          "if(canvas()<0)return 1; color(0x2767a1); rect(0,0,640,360);"
          "if(click())circle(mouse_x(),mouse_y(),twice(6));"
          "text(10,20,\"Hello!\");show();return key();}", NULL);
    check("int main(){vibe_canvas();vibe_color(0xffffff);vibe_rect(1,2,3,4);"
          "vibe_circle(4,5,6);vibe_text(0,0,\"0123456789012345678901234567890123456789"
          "0123456789012345678901234567890123456789\");vibe_show();"
          "return vibe_key()+vibe_click()+vibe_mouse_x()+vibe_mouse_y();}", NULL);
    check("int main(){canvas(1);}", "expected ')'");
    check("int main(){rect(1,2,3);}", "expected ','");
    check("int main(){circle(1,2,3,4);}", "expected ')'");
    check("int main(){text(0,1,42);}", "expected string literal");
    check("int main(){text(0,0,\"foo\\0bar\");}", "printable ASCII");
    check("int main(){text(0,0,\"foo\\n\");}", "printable ASCII");
    check("int main(){text(0,0,\"0123456789012345678901234567890123456789"
          "01234567890123456789012345678901234567890\");}", "exceeds 80 bytes");
    check("int main(){int n=24;ui_begin(\"Desk\");ui_label(\"Volume\");ui_row(2);"
          "if(ui_button(\"Reset\")) n=0;int active=ui_check(\"Active\",n>0);"
          "n=ui_slider(\"Level\",n+active);ui_progress(n);return ui_end();}", NULL);
    check("int main(){vibe_ui_begin(\"\");vibe_ui_label(\"Ready\");vibe_ui_row(1);"
          "vibe_ui_button(\"Go\");vibe_ui_check(\"Tick\",1);vibe_ui_slider(\"Level\",-1);"
          "vibe_ui_progress(100);return vibe_ui_end();}", NULL);
    check("int main(){ui_label(1);}", "expected string literal");
    check("int main(){ui_check(\"Tick\");}", "expected ','");
    check("int main(){ui_slider(\"Level\",);}", "expected expression");
    check("int main(){ui_progress();}", "expected expression");
    check("int main(){ui_button(\"Reset\\n\");}", "printable ASCII");
    check("int main(){ui_end(1);}", "expected ')'");
    check("int main(){ // bad\n int a = ; }", "cc: line 2: expected expression");
    check("int main(){\n/*", "cc: line 2: unterminated comment");
    check("int main(){puts(\"bad\\", "unknown escape");
    check("int main(){puts(\"bad", "unterminated string");
    check("int main(){putchar('\\x1');}", "hex digits");
    check("int main(){return 4294967296;}", "exceeds 32 bits");
    check("int main(){return 0x;}", "expected hexadecimal");
    check("int main(int argc){}", "main takes no arguments");
    check("int f(){}", "missing int main");
    check("int main(){f();} int f(){}", "defined before use");
    check("int f(int n){} int main(){return f();}", "wrong argument count");
    check("int main(){break;}", "break outside loop");
    check("int main(){continue;}", "continue outside loop");
    check("int main(){for(int i=0;i<4;i++){}return i;}", "undeclared variable");
    check("int main(){int i; int i;}", "duplicate variable");
    check("int main(){printf(\"%f\",0);}", "unsupported printf format");
    check_bytes("int main(){}\0", 13, "NUL byte");
    static char large[VIBE_IO_MAX + 2];
    memset(large, ' ', VIBE_IO_MAX);
    memcpy(large, "int main(){}", 12);
    check_bytes(large, VIBE_IO_MAX, NULL);
    check_bytes(large, VIBE_IO_MAX + 1, "source exceeds 64 KiB");
    strcpy(large, "int main(){return ");
    memset(large + strlen(large), '!', 1024);
    check(large, "nesting limit");
    strcpy(large, "int main(){");
    for (int i = 0; i < MAX_VARS + 1; ++i)
        sprintf(large + strlen(large), "int v%d;", i);
    check(large, "too many active variables");
    strcpy(large, "int main(){");
    char *p = large + strlen(large);
    for (int i = 0; i < 14000; ++i) { *p++ = '0'; *p++ = ';'; }
    strcpy(p, "}");
    check(large, "executable would exceed 64 KiB");
    puts("VibeCC parser, diagnostics, resource limits and ELF64 header checks passed");
    return 0;
}
