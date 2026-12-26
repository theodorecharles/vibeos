/* Freestanding C++23 x86-64 RFC 8259 JSON validator, formatter, minifier,
 * and path-query tool for VibeOS (/bin/json).
 *
 * AST nodes and decoded strings are allocated from a page-backed bump arena
 * on top of vibe_alloc. No host libc or STL headers are used. */
#include "vibe_util.h"

namespace {

constexpr vu_u32 MAX_DEPTH = 64u;
constexpr vu_u32 ARENA_CHUNK = 65536u;
constexpr unsigned long MAX_FILE_BYTES = 16ul * 1024ul * 1024ul;
constexpr vu_u32 SCRATCH_INIT_CAP = 4096u;

class Writer {
    static constexpr unsigned BUF_SIZE = 4096u;
    char buf[BUF_SIZE] = {};
    unsigned len = 0u;

public:
    constexpr Writer() = default;
    void flush() {
        if (len > 0) {
            vu_print_n(buf, len);
            len = 0;
        }
    }

    void putc(char c) {
        if (len == BUF_SIZE) flush();
        buf[len++] = c;
    }

    void write(const char *s, unsigned long n) {
        if (n == 0) return;
        if (n >= BUF_SIZE) {
            flush();
            vu_print_n(s, n);
            return;
        }
        if (len + n > BUF_SIZE) flush();
        vu_memcpy(buf + len, s, n);
        len += static_cast<unsigned>(n);
    }

    void puts(const char *s) {
        write(s, vu_strlen(s));
    }

    void put_uint(vu_u64 v) {
        char tmp[24];
        unsigned n = 0;
        do {
            tmp[n++] = static_cast<char>('0' + (v % 10u));
            v /= 10u;
        } while (v != 0);
        while (n > 0) putc(tmp[--n]);
    }

    void put_hex2(vu_u8 v) {
        static constexpr char hex[16] = {
            '0', '1', '2', '3', '4', '5', '6', '7',
            '8', '9', 'a', 'b', 'c', 'd', 'e', 'f'
        };
        putc(hex[(v >> 4) & 0x0Fu]);
        putc(hex[v & 0x0Fu]);
    }

    void indent(unsigned depth) {
        static constexpr char spaces[16] = {
            ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' ',
            ' ', ' ', ' ', ' ', ' ', ' ', ' ', ' '
        };
        unsigned total = depth * 2u;
        while (total > 0) {
            unsigned chunk = total > 16u ? 16u : total;
            write(spaces, chunk);
            total -= chunk;
        }
    }
};

static constinit Writer g_out;

class Arena {
    struct Block {
        Block *next;
        vu_u32 cap;
        vu_u32 used;
    };

    Block *cur = nullptr;
    bool oom = false;

public:
    void *alloc(unsigned long size, unsigned long align = 8ul) {
        if (oom) return nullptr;
        if (align == 0ul) align = 1ul;
        if (size > 32ul * 1024ul * 1024ul) {
            oom = true;
            return nullptr;
        }

        unsigned long aligned = 0ul;
        if (cur) {
            aligned = (static_cast<unsigned long>(cur->used) + (align - 1ul)) & ~(align - 1ul);
        }

        if (!cur || aligned + size > cur->cap) {
            unsigned long header = (sizeof(Block) + 7ul) & ~7ul;
            unsigned long need = header + size + align;
            unsigned long block_sz = need > ARENA_CHUNK
                                         ? ((need + 4095ul) & ~4095ul)
                                         : static_cast<unsigned long>(ARENA_CHUNK);
            if (block_sz > 0xFFFFFFFFul) {
                oom = true;
                return nullptr;
            }
            void *raw = vibe_alloc(static_cast<unsigned>(block_sz));
            if (!raw) {
                oom = true;
                return nullptr;
            }
            Block *b = static_cast<Block *>(raw);
            b->next = cur;
            b->cap = static_cast<vu_u32>(block_sz - header);
            b->used = 0u;
            cur = b;
            aligned = 0ul;
        }

        unsigned long header = (sizeof(Block) + 7ul) & ~7ul;
        vu_u8 *base = reinterpret_cast<vu_u8 *>(cur) + header;
        void *ptr = base + aligned;
        cur->used = static_cast<vu_u32>(aligned + size);
        return ptr;
    }

    template <typename T>
    T *alloc_one() {
        return static_cast<T *>(alloc(sizeof(T), alignof(T)));
    }

    char *copy_bytes(const char *src, vu_u32 n) {
        char *dst = static_cast<char *>(alloc(static_cast<unsigned long>(n) + 1ul, 1ul));
        if (!dst) return nullptr;
        if (n > 0) vu_memcpy(dst, src, n);
        dst[n] = '\0';
        return dst;
    }
};

class Scratch {
    char *buf = nullptr;
    vu_u32 cap = 0u;
    vu_u32 len = 0u;

    bool ensure(vu_u32 extra) {
        if (extra > 0x7FFFFFFFu - len) return false;
        vu_u32 need = len + extra;
        if (need <= cap) return true;
        vu_u32 next_cap = cap ? cap : SCRATCH_INIT_CAP;
        while (next_cap < need) {
            if (next_cap > 0x3FFFFFFFu) {
                next_cap = (need + 4095u) & ~4095u;
                break;
            }
            next_cap *= 2u;
        }
        char *next_buf = static_cast<char *>(vibe_alloc(next_cap));
        if (!next_buf) return false;
        if (buf && len > 0) vu_memcpy(next_buf, buf, len);
        buf = next_buf;
        cap = next_cap;
        return true;
    }

public:
    void clear() { len = 0u; }
    const char *data() const { return buf ? buf : ""; }
    vu_u32 size() const { return len; }

    bool push(char c) {
        if (!ensure(1u)) return false;
        buf[len++] = c;
        return true;
    }

    bool append(const char *s, vu_u32 n) {
        if (n == 0u) return true;
        if (!ensure(n)) return false;
        vu_memcpy(buf + len, s, n);
        len += n;
        return true;
    }

    bool push_utf8(vu_u32 cp) {
        if (cp <= 0x7Fu) {
            return push(static_cast<char>(cp));
        }
        if (cp <= 0x7FFu) {
            if (!ensure(2u)) return false;
            buf[len++] = static_cast<char>(0xC0u | (cp >> 6));
            buf[len++] = static_cast<char>(0x80u | (cp & 0x3Fu));
            return true;
        }
        if (cp <= 0xFFFFu) {
            if (!ensure(3u)) return false;
            buf[len++] = static_cast<char>(0xE0u | (cp >> 12));
            buf[len++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            buf[len++] = static_cast<char>(0x80u | (cp & 0x3Fu));
            return true;
        }
        if (cp <= 0x10FFFFu) {
            if (!ensure(4u)) return false;
            buf[len++] = static_cast<char>(0xF0u | (cp >> 18));
            buf[len++] = static_cast<char>(0x80u | ((cp >> 12) & 0x3Fu));
            buf[len++] = static_cast<char>(0x80u | ((cp >> 6) & 0x3Fu));
            buf[len++] = static_cast<char>(0x80u | (cp & 0x3Fu));
            return true;
        }
        return false;
    }
};

enum class Kind : vu_u8 {
    Null = 0,
    Bool,
    Number,
    String,
    Array,
    Object
};

const char *kind_name(Kind k) {
    switch (k) {
    case Kind::Null:   return "null";
    case Kind::Bool:   return "boolean";
    case Kind::Number: return "number";
    case Kind::String: return "string";
    case Kind::Array:  return "array";
    case Kind::Object: return "object";
    }
    return "value";
}

struct Value;

struct Member {
    const char *key;
    vu_u32 key_len;
    Value *val;
    Member *next;
};

struct Elem {
    Value *val;
    Elem *next;
};

struct Value {
    Kind kind;
    bool bool_val;
    union {
        struct {
            const char *ptr;
            vu_u32 len;
        } str;
        struct {
            Elem *head;
            Elem *tail;
            vu_u32 count;
        } arr;
        struct {
            Member *head;
            Member *tail;
            vu_u32 count;
        } obj;
    } as;
};

struct Stats {
    vu_u64 objects = 0u;
    vu_u64 arrays = 0u;
    vu_u64 values = 0u;
};

class Parser {
    const char *src;
    vu_u32 len;
    vu_u32 pos = 0u;
    vu_u32 line = 1u;
    vu_u32 col = 1u;
    vu_u32 depth = 0u;
    Arena &arena;
    Scratch scratch;
    Stats stats;
    bool failed = false;
    vu_u32 err_line = 1u;
    vu_u32 err_col = 1u;
    const char *err_msg = nullptr;

    static bool is_ws(vu_u8 c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r';
    }

    static bool is_digit(vu_u8 c) {
        return c >= '0' && c <= '9';
    }

    static int hex_val(vu_u8 c) {
        if (c >= '0' && c <= '9') return static_cast<int>(c - '0');
        if (c >= 'a' && c <= 'f') return static_cast<int>(c - 'a' + 10);
        if (c >= 'A' && c <= 'F') return static_cast<int>(c - 'A' + 10);
        return -1;
    }

    bool eof() const { return pos >= len; }

    vu_u8 peek() const {
        return pos < len ? static_cast<vu_u8>(src[pos]) : 0u;
    }

    vu_u8 advance() {
        vu_u8 c = static_cast<vu_u8>(src[pos++]);
        if (c == '\n') {
            ++line;
            col = 1u;
        } else if (c == '\r') {
            if (pos < len && src[pos] == '\n') {
                ++col;
            } else {
                ++line;
                col = 1u;
            }
        } else {
            ++col;
        }
        return c;
    }

    void skip_ws() {
        while (!eof() && is_ws(peek())) advance();
    }

    bool fail_at(vu_u32 l, vu_u32 c, const char *msg) {
        if (!failed) {
            failed = true;
            err_line = l;
            err_col = c;
            err_msg = msg;
        }
        return false;
    }

    bool fail(const char *msg) {
        return fail_at(line, col, msg);
    }

    Value *fail_null(const char *msg) {
        fail(msg);
        return nullptr;
    }

    Value *make_value(Kind k) {
        Value *v = arena.alloc_one<Value>();
        if (!v) return fail_null("out of memory");
        v->kind = k;
        return v;
    }

    bool parse_hex4(vu_u32 &out) {
        vu_u32 val = 0u;
        for (int i = 0; i < 4; ++i) {
            if (eof()) return fail("incomplete \\uXXXX escape in string");
            int d = hex_val(peek());
            if (d < 0) return fail("invalid hex digit in \\uXXXX escape");
            advance();
            val = (val << 4) | static_cast<vu_u32>(d);
        }
        out = val;
        return true;
    }

    bool consume_utf8(bool copy_to_scratch) {
        vu_u32 seq_line = line;
        vu_u32 seq_col = col;
        vu_u8 b0 = peek();

        unsigned need = 0u;
        if (b0 >= 0xC2u && b0 <= 0xDFu) {
            need = 2u;
        } else if (b0 >= 0xE0u && b0 <= 0xEFu) {
            need = 3u;
        } else if (b0 >= 0xF0u && b0 <= 0xF4u) {
            need = 4u;
        } else {
            return fail_at(seq_line, seq_col, "invalid UTF-8 byte in string");
        }

        if (pos + need > len) {
            return fail_at(seq_line, seq_col, "truncated UTF-8 sequence in string");
        }

        vu_u8 b1 = static_cast<vu_u8>(src[pos + 1u]);
        if (need == 2u) {
            if (b1 < 0x80u || b1 > 0xBFu) {
                return fail_at(seq_line, seq_col, "invalid UTF-8 sequence in string");
            }
        } else if (need == 3u) {
            vu_u8 b2 = static_cast<vu_u8>(src[pos + 2u]);
            if (b0 == 0xE0u) {
                if (b1 < 0xA0u || b1 > 0xBFu)
                    return fail_at(seq_line, seq_col, "overlong UTF-8 sequence in string");
            } else if (b0 == 0xEDu) {
                if (b1 < 0x80u || b1 > 0x9Fu)
                    return fail_at(seq_line, seq_col, "UTF-16 surrogate encoded in UTF-8 string");
            } else {
                if (b1 < 0x80u || b1 > 0xBFu)
                    return fail_at(seq_line, seq_col, "invalid UTF-8 sequence in string");
            }
            if (b2 < 0x80u || b2 > 0xBFu) {
                return fail_at(seq_line, seq_col, "invalid UTF-8 sequence in string");
            }
        } else {
            vu_u8 b2 = static_cast<vu_u8>(src[pos + 2u]);
            vu_u8 b3 = static_cast<vu_u8>(src[pos + 3u]);
            if (b0 == 0xF0u) {
                if (b1 < 0x90u || b1 > 0xBFu)
                    return fail_at(seq_line, seq_col, "overlong UTF-8 sequence in string");
            } else if (b0 == 0xF4u) {
                if (b1 < 0x80u || b1 > 0x8Fu)
                    return fail_at(seq_line, seq_col, "UTF-8 code point out of Unicode range");
            } else {
                if (b1 < 0x80u || b1 > 0xBFu)
                    return fail_at(seq_line, seq_col, "invalid UTF-8 sequence in string");
            }
            if (b2 < 0x80u || b2 > 0xBFu || b3 < 0x80u || b3 > 0xBFu) {
                return fail_at(seq_line, seq_col, "invalid UTF-8 sequence in string");
            }
        }

        for (unsigned i = 0u; i < need; ++i) {
            vu_u8 b = advance();
            if (copy_to_scratch && !scratch.push(static_cast<char>(b))) {
                return fail_at(seq_line, seq_col, "out of memory");
            }
        }
        return true;
    }

    bool parse_raw_string(const char *&out_ptr, vu_u32 &out_len) {
        if (eof() || peek() != '"') return fail("expected '\"'");
        advance();

        vu_u32 content_start = pos;
        bool had_escape = false;
        scratch.clear();

        while (!eof()) {
            vu_u8 c = peek();
            if (c == '"') {
                vu_u32 content_end = pos;
                advance();
                if (!had_escape) {
                    out_ptr = src + content_start;
                    out_len = content_end - content_start;
                    return true;
                }
                vu_u32 slen = scratch.size();
                if (slen == 0u) {
                    out_ptr = "";
                    out_len = 0u;
                    return true;
                }
                char *copy = arena.copy_bytes(scratch.data(), slen);
                if (!copy) return fail("out of memory");
                out_ptr = copy;
                out_len = slen;
                return true;
            }

            if (c == '\\') {
                if (!had_escape) {
                    had_escape = true;
                    if (!scratch.append(src + content_start, pos - content_start)) {
                        return fail("out of memory");
                    }
                }
                vu_u32 esc_line = line;
                vu_u32 esc_col = col;
                advance();
                if (eof()) return fail_at(esc_line, esc_col, "unterminated escape sequence in string");
                vu_u8 esc = advance();
                switch (esc) {
                case '"':  if (!scratch.push('"'))  return fail("out of memory"); break;
                case '\\': if (!scratch.push('\\')) return fail("out of memory"); break;
                case '/':  if (!scratch.push('/'))  return fail("out of memory"); break;
                case 'b':  if (!scratch.push('\b')) return fail("out of memory"); break;
                case 'f':  if (!scratch.push('\f')) return fail("out of memory"); break;
                case 'n':  if (!scratch.push('\n')) return fail("out of memory"); break;
                case 'r':  if (!scratch.push('\r')) return fail("out of memory"); break;
                case 't':  if (!scratch.push('\t')) return fail("out of memory"); break;
                case 'u': {
                    vu_u32 cp = 0u;
                    if (!parse_hex4(cp)) return false;
                    if (cp >= 0xD800u && cp <= 0xDBFFu) {
                        if (pos + 2u > len || src[pos] != '\\' || src[pos + 1u] != 'u') {
                            return fail_at(esc_line, esc_col, "unpaired high UTF-16 surrogate in string");
                        }
                        advance();
                        advance();
                        vu_u32 low = 0u;
                        if (!parse_hex4(low)) return false;
                        if (low < 0xDC00u || low > 0xDFFFu) {
                            return fail_at(esc_line, esc_col, "expected low UTF-16 surrogate after high surrogate");
                        }
                        cp = 0x10000u + (((cp - 0xD800u) << 10) | (low - 0xDC00u));
                    } else if (cp >= 0xDC00u && cp <= 0xDFFFu) {
                        return fail_at(esc_line, esc_col, "unpaired low UTF-16 surrogate in string");
                    }
                    if (!scratch.push_utf8(cp)) return fail("out of memory");
                    break;
                }
                default:
                    return fail_at(esc_line, esc_col, "invalid escape sequence in string");
                }
                continue;
            }

            if (c < 0x20u) {
                return fail("unescaped control character in string");
            }

            if (c < 0x80u) {
                advance();
                if (had_escape && !scratch.push(static_cast<char>(c))) {
                    return fail("out of memory");
                }
                continue;
            }

            if (!consume_utf8(had_escape)) return false;
        }

        return fail("unterminated string");
    }

    Value *parse_string() {
        const char *ptr = nullptr;
        vu_u32 slen = 0u;
        if (!parse_raw_string(ptr, slen)) return nullptr;
        Value *v = make_value(Kind::String);
        if (!v) return nullptr;
        v->as.str.ptr = ptr;
        v->as.str.len = slen;
        return v;
    }

    Value *parse_number() {
        vu_u32 start = pos;

        if (!eof() && peek() == '-') advance();

        if (eof()) return fail_null("expected digit in number");
        if (peek() == '0') {
            advance();
            if (!eof() && is_digit(peek())) {
                return fail_null("leading zeros are not allowed in numbers");
            }
        } else if (peek() >= '1' && peek() <= '9') {
            advance();
            while (!eof() && is_digit(peek())) advance();
        } else {
            return fail_null("expected digit in number");
        }

        if (!eof() && peek() == '.') {
            advance();
            if (eof() || !is_digit(peek())) {
                return fail_null("expected digit after decimal point");
            }
            while (!eof() && is_digit(peek())) advance();
        }

        if (!eof() && (peek() == 'e' || peek() == 'E')) {
            advance();
            if (!eof() && (peek() == '+' || peek() == '-')) advance();
            if (eof() || !is_digit(peek())) {
                return fail_null("expected digit in exponent");
            }
            while (!eof() && is_digit(peek())) advance();
        }

        Value *v = make_value(Kind::Number);
        if (!v) return nullptr;
        v->as.str.ptr = src + start;
        v->as.str.len = pos - start;
        return v;
    }

    Value *parse_literal(const char *lit, Kind k, bool bval, const char *err) {
        vu_u32 start_line = line;
        vu_u32 start_col = col;
        for (unsigned i = 0u; lit[i] != '\0'; ++i) {
            if (eof() || src[pos] != lit[i]) {
                fail_at(start_line, start_col, err);
                return nullptr;
            }
            advance();
        }
        Value *v = make_value(k);
        if (!v) return nullptr;
        v->bool_val = bval;
        return v;
    }

    Value *parse_array() {
        if (depth >= MAX_DEPTH) {
            return fail_null("maximum nesting depth (64) exceeded");
        }
        advance(); // '['
        ++depth;

        Value *arr = make_value(Kind::Array);
        if (!arr) return nullptr;

        skip_ws();
        if (!eof() && peek() == ']') {
            advance();
            --depth;
            ++stats.arrays;
            return arr;
        }

        for (;;) {
            skip_ws();
            if (eof()) return fail_null("unterminated array, expected value");
            if (peek() == ']') return fail_null("trailing comma in array");

            Value *item = parse_value();
            if (!item) return nullptr;

            Elem *node = arena.alloc_one<Elem>();
            if (!node) return fail_null("out of memory");
            node->val = item;
            node->next = nullptr;
            if (!arr->as.arr.head) {
                arr->as.arr.head = node;
            } else {
                arr->as.arr.tail->next = node;
            }
            arr->as.arr.tail = node;
            ++arr->as.arr.count;

            skip_ws();
            if (eof()) return fail_null("unterminated array, expected ',' or ']'");
            if (peek() == ',') {
                advance();
                continue;
            }
            if (peek() == ']') {
                advance();
                break;
            }
            return fail_null("expected ',' or ']' in array");
        }

        --depth;
        ++stats.arrays;
        return arr;
    }

    Value *parse_object() {
        if (depth >= MAX_DEPTH) {
            return fail_null("maximum nesting depth (64) exceeded");
        }
        advance(); // '{'
        ++depth;

        Value *obj = make_value(Kind::Object);
        if (!obj) return nullptr;

        skip_ws();
        if (!eof() && peek() == '}') {
            advance();
            --depth;
            ++stats.objects;
            return obj;
        }

        for (;;) {
            skip_ws();
            if (eof()) return fail_null("unterminated object, expected string key");
            if (peek() == '}') return fail_null("trailing comma in object");
            if (peek() != '"') return fail_null("expected string key in object");

            const char *key = nullptr;
            vu_u32 key_len = 0u;
            if (!parse_raw_string(key, key_len)) return nullptr;

            skip_ws();
            if (eof() || peek() != ':') {
                return fail_null("expected ':' after object key");
            }
            advance();

            skip_ws();
            Value *val = parse_value();
            if (!val) return nullptr;

            Member *mem = arena.alloc_one<Member>();
            if (!mem) return fail_null("out of memory");
            mem->key = key;
            mem->key_len = key_len;
            mem->val = val;
            mem->next = nullptr;
            if (!obj->as.obj.head) {
                obj->as.obj.head = mem;
            } else {
                obj->as.obj.tail->next = mem;
            }
            obj->as.obj.tail = mem;
            ++obj->as.obj.count;

            skip_ws();
            if (eof()) return fail_null("unterminated object, expected ',' or '}'");
            if (peek() == ',') {
                advance();
                continue;
            }
            if (peek() == '}') {
                advance();
                break;
            }
            return fail_null("expected ',' or '}' in object");
        }

        --depth;
        ++stats.objects;
        return obj;
    }

    Value *parse_value() {
        skip_ws();
        if (eof()) return fail_null("expected JSON value, got end of input");

        Value *v = nullptr;
        vu_u8 c = peek();
        switch (c) {
        case '{': v = parse_object(); break;
        case '[': v = parse_array(); break;
        case '"': v = parse_string(); break;
        case 't': v = parse_literal("true", Kind::Bool, true, "invalid literal, expected 'true'"); break;
        case 'f': v = parse_literal("false", Kind::Bool, false, "invalid literal, expected 'false'"); break;
        case 'n': v = parse_literal("null", Kind::Null, false, "invalid literal, expected 'null'"); break;
        default:
            if (c == '-' || is_digit(c)) {
                v = parse_number();
            } else {
                return fail_null("unexpected character while parsing value");
            }
            break;
        }
        if (v) ++stats.values;
        return v;
    }

public:
    Parser(const char *input, vu_u32 length, Arena &mem)
        : src(input), len(length), arena(mem) {}

    Value *parse_document() {
        skip_ws();
        Value *root = parse_value();
        if (!root) return nullptr;
        skip_ws();
        if (!eof()) {
            return fail_null("unexpected trailing data after JSON value");
        }
        return root;
    }

    const Stats &get_stats() const { return stats; }
    bool has_error() const { return failed; }
    vu_u32 error_line() const { return err_line; }
    vu_u32 error_col() const { return err_col; }
    const char *error_message() const { return err_msg ? err_msg : "syntax error"; }
};

void emit_escaped_string(Writer &out, const char *s, vu_u32 len) {
    out.putc('"');
    for (vu_u32 i = 0u; i < len; ++i) {
        vu_u8 c = static_cast<vu_u8>(s[i]);
        switch (c) {
        case '"':  out.puts("\\\""); break;
        case '\\': out.puts("\\\\"); break;
        case '\b': out.puts("\\b"); break;
        case '\f': out.puts("\\f"); break;
        case '\n': out.puts("\\n"); break;
        case '\r': out.puts("\\r"); break;
        case '\t': out.puts("\\t"); break;
        default:
            if (c < 0x20u) {
                out.puts("\\u00");
                out.put_hex2(c);
            } else {
                out.putc(static_cast<char>(c));
            }
            break;
        }
    }
    out.putc('"');
}

void emit_json(Writer &out, const Value *v, bool pretty, unsigned depth) {
    switch (v->kind) {
    case Kind::Null:
        out.puts("null");
        break;
    case Kind::Bool:
        out.puts(v->bool_val ? "true" : "false");
        break;
    case Kind::Number:
        out.write(v->as.str.ptr, v->as.str.len);
        break;
    case Kind::String:
        emit_escaped_string(out, v->as.str.ptr, v->as.str.len);
        break;
    case Kind::Array:
        if (!v->as.arr.head) {
            out.puts("[]");
            return;
        }
        out.putc('[');
        if (pretty) out.putc('\n');
        for (const Elem *e = v->as.arr.head; e; e = e->next) {
            if (pretty) out.indent(depth + 1u);
            emit_json(out, e->val, pretty, depth + 1u);
            if (e->next) out.putc(',');
            if (pretty) out.putc('\n');
        }
        if (pretty) out.indent(depth);
        out.putc(']');
        break;
    case Kind::Object:
        if (!v->as.obj.head) {
            out.puts("{}");
            return;
        }
        out.putc('{');
        if (pretty) out.putc('\n');
        for (const Member *m = v->as.obj.head; m; m = m->next) {
            if (pretty) out.indent(depth + 1u);
            emit_escaped_string(out, m->key, m->key_len);
            out.puts(pretty ? ": " : ":");
            emit_json(out, m->val, pretty, depth + 1u);
            if (m->next) out.putc(',');
            if (pretty) out.putc('\n');
        }
        if (pretty) out.indent(depth);
        out.putc('}');
        break;
    }
}

const Value *lookup_key(const Value *obj, const char *key, vu_u32 key_len) {
    const Value *found = nullptr;
    for (const Member *m = obj->as.obj.head; m; m = m->next) {
        if (m->key_len == key_len &&
            (key_len == 0u || vu_memcmp(m->key, key, key_len) == 0)) {
            found = m->val;
        }
    }
    return found;
}

const Value *lookup_index(const Value *arr, vu_u32 idx) {
    if (idx >= arr->as.arr.count) return nullptr;
    const Elem *e = arr->as.arr.head;
    for (vu_u32 i = 0u; i < idx && e; ++i) e = e->next;
    return e ? e->val : nullptr;
}

const Value *query_path(const Value *root, const char *path, Writer &err_out) {
    const Value *cur = root;
    const char *p = path;

    if (!p || *p == '\0') return cur;
    if (p[0] == '.' && p[1] == '\0') return cur;
    if (*p == '$') {
        ++p;
        if (*p == '\0') return cur;
        if (*p != '.' && *p != '[') {
            err_out.puts("ERROR query path: expected '.' or '[' after '$'\n");
            return nullptr;
        }
    }

    Scratch key_buf;

    while (*p != '\0') {
        if (*p == '.') {
            ++p;
            if (*p == '\0') {
                err_out.puts("ERROR query path: trailing '.'\n");
                return nullptr;
            }
            if (*p == '.') {
                err_out.puts("ERROR query path: unexpected '..'\n");
                return nullptr;
            }
        }

        if (*p == '[') {
            ++p;
            if (*p == '"' || *p == '\'') {
                char quote = *p++;
                key_buf.clear();
                while (*p != '\0' && *p != quote) {
                    if (*p == '\\') {
                        ++p;
                        if (*p == '\0') {
                            err_out.puts("ERROR query path: unterminated escape in quoted key\n");
                            return nullptr;
                        }
                        char ch = *p++;
                        if (ch == 'n') ch = '\n';
                        else if (ch == 'r') ch = '\r';
                        else if (ch == 't') ch = '\t';
                        if (!key_buf.push(ch)) {
                            err_out.puts("ERROR query: out of memory\n");
                            return nullptr;
                        }
                    } else {
                        if (!key_buf.push(*p++)) {
                            err_out.puts("ERROR query: out of memory\n");
                            return nullptr;
                        }
                    }
                }
                if (*p != quote) {
                    err_out.puts("ERROR query path: unterminated quoted key\n");
                    return nullptr;
                }
                ++p;
                if (*p != ']') {
                    err_out.puts("ERROR query path: expected ']' after quoted key\n");
                    return nullptr;
                }
                ++p;

                if (cur->kind != Kind::Object) {
                    err_out.puts("ERROR query: cannot access key '");
                    err_out.write(key_buf.data(), key_buf.size());
                    err_out.puts("' on ");
                    err_out.puts(kind_name(cur->kind));
                    err_out.putc('\n');
                    return nullptr;
                }
                const Value *next = lookup_key(cur, key_buf.data(), key_buf.size());
                if (!next) {
                    err_out.puts("ERROR query: key '");
                    err_out.write(key_buf.data(), key_buf.size());
                    err_out.puts("' not found\n");
                    return nullptr;
                }
                cur = next;
            } else if (*p >= '0' && *p <= '9') {
                vu_u64 idx = 0u;
                while (*p >= '0' && *p <= '9') {
                    idx = idx * 10u + static_cast<vu_u64>(*p - '0');
                    if (idx > 0xFFFFFFFFull) {
                        err_out.puts("ERROR query path: array index overflow\n");
                        return nullptr;
                    }
                    ++p;
                }
                if (*p != ']') {
                    err_out.puts("ERROR query path: expected ']' after array index\n");
                    return nullptr;
                }
                ++p;

                if (cur->kind != Kind::Array) {
                    err_out.puts("ERROR query: cannot index ");
                    err_out.puts(kind_name(cur->kind));
                    err_out.puts(" with [");
                    err_out.put_uint(idx);
                    err_out.puts("]\n");
                    return nullptr;
                }
                const Value *next = lookup_index(cur, static_cast<vu_u32>(idx));
                if (!next) {
                    err_out.puts("ERROR query: array index ");
                    err_out.put_uint(idx);
                    err_out.puts(" out of bounds (length ");
                    err_out.put_uint(cur->as.arr.count);
                    err_out.puts(")\n");
                    return nullptr;
                }
                cur = next;
            } else {
                err_out.puts("ERROR query path: expected array index or quoted key inside '[...]'\n");
                return nullptr;
            }

            if (*p != '\0' && *p != '.' && *p != '[') {
                err_out.puts("ERROR query path: expected '.' or '[' after ']'\n");
                return nullptr;
            }
            continue;
        }

        const char *seg_start = p;
        while (*p != '\0' && *p != '.' && *p != '[') {
            if (*p == ']') {
                err_out.puts("ERROR query path: unexpected ']'\n");
                return nullptr;
            }
            ++p;
        }
        vu_u32 seg_len = static_cast<vu_u32>(p - seg_start);
        if (seg_len == 0u) {
            err_out.puts("ERROR query path: empty path segment\n");
            return nullptr;
        }

        if (cur->kind != Kind::Object) {
            err_out.puts("ERROR query: cannot access key '");
            err_out.write(seg_start, seg_len);
            err_out.puts("' on ");
            err_out.puts(kind_name(cur->kind));
            err_out.putc('\n');
            return nullptr;
        }
        const Value *next = lookup_key(cur, seg_start, seg_len);
        if (!next) {
            err_out.puts("ERROR query: key '");
            err_out.write(seg_start, seg_len);
            err_out.puts("' not found\n");
            return nullptr;
        }
        cur = next;
    }

    return cur;
}

void print_usage(Writer &out) {
    out.puts("usage: run json [-v | -p | -m | -q PATH] FILE\n");
    out.puts("  (default) / -v   validate JSON and report counts\n");
    out.puts("  -p               pretty-print formatted JSON\n");
    out.puts("  -m               output minified JSON\n");
    out.puts("  -q PATH          query path (e.g. user.name, items[1].price, tags[0])\n");
}

} // namespace

int main(int argc, char **argv) {
    if (argc < 2) {
        print_usage(g_out);
        g_out.flush();
        return 2;
    }

    enum class Mode : vu_u8 {
        Default,
        Validate,
        Pretty,
        Minify,
        Query
    };

    Mode mode = Mode::Default;
    bool query_minify = false;
    const char *query = nullptr;
    const char *file_path = nullptr;

    for (int i = 1; i < argc; ++i) {
        const char *arg = argv[i];
        if (vu_strcmp(arg, "-h") == 0 || vu_strcmp(arg, "--help") == 0) {
            print_usage(g_out);
            g_out.flush();
            return 0;
        } else if (vu_strcmp(arg, "-v") == 0) {
            if (mode != Mode::Default && mode != Mode::Validate) {
                g_out.puts("json: conflicting mode flags\n");
                print_usage(g_out);
                g_out.flush();
                return 2;
            }
            mode = Mode::Validate;
        } else if (vu_strcmp(arg, "-p") == 0) {
            if (mode == Mode::Query) {
                query_minify = false;
            } else if (mode != Mode::Default && mode != Mode::Pretty) {
                g_out.puts("json: conflicting mode flags\n");
                print_usage(g_out);
                g_out.flush();
                return 2;
            } else {
                mode = Mode::Pretty;
            }
        } else if (vu_strcmp(arg, "-m") == 0) {
            if (mode == Mode::Query) {
                query_minify = true;
            } else if (mode != Mode::Default && mode != Mode::Minify) {
                g_out.puts("json: conflicting mode flags\n");
                print_usage(g_out);
                g_out.flush();
                return 2;
            } else {
                mode = Mode::Minify;
            }
        } else if (vu_strcmp(arg, "-q") == 0) {
            if (mode == Mode::Minify) {
                query_minify = true;
            } else if (mode == Mode::Pretty) {
                query_minify = false;
            } else if (mode != Mode::Default) {
                g_out.puts("json: conflicting mode flags\n");
                print_usage(g_out);
                g_out.flush();
                return 2;
            }
            if (i + 1 >= argc) {
                g_out.puts("json: -q requires a PATH argument\n");
                print_usage(g_out);
                g_out.flush();
                return 2;
            }
            mode = Mode::Query;
            query = argv[++i];
        } else if (arg[0] == '-' && arg[1] != '\0') {
            g_out.puts("json: unknown option: ");
            g_out.puts(arg);
            g_out.putc('\n');
            print_usage(g_out);
            g_out.flush();
            return 2;
        } else {
            if (file_path) {
                g_out.puts("json: unexpected argument: ");
                g_out.puts(arg);
                g_out.putc('\n');
                print_usage(g_out);
                g_out.flush();
                return 2;
            }
            file_path = arg;
        }
    }

    if (!file_path) {
        g_out.puts("json: missing FILE argument\n");
        print_usage(g_out);
        g_out.flush();
        return 2;
    }

    long fsize = vibe_file_size(file_path);
    if (fsize < 0) {
        g_out.puts("json: ");
        if (fsize == -VIBE_ENOENT) {
            g_out.puts("file not found: ");
        } else if (fsize == -VIBE_EISDIR) {
            g_out.puts("is a directory: ");
        } else {
            g_out.puts("cannot read: ");
        }
        g_out.puts(file_path);
        g_out.putc('\n');
        g_out.flush();
        return 1;
    }

    if (static_cast<unsigned long>(fsize) > MAX_FILE_BYTES) {
        g_out.puts("json: file too large: ");
        g_out.puts(file_path);
        g_out.putc('\n');
        g_out.flush();
        return 1;
    }

    unsigned long file_len = 0ul;
    char *input = vu_read_all(file_path, &file_len);
    if (!input) {
        g_out.puts("json: failed to read: ");
        g_out.puts(file_path);
        g_out.putc('\n');
        g_out.flush();
        return 1;
    }

    Arena arena;
    Parser parser(input, static_cast<vu_u32>(file_len), arena);
    Value *root = parser.parse_document();

    if (!root || parser.has_error()) {
        g_out.puts("ERROR line ");
        g_out.put_uint(parser.error_line());
        g_out.puts(" col ");
        g_out.put_uint(parser.error_col());
        g_out.puts(": ");
        g_out.puts(parser.error_message());
        g_out.putc('\n');
        g_out.flush();
        return 1;
    }

    if (mode == Mode::Default || mode == Mode::Validate) {
        const Stats &st = parser.get_stats();
        g_out.puts("VALID JSON (");
        g_out.put_uint(st.objects);
        g_out.puts(" objects, ");
        g_out.put_uint(st.arrays);
        g_out.puts(" arrays, ");
        g_out.put_uint(st.values);
        g_out.puts(" values)\n");
        g_out.flush();
        return 0;
    }

    if (mode == Mode::Pretty) {
        emit_json(g_out, root, true, 0u);
        g_out.putc('\n');
        g_out.flush();
        return 0;
    }

    if (mode == Mode::Minify) {
        emit_json(g_out, root, false, 0u);
        g_out.putc('\n');
        g_out.flush();
        return 0;
    }

    const Value *result = query_path(root, query, g_out);
    if (!result) {
        g_out.flush();
        return 1;
    }

    if (result->kind == Kind::String) {
        g_out.write(result->as.str.ptr, result->as.str.len);
        g_out.putc('\n');
    } else if (result->kind == Kind::Object || result->kind == Kind::Array) {
        emit_json(g_out, result, !query_minify, 0u);
        g_out.putc('\n');
    } else {
        emit_json(g_out, result, false, 0u);
        g_out.putc('\n');
    }

    g_out.flush();
    return 0;
}
