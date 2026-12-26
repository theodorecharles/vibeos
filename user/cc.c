/* VibeCC: one-pass, freestanding C subset -> static VibeOS ELF64.
 * Source references stay in the input buffer. Expressions produce an int
 * in EAX, spilling intermediate results on the application's own stack.
 * All jump fixups point into code already emitted by the compiler. */
#include "vibe.h"

enum {
    BASE = 0x08200000, HEADER = 128, MAX_VARS = 128, MAX_FUNCS = 64,
    MAX_ARGS = 8, MAX_DEPTH = 96, MAX_CALLS = 128
};

#ifdef VIBE_LANG
/* Checked Vibe expressions expand into this in-memory input stream. */
static char source[512 * 1024 + 2];
#else
static char source[VIBE_IO_MAX + 2];
#endif
static unsigned char image[VIBE_IO_MAX];
static unsigned pc = HEADER, depth;

enum {
    END = 256, NAME, NUM, STRING, EQ, NE, LE, GE, AND, OR, SHL, SHR,
    INC, DEC, ADD_EQ, SUB_EQ, MUL_EQ, DIV_EQ, MOD_EQ
};

struct token {
    const char *s;
    unsigned n, line, value;
    int kind;
};
static struct token tok;
static const char *cursor = source;
static unsigned line = 1;

static __attribute__((noreturn)) void error(const char *message)
{
#ifdef VIBE_LANG
    vibe_print("vibe: line ");
#else
    vibe_print("cc: line ");
#endif
    vibe_print_uint(tok.line);
    vibe_print(": ");
    vibe_print(message);
    vibe_print("\n");
    vibe_exit(1);
}

static void descend(void)
{
    if (++depth > MAX_DEPTH) error("nesting limit exceeded");
}

static int matches(struct token t, const char *name)
{
    unsigned i = 0;
    while (i < t.n && name[i] && t.s[i] == name[i]) i++;
    return i == t.n && !name[i];
}

static int same(struct token a, struct token b)
{
    if (a.n != b.n) return 0;
    for (unsigned i = 0; i < a.n; ++i)
        if (a.s[i] != b.s[i]) return 0;
    return 1;
}

static int alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 16;
}

static unsigned escaped(const char **ptr)
{
    const char *p = *ptr;
    unsigned c = (unsigned char)*p++;
    if (c == '\\') {
        switch (*p++) {
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case '0': c = 0; break;
        case '"': case '\'': case '\\': c = p[-1]; break;
        case 'x':
            if (digit(p[0]) == 16 || digit(p[1]) == 16)
                error("expected two hex digits after \\x");
            c = digit(p[0]) * 16 + digit(p[1]);
            p += 2;
            break;
        default: error("unknown escape sequence");
        }
    }
    *ptr = p;
    return c;
}

static void next(void)
{
    static const struct { char a, b; int kind; } pairs[] = {
        {'=', '=', EQ}, {'!', '=', NE}, {'<', '=', LE}, {'>', '=', GE},
        {'&', '&', AND}, {'|', '|', OR}, {'<', '<', SHL}, {'>', '>', SHR},
        {'+', '+', INC}, {'-', '-', DEC}, {'+', '=', ADD_EQ}, {'-', '=', SUB_EQ},
        {'*', '=', MUL_EQ}, {'/', '=', DIV_EQ}, {'%', '=', MOD_EQ}
    };
    const char *p = cursor;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            if (*p++ == '\n') ++line;
        }
        tok = (struct token){ .s = p, .line = line };
        if (*p == '#') {
#ifdef VIBE_LANG
            error("preprocessor directives are unsupported");
#else
            /* Built-ins have no declarations to import. */
            p++;
            while (*p == ' ' || *p == '\t') p++;
            const char *start = p;
            while (alpha(*p)) ++p;
            if (!matches((struct token){.s = start, .n = p - start}, "include"))
                error("only #include is supported");
            while (*p && *p != '\n') p++;
#endif
        } else if (p[0] == '/' && p[1] == '/') {
            while (*p && *p != '\n') p++;
        } else if (p[0] == '/' && p[1] == '*') {
            p += 2;
            while (*p && !(p[0] == '*' && p[1] == '/'))
                if (*p++ == '\n') ++line;
            if (!*p) error("unterminated comment");
            p += 2;
        } else break;
    }
    if (!*p) tok.kind = END;
    else if (alpha(*p)) {
        tok.kind = NAME;
        do p++; while (alpha(*p) || digit(*p) < 10);
    } else if (digit(*p) < 10) {
        tok.kind = NUM;
        unsigned base = 10;
        if (*p == '0' && (p[1] == 'x' || p[1] == 'X')) {
            p += 2;
            base = 16;
            if (digit(*p) == 16) error("expected hexadecimal digits");
        }
        while ((unsigned)digit(*p) < base) {
            unsigned d = digit(*p++);
            if (tok.value > (~0u - d) / base) error("integer literal exceeds 32 bits");
            tok.value = tok.value * base + d;
        }
        if (alpha(*p)) error("invalid integer literal");
    } else if (*p == '\'') {
        tok.kind = NUM;
        p++;
        if (!*p || *p == '\'' || *p == '\n') error("expected character");
        tok.value = escaped(&p);
        if (*p++ != '\'') error("expected closing single quote");
    } else if (*p == '"') {
        tok.kind = STRING;
        ++p;
        while (*p && *p != '"') {
            if (*p == '\n' || *p == '\r') error("line break in string literal");
            escaped(&p);
        }
        if (!*p) error("unterminated string literal");
        ++p;
    } else {
        tok.kind = (unsigned char)*p++;
        for (unsigned i = 0; i < sizeof(pairs) / sizeof(*pairs); ++i)
            if (tok.kind == pairs[i].a && *p == pairs[i].b) {
                tok.kind = pairs[i].kind;
                ++p;
                break;
            }
    }
    tok.n = p - tok.s;
    cursor = p;
}

static int take(int kind)
{
    if (tok.kind != kind) return 0;
    next();
    return 1;
}

static int word(const char *name)
{
    return tok.kind == NAME && matches(tok, name) && take(NAME);
}

static void expect(int kind)
{
    if (take(kind)) return;
    char message[] = "expected '?'";
    message[10] = kind;
    error(message);
}

static struct token identifier(void)
{
    static const char *const reserved[] = {
        "int", "void", "if", "else", "while", "for", "break", "continue", "return"
    };
    struct token id = tok;
    if (id.kind != NAME) error("expected identifier");
    for (unsigned i = 0; i < sizeof(reserved) / sizeof(*reserved); ++i)
        if (matches(id, reserved[i])) error("expected identifier");
    next();
    return id;
}

/* The position-independent runtime is assembled with cc itself. Only
 * these bytes go into the output, with no host addresses or relocations. */
#define STRINGIFY_(x) #x
#define STRINGIFY(x) STRINGIFY_(x)
extern const unsigned char rt_start[], rt_end[], rt_number[], rt_div[], rt_error[];
__asm__(
    ".pushsection .rodata.vibecc,\"a\",@progbits\n"
    "rt_start:\n"
    /* EAX value, EBX radix (0 for signed decimal). Build digits backwards. */
    "rt_number:\n"
    "sub $16,%rsp; lea 16(%rsp),%rsi; xor %ecx,%ecx; xor %r8d,%r8d\n"
    "test %ebx,%ebx; jnz 1f; mov $10,%ebx; test %eax,%eax; jns 1f\n"
    "neg %eax; inc %r8d\n"
    "1: xor %edx,%edx; div %ebx; add $48,%edx; cmp $57,%edx; jbe 2f\n"
    "add $39,%edx\n"
    "2: dec %rsi; mov %dl,(%rsi); inc %ecx; test %eax,%eax; jnz 1b\n"
    "test %r8d,%r8d; jz 3f; dec %rsi; movb $45,(%rsi); inc %ecx\n"
    "3: mov %ecx,%edx; mov $1,%edi; mov $" STRINGIFY(VIBE_WRITE) ",%eax\n"
    "int $0x80; add $16,%rsp; ret\n"
    /* Widen before division so INT_MIN / -1 wraps without a CPU fault. */
    "rt_div:\n"
    "test %ecx,%ecx; jz rt_error; movslq %eax,%rax; movslq %ecx,%rcx\n"
    "cqto; idivq %rcx; ret\n"
    "rt_error:\n"
    "mov $70,%edi; mov $" STRINGIFY(VIBE_EXIT) ",%eax; int $0x80; ud2\n"
    "rt_end:\n"
    ".popsection\n"
);

static void emit(const unsigned char *data, unsigned n)
{
    if (n > sizeof(image) - pc) error("executable would exceed 64 KiB");
    for (unsigned i = 0; i < n; i++) image[pc++] = data[i];
}

#define op(...) emit((const unsigned char[]){__VA_ARGS__}, sizeof((const unsigned char[]){__VA_ARGS__}))

static void patch(unsigned at, unsigned value)
{
    for (unsigned i = 0; i < 4; ++i) image[at + i] = value >> (8 * i);
}

static void immediate(unsigned value)
{
    if (sizeof(image) - pc < 4) error("executable would exceed 64 KiB");
    patch(pc, value);
    pc += 4;
}

static void constant(unsigned value) { op(0xb8); immediate(value); } /* mov eax, imm */
static void syscall(unsigned code) { constant(code); op(0xcd,0x80); }
static void link(unsigned at, unsigned to) { patch(at, to - at - 4); }
static void resolve(unsigned at) { link(at, pc); }

static unsigned jump(void)
{
    op(0xe9); immediate(0);
    return pc - 4;
}

static unsigned test_jump(int nonzero)
{
    op(0x85,0xc0,0x0f,nonzero ? 0x85 : 0x84);  /* test eax,eax; jne / je */
    immediate(0);
    return pc - 4;
}

static void call(unsigned dest)
{
    op(0xe8); immediate(dest - pc - 4);
}

static unsigned runtime(const unsigned char *label)
{
    return HEADER + (unsigned long)label - (unsigned long)rt_start;
}

static unsigned literal(const unsigned char *bytes, unsigned n)
{
    unsigned skip = jump();
    unsigned address = BASE + pc;
    emit(bytes, n);
    resolve(skip);
    return address;
}

static unsigned string(unsigned char *buf)
{
    if (tok.kind != STRING) error("expected string literal");
    const char *p = tok.s + 1;
    unsigned n = 0;
    while (*p != '"') {
#ifdef VIBE_LANG
        if (n == VIBE_IO_MAX) error("literal exceeds 64 KiB");
#endif
        buf[n++] = escaped(&p);
    }
    buf[n] = 0;
    next();
    return n;
}

static unsigned char text[VIBE_IO_MAX + 1];

static unsigned path_literal(void)
{
    unsigned n = string(text);
    if (!n || n >= VIBE_PATH_MAX) error("invalid path length");
    for (unsigned i = 0; i < n; ++i) if (!text[i]) error("NUL in file path");
    return literal(text, n + 1);
}

static void output(const unsigned char *s, unsigned length)
{
    if (!length) return;
    unsigned ptr = literal(s, length);
    op(0xbf); immediate(1);  /* edi = stdout */
    op(0xbe); immediate(ptr);
    op(0xba); immediate(length);
    syscall(VIBE_WRITE);
}

static void number(unsigned base)
{
    op(0xbb); immediate(base);
    call(runtime(rt_number));
}

static void put_char(void)
{
    op(0x50,0x48,0x89,0xe6); /* push rax; mov rsi,rsp */
    op(0xbf); immediate(1);
    op(0xba); immediate(1);
    syscall(VIBE_WRITE);
    op(0x58);
}

/* Private calling convention: caller pushes argument values from left to
 * right. Callee releases them with RET imm16. Locals use negative RBP
 * offsets, arguments positive ones. Only RBP and call depth R12 survive. */
struct variable { struct token name; int slot; };
struct function { struct token name; unsigned address, args; };
static struct variable vars[MAX_VARS];
static struct function funcs[MAX_FUNCS];
static unsigned nvars, scope, nfuncs;

static int lookup(struct token id)
{
    for (unsigned i = nvars; i; --i)
        if (same(vars[i - 1].name, id)) return vars[i - 1].slot;
    tok = id;
    error("undeclared variable");
}

static int declare(struct token id)
{
    if (nvars == MAX_VARS) error("too many active variables");
    for (unsigned i = scope; i < nvars; i++)
        if (same(vars[i].name, id)) error("duplicate variable");
    int slot = -4 * ((int)nvars + 1);
    vars[nvars++] = (struct variable){id, slot};
    return slot;
}

static void load(int slot)  { op(0x8b,0x85); immediate(slot); }
static void store(int slot) { op(0x89,0x85); immediate(slot); }

static void expression(void);

static int canvas_opcode(struct token id)
{
    static const struct { const char *name; int op; } calls[] = {
        {"canvas", VIBE_CANVAS_OPEN}, {"color", VIBE_CANVAS_COLOR},
        {"rect", VIBE_CANVAS_RECT}, {"circle", VIBE_CANVAS_CIRCLE},
        {"text", VIBE_CANVAS_TEXT}, {"show", VIBE_CANVAS_SHOW},
        {"key", VIBE_CANVAS_KEY}, {"click", VIBE_CANVAS_CLICK},
        {"mouse_x", VIBE_CANVAS_MOUSE_X}, {"mouse_y", VIBE_CANVAS_MOUSE_Y},
        {"ui_begin", VIBE_UI_BEGIN}, {"ui_label", VIBE_UI_LABEL},
        {"ui_button", VIBE_UI_BUTTON}, {"ui_check", VIBE_UI_CHECK},
        {"ui_slider", VIBE_UI_SLIDER}, {"ui_progress", VIBE_UI_PROGRESS},
        {"ui_row", VIBE_UI_ROW}, {"ui_end", VIBE_UI_END}
    };
    if (id.n > 5 && matches((struct token){.s = id.s, .n = 5}, "vibe_")) {
        id.s += 5;
        id.n -= 5;
    }
    for (unsigned i = 0; i < sizeof(calls) / sizeof(*calls); i++)
        if (matches(id, calls[i].name)) return calls[i].op;
    return -1;
}

static unsigned canvas_text_literal(void)
{
    unsigned bytes = string(text);
    if (bytes > VIBE_CANVAS_TEXT_MAX) error("canvas text exceeds 80 bytes");
    for (unsigned i = 0; i < bytes; ++i)
        if (text[i] < 32 || text[i] > 126) error("canvas text requires printable ASCII");
    return literal(text, bytes + 1);
}

static void ui_call(int code)
{
    unsigned address = 0;
    if (code == VIBE_UI_BEGIN || code == VIBE_UI_LABEL || code == VIBE_UI_BUTTON ||
        code == VIBE_UI_CHECK || code == VIBE_UI_SLIDER)
        address = canvas_text_literal();
    if (code == VIBE_UI_CHECK || code == VIBE_UI_SLIDER ||
        code == VIBE_UI_PROGRESS || code == VIBE_UI_ROW) {
        if (address) expect(',');
        expression();
        op(0x89,0xc6); /* mov esi,eax, preserving the signed i32 bit pattern */
    } else op(0x31,0xf6); /* xor esi,esi */
    expect(')');
    /* A nested argument may have made a syscall. Load its label last. */
    op(0x31,0xd2); /* xor edx,edx */
    op(0xb9); immediate(address);
    op(0xbf); immediate(code);
    syscall(VIBE_CANVAS);
#ifdef VIBE_LANG
    /* Typed calls keep the result within the boolean or slider domain
     * even if the window has closed. C callers get the raw status. */
    if (code == VIBE_UI_BUTTON || code == VIBE_UI_CHECK || code == VIBE_UI_SLIDER)
        op(0x85,0xc0,0x0f,0x48,0xc2); /* test eax,eax; cmovs eax,edx (zero) */
#endif
}

static void canvas_call(int code)
{
    unsigned invalid = 0;
    if (code == VIBE_CANVAS_COLOR) {
        expression();
        op(0x89,0xc6); /* mov esi,eax */
    } else if (code == VIBE_CANVAS_RECT || code == VIBE_CANVAS_CIRCLE ||
               code == VIBE_CANVAS_TEXT) {
        /* Preserve x and y across nested calls in the remaining arguments. */
        expression(); op(0x50);
        expect(',');
        expression(); op(0x50);
        expect(',');
        if (code == VIBE_CANVAS_TEXT) {
            unsigned address = canvas_text_literal();
            op(0xb9); immediate(address); /* mov ecx, address */
        } else {
            expression();
            if (code == VIBE_CANVAS_RECT) {
                op(0x50);
                expect(',');
                expression();
                op(0x59); /* width in ECX, height in EAX */
            } else op(0x89,0xc1); /* mov ecx,eax (radius) */
        }
        op(0x5a,0x5e,0x89,0xd2,0x89,0xf6); /* pop rdx,rsi; zero extend y,x */
        if (code == VIBE_CANVAS_RECT) {
            /* Reject dimensions outside 0..65535 before packing, just as
             * vibe_rect does. No oversized width can change the height. */
            op(0x89,0xcb,0x09,0xc3,0xc1,0xeb,16,0x0f,0x85); /* (w | h) >> 16 */
            immediate(0);
            invalid = pc - 4;
            op(0xc1,0xe0,16,0x09,0xc1); /* ecx = w | (h << 16) */
        }
    }
    expect(')');
    op(0xbf); immediate(code);
    syscall(VIBE_CANVAS);
    if (invalid) {
        unsigned done = jump();
        resolve(invalid);
        constant(-VIBE_EINVAL);
        resolve(done);
    }
}

static void invoke(struct token id)
{
#ifdef VIBE_LANG
    if (lang_invoke(id)) return;
#endif
    int code = canvas_opcode(id);
    if (code >= VIBE_UI_BEGIN) {
        ui_call(code);
    } else if (code >= 0) {
        canvas_call(code);
    } else if (matches(id, "vibe_clock_ms")) {
        expect(')');
        syscall(VIBE_CLOCK_MS);
    } else if (matches(id, "vibe_sleep") || matches(id, "vibe_exit")) {
        expression();
        expect(')');
        op(0x89,0xc7);  /* mov edi,eax */
        syscall(matches(id, "vibe_exit") ? VIBE_EXIT : VIBE_SLEEP);
    } else if (matches(id, "vibe_file_size")) {
        unsigned ptr = path_literal();
        expect(')');
        op(0xbf); immediate(ptr);
        syscall(VIBE_FILE_SIZE);
    } else if (matches(id, "read_byte")) {
        unsigned ptr = path_literal();
        expect(',');
        expression();
        expect(')');
        op(0x89,0xc1,0x6a,0,0x48,0x89,0xe6); /* ecx=offset; push 0; rsi=rsp */
        op(0xbf); immediate(ptr);
        op(0xba); immediate(1);
        syscall(VIBE_PREAD_FILE);
        op(0x59,0x83,0xf8,1,0x74,5); /* pop rcx; cmp eax,1; je success */
        op(0xb9); immediate(~0u);
        op(0x89,0xc8);
    } else {
        unsigned i = 0;
        while (i < nfuncs && !same(id, funcs[i].name)) i++;
        if (i == nfuncs) { tok = id; error("function must be defined before use"); }
        unsigned n = 0;
        if (tok.kind != ')') do {
            if (++n > MAX_ARGS) error("too many arguments");
            expression();
            op(0x50);
        } while (take(','));
        if (n != funcs[i].args) error("wrong argument count");
        expect(')');
        call(funcs[i].address);
    }
}

static void increment(int slot, int kind, int postfix)
{
    load(slot);
    if (postfix) op(0x50);
    op(0xff,kind == INC ? 0xc0 : 0xc8);
    store(slot);
    if (postfix) op(0x58);
}

static void unary(void)
{
    descend();
    struct token t = tok;
    if (take(NUM)) constant(t.value);
    else if (take('(')) {
        expression();
        expect(')');
    } else if (take(NAME)) {
        if (take('(')) invoke(t);
        else {
            int slot = lookup(t);
            int kind = tok.kind;
            if (take(INC) || take(DEC)) increment(slot, kind, 1);
            else load(slot);
        }
    } else if (take(INC) || take(DEC)) {
        increment(lookup(identifier()), t.kind, 0);
    } else if (take('-') || take('+') || take('~') || take('!')) {
        unary();
        if (t.kind == '-') op(0xf7,0xd8);
        if (t.kind == '~') op(0xf7,0xd0);
        if (t.kind == '!') op(0x85,0xc0,0x0f,0x94,0xc0,0x0f,0xb6,0xc0);
    } else error("expected expression");
    depth--;
}

static int precedence(int kind)
{
    switch (kind) {
    case OR: return 1;
    case AND: return 2;
    case '|': return 3;
    case '^': return 4;
    case '&': return 5;
    case EQ: case NE: return 6;
    case '<': case '>': case LE: case GE: return 7;
    case SHL: case SHR: return 8;
    case '+': case '-': return 9;
    case '*': case '/': case '%': return 10;
    default: return 0;
    }
}

static void arithmetic(int kind)
{
    op(0x89,0xc1,0x58); /* mov ecx,eax; pop rax */
    switch (kind) {
    case '+': case ADD_EQ: op(0x01,0xc8); break;
    case '-': case SUB_EQ: op(0x29,0xc8); break;
    case '*': case MUL_EQ: op(0x0f,0xaf,0xc1); break;
    case '/': case DIV_EQ: call(runtime(rt_div)); break;
    case '%': case MOD_EQ: call(runtime(rt_div)); op(0x89,0xd0); break;
    case SHL: op(0xd3,0xe0); break;
    case SHR: op(0xd3,0xf8); break;
    case '&': op(0x21,0xc8); break;
    case '|': op(0x09,0xc8); break;
    case '^': op(0x31,0xc8); break;
    default: {
        unsigned set = kind == EQ ? 0x94 : kind == NE ? 0x95 :
            kind == '<' ? 0x9c : kind == '>' ? 0x9f : kind == LE ? 0x9e : 0x9d;
        op(0x39,0xc8,0x0f,set,0xc0,0x0f,0xb6,0xc0); /* cmp; setcc; movzx */
    }
    }
}

static void binary(int min)
{
    descend();
    unary();
    while (precedence(tok.kind) >= min) {
        int kind = tok.kind;
        next();
        if (kind == AND || kind == OR) {
            unsigned skip = test_jump(kind == OR);
            binary(precedence(kind) + 1);
            resolve(skip);
            op(0x85,0xc0,0x0f,0x95,0xc0,0x0f,0xb6,0xc0); /* eax = !!eax */
        } else {
            op(0x50);
            binary(precedence(kind) + 1);
            arithmetic(kind);
        }
    }
    depth--;
}

static void expression(void)
{
    descend();
    /* Look one token ahead for a bare variable on the left of assignment. */
    if (tok.kind == NAME) {
        struct token id = tok;
        next();
        int kind = tok.kind;
        if (kind == '=' || (kind >= ADD_EQ && kind <= MOD_EQ)) {
            int slot = lookup(id);
            next();
            if (kind != '=') { load(slot); op(0x50); }
            expression();
            if (kind != '=') arithmetic(kind);
            store(slot);
            depth--;
            return;
        }
        tok = id;
        cursor = id.s + id.n;
        line = id.line;
    }
    binary(1);
    depth--;
}

/* Formatting uses a separate buffer: arguments may themselves contain
 * string literals, for instance read_byte("/bin/cc", 0). */
static void formatted_output(void)
{
    static unsigned char format[VIBE_IO_MAX + 1];
    unsigned n = string(format);
    unsigned start = 0;
    for (unsigned i = 0; i < n; ++i) {
        if (format[i] != '%') continue;
        output(format + start, i - start);
        if (++i == n) error("incomplete printf format");
        int spec = format[i];
        if (spec == '%') output(format + i, 1);
        else {
            if (spec != 'd' && spec != 'i' && spec != 'u' && spec != 'x' &&
                spec != 'c' && spec != 's') error("unsupported printf format");
            expect(',');
            if (spec == 's') {
                unsigned bytes = string(text);
                output(text, bytes);
            } else {
                expression();
                if (spec == 'c') put_char();
                else number(spec == 'x' ? 16 : spec == 'u' ? 10 : 0);
            }
        }
        start = i + 1;
    }
    output(format + start, n - start);
}

static int printing(void)
{
    struct token id = tok;
    if (!word("printf") && !word("print") && !word("puts") && !word("putchar") &&
        !word("vibe_print") && !word("vibe_print_uint")) return 0;
    expect('(');
    if (matches(id, "printf")) formatted_output();
    else if (matches(id, "puts") || matches(id, "vibe_print") ||
             (matches(id, "print") && tok.kind == STRING)) {
        unsigned n = string(text);
        output(text, n);
    } else {
        expression();
        if (matches(id, "putchar")) put_char();
        else number(matches(id, "vibe_print_uint") ? 10 : 0);
    }
    if (matches(id, "puts") || matches(id, "print")) output((const unsigned char *)"\n", 1);
    expect(')');
    expect(';');
    return 1;
}

static void declaration(void)
{
    do {
        int slot = declare(identifier());
        if (take('=')) expression();
        else constant(0);
        store(slot);
    } while (take(','));
    expect(';');
}

static void finish_function(void)
{
    unsigned args = funcs[nfuncs - 1].args;
    op(0x41,0xff,0xcc,0xc9,0xc2,8 * args,0); /* dec r12d; leave; ret 8*args */
}

static void statement(void);

static void block(void)
{
    expect('{');
    while (!take('}')) {
        if (tok.kind == END) error("expected '}'");
        if (word("int")) declaration();
        else statement();
    }
}

static struct loop {
    unsigned update, leave;
} loop;

/* Emit the increment before the body, with a branch over it. Breaks go
 * through the common exit jump, so each loop needs only one exit fixup. */
static void iteration(int is_for)
{
    struct loop outer = loop;
    expect('(');
    if (is_for) {
        if (word("int")) declaration();
        else if (!take(';')) { expression(); expect(';'); }
    }
    unsigned top = pc;
    if (is_for && tok.kind == ';') constant(1);
    else expression();
    unsigned body = test_jump(1);
    loop.leave = pc;
    unsigned exit_jump = jump();
    loop.update = top;
    if (is_for) {
        expect(';');
        loop.update = pc;
        if (tok.kind != ')') expression();
        link(jump(), top);
    }
    expect(')');
    resolve(body);
    statement();
    link(jump(), loop.update);
    resolve(exit_jump);
    loop = outer;
}

static void statement(void)
{
    descend();
    unsigned outer = scope;
    scope = nvars;
    if (tok.kind == '{') block();
    else if (word("if")) {
        expect('(');
        expression();
        expect(')');
        unsigned skip = test_jump(0);
        statement();
        if (word("else")) {
            unsigned end = jump();
            resolve(skip);
            statement();
            resolve(end);
        } else resolve(skip);
    } else if (word("while")) iteration(0);
    else if (word("for")) iteration(1);
    else if (word("break")) {
        if (!loop.leave) error("break outside loop");
        link(jump(), loop.leave);
        expect(';');
    } else if (word("continue")) {
        if (!loop.update) error("continue outside loop");
        link(jump(), loop.update);
        expect(';');
    } else if (word("return")) {
        expression();
        expect(';');
        finish_function();
    } else if (!take(';') && !printing()) {
        expression();
        expect(';');
    }
    nvars = scope;
    scope = outer;
    depth--;
}

static void function(void)
{
    if (!word("int")) error("expected int function definition");
    struct token name = identifier();
    if (nfuncs == MAX_FUNCS) error("too many functions");
    for (unsigned i = 0; i < nfuncs; ++i)
        if (same(name, funcs[i].name)) error("duplicate function");
    expect('(');
    nvars = scope = 0;
    if (tok.kind != ')' && !word("void")) do {
        if (!word("int")) error("expected int parameter");
        if (nvars == MAX_ARGS) error("too many parameters");
        declare(identifier());
    } while (take(','));
    expect(')');
    if (matches(name, "main") && nvars) error("main takes no arguments");
    for (unsigned i = 0; i < nvars; ++i) vars[i].slot = 16 + 8 * (nvars - i - 1);
    funcs[nfuncs++] = (struct function){name, pc, nvars};

    /* Cap recursion before reserving locals. Each active frame uses at
     * most 512 local bytes plus bounded expression and argument spills. */
    op(0x41,0xff,0xc4,0x41,0x81,0xfc); immediate(MAX_CALLS); /* inc r12d; cmp */
    op(0x0f,0x87); immediate(runtime(rt_error) - pc - 4);   /* ja rt_error */
    op(0x55,0x48,0x89,0xe5,0x48,0x81,0xec); immediate(MAX_VARS * 4);
    block();
    constant(0);
    finish_function();
}

static void compile(void)
{
    next();
    emit(rt_start, runtime(rt_end) - HEADER);
#ifdef VIBE_LANG
    lang_emit_runtime();
#endif
    unsigned entry = pc;
    op(0x45,0x31,0xe4); /* xor r12d,r12d */
#ifdef VIBE_LANG
    op(0x45,0x31,0xed); /* xor r13d,r13d (allocated Buffer count) */
#endif
    unsigned main_call = pc;
    call(0);
    op(0x89,0xc7);
    syscall(VIBE_EXIT);
    op(0x0f,0x0b);

    while (tok.kind != END) function();
    unsigned i = 0;
    while (i < nfuncs && !matches(funcs[i].name, "main")) i++;
    if (i == nfuncs) error("missing int main(void)");
    link(main_call + 1, funcs[i].address);

    /* Fixed little-endian ELF64 header and one executable, read-only
     * PT_LOAD. The kernel provides a separate, non-executable stack. */
    patch(0, 0x464c457f);
    patch(4, 0x00010102);
    patch(16, (62u << 16) | 2);  /* EM_X86_64, ET_EXEC */
    patch(20, 1);
    patch(24, BASE + entry);
    patch(32, 64);
    patch(52, (56u << 16) | 64); /* e_phentsize, e_ehsize */
    patch(56, 1);
    patch(64, 1);                 /* PT_LOAD */
    patch(68, 5);                 /* PF_R | PF_X */
    patch(80, BASE);
    patch(88, BASE);
    patch(96, pc);
    patch(104, pc);
    patch(112, 4096);
}

#ifndef VIBE_LANG
static int failure(const char *message)
{
    vibe_print("cc: ");
    vibe_print(message);
    vibe_print("\n");
    return 1;
}

int main(int argc, char **argv)
{
    if (argc != 3) return failure("usage: run cc source.c /home/user/program");
    long size = vibe_read_file(argv[1], source, VIBE_IO_MAX);
    if (size == -VIBE_ENOSPC) return failure("source exceeds 64 KiB");
    if (size < 0) return failure("cannot read source");
    for (long i = 0; i < size; ++i)
        if (!source[i]) return failure("NUL byte in source");
    compile();
    long written = vibe_save_file(argv[2], image, pc);
    if (written == -VIBE_EEXIST) return failure("output already exists");
    if (written == -VIBE_EACCES) return failure("output must be under /home/user");
    if (written != (long)pc) return failure("cannot save output");
    vibe_print("cc: wrote ");
    vibe_print(argv[2]);
    vibe_print(" (");
    vibe_print_uint(pc);
    vibe_print(" bytes)\n");
    return 0;
}
#endif
