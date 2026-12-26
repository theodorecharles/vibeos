#define VIBE_LANG 1
#include "lang/backend.h"

/* Vibe 0.1 native compiler frontend.
 *
 * Parses, type-checks, and ownership/borrow-checks Vibe 0.1 source code,
 * then lowers checked functions into cc.c's in-memory C-subset buffer
 * (`source[]`) and invokes cc.c's `compile()` to emit a static x86-64
 * VibeOS ELF64 binary into `image[0..pc]`.
 */

enum {
    V_MAX_DEPTH = 64,
    V_MAX_CONSTS = 64,
    V_MAX_ENUMS = 16,
    V_MAX_VARIANTS = 16,
    V_MAX_FMT_ARGS = 32
};

enum {
    VT_END = 256,
    VT_NAME,
    VT_NUM,
    VT_STRING,
    VT_ARROW,      /* -> */
    VT_FAT_ARROW,  /* => */
    VT_COLON2,     /* :: */
    VT_DOTDOT,     /* .. */
    VT_EQ,         /* == */
    VT_NE,         /* != */
    VT_LE,         /* <= */
    VT_GE,         /* >= */
    VT_AND,        /* && */
    VT_OR,         /* || */
    VT_SHL,        /* << */
    VT_SHR,        /* >> */
    VT_ADD_EQ,     /* += */
    VT_SUB_EQ,     /* -= */
    VT_MUL_EQ,     /* *= */
    VT_DIV_EQ,     /* /= */
    VT_MOD_EQ      /* %= */
};

enum v_type {
    TY_UNIT = 0,
    TY_I32,
    TY_BOOL,
    TY_BUFFER,
    TY_REF_BUF,
    TY_MUT_REF_BUF,
    TY_ENUM_BASE
};

struct v_tok {
    const char *s;
    unsigned n, line, value;
    int kind;
};

struct v_lex_state {
    struct v_tok tok;
    const char *cursor;
    unsigned line;
};

struct v_var {
    struct v_tok name;
    unsigned cname;
    int type;
    unsigned scope_depth;
    unsigned loop_depth;
    unsigned char is_mut;
    unsigned char moved;
    int borrow_target;
    unsigned char borrow_mut;
    unsigned shared_borrows;
    unsigned mut_borrows;
};

struct v_func {
    struct v_tok name;
    unsigned cname;
    int is_main;
    int ret_type;
    unsigned nparams;
    int param_types[MAX_ARGS];
};

struct v_const {
    struct v_tok name;
    int type;
    unsigned value;
    unsigned scope_depth;
};

struct v_enum {
    struct v_tok name;
    struct v_tok variants[V_MAX_VARIANTS];
    int values[V_MAX_VARIANTS];
    unsigned nvariants;
};

struct v_expr {
    int type;
    int borrow_target;
    int borrow_mut;
};

static char v_input[VIBE_IO_MAX + 2];
static unsigned char v_strbuf[VIBE_IO_MAX + 2];
static unsigned char v_fmt_buf[VIBE_IO_MAX + 2];

static struct v_tok v_tok;
static const char *v_cursor;
static unsigned v_line;
static unsigned v_depth;
static unsigned v_loop_depth;
static unsigned v_loop_breaks;
static unsigned v_scope_depth;
static unsigned v_scope_start;
static int v_cur_ret_type;

static struct v_var v_vars[MAX_VARS];
static unsigned v_nvars;

static struct v_func v_funcs[MAX_FUNCS];
static unsigned v_nfuncs;

static struct v_const v_consts[V_MAX_CONSTS];
static unsigned v_nconsts;

static struct v_enum v_enums[V_MAX_ENUMS];
static unsigned v_nenums;

static unsigned v_out_len;
static unsigned v_emit_line;
static unsigned v_next_cname;
static unsigned v_next_tmp;

/* ---------- Freestanding utility helpers ---------- */

static unsigned v_strlen(const char *s)
{
    unsigned n = 0;
    while (s[n]) ++n;
    return n;
}

static int v_streq(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

static char v_lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c + ('a' - 'A')) : c;
}

static int v_starts_with_ci(const char *s, const char *prefix)
{
    while (*prefix) {
        if (v_lower(*s++) != v_lower(*prefix++)) return 0;
    }
    return 1;
}

static void v_memcpy(void *dst, const void *src, unsigned n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    for (unsigned i = 0; i < n; ++i) d[i] = s[i];
}

static void v_memmove(void *dst, const void *src, unsigned n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;
    if (d < s) {
        for (unsigned i = 0; i < n; ++i) d[i] = s[i];
    } else if (d > s) {
        for (unsigned i = n; i; --i) d[i - 1] = s[i - 1];
    }
}

static int v_fail(const char *msg)
{
    vibe_print("vibe: ");
    vibe_print(msg);
    vibe_print("\n");
    return 1;
}

static __attribute__((noreturn)) void v_error(unsigned ln, const char *msg)
{
    vibe_print("vibe: line ");
    vibe_print_uint(ln ? ln : 1);
    vibe_print(": ");
    vibe_print(msg);
    vibe_print("\n");
    vibe_exit(1);
}

static void v_descend(void)
{
    if (++v_depth > V_MAX_DEPTH) v_error(v_tok.line, "nesting limit exceeded");
}

static int v_matches(struct v_tok t, const char *s)
{
    unsigned i = 0;
    while (i < t.n && s[i] && t.s[i] == s[i]) ++i;
    return i == t.n && !s[i];
}

static int v_same(struct v_tok a, struct v_tok b)
{
    if (a.n != b.n) return 0;
    for (unsigned i = 0; i < a.n; ++i)
        if (a.s[i] != b.s[i]) return 0;
    return 1;
}

/* ---------- Lowered C-subset emitter into cc.c's source[] ---------- */

static void v_emit_ch(char c)
{
    if (v_out_len + 2 >= sizeof(source))
        v_error(v_tok.line, "program exceeds 64 KiB executable limit");
    source[v_out_len++] = c;
}

static void v_emit_str(const char *s)
{
    while (*s) v_emit_ch(*s++);
}

static void v_emit_u32(unsigned n)
{
    char buf[16];
    unsigned len = 0;
    do {
        buf[len++] = (char)('0' + (n % 10));
        n /= 10;
    } while (n);
    while (len) v_emit_ch(buf[--len]);
}

static void v_emit_i32_val(unsigned val)
{
    if (val == 0x80000000u) {
        v_emit_str("(-2147483647 - 1)");
    } else if ((int)val < 0) {
        v_emit_str("- ");
        v_emit_u32(0u - val);
    } else {
        v_emit_u32(val);
    }
}

static void v_emit_insert(unsigned pos, const char *s)
{
    unsigned add = v_strlen(s);
    if (v_out_len + add + 2 >= sizeof(source))
        v_error(v_tok.line, "program exceeds 64 KiB executable limit");
    v_memmove(source + pos + add, source + pos, v_out_len - pos);
    v_memcpy(source + pos, s, add);
    v_out_len += add;
}

static void v_sync_line(unsigned target_line)
{
    while (v_emit_line < target_line) {
        v_emit_ch('\n');
        v_emit_line++;
    }
}

static void v_emit_var(unsigned cname)
{
    v_emit_ch('v');
    v_emit_u32(cname);
}

static void v_emit_tmp(unsigned tid)
{
    v_emit_ch('t');
    v_emit_u32(tid);
}

static void v_emit_c_str(const unsigned char *bytes, unsigned len)
{
    static const char hex[] = "0123456789abcdef";
    v_emit_ch('"');
    for (unsigned i = 0; i < len; ++i) {
        unsigned char c = bytes[i];
        if (c == '\\') v_emit_str("\\\\");
        else if (c == '"') v_emit_str("\\\"");
        else if (c == '\n') v_emit_str("\\n");
        else if (c == '\r') v_emit_str("\\r");
        else if (c == '\t') v_emit_str("\\t");
        else if (c == 0) v_emit_str("\\0");
        else if (c < 32 || c > 126) {
            v_emit_str("\\x");
            v_emit_ch(hex[c >> 4]);
            v_emit_ch(hex[c & 15]);
        } else {
            v_emit_ch((char)c);
        }
    }
    v_emit_ch('"');
}

/* ---------- Vibe Lexer ---------- */

static int v_alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int v_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 16;
}

static unsigned v_escaped(const char **ptr, unsigned ln)
{
    const char *p = *ptr;
    unsigned c = (unsigned char)*p++;
    if (c == '\\') {
        if (!*p) v_error(ln, "unterminated escape sequence");
        switch (*p++) {
        case 'n': c = '\n'; break;
        case 'r': c = '\r'; break;
        case 't': c = '\t'; break;
        case '0': c = 0; break;
        case '"': case '\'': case '\\': c = (unsigned char)p[-1]; break;
        case 'x':
            if (v_digit(p[0]) == 16 || v_digit(p[1]) == 16)
                v_error(ln, "expected two hex digits after \\x");
            c = (unsigned)(v_digit(p[0]) * 16 + v_digit(p[1]));
            p += 2;
            break;
        default:
            v_error(ln, "unknown escape sequence");
        }
    }
    *ptr = p;
    return c;
}

static void v_next(void)
{
    static const struct { char a, b; int kind; } pairs[] = {
        {'-', '>', VT_ARROW}, {'=', '>', VT_FAT_ARROW},
        {':', ':', VT_COLON2}, {'.', '.', VT_DOTDOT},
        {'=', '=', VT_EQ}, {'!', '=', VT_NE},
        {'<', '=', VT_LE}, {'>', '=', VT_GE},
        {'&', '&', VT_AND}, {'|', '|', VT_OR},
        {'<', '<', VT_SHL}, {'>', '>', VT_SHR},
        {'+', '=', VT_ADD_EQ}, {'-', '=', VT_SUB_EQ},
        {'*', '=', VT_MUL_EQ}, {'/', '=', VT_DIV_EQ},
        {'%', '=', VT_MOD_EQ}
    };
    const char *p = v_cursor;
    for (;;) {
        while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') {
            if (*p++ == '\n') ++v_line;
        }
        v_tok = (struct v_tok){ .s = p, .n = 0, .line = v_line, .value = 0, .kind = 0 };
        if (p[0] == '/' && p[1] == '/') {
            while (*p && *p != '\n') ++p;
        } else if (p[0] == '/' && p[1] == '*') {
            p += 2;
            while (*p && !(p[0] == '*' && p[1] == '/')) {
                if (*p++ == '\n') ++v_line;
            }
            if (!*p) v_error(v_tok.line, "unterminated comment");
            p += 2;
        } else {
            break;
        }
    }
    if (!*p) {
        v_tok.kind = VT_END;
    } else if (v_alpha(*p)) {
        v_tok.kind = VT_NAME;
        do ++p; while (v_alpha(*p) || v_digit(*p) < 10);
    } else if (v_digit(*p) < 10) {
        v_tok.kind = VT_NUM;
        unsigned base = 10;
        if (*p == '0' && (p[1] == 'x' || p[1] == 'X')) {
            p += 2;
            base = 16;
            if (v_digit(*p) == 16) v_error(v_tok.line, "expected hexadecimal digits");
        }
        while ((unsigned)v_digit(*p) < base || *p == '_') {
            if (*p == '_') { ++p; continue; }
            unsigned d = (unsigned)v_digit(*p++);
            if (v_tok.value > (~0u - d) / base)
                v_error(v_tok.line, "integer literal exceeds 32 bits");
            v_tok.value = v_tok.value * base + d;
        }
        if (v_alpha(*p)) v_error(v_tok.line, "invalid integer literal");
    } else if (*p == '\'') {
        v_tok.kind = VT_NUM;
        ++p;
        if (!*p || *p == '\'' || *p == '\n' || *p == '\r')
            v_error(v_tok.line, "expected character literal");
        v_tok.value = v_escaped(&p, v_tok.line);
        if (*p++ != '\'') v_error(v_tok.line, "expected closing single quote");
    } else if (*p == '"') {
        v_tok.kind = VT_STRING;
        ++p;
        while (*p && *p != '"') {
            if (*p == '\n' || *p == '\r')
                v_error(v_tok.line, "line break in string literal");
            v_escaped(&p, v_tok.line);
        }
        if (!*p) v_error(v_tok.line, "unterminated string literal");
        ++p;
    } else {
        v_tok.kind = (unsigned char)*p++;
        for (unsigned i = 0; i < sizeof(pairs) / sizeof(*pairs); ++i) {
            if (v_tok.kind == pairs[i].a && *p == pairs[i].b) {
                v_tok.kind = pairs[i].kind;
                ++p;
                break;
            }
        }
    }
    v_tok.n = (unsigned)(p - v_tok.s);
    v_cursor = p;
}

static struct v_lex_state v_save_lex(void)
{
    return (struct v_lex_state){ v_tok, v_cursor, v_line };
}

static void v_restore_lex(struct v_lex_state st)
{
    v_tok = st.tok;
    v_cursor = st.cursor;
    v_line = st.line;
}

static int v_take(int kind)
{
    if (v_tok.kind != kind) return 0;
    v_next();
    return 1;
}

static int v_word(const char *name)
{
    return v_tok.kind == VT_NAME && v_matches(v_tok, name) && v_take(VT_NAME);
}

static void v_expect(int kind)
{
    if (v_take(kind)) return;
    if (kind == VT_ARROW) v_error(v_tok.line, "expected '->'");
    if (kind == VT_FAT_ARROW) v_error(v_tok.line, "expected '=>'");
    if (kind == VT_COLON2) v_error(v_tok.line, "expected '::'");
    if (kind == VT_DOTDOT) v_error(v_tok.line, "expected '..'");
    char msg[] = "expected '?'";
    msg[10] = (char)kind;
    v_error(v_tok.line, msg);
}

static int v_is_keyword(struct v_tok id)
{
    static const char *const kws[] = {
        "fn", "let", "mut", "if", "else", "while", "for", "in",
        "loop", "break", "continue", "return", "true", "false",
        "const", "enum", "match", "i32", "bool", "Buffer"
    };
    for (unsigned i = 0; i < sizeof(kws) / sizeof(*kws); ++i)
        if (v_matches(id, kws[i])) return 1;
    return 0;
}

static struct v_tok v_expect_ident(void)
{
    struct v_tok id = v_tok;
    if (id.kind != VT_NAME || v_is_keyword(id))
        v_error(id.line, "expected identifier");
    v_next();
    return id;
}

static unsigned v_decode_string(struct v_tok t, unsigned char *dst, unsigned cap)
{
    if (t.kind != VT_STRING) v_error(t.line, "expected string literal");
    const char *p = t.s + 1;
    unsigned n = 0;
    while (*p != '"') {
        if (n >= cap) v_error(t.line, "string literal too long");
        dst[n++] = (unsigned char)v_escaped(&p, t.line);
    }
    dst[n] = 0;
    return n;
}

static unsigned v_parse_ascii80(unsigned char *dst)
{
    struct v_tok t = v_tok;
    if (t.kind != VT_STRING) v_error(t.line, "expected string literal");
    unsigned n = v_decode_string(t, dst, VIBE_IO_MAX);
    if (n > VIBE_CANVAS_TEXT_MAX)
        v_error(t.line, "canvas text exceeds 80 bytes");
    for (unsigned i = 0; i < n; ++i) {
        if (dst[i] < 32 || dst[i] > 126)
            v_error(t.line, "canvas text requires printable ASCII");
    }
    v_next();
    return n;
}

static unsigned v_parse_path_literal(unsigned char *dst)
{
    struct v_tok t = v_tok;
    if (t.kind != VT_STRING) v_error(t.line, "expected string literal");
    unsigned n = v_decode_string(t, dst, VIBE_IO_MAX);
    if (!n || n >= VIBE_PATH_MAX) v_error(t.line, "invalid path length");
    for (unsigned i = 0; i < n; ++i)
        if (!dst[i]) v_error(t.line, "NUL byte in file path");
    v_next();
    return n;
}

/* ---------- Symbol table & borrow helpers ---------- */

static int v_find_enum(struct v_tok id)
{
    for (unsigned i = 0; i < v_nenums; ++i)
        if (v_same(v_enums[i].name, id)) return (int)i;
    return -1;
}

static int v_find_const(struct v_tok id)
{
    for (unsigned i = v_nconsts; i; --i)
        if (v_same(v_consts[i - 1].name, id)) return (int)(i - 1);
    return -1;
}

static int v_find_var(struct v_tok id)
{
    for (unsigned i = v_nvars; i; --i)
        if (v_same(v_vars[i - 1].name, id)) return (int)(i - 1);
    return -1;
}

static int v_find_func(struct v_tok id)
{
    for (unsigned i = 0; i < v_nfuncs; ++i)
        if (v_same(v_funcs[i].name, id)) return (int)i;
    return -1;
}

static int v_is_builtin_name(struct v_tok id)
{
    static const char *const names[] = {
        "canvas", "clear", "rect", "circle", "text", "show",
        "sleep", "clock_ms", "key", "click", "mouse_x", "mouse_y",
        "file_size", "read_byte",
        "ui_begin", "ui_label", "ui_button", "ui_check",
        "ui_slider", "ui_progress", "ui_row", "ui_end",
        "print", "println"
    };
    for (unsigned i = 0; i < sizeof(names) / sizeof(*names); ++i)
        if (v_matches(id, names[i])) return 1;
    return 0;
}

static void v_release_borrow(int target, int is_mut)
{
    if (target < 0) return;
    if (is_mut) {
        if (v_vars[target].mut_borrows) v_vars[target].mut_borrows--;
    } else {
        if (v_vars[target].shared_borrows) v_vars[target].shared_borrows--;
    }
}

static void v_pop_vars(unsigned target_nvars)
{
    while (v_nvars > target_nvars) {
        --v_nvars;
        v_release_borrow(v_vars[v_nvars].borrow_target, v_vars[v_nvars].borrow_mut);
    }
}

static int v_declare_var(struct v_tok id, int type, int is_mut,
                         int borrow_target, int borrow_mut)
{
    if (v_nvars >= MAX_VARS) v_error(id.line, "too many active variables");
    for (unsigned i = v_scope_start; i < v_nvars; ++i) {
        if (v_same(v_vars[i].name, id))
            v_error(id.line, "duplicate variable in same scope");
    }
    unsigned idx = v_nvars++;
    v_vars[idx] = (struct v_var){
        .name = id,
        .cname = v_next_cname++,
        .type = type,
        .scope_depth = v_scope_depth,
        .loop_depth = v_loop_depth,
        .is_mut = (unsigned char)(is_mut ? 1 : 0),
        .moved = 0,
        .borrow_target = borrow_target,
        .borrow_mut = (unsigned char)(borrow_mut ? 1 : 0),
        .shared_borrows = 0,
        .mut_borrows = 0
    };
    return (int)idx;
}

static int v_parse_type(int for_return)
{
    unsigned ln = v_tok.line;
    if (v_take('(')) {
        v_expect(')');
        return TY_UNIT;
    }
    if (v_take('&')) {
        int is_mut = v_word("mut");
        if (!v_word("Buffer"))
            v_error(ln, "only &Buffer and &mut Buffer references are supported");
        if (for_return)
            v_error(ln, "cannot return Buffer or reference from function");
        return is_mut ? TY_MUT_REF_BUF : TY_REF_BUF;
    }
    if (v_word("i32")) return TY_I32;
    if (v_word("bool")) return TY_BOOL;
    if (v_word("Buffer")) {
        if (for_return)
            v_error(ln, "cannot return Buffer or reference from function");
        return TY_BUFFER;
    }
    if (v_tok.kind == VT_NAME) {
        int eid = v_find_enum(v_tok);
        if (eid >= 0) {
            v_next();
            return TY_ENUM_BASE + eid;
        }
    }
    v_error(ln, "expected type");
}

/* ---------- Compile-time constant expression evaluator ---------- */

struct v_cval {
    int type;
    unsigned value;
};

static struct v_cval v_const_expr(void);

static struct v_cval v_const_unary(void)
{
    v_descend();
    struct v_cval r = { TY_I32, 0 };
    unsigned ln = v_tok.line;
    if (v_tok.kind == VT_NUM) {
        r.type = TY_I32;
        r.value = v_tok.value;
        v_next();
    } else if (v_word("true")) {
        r.type = TY_BOOL;
        r.value = 1;
    } else if (v_word("false")) {
        r.type = TY_BOOL;
        r.value = 0;
    } else if (v_take('(')) {
        r = v_const_expr();
        v_expect(')');
    } else if (v_take('-')) {
        r = v_const_unary();
        if (r.type != TY_I32) v_error(ln, "unary '-' requires i32");
        r.value = 0u - r.value;
    } else if (v_take('!')) {
        r = v_const_unary();
        if (r.type == TY_BOOL) r.value = r.value ? 0u : 1u;
        else if (r.type == TY_I32) r.value = ~r.value;
        else v_error(ln, "operator '!' requires bool or i32");
    } else if (v_tok.kind == VT_NAME) {
        struct v_tok id = v_tok;
        v_next();
        if (v_take(VT_COLON2)) {
            int eid = v_find_enum(id);
            if (eid < 0) v_error(id.line, "unknown enum in constant expression");
            struct v_tok vname = v_expect_ident();
            int found = -1;
            for (unsigned i = 0; i < v_enums[eid].nvariants; ++i) {
                if (v_same(v_enums[eid].variants[i], vname)) {
                    found = (int)i;
                    break;
                }
            }
            if (found < 0) v_error(vname.line, "unknown enum variant");
            r.type = TY_ENUM_BASE + eid;
            r.value = (unsigned)v_enums[eid].values[found];
        } else {
            int cid = v_find_const(id);
            if (cid < 0) v_error(id.line, "expected constant expression");
            r.type = v_consts[cid].type;
            r.value = v_consts[cid].value;
        }
    } else {
        v_error(ln, "expected constant expression");
    }
    v_depth--;
    return r;
}

static int v_prec(int kind)
{
    switch (kind) {
    case VT_OR: return 1;
    case VT_AND: return 2;
    case VT_EQ: case VT_NE: case '<': case '>': case VT_LE: case VT_GE: return 3;
    case '|': return 4;
    case '^': return 5;
    case '&': return 6;
    case VT_SHL: case VT_SHR: return 7;
    case '+': case '-': return 8;
    case '*': case '/': case '%': return 9;
    default: return 0;
    }
}

static struct v_cval v_const_binary(int min_prec)
{
    v_descend();
    struct v_cval lhs = v_const_unary();
    while (v_prec(v_tok.kind) >= min_prec) {
        int opk = v_tok.kind;
        unsigned ln = v_tok.line;
        int p = v_prec(opk);
        v_next();
        struct v_cval rhs = v_const_binary(p + 1);
        if (opk == VT_AND || opk == VT_OR) {
            if (lhs.type != TY_BOOL || rhs.type != TY_BOOL)
                v_error(ln, "logical operator requires bool operands");
            lhs.type = TY_BOOL;
            lhs.value = (opk == VT_AND) ? (lhs.value && rhs.value) : (lhs.value || rhs.value);
        } else if (opk == VT_EQ || opk == VT_NE) {
            if (lhs.type != rhs.type) v_error(ln, "type mismatch in comparison");
            lhs.type = TY_BOOL;
            lhs.value = (opk == VT_EQ) ? (lhs.value == rhs.value) : (lhs.value != rhs.value);
        } else if (opk == '<' || opk == '>' || opk == VT_LE || opk == VT_GE) {
            if (lhs.type != TY_I32 || rhs.type != TY_I32)
                v_error(ln, "comparison requires i32 operands");
            int a = (int)lhs.value, b = (int)rhs.value;
            lhs.type = TY_BOOL;
            lhs.value = opk == '<' ? (a < b) : opk == '>' ? (a > b) :
                        opk == VT_LE ? (a <= b) : (a >= b);
        } else {
            if (lhs.type != TY_I32 || rhs.type != TY_I32)
                v_error(ln, "operator requires i32 operands");
            int a = (int)lhs.value, b = (int)rhs.value;
            switch (opk) {
            case '+': lhs.value = lhs.value + rhs.value; break;
            case '-': lhs.value = lhs.value - rhs.value; break;
            case '*': lhs.value = lhs.value * rhs.value; break;
            case '/':
                if (!b) v_error(ln, "division by zero in constant expression");
                lhs.value = (a == (-2147483647 - 1) && b == -1) ? 0x80000000u : (unsigned)(a / b);
                break;
            case '%':
                if (!b) v_error(ln, "remainder by zero in constant expression");
                lhs.value = (a == (-2147483647 - 1) && b == -1) ? 0u : (unsigned)(a % b);
                break;
            case VT_SHL: lhs.value = lhs.value << (rhs.value & 31u); break;
            case VT_SHR: lhs.value = (unsigned)(a >> (rhs.value & 31u)); break;
            case '&': lhs.value &= rhs.value; break;
            case '|': lhs.value |= rhs.value; break;
            case '^': lhs.value ^= rhs.value; break;
            }
        }
    }
    v_depth--;
    return lhs;
}

static struct v_cval v_const_expr(void)
{
    return v_const_binary(1);
}

/* ---------- Runtime Expression Parser & Lowerer ---------- */

static struct v_expr v_parse_expr(void);

static void v_expect_arg_type(int got, int want, unsigned ln)
{
    if (got == want) return;
    if (want == TY_I32) v_error(ln, "expected i32 argument");
    if (want == TY_BOOL) v_error(ln, "expected bool argument");
    v_error(ln, "argument type mismatch");
}

static struct v_expr v_parse_arg_expect(int want, int *out_bt, int *out_bm)
{
    unsigned ln = v_tok.line;
    struct v_expr e = v_parse_expr();
    if (out_bt) { *out_bt = e.borrow_target; *out_bm = e.borrow_mut; }
    else v_release_borrow(e.borrow_target, e.borrow_mut);
    v_expect_arg_type(e.type, want, ln);
    return e;
}

static void v_parse_arg_i32(void)
{
    v_parse_arg_expect(TY_I32, 0, 0);
}

static void v_parse_arg_bool(void)
{
    v_parse_arg_expect(TY_BOOL, 0, 0);
}

static int v_parse_builtin_call(struct v_tok id, struct v_expr *out)
{
    unsigned ln = id.line;
    *out = (struct v_expr){ TY_UNIT, -1, 0 };

    if (v_matches(id, "canvas")) {
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("canvas()");
        out->type = TY_UNIT;
        return 1;
    }
    if (v_matches(id, "show")) {
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("show()");
        out->type = TY_UNIT;
        return 1;
    }
    if (v_matches(id, "clock_ms")) {
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("vibe_clock_ms()");
        out->type = TY_I32;
        return 1;
    }
    if (v_matches(id, "key")) {
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("key()");
        out->type = TY_I32;
        return 1;
    }
    if (v_matches(id, "click")) {
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("(click() > 0)");
        out->type = TY_BOOL;
        return 1;
    }
    if (v_matches(id, "mouse_x")) {
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("mouse_x()");
        out->type = TY_I32;
        return 1;
    }
    if (v_matches(id, "mouse_y")) {
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("mouse_y()");
        out->type = TY_I32;
        return 1;
    }
    if (v_matches(id, "clear") || v_matches(id, "sleep")) {
        int is_clear = v_matches(id, "clear");
        if (v_tok.kind == ')') v_error(ln, "wrong argument count");
        v_emit_str(is_clear ? "__v_clear(" : "vibe_sleep(");
        v_parse_arg_i32();
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        out->type = TY_UNIT;
        return 1;
    }
    if (v_matches(id, "rect")) {
        v_emit_str("__v_rect(");
        for (unsigned i = 0; i < 5; ++i) {
            if (i) {
                if (!v_take(',')) v_error(v_tok.line, "wrong argument count");
                v_emit_str(", ");
            } else if (v_tok.kind == ')') {
                v_error(ln, "wrong argument count");
            }
            v_parse_arg_i32();
        }
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        out->type = TY_UNIT;
        return 1;
    }
    if (v_matches(id, "circle")) {
        v_emit_str("__v_circle(");
        for (unsigned i = 0; i < 4; ++i) {
            if (i) {
                if (!v_take(',')) v_error(v_tok.line, "wrong argument count");
                v_emit_str(", ");
            } else if (v_tok.kind == ')') {
                v_error(ln, "wrong argument count");
            }
            v_parse_arg_i32();
        }
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        out->type = TY_UNIT;
        return 1;
    }
    if (v_matches(id, "text")) {
        if (v_tok.kind == ')') v_error(ln, "wrong argument count");
        v_emit_str("__v_text(");
        v_parse_arg_i32();
        if (!v_take(',')) v_error(v_tok.line, "wrong argument count");
        v_emit_str(", ");
        v_parse_arg_i32();
        if (!v_take(',')) v_error(v_tok.line, "wrong argument count");
        v_emit_str(", ");
        unsigned n = v_parse_ascii80(v_strbuf);
        v_emit_c_str(v_strbuf, n);
        if (!v_take(',')) v_error(v_tok.line, "wrong argument count");
        v_emit_str(", ");
        v_parse_arg_i32();
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        out->type = TY_UNIT;
        return 1;
    }
    if (v_matches(id, "file_size")) {
        if (v_tok.kind == ')') v_error(ln, "wrong argument count");
        unsigned n = v_parse_path_literal(v_strbuf);
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("vibe_file_size(");
        v_emit_c_str(v_strbuf, n);
        v_emit_ch(')');
        out->type = TY_I32;
        return 1;
    }
    if (v_matches(id, "read_byte")) {
        if (v_tok.kind == ')') v_error(ln, "wrong argument count");
        unsigned n = v_parse_path_literal(v_strbuf);
        if (!v_take(',')) v_error(v_tok.line, "wrong argument count");
        v_emit_str("read_byte(");
        v_emit_c_str(v_strbuf, n);
        v_emit_str(", ");
        v_parse_arg_i32();
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        out->type = TY_I32;
        return 1;
    }
    /* VibeUI built-ins (opcodes 10..17 in kernel/x64/abi.h & user/cc.c) */
    if (v_matches(id, "ui_begin") || v_matches(id, "ui_label") || v_matches(id, "ui_button")) {
        int is_btn = v_matches(id, "ui_button");
        int is_begin = v_matches(id, "ui_begin");
        if (v_tok.kind == ')') v_error(ln, "wrong argument count");
        unsigned n = v_parse_ascii80(v_strbuf);
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str(is_btn ? "ui_button(" : is_begin ? "ui_begin(" : "ui_label(");
        v_emit_c_str(v_strbuf, n);
        v_emit_ch(')');
        out->type = is_btn ? TY_BOOL : TY_UNIT;
        return 1;
    }
    if (v_matches(id, "ui_check") || v_matches(id, "ui_slider")) {
        int is_check = v_matches(id, "ui_check");
        if (v_tok.kind == ')') v_error(ln, "wrong argument count");
        unsigned n = v_parse_ascii80(v_strbuf);
        if (!v_take(',')) v_error(v_tok.line, "wrong argument count");
        v_emit_str(is_check ? "ui_check(" : "ui_slider(");
        v_emit_c_str(v_strbuf, n);
        v_emit_str(", ");
        if (is_check) v_parse_arg_bool(); else v_parse_arg_i32();
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        out->type = is_check ? TY_BOOL : TY_I32;
        return 1;
    }
    if (v_matches(id, "ui_progress") || v_matches(id, "ui_row")) {
        int is_prog = v_matches(id, "ui_progress");
        if (v_tok.kind == ')') v_error(ln, "wrong argument count");
        v_emit_str(is_prog ? "ui_progress(" : "ui_row(");
        v_parse_arg_i32();
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        out->type = TY_UNIT;
        return 1;
    }
    if (v_matches(id, "ui_end")) {
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("ui_end()");
        out->type = TY_UNIT;
        return 1;
    }
    return 0;
}

static struct v_expr v_parse_user_call(struct v_tok id)
{
    int fid = v_find_func(id);
    if (fid < 0) v_error(id.line, "function must be defined before use");
    struct v_func *fn = &v_funcs[fid];
    if (fn->is_main) {
        v_emit_str("main(");
    } else {
        v_emit_str("uf");
        v_emit_u32(fn->cname);
        v_emit_ch('(');
    }

    int temp_bt[MAX_ARGS];
    int temp_bm[MAX_ARGS];
    unsigned nargs = 0;

    if (v_tok.kind != ')') {
        for (;;) {
            if (nargs >= MAX_ARGS || nargs >= fn->nparams)
                v_error(v_tok.line, "wrong argument count");
            if (nargs) v_emit_str(", ");
            unsigned arg_ln = v_tok.line;
            /* Check direct passing of a &mut Buffer variable so two args
             * cannot alias the same exclusive borrow in one call. */
            struct v_expr arg;
            struct v_lex_state st = v_save_lex();
            int handled_mut_ref = 0;
            if (v_tok.kind == VT_NAME) {
                struct v_tok aid = v_tok;
                v_next();
                if (v_tok.kind == ',' || v_tok.kind == ')') {
                    int vid = v_find_var(aid);
                    if (vid >= 0 && v_vars[vid].type == TY_MUT_REF_BUF) {
                        if (v_vars[vid].moved) v_error(aid.line, "use of moved value");
                        if (v_vars[vid].shared_borrows || v_vars[vid].mut_borrows)
                            v_error(aid.line, "cannot borrow exclusively borrowed Buffer");
                        v_vars[vid].mut_borrows++;
                        v_emit_var(v_vars[vid].cname);
                        arg = (struct v_expr){ TY_MUT_REF_BUF, vid, 1 };
                        handled_mut_ref = 1;
                    }
                }
                if (!handled_mut_ref) v_restore_lex(st);
            }
            if (!handled_mut_ref) arg = v_parse_expr();
            temp_bt[nargs] = arg.borrow_target;
            temp_bm[nargs] = arg.borrow_mut;
            v_expect_arg_type(arg.type, fn->param_types[nargs], arg_ln);
            nargs++;
            if (!v_take(',')) break;
            if (v_tok.kind == ')') break;
        }
    }
    if (nargs != fn->nparams) v_error(id.line, "wrong argument count");
    v_expect(')');
    v_emit_ch(')');

    for (unsigned i = nargs; i; --i)
        v_release_borrow(temp_bt[i - 1], temp_bm[i - 1]);

    return (struct v_expr){ fn->ret_type, -1, 0 };
}

static struct v_expr v_parse_var_method(struct v_tok id)
{
    int vid = v_find_var(id);
    if (vid < 0) v_error(id.line, "undeclared variable");
    struct v_var *var = &v_vars[vid];
    if (var->moved) v_error(id.line, "use of moved value");
    if (var->type != TY_BUFFER && var->type != TY_REF_BUF && var->type != TY_MUT_REF_BUF)
        v_error(id.line, "methods are only supported on Buffer values");

    struct v_tok method = v_expect_ident();
    v_expect('(');

    if (v_matches(method, "len")) {
        if (var->mut_borrows) v_error(id.line, "cannot access exclusively borrowed Buffer");
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_str("__v_len(");
        v_emit_var(var->cname);
        v_emit_ch(')');
        return (struct v_expr){ TY_I32, -1, 0 };
    }
    if (v_matches(method, "get")) {
        if (var->mut_borrows) v_error(id.line, "cannot access exclusively borrowed Buffer");
        if (v_tok.kind == ')') v_error(method.line, "wrong argument count");
        v_emit_str("__v_get(");
        v_emit_var(var->cname);
        v_emit_str(", ");
        v_parse_arg_i32();
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        if (var->moved) v_error(id.line, "use of moved value");
        if (var->mut_borrows) v_error(id.line, "cannot access exclusively borrowed Buffer");
        return (struct v_expr){ TY_I32, -1, 0 };
    }
    if (v_matches(method, "set")) {
        if (var->type == TY_REF_BUF || (var->type == TY_BUFFER && !var->is_mut))
            v_error(id.line, "set requires mutable Buffer or &mut Buffer");
        if (var->shared_borrows || var->mut_borrows)
            v_error(id.line, "cannot mutate borrowed Buffer");
        if (v_tok.kind == ')') v_error(method.line, "wrong argument count");
        v_emit_str("__v_set(");
        v_emit_var(var->cname);
        v_emit_str(", ");
        v_parse_arg_i32();
        if (!v_take(',')) v_error(v_tok.line, "wrong argument count");
        v_emit_str(", ");
        v_parse_arg_i32();
        if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
        v_expect(')');
        v_emit_ch(')');
        if (var->moved) v_error(id.line, "use of moved value");
        if (var->shared_borrows || var->mut_borrows)
            v_error(id.line, "cannot mutate borrowed Buffer");
        return (struct v_expr){ TY_UNIT, -1, 0 };
    }
    v_error(method.line, "unknown Buffer method");
}

static struct v_expr v_parse_primary(void)
{
    v_descend();
    struct v_expr res = { TY_I32, -1, 0 };
    unsigned start_pos = v_out_len;

    if (v_tok.kind == VT_NUM) {
        v_emit_u32(v_tok.value);
        v_next();
        res.type = TY_I32;
    } else if (v_word("true")) {
        v_emit_ch('1');
        res.type = TY_BOOL;
    } else if (v_word("false")) {
        v_emit_ch('0');
        res.type = TY_BOOL;
    } else if (v_take('(')) {
        v_emit_ch('(');
        res = v_parse_expr();
        v_expect(')');
        v_emit_ch(')');
    } else if (v_tok.kind == VT_NAME) {
        struct v_tok id = v_tok;
        v_next();
        if (v_take(VT_COLON2)) {
            if (v_matches(id, "Buffer")) {
                struct v_tok meth = v_expect_ident();
                if (!v_matches(meth, "new"))
                    v_error(meth.line, "unknown Buffer associated function");
                v_expect('(');
                if (v_tok.kind == ')') v_error(meth.line, "wrong argument count");
                v_emit_str("__v_new(");
                v_parse_arg_i32();
                if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
                v_expect(')');
                v_emit_ch(')');
                res.type = TY_BUFFER;
            } else {
                int eid = v_find_enum(id);
                if (eid < 0) v_error(id.line, "unknown type before '::'");
                struct v_tok vname = v_expect_ident();
                int found = -1;
                for (unsigned i = 0; i < v_enums[eid].nvariants; ++i) {
                    if (v_same(v_enums[eid].variants[i], vname)) {
                        found = (int)i;
                        break;
                    }
                }
                if (found < 0) v_error(vname.line, "unknown enum variant");
                v_emit_i32_val((unsigned)v_enums[eid].values[found]);
                res.type = TY_ENUM_BASE + eid;
            }
        } else if (v_take('(')) {
            if (!v_parse_builtin_call(id, &res)) {
                res = v_parse_user_call(id);
            }
        } else if (v_take('.')) {
            res = v_parse_var_method(id);
        } else {
            if (v_is_keyword(id)) v_error(id.line, "expected expression");
            int vid = v_find_var(id);
            if (vid >= 0) {
                struct v_var *var = &v_vars[vid];
                if (var->moved) v_error(id.line, "use of moved value");
                if (var->type == TY_BUFFER) {
                    if (var->shared_borrows || var->mut_borrows)
                        v_error(id.line, "cannot move borrowed Buffer");
                    if (var->loop_depth < v_loop_depth)
                        v_error(id.line, "cannot move outer Buffer inside loop");
                    var->moved = 1;
                } else if (var->type == TY_REF_BUF) {
                    if (var->borrow_target >= 0) {
                        v_vars[var->borrow_target].shared_borrows++;
                        res.borrow_target = var->borrow_target;
                        res.borrow_mut = 0;
                    }
                } else if (var->type == TY_MUT_REF_BUF) {
                    if (var->shared_borrows || var->mut_borrows)
                        v_error(id.line, "cannot borrow exclusively borrowed Buffer");
                    var->mut_borrows++;
                    res.borrow_target = vid;
                    res.borrow_mut = 1;
                }
                v_emit_var(var->cname);
                res.type = var->type;
            } else {
                int cid = v_find_const(id);
                if (cid < 0) v_error(id.line, "undeclared variable");
                v_emit_i32_val(v_consts[cid].value);
                res.type = v_consts[cid].type;
            }
        }
    } else {
        v_error(v_tok.line, "expected expression");
    }

    /* Postfix method calls on non-variable Buffer expressions (e.g. Buffer::new(4).len()) */
    if (v_take('.')) {
        if (res.type != TY_BUFFER && res.type != TY_REF_BUF && res.type != TY_MUT_REF_BUF)
            v_error(v_tok.line, "methods are only supported on Buffer values");
        struct v_tok method = v_expect_ident();
        v_expect('(');
        if (v_matches(method, "len")) {
            if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
            v_expect(')');
            v_emit_insert(start_pos, "__v_len(");
            v_emit_ch(')');
            v_release_borrow(res.borrow_target, res.borrow_mut);
            res = (struct v_expr){ TY_I32, -1, 0 };
        } else if (v_matches(method, "get")) {
            if (v_tok.kind == ')') v_error(method.line, "wrong argument count");
            v_emit_insert(start_pos, "__v_get(");
            v_emit_str(", ");
            v_parse_arg_i32();
            if (v_tok.kind != ')') v_error(v_tok.line, "wrong argument count");
            v_expect(')');
            v_emit_ch(')');
            v_release_borrow(res.borrow_target, res.borrow_mut);
            res = (struct v_expr){ TY_I32, -1, 0 };
        } else if (v_matches(method, "set")) {
            v_error(method.line, "set requires mutable Buffer or &mut Buffer");
        } else {
            v_error(method.line, "unknown Buffer method");
        }
    }

    v_depth--;
    return res;
}

static struct v_expr v_parse_unary(void)
{
    v_descend();
    struct v_expr res;
    unsigned ln = v_tok.line;

    if (v_take('&')) {
        int is_mut = v_word("mut");
        if (v_tok.kind != VT_NAME || v_is_keyword(v_tok))
            v_error(ln, "borrow requires a Buffer variable");
        struct v_tok id = v_tok;
        v_next();
        /* Reject borrowing a call/associated-fn temporary like &Buffer::new(1) */
        if (v_tok.kind == VT_COLON2 || v_tok.kind == '(' || v_tok.kind == '.')
            v_error(id.line, "borrow requires a Buffer variable");
        int vid = v_find_var(id);
        if (vid < 0) v_error(id.line, "undeclared variable");
        struct v_var *var = &v_vars[vid];
        if (var->type != TY_BUFFER && var->type != TY_REF_BUF && var->type != TY_MUT_REF_BUF)
            v_error(id.line, "only Buffer variables can be borrowed");
        if (var->moved) v_error(id.line, "use of moved value");
        if (is_mut) {
            if (var->type == TY_REF_BUF || (var->type == TY_BUFFER && !var->is_mut))
                v_error(id.line, "cannot borrow immutable Buffer as mutable");
            if (var->shared_borrows || var->mut_borrows)
                v_error(id.line, "cannot borrow Buffer mutably while already borrowed");
            var->mut_borrows++;
            v_emit_var(var->cname);
            res = (struct v_expr){ TY_MUT_REF_BUF, vid, 1 };
        } else {
            if (var->mut_borrows)
                v_error(id.line, "cannot borrow exclusively borrowed Buffer");
            var->shared_borrows++;
            v_emit_var(var->cname);
            res = (struct v_expr){ TY_REF_BUF, vid, 0 };
        }
        v_depth--;
        return res;
    }
    if (v_take('!')) {
        unsigned op_pos = v_out_len;
        v_emit_str("! ");
        res = v_parse_unary();
        if (res.type == TY_BOOL) {
            /* keep '!' */
        } else if (res.type == TY_I32) {
            source[op_pos] = '~';
        } else {
            v_error(ln, "operator '!' requires bool or i32");
        }
        v_depth--;
        return res;
    }
    if (v_take('-')) {
        v_emit_str("- ");
        res = v_parse_unary();
        if (res.type != TY_I32) v_error(ln, "unary '-' requires i32");
        v_depth--;
        return res;
    }

    res = v_parse_primary();
    v_depth--;
    return res;
}

static const char *v_op_str(int kind)
{
    switch (kind) {
    case '*': return " * ";
    case '/': return " / ";
    case '%': return " % ";
    case '+': return " + ";
    case '-': return " - ";
    case VT_SHL: return " << ";
    case VT_SHR: return " >> ";
    case '&': return " & ";
    case '^': return " ^ ";
    case '|': return " | ";
    case VT_EQ: return " == ";
    case VT_NE: return " != ";
    case '<': return " < ";
    case '>': return " > ";
    case VT_LE: return " <= ";
    case VT_GE: return " >= ";
    case VT_AND: return " && ";
    case VT_OR: return " || ";
    default: return "";
    }
}

static struct v_expr v_parse_arith(int min_prec, int *saw_bitwise)
{
    v_descend();
    struct v_expr lhs = v_parse_unary();
    while (v_prec(v_tok.kind) >= min_prec) {
        int opk = v_tok.kind;
        int p = v_prec(opk);
        if (p < 4) break;
        unsigned ln = v_tok.line;
        if (p <= 6 && saw_bitwise) *saw_bitwise = 1;
        v_next();
        if (lhs.type != TY_I32) v_error(ln, "operator requires i32 operands");
        v_emit_str(v_op_str(opk));
        struct v_expr rhs = v_parse_arith(p + 1, saw_bitwise);
        if (rhs.type != TY_I32) v_error(ln, "operator requires i32 operands");
        lhs = (struct v_expr){ TY_I32, -1, 0 };
    }
    v_depth--;
    return lhs;
}

static struct v_expr v_parse_bitor(void)
{
    /* In Vibe (Rust precedence), &, ^, | bind tighter than == != < <= > >=,
     * whereas cc.c uses C precedence where &, ^, | bind looser. Wrap any
     * bitwise subexpression once in (...) so cc.c preserves Vibe precedence. */
    unsigned start_pos = v_out_len;
    int saw_bitwise = 0;
    struct v_expr e = v_parse_arith(4, &saw_bitwise);
    if (saw_bitwise) {
        v_emit_insert(start_pos, "(");
        v_emit_ch(')');
    }
    return e;
}

static struct v_expr v_parse_cmp(void)
{
    v_descend();
    struct v_expr lhs = v_parse_bitor();
    while (v_prec(v_tok.kind) == 3) {
        int opk = v_tok.kind;
        unsigned ln = v_tok.line;
        v_next();
        v_emit_str(v_op_str(opk));
        struct v_expr rhs = v_parse_bitor();
        if (opk == VT_EQ || opk == VT_NE) {
            if (lhs.type != rhs.type) v_error(ln, "type mismatch in comparison");
            if (lhs.type != TY_I32 && lhs.type != TY_BOOL && lhs.type < TY_ENUM_BASE)
                v_error(ln, "cannot compare values of this type");
        } else {
            if (lhs.type != TY_I32 || rhs.type != TY_I32)
                v_error(ln, "comparison requires i32 operands");
        }
        lhs = (struct v_expr){ TY_BOOL, -1, 0 };
    }
    v_depth--;
    return lhs;
}

static struct v_expr v_parse_logand(void)
{
    v_descend();
    struct v_expr lhs = v_parse_cmp();
    while (v_tok.kind == VT_AND) {
        unsigned ln = v_tok.line;
        v_next();
        if (lhs.type != TY_BOOL) v_error(ln, "logical operator requires bool operands");
        v_emit_str(" && ");
        struct v_expr rhs = v_parse_cmp();
        if (rhs.type != TY_BOOL) v_error(ln, "logical operator requires bool operands");
        lhs = (struct v_expr){ TY_BOOL, -1, 0 };
    }
    v_depth--;
    return lhs;
}

static struct v_expr v_parse_expr(void)
{
    v_descend();
    struct v_expr lhs = v_parse_logand();
    while (v_tok.kind == VT_OR) {
        unsigned ln = v_tok.line;
        v_next();
        if (lhs.type != TY_BOOL) v_error(ln, "logical operator requires bool operands");
        v_emit_str(" || ");
        struct v_expr rhs = v_parse_logand();
        if (rhs.type != TY_BOOL) v_error(ln, "logical operator requires bool operands");
        lhs = (struct v_expr){ TY_BOOL, -1, 0 };
    }
    v_depth--;
    return lhs;
}

/* ---------- print! / println! Macro ---------- */

static void v_parse_print(int is_println, unsigned ln)
{
    v_expect('(');
    if (v_tok.kind != VT_STRING) v_error(v_tok.line, "expected format string literal");
    struct v_tok ftok = v_tok;
    unsigned flen = v_decode_string(ftok, v_fmt_buf, VIBE_IO_MAX);
    v_next();

    /* First pass over format string: validate braces and count {} placeholders. */
    unsigned nph = 0;
    for (unsigned i = 0; i < flen; ++i) {
        if (v_fmt_buf[i] == '{') {
            if (i + 1 >= flen) v_error(ftok.line, "invalid format string: unmatched '{'");
            if (v_fmt_buf[i + 1] == '{') {
                ++i;
            } else if (v_fmt_buf[i + 1] == '}') {
                if (nph >= V_MAX_FMT_ARGS)
                    v_error(ftok.line, "too many format arguments");
                ++nph;
                ++i;
            } else {
                v_error(ftok.line, "invalid format specifier in format string");
            }
        } else if (v_fmt_buf[i] == '}') {
            if (i + 1 < flen && v_fmt_buf[i + 1] == '}') {
                ++i;
            } else {
                v_error(ftok.line, "invalid format string: unmatched '}'");
            }
        }
    }

    v_sync_line(ln);
    v_emit_str("{ ");

    unsigned tids[V_MAX_FMT_ARGS];
    int atypes[V_MAX_FMT_ARGS];
    unsigned nargs = 0;

    while (v_take(',')) {
        if (v_tok.kind == ')') break;
        if (nargs >= nph)
            v_error(v_tok.line, "too many arguments for format string");
        unsigned arg_ln = v_tok.line;
        tids[nargs] = v_next_tmp++;
        v_emit_str("int ");
        v_emit_tmp(tids[nargs]);
        v_emit_str(" = ");
        struct v_expr e = v_parse_expr();
        v_release_borrow(e.borrow_target, e.borrow_mut);
        if (e.type != TY_I32 && e.type != TY_BOOL)
            v_error(arg_ln, "format argument must be i32 or bool");
        atypes[nargs] = e.type;
        v_emit_str("; ");
        ++nargs;
    }
    if (nargs < nph)
        v_error(ftok.line, "too few arguments for format string");
    v_expect(')');

    /* Second pass: emit literal segments via vibe_print and placeholders via printf / __v_bool. */
    unsigned arg_idx = 0;
    unsigned chunk_len = 0;
    for (unsigned i = 0; i < flen; ++i) {
        if (v_fmt_buf[i] == '{') {
            if (v_fmt_buf[i + 1] == '{') {
                v_strbuf[chunk_len++] = '{';
                ++i;
            } else {
                if (chunk_len) {
                    v_emit_str("vibe_print(");
                    v_emit_c_str(v_strbuf, chunk_len);
                    v_emit_str("); ");
                    chunk_len = 0;
                }
                if (atypes[arg_idx] == TY_I32) {
                    v_emit_str("printf(\"%d\", ");
                    v_emit_tmp(tids[arg_idx]);
                    v_emit_str("); ");
                } else {
                    v_emit_str("__v_bool(");
                    v_emit_tmp(tids[arg_idx]);
                    v_emit_str("); ");
                }
                ++arg_idx;
                ++i;
            }
        } else if (v_fmt_buf[i] == '}') {
            v_strbuf[chunk_len++] = '}';
            ++i;
        } else {
            v_strbuf[chunk_len++] = v_fmt_buf[i];
        }
    }
    if (is_println) {
        if (chunk_len >= VIBE_IO_MAX) {
            v_emit_str("vibe_print(");
            v_emit_c_str(v_strbuf, chunk_len);
            v_emit_str("); ");
            chunk_len = 0;
        }
        v_strbuf[chunk_len++] = '\n';
    }
    if (chunk_len) {
        v_emit_str("vibe_print(");
        v_emit_c_str(v_strbuf, chunk_len);
        v_emit_str("); ");
    }
    v_emit_str("} ");
}

/* ---------- Statements & Blocks ---------- */

static int v_parse_block(int allow_tail);

static void v_parse_const_decl(void)
{
    struct v_tok name = v_expect_ident();
    v_expect(':');
    unsigned type_ln = v_tok.line;
    int ty = v_parse_type(0);
    if (ty != TY_I32 && ty != TY_BOOL && ty < TY_ENUM_BASE)
        v_error(type_ln, "const must have type i32, bool, or enum");
    v_expect('=');
    unsigned val_ln = v_tok.line;
    struct v_cval cv = v_const_expr();
    if (cv.type != ty) v_error(val_ln, "type mismatch in const declaration");
    v_expect(';');
    if (v_nconsts >= V_MAX_CONSTS) v_error(name.line, "too many constants");
    for (unsigned i = 0; i < v_nconsts; ++i) {
        if (v_consts[i].scope_depth == v_scope_depth && v_same(v_consts[i].name, name))
            v_error(name.line, "duplicate constant in same scope");
    }
    v_consts[v_nconsts++] = (struct v_const){ name, ty, cv.value, v_scope_depth };
}

static int v_parse_if(void)
{
    unsigned ln = v_tok.line;
    v_sync_line(ln);
    v_emit_str("if (");
    struct v_expr cond = v_parse_expr();
    v_release_borrow(cond.borrow_target, cond.borrow_mut);
    if (cond.type != TY_BOOL) v_error(ln, "if condition must have type bool");
    v_emit_str(") ");

    unsigned outer_n = v_nvars;
    unsigned char saved_moved[MAX_VARS];
    unsigned char then_moved[MAX_VARS];
    for (unsigned i = 0; i < outer_n; ++i) saved_moved[i] = v_vars[i].moved;

    int then_ret = v_parse_block(0);
    for (unsigned i = 0; i < outer_n; ++i) then_moved[i] = v_vars[i].moved;

    int else_ret = 0;
    if (v_word("else")) {
        for (unsigned i = 0; i < outer_n; ++i) v_vars[i].moved = saved_moved[i];
        v_emit_str("else ");
        if (v_word("if")) {
            else_ret = v_parse_if();
        } else {
            else_ret = v_parse_block(0);
        }
        for (unsigned i = 0; i < outer_n; ++i)
            v_vars[i].moved = (unsigned char)(then_moved[i] || v_vars[i].moved);
    } else {
        for (unsigned i = 0; i < outer_n; ++i)
            v_vars[i].moved = (unsigned char)(saved_moved[i] || then_moved[i]);
    }
    return then_ret && else_ret;
}

static void v_parse_while(void)
{
    unsigned ln = v_tok.line;
    v_sync_line(ln);
    v_emit_str("while (");
    v_loop_depth++;
    struct v_expr cond = v_parse_expr();
    v_release_borrow(cond.borrow_target, cond.borrow_mut);
    if (cond.type != TY_BOOL) v_error(ln, "while condition must have type bool");
    v_emit_str(") ");
    unsigned saved_breaks = v_loop_breaks;
    v_loop_breaks = 0;
    v_parse_block(0);
    v_loop_breaks = saved_breaks;
    v_loop_depth--;
}

static int v_parse_loop(void)
{
    v_emit_str("while (1) ");
    unsigned saved_breaks = v_loop_breaks;
    v_loop_breaks = 0;
    v_loop_depth++;
    v_parse_block(0);
    int has_break = v_loop_breaks != 0;
    v_loop_depth--;
    v_loop_breaks = saved_breaks;
    return !has_break;
}

static void v_parse_for(void)
{
    unsigned ln = v_tok.line;
    struct v_tok ivar = v_expect_ident();
    if (!v_word("in")) v_error(v_tok.line, "expected 'in' in for loop");
    v_sync_line(ln);

    unsigned cname = v_next_cname++;
    unsigned end_tmp = v_next_tmp++;
    v_emit_str("for (int ");
    v_emit_var(cname);
    v_emit_str(" = ");
    unsigned start_ln = v_tok.line;
    struct v_expr lo = v_parse_expr();
    v_release_borrow(lo.borrow_target, lo.borrow_mut);
    if (lo.type != TY_I32) v_error(start_ln, "for range start must be i32");

    v_expect(VT_DOTDOT);
    v_emit_str(", ");
    v_emit_tmp(end_tmp);
    v_emit_str(" = ");
    unsigned end_ln = v_tok.line;
    struct v_expr hi = v_parse_expr();
    v_release_borrow(hi.borrow_target, hi.borrow_mut);
    if (hi.type != TY_I32) v_error(end_ln, "for range end must be i32");

    v_emit_str("; ");
    v_emit_var(cname);
    v_emit_str(" < ");
    v_emit_tmp(end_tmp);
    v_emit_str("; ");
    v_emit_var(cname);
    v_emit_str(" += 1) ");

    unsigned outer_n = v_nvars;
    unsigned outer_scope = v_scope_start;
    v_scope_depth++;
    v_scope_start = v_nvars;
    v_loop_depth++;

    if (v_nvars >= MAX_VARS) v_error(ivar.line, "too many active variables");
    v_vars[v_nvars++] = (struct v_var){
        .name = ivar,
        .cname = cname,
        .type = TY_I32,
        .scope_depth = v_scope_depth,
        .loop_depth = v_loop_depth,
        .is_mut = 0,
        .moved = 0,
        .borrow_target = -1,
        .borrow_mut = 0,
        .shared_borrows = 0,
        .mut_borrows = 0
    };

    unsigned saved_breaks = v_loop_breaks;
    v_loop_breaks = 0;
    v_parse_block(0);
    v_loop_breaks = saved_breaks;

    v_loop_depth--;
    v_pop_vars(outer_n);
    v_scope_start = outer_scope;
    v_scope_depth--;
}

static struct v_cval v_parse_match_pat(void)
{
    unsigned ln = v_tok.line;
    if (v_take('-')) {
        if (v_tok.kind != VT_NUM) v_error(ln, "expected integer literal after '-' in pattern");
        unsigned val = 0u - v_tok.value;
        v_next();
        return (struct v_cval){ TY_I32, val };
    }
    if (v_tok.kind == VT_NUM) {
        unsigned val = v_tok.value;
        v_next();
        return (struct v_cval){ TY_I32, val };
    }
    if (v_word("true")) return (struct v_cval){ TY_BOOL, 1 };
    if (v_word("false")) return (struct v_cval){ TY_BOOL, 0 };
    if (v_tok.kind == VT_NAME) {
        struct v_tok id = v_tok;
        v_next();
        if (v_take(VT_COLON2)) {
            int eid = v_find_enum(id);
            if (eid < 0) v_error(id.line, "unknown enum in match pattern");
            struct v_tok vname = v_expect_ident();
            for (unsigned i = 0; i < v_enums[eid].nvariants; ++i) {
                if (v_same(v_enums[eid].variants[i], vname))
                    return (struct v_cval){ TY_ENUM_BASE + eid, (unsigned)v_enums[eid].values[i] };
            }
            v_error(vname.line, "unknown enum variant");
        }
        int cid = v_find_const(id);
        if (cid >= 0) return (struct v_cval){ v_consts[cid].type, v_consts[cid].value };
    }
    v_error(ln, "expected match pattern");
}

static int v_parse_match(void)
{
    unsigned ln = v_tok.line;
    v_sync_line(ln);
    unsigned scrut = v_next_tmp++;
    v_emit_str("{ int ");
    v_emit_tmp(scrut);
    v_emit_str(" = ");
    struct v_expr se = v_parse_expr();
    v_release_borrow(se.borrow_target, se.borrow_mut);
    if (se.type != TY_I32 && se.type != TY_BOOL && se.type < TY_ENUM_BASE)
        v_error(ln, "match requires i32, bool, or enum expression");
    v_emit_str("; ");
    v_expect('{');

    unsigned outer_n = v_nvars;
    unsigned char saved_moved[MAX_VARS];
    unsigned char acc_moved[MAX_VARS];
    for (unsigned i = 0; i < outer_n; ++i) {
        saved_moved[i] = v_vars[i].moved;
        acc_moved[i] = v_vars[i].moved;
    }

    int first = 1;
    int has_wildcard = 0;
    int all_return = 1;

    while (!v_take('}')) {
        if (v_tok.kind == VT_END) v_error(v_tok.line, "expected '}'");
        if (has_wildcard) v_error(v_tok.line, "unreachable match arm after '_'");
        for (unsigned i = 0; i < outer_n; ++i) v_vars[i].moved = saved_moved[i];

        if (v_tok.kind == VT_NAME && v_matches(v_tok, "_")) {
            v_next();
            has_wildcard = 1;
            if (!first) v_emit_str("else ");
        } else {
            v_emit_str(first ? "if (" : "else if (");
            int npat = 0;
            do {
                if (npat++) v_emit_str(" || ");
                unsigned pat_ln = v_tok.line;
                struct v_cval pv = v_parse_match_pat();
                if (pv.type != se.type) v_error(pat_ln, "match pattern type mismatch");
                v_emit_tmp(scrut);
                v_emit_str(" == ");
                v_emit_i32_val(pv.value);
            } while (v_take('|'));
            v_emit_str(") ");
        }
        v_expect(VT_FAT_ARROW);
        int arm_ret = 0;
        if (v_tok.kind == '{') {
            arm_ret = v_parse_block(0);
            v_take(',');
        } else {
            v_emit_str("{ ");
            if (v_word("return")) {
                if (v_cur_ret_type == TY_UNIT) {
                    v_emit_str("return 0; ");
                } else {
                    unsigned rln = v_tok.line;
                    v_emit_str("return ");
                    struct v_expr re = v_parse_expr();
                    v_release_borrow(re.borrow_target, re.borrow_mut);
                    if (re.type != v_cur_ret_type) v_error(rln, "return type mismatch");
                    v_emit_str("; ");
                }
                arm_ret = 1;
            } else if (v_word("break")) {
                if (!v_loop_depth) v_error(v_tok.line, "break outside loop");
                v_loop_breaks++;
                v_emit_str("break; ");
            } else if (v_word("continue")) {
                if (!v_loop_depth) v_error(v_tok.line, "continue outside loop");
                v_emit_str("continue; ");
            } else if (v_tok.kind == VT_NAME) {
                struct v_lex_state st = v_save_lex();
                struct v_tok id = v_tok;
                v_next();
                if (v_tok.kind == '!' && (v_matches(id, "print") || v_matches(id, "println"))) {
                    v_next();
                    v_parse_print(v_matches(id, "println"), id.line);
                } else {
                    v_restore_lex(st);
                    struct v_expr ae = v_parse_expr();
                    v_release_borrow(ae.borrow_target, ae.borrow_mut);
                    v_emit_str("; ");
                }
            } else {
                struct v_expr ae = v_parse_expr();
                v_release_borrow(ae.borrow_target, ae.borrow_mut);
                v_emit_str("; ");
            }
            v_emit_str("} ");
            if (v_tok.kind != '}') v_expect(',');
        }
        if (!arm_ret) all_return = 0;
        for (unsigned i = 0; i < outer_n; ++i)
            acc_moved[i] = (unsigned char)(acc_moved[i] || v_vars[i].moved);
        first = 0;
    }

    for (unsigned i = 0; i < outer_n; ++i) v_vars[i].moved = acc_moved[i];
    v_emit_str("} ");
    return has_wildcard && all_return;
}

static void v_parse_let(unsigned ln)
{
    int is_mut = v_word("mut");
    int is_discard = 0;
    struct v_tok name;
    if (v_tok.kind == VT_NAME && v_matches(v_tok, "_")) {
        name = v_tok;
        is_discard = 1;
        v_next();
    } else {
        name = v_expect_ident();
    }

    int annotated_type = -1;
    if (v_take(':')) {
        unsigned tln = v_tok.line;
        annotated_type = v_parse_type(0);
        if (annotated_type == TY_UNIT) v_error(tln, "cannot declare variable of unit type");
    }
    v_expect('=');

    v_sync_line(ln);
    unsigned cname = is_discard ? 0 : v_next_cname++;
    if (is_discard) {
        struct v_expr init = v_parse_expr();
        v_release_borrow(init.borrow_target, init.borrow_mut);
        if (annotated_type >= 0 && init.type != annotated_type)
            v_error(name.line, "type mismatch in let declaration");
        v_expect(';');
        v_emit_str("; ");
        return;
    }

    v_emit_str("int ");
    v_emit_var(cname);
    v_emit_str(" = ");
    unsigned init_ln = v_tok.line;
    struct v_expr init = v_parse_expr();
    if (init.type == TY_UNIT) v_error(init_ln, "cannot bind unit value (type mismatch)");
    if (annotated_type >= 0 && init.type != annotated_type)
        v_error(init_ln, "type mismatch in let declaration");
    v_expect(';');
    v_emit_str("; ");

    if (v_nvars >= MAX_VARS) v_error(name.line, "too many active variables");
    for (unsigned i = v_scope_start; i < v_nvars; ++i) {
        if (v_same(v_vars[i].name, name))
            v_error(name.line, "duplicate variable in same scope");
    }
    v_vars[v_nvars++] = (struct v_var){
        .name = name,
        .cname = cname,
        .type = init.type,
        .scope_depth = v_scope_depth,
        .loop_depth = v_loop_depth,
        .is_mut = (unsigned char)(is_mut ? 1 : 0),
        .moved = 0,
        .borrow_target = init.borrow_target,
        .borrow_mut = (unsigned char)(init.borrow_mut ? 1 : 0),
        .shared_borrows = 0,
        .mut_borrows = 0
    };
}

static void v_parse_assign(struct v_tok id, int opk)
{
    int vid = v_find_var(id);
    if (vid < 0) v_error(id.line, "undeclared variable");
    struct v_var *var = &v_vars[vid];
    if (!var->is_mut) v_error(id.line, "cannot mutate immutable variable (declare with mut)");
    if (var->type == TY_REF_BUF || var->type == TY_MUT_REF_BUF)
        v_error(id.line, "cannot reassign borrowed reference");
    if (var->type == TY_BUFFER) {
        if (var->shared_borrows || var->mut_borrows)
            v_error(id.line, "cannot mutate borrowed Buffer");
        if (opk != '=') v_error(id.line, "compound assignment requires i32");
    } else if (opk != '=' && var->type != TY_I32) {
        v_error(id.line, "compound assignment requires i32");
    }

    const char *ops = opk == '=' ? " = " : opk == VT_ADD_EQ ? " += " :
                      opk == VT_SUB_EQ ? " -= " : opk == VT_MUL_EQ ? " *= " :
                      opk == VT_DIV_EQ ? " /= " : " %= ";
    v_sync_line(id.line);
    v_emit_var(var->cname);
    v_emit_str(ops);

    unsigned rhs_ln = v_tok.line;
    struct v_expr rhs = v_parse_expr();
    v_release_borrow(rhs.borrow_target, rhs.borrow_mut);
    if (rhs.type != var->type) v_error(rhs_ln, "type mismatch in assignment");
    if (var->type == TY_BUFFER) var->moved = 0;
    v_expect(';');
    v_emit_str("; ");
}

static int v_parse_block(int allow_tail)
{
    v_descend();
    v_expect('{');
    v_emit_str("{ ");

    unsigned outer_n = v_nvars;
    unsigned outer_scope = v_scope_start;
    unsigned outer_consts = v_nconsts;
    /* Function body keeps parameters in the same top scope (allow_tail == 1). */
    if (!allow_tail) {
        v_scope_depth++;
        v_scope_start = v_nvars;
    }

    int always_returns = 0;
    while (!v_take('}')) {
        if (v_tok.kind == VT_END) v_error(v_tok.line, "expected '}'");
        if (v_take(';')) continue;
        unsigned stmt_ln = v_tok.line;

        if (v_tok.kind == '{') {
            if (v_parse_block(0)) always_returns = 1;
        } else if (v_word("let")) {
            v_parse_let(stmt_ln);
        } else if (v_word("const")) {
            v_parse_const_decl();
        } else if (v_word("if")) {
            if (v_parse_if()) always_returns = 1;
        } else if (v_word("while")) {
            v_parse_while();
        } else if (v_word("loop")) {
            if (v_parse_loop()) always_returns = 1;
        } else if (v_word("for")) {
            v_parse_for();
        } else if (v_word("match")) {
            if (v_parse_match()) always_returns = 1;
        } else if (v_word("break")) {
            if (!v_loop_depth) v_error(stmt_ln, "break outside loop");
            v_loop_breaks++;
            v_expect(';');
            v_sync_line(stmt_ln);
            v_emit_str("break; ");
        } else if (v_word("continue")) {
            if (!v_loop_depth) v_error(stmt_ln, "continue outside loop");
            v_expect(';');
            v_sync_line(stmt_ln);
            v_emit_str("continue; ");
        } else if (v_word("return")) {
            v_sync_line(stmt_ln);
            if (v_cur_ret_type == TY_UNIT) {
                if (!v_take(';')) v_error(v_tok.line, "unit function cannot return a value");
                v_emit_str("return 0; ");
            } else {
                if (v_tok.kind == ';') v_error(stmt_ln, "expected return value of declared type");
                unsigned rln = v_tok.line;
                v_emit_str("return ");
                struct v_expr re = v_parse_expr();
                v_release_borrow(re.borrow_target, re.borrow_mut);
                if (re.type != v_cur_ret_type) v_error(rln, "return type mismatch");
                v_expect(';');
                v_emit_str("; ");
            }
            always_returns = 1;
        } else {
            /* Check for print!/println! or assignment statement */
            int handled = 0;
            if (v_tok.kind == VT_NAME) {
                struct v_lex_state st = v_save_lex();
                struct v_tok id = v_tok;
                v_next();
                if (v_tok.kind == '!' && (v_matches(id, "print") || v_matches(id, "println"))) {
                    int is_ln = v_matches(id, "println");
                    v_next();
                    v_parse_print(is_ln, id.line);
                    if (v_take(';')) {
                        /* normal print statement */
                    } else if (allow_tail && v_tok.kind == '}' && v_cur_ret_type == TY_UNIT) {
                        /* unit tail expression */
                    } else {
                        v_expect(';');
                    }
                    handled = 1;
                } else if (v_tok.kind == '=' ||
                           (v_tok.kind >= VT_ADD_EQ && v_tok.kind <= VT_MOD_EQ)) {
                    int opk = v_tok.kind;
                    v_next();
                    v_parse_assign(id, opk);
                    handled = 1;
                } else {
                    v_restore_lex(st);
                }
            }
            if (!handled) {
                v_sync_line(stmt_ln);
                unsigned expr_start = v_out_len;
                struct v_expr e = v_parse_expr();
                v_release_borrow(e.borrow_target, e.borrow_mut);
                if (v_take(';')) {
                    v_emit_str("; ");
                } else if (allow_tail && v_tok.kind == '}') {
                    if (v_cur_ret_type == TY_UNIT) {
                        if (e.type != TY_UNIT)
                            v_error(stmt_ln, "expected ';' or matching return type");
                        v_emit_str("; ");
                    } else {
                        if (e.type != v_cur_ret_type)
                            v_error(stmt_ln, "return type mismatch");
                        v_emit_insert(expr_start, "return ");
                        v_emit_str("; ");
                        always_returns = 1;
                    }
                } else {
                    v_expect(';');
                }
            }
        }
    }

    v_emit_str("} ");
    if (!allow_tail) {
        v_pop_vars(outer_n);
        v_scope_start = outer_scope;
        v_nconsts = outer_consts;
        v_scope_depth--;
    }
    v_depth--;
    return always_returns;
}

/* ---------- Top-Level Items: fn, enum, const ---------- */

static void v_parse_enum(void)
{
    struct v_tok name = v_expect_ident();
    if (v_nenums >= V_MAX_ENUMS) v_error(name.line, "too many enums");
    if (v_find_enum(name) >= 0) v_error(name.line, "duplicate enum");
    v_expect('{');
    struct v_enum *en = &v_enums[v_nenums];
    en->name = name;
    en->nvariants = 0;
    int next_val = 0;
    while (!v_take('}')) {
        if (v_tok.kind == VT_END) v_error(v_tok.line, "expected '}'");
        if (en->nvariants >= V_MAX_VARIANTS)
            v_error(v_tok.line, "too many enum variants");
        struct v_tok vname = v_expect_ident();
        for (unsigned i = 0; i < en->nvariants; ++i) {
            if (v_same(en->variants[i], vname))
                v_error(vname.line, "duplicate enum variant");
        }
        if (v_take('=')) {
            unsigned vln = v_tok.line;
            struct v_cval cv = v_const_expr();
            if (cv.type != TY_I32) v_error(vln, "enum discriminant must be i32");
            next_val = (int)cv.value;
        }
        en->variants[en->nvariants] = vname;
        en->values[en->nvariants] = next_val++;
        en->nvariants++;
        if (!v_take(',')) {
            v_expect('}');
            break;
        }
    }
    v_nenums++;
}

static void v_parse_fn(void)
{
    unsigned fn_ln = v_tok.line;
    struct v_tok name = v_expect_ident();
    if (v_nfuncs >= MAX_FUNCS) v_error(name.line, "too many functions (max 64)");
    if (v_is_builtin_name(name)) v_error(name.line, "cannot redefine built-in function");
    if (v_find_func(name) >= 0) v_error(name.line, "duplicate function");

    int is_main = v_matches(name, "main");
    unsigned fid = v_nfuncs++;
    struct v_func *fn = &v_funcs[fid];
    fn->name = name;
    fn->cname = fid;
    fn->is_main = is_main;
    fn->nparams = 0;
    fn->ret_type = TY_UNIT;

    v_expect('(');
    v_nvars = 0;
    v_scope_depth = 1;
    v_scope_start = 0;
    v_loop_depth = 0;
    v_next_cname = 0;
    v_next_tmp = 0;

    if (v_tok.kind != ')') {
        for (;;) {
            if (fn->nparams >= MAX_ARGS)
                v_error(v_tok.line, "too many arguments (max 8)");
            int is_mut = v_word("mut");
            struct v_tok pname = v_expect_ident();
            v_expect(':');
            unsigned ptype_ln = v_tok.line;
            int ptype = v_parse_type(0);
            if (ptype == TY_UNIT) v_error(ptype_ln, "parameter cannot have unit type");
            v_declare_var(pname, ptype, is_mut, -1, 0);
            fn->param_types[fn->nparams++] = ptype;
            if (!v_take(',')) break;
            if (v_tok.kind == ')') break;
        }
    }
    v_expect(')');

    if (is_main && fn->nparams)
        v_error(name.line, "main takes no arguments");

    if (v_take(VT_ARROW)) {
        unsigned rln = v_tok.line;
        fn->ret_type = v_parse_type(1);
        if (is_main && fn->ret_type != TY_UNIT && fn->ret_type != TY_I32)
            v_error(rln, "main must return () or i32");
    }

    v_sync_line(fn_ln);
    v_emit_str("int ");
    if (is_main) {
        v_emit_str("main(void) ");
    } else {
        v_emit_str("uf");
        v_emit_u32(fn->cname);
        v_emit_ch('(');
        if (!fn->nparams) {
            v_emit_str("void");
        } else {
            for (unsigned i = 0; i < fn->nparams; ++i) {
                if (i) v_emit_str(", ");
                v_emit_str("int ");
                v_emit_var(v_vars[i].cname);
            }
        }
        v_emit_str(") ");
    }

    v_cur_ret_type = fn->ret_type;
    unsigned outer_consts = v_nconsts;
    int always_returns = v_parse_block(1);
    v_pop_vars(0);
    v_nconsts = outer_consts;
    v_scope_depth = 0;

    if (fn->ret_type != TY_UNIT && !always_returns)
        v_error(name.line, "missing return value of declared type");
}

static void v_compile_program(void)
{
    v_cursor = v_input;
    v_line = 1;
    v_depth = 0;
    v_loop_depth = 0;
    v_loop_breaks = 0;
    v_scope_depth = 0;
    v_scope_start = 0;
    v_nvars = 0;
    v_nfuncs = 0;
    v_nconsts = 0;
    v_nenums = 0;
    v_out_len = 0;
    v_emit_line = 1;
    v_next_cname = 0;
    v_next_tmp = 0;

    v_next();
    while (v_tok.kind != VT_END) {
        if (v_word("fn")) {
            v_parse_fn();
        } else if (v_word("const")) {
            v_parse_const_decl();
        } else if (v_word("enum")) {
            v_parse_enum();
        } else {
            v_error(v_tok.line, "expected function definition 'fn'");
        }
    }

    int has_main = 0;
    for (unsigned i = 0; i < v_nfuncs; ++i) {
        if (v_funcs[i].is_main) { has_main = 1; break; }
    }
    if (!has_main) v_error(1, "missing fn main()");

    source[v_out_len] = 0;
    cursor = source;
    line = 1;
    pc = HEADER;
    depth = 0;
    nvars = 0;
    scope = 0;
    nfuncs = 0;
    loop = (struct loop){0};
    compile();
}

/* ---------- CLI Driver ---------- */

static int v_read_source(const char *path)
{
    long size = vibe_read_file(path, v_input, VIBE_IO_MAX);
    if (size == -VIBE_ENOSPC) return v_fail("source exceeds 64 KiB");
    if (size < 0) return v_fail("cannot read source");
    for (long i = 0; i < size; ++i)
        if (!v_input[i]) return v_fail("NUL byte in source");
    v_input[size] = 0;
    return 0;
}

static int v_cmd_help(void)
{
    vibe_print("Vibe 0.1 native compiler\n");
    vibe_print("Usage:\n");
    vibe_print("  vibe help                    Show this help\n");
    vibe_print("  vibe init NAME               Create /home/user/NAME.vibe\n");
    vibe_print("  vibe check SOURCE            Check syntax, types and ownership\n");
    vibe_print("  vibe run SOURCE              Compile and run in memory\n");
    vibe_print("  vibe build SOURCE [OUTPUT]   Compile to an x86-64 ELF64 binary\n");
    return 0;
}

static int v_cmd_init(const char *name)
{
    unsigned n = v_strlen(name);
    if (!n || n > 64) return v_fail("invalid program name");
    for (unsigned i = 0; i < n; ++i) {
        char c = name[i];
        int ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                 (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok) return v_fail("invalid program name");
    }

    char path[VIBE_PATH_MAX];
    const char *prefix = "/home/user/";
    const char *suffix = ".vibe";
    unsigned plen = v_strlen(prefix);
    unsigned slen = v_strlen(suffix);
    if (plen + n + slen >= sizeof(path)) return v_fail("path too long");
    v_memcpy(path, prefix, plen);
    v_memcpy(path + plen, name, n);
    v_memcpy(path + plen + n, suffix, slen + 1);

    static const char starter[] =
        "// Starter Vibe program\n"
        "fn main() {\n"
        "    println!(\"Hello from VibeOS!\");\n"
        "}\n";
    unsigned body_len = sizeof(starter) - 1;
    long written = vibe_save_file(path, starter, body_len);
    if (written == -VIBE_EEXIST) return v_fail("file already exists");
    if (written == -VIBE_EACCES) return v_fail("output must be under /home/user");
    if (written == -VIBE_ENOSPC) return v_fail("no space left to create file");
    if (written != (long)body_len) return v_fail("cannot create source file");

    vibe_print("vibe: created ");
    vibe_print(path);
    vibe_print("\n");
    return 0;
}

static int v_derive_output(const char *src, char *out, unsigned cap)
{
    unsigned len = v_strlen(src);
    if (len <= 5 || len >= cap) return 0;
    if (!v_streq(src + len - 5, ".vibe")) return 0;
    if (src[len - 6] == '/') return 0;
    if (!v_starts_with_ci(src, "/home/user/")) return 0;
    v_memcpy(out, src, len - 5);
    out[len - 5] = 0;
    return 1;
}

int main(int argc, char **argv)
{
    if (argc < 2) return v_cmd_help();
    const char *verb = argv[1];

    if (v_streq(verb, "help")) {
        return v_cmd_help();
    }
    if (v_streq(verb, "init")) {
        if (argc != 3) return v_fail("usage: vibe init NAME");
        return v_cmd_init(argv[2]);
    }
    if (v_streq(verb, "check")) {
        if (argc != 3) return v_fail("usage: vibe check SOURCE");
        if (v_read_source(argv[2])) return 1;
        v_compile_program();
        vibe_print("vibe: check passed\n");
        return 0;
    }
    if (v_streq(verb, "run")) {
        if (argc != 3) return v_fail("usage: vibe run SOURCE");
        if (v_read_source(argv[2])) return 1;
        v_compile_program();
        long written = vibe_save_file("/dev/launch", image, pc);
        if (written != (long)pc) return v_fail("cannot launch compiled program");
        vibe_print("vibe: running ");
        vibe_print(argv[2]);
        vibe_print("\n");
        return 0;
    }
    if (v_streq(verb, "build")) {
        if (argc != 3 && argc != 4) return v_fail("usage: vibe build SOURCE [OUTPUT]");
        char derived[VIBE_PATH_MAX];
        const char *out_path = 0;
        if (argc == 4) {
            out_path = argv[3];
        } else {
            if (!v_derive_output(argv[2], derived, sizeof(derived)))
                return v_fail("source must be /home/user/NAME.vibe or specify output path");
            out_path = derived;
        }
        if (v_read_source(argv[2])) return 1;
        v_compile_program();
        long written = vibe_save_file(out_path, image, pc);
        if (written == -VIBE_EEXIST) return v_fail("output already exists");
        if (written == -VIBE_EACCES) return v_fail("output must be under /home/user");
        if (written == -VIBE_ENOSPC) return v_fail("no space left to save output");
        if (written != (long)pc) return v_fail("cannot save output");
        vibe_print("vibe: wrote ");
        vibe_print(out_path);
        vibe_print(" (");
        vibe_print_uint(pc);
        vibe_print(" bytes)\n");
        return 0;
    }

    return v_fail("unknown command (try 'vibe help')");
}
