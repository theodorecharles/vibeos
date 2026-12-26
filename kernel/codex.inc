/* Terminal's optional Codex link. No traffic or COM2 setup at boot.
 * VIBECX1 uses a request id and hex text, with one reply chunk in flight.
 * UART waits and the host's inference time never block the desktop. */
#define CODEX_UART 0x2f8
#define CODEX_INPUT 8192
#define CODEX_OUTPUT 16384
#define CODEX_CHUNK 32

static void shell_join(char *out, int max, int argc, char **argv, int first);

enum CodexState { CX_IDLE, CX_ACK, CX_REPLY, CX_MORE, CX_PRINT, CX_CANCEL };
static struct {
    enum CodexState state;
    char mode, header[18], path[INPUT_MAX];
    char tx[2 * CODEX_INPUT + 32], line[32 + 2 * CODEX_CHUNK];
    char text[CODEX_OUTPUT + 1];
    u32 tx_pos, tx_len, line_len, size, printed, deadline, fifo;
} cx;
static const char codex_hex[] = "0123456789abcdef";

static int codex_text_byte(u8 c)
{
    return (c >= 32 && c != 127) || c == '\t' || c == '\n' || c == '\r';
}

static int codex_nibble(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    c = upper_char(c);
    return c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
}

static int codex_uart_init(void)
{
    if (inb(CODEX_UART + 5) == 0xff) return 0;
    outb(CODEX_UART + 3, 0x80);
    outb(CODEX_UART, 1);          /* 115200 baud */
    outb(CODEX_UART + 1, 0);
    outb(CODEX_UART + 3, 3);      /* 8N1 */
    outb(CODEX_UART + 1, 0);      /* polled, no IRQ */
    outb(CODEX_UART + 2, 7);      /* enable and clear FIFOs */
    outb(CODEX_UART + 4, 3);
    cx.fifo = (inb(CODEX_UART + 2) & 0xc0) == 0xc0 ? 16 : 1;
    return 1;
}

static void codex_clear(void)
{
    k_memset(&cx, 0, sizeof(cx));
}

/* On cancel/lock immediately forget all unsent text, replies and paths. If
 * part of the original request was sent, invalidate that line before CANCEL. */
static void codex_reset(void)
{
    if (cx.state == CX_IDLE || cx.state == CX_PRINT) {
        codex_clear();
        return;
    }
    if (cx.state == CX_CANCEL) return;
    char header[sizeof(cx.header)];
    str_copy(header, cx.header, sizeof(header));
    u32 fifo = cx.fifo;
    int partial = cx.tx_pos && cx.tx_pos < cx.tx_len;
    codex_clear();
    cx.state = CX_CANCEL;
    cx.fifo = fifo;
    if (partial) str_copy(cx.tx, "!\n", sizeof(cx.tx));
    append_str(cx.tx, sizeof(cx.tx), header);
    append_str(cx.tx, sizeof(cx.tx), "CANCEL\n");
    cx.tx_len = k_strlen(cx.tx);
    cx.deadline = platform_ticks_ms() + 1000;
}

static int codex_stop(const char *message)
{
    codex_clear();
    if (term_col) term_putc('\n');
    term_println(message);
    return 1;
}

/* Choose the generator from the leaf name. Keep one absolute destination
 * throughout the request. x64_save_file rechecks its parent on completion. */
static char codex_destination(const char *path)
{
    int parent, home = fs_resolve("/home/user");
    char name[FS_NAME_MAX + 1];
    int n = k_strlen(path);
    if (!n || path[n - 1] == '/') return 0;
    if (*path != '/') str_copy(cx.path, "/home/user/", sizeof(cx.path));
    if (k_strlen(cx.path) + n >= INPUT_MAX) return 0;
    append_str(cx.path, sizeof(cx.path), path);
    if (!fs_is_dir(home) || !fs_parent_and_name(cx.path, &parent, name, sizeof(name)) ||
        !fs_is_descendant(parent, home)) return 0;
    for (int i = 0; cx.path[i]; ++i)
        if (cx.path[i] < 32 || cx.path[i] > 126) return 0;
    n = k_strlen(name);
    if (n > 2 && str_eq_ci(name + n - 2, ".c")) return 'C';
    if (n > 5 && str_eq_ci(name + n - 5, ".vibe")) return 'V';
    return 0;
}

static int codex_review(const char *path)
{
    if (!*cx.text) str_copy(cx.text, "Review this VibeOS file for bugs.", CODEX_INPUT);
    append_str(cx.text, CODEX_INPUT, "\nFile: ");
    append_str(cx.text, CODEX_INPUT, path);
    append_str(cx.text, CODEX_INPUT, "\n");
    u32 offset = k_strlen(cx.text), size;
    if (!fs_read_file(path, (u8 *)cx.text + offset, CODEX_INPUT - offset, &size) || !size)
        return 0;
    for (u32 i = 0; i < size; ++i)
        if (!codex_text_byte(cx.text[offset + i])) return 0;
    cx.text[offset + size] = 0;
    return 1;
}

static void codex_start(void)
{
    static u32 sequence;
    u32 id = platform_ticks_ms() ^ (++sequence * 0x9e3779b9u);
    str_copy(cx.header, "VIBECX1 ", sizeof(cx.header));
    for (int i = 0; i < 8; ++i) cx.header[8 + i] = codex_hex[id >> (28 - 4*i) & 15];
    cx.header[16] = ' ';
    cx.header[17] = 0;
    str_copy(cx.tx, cx.header, sizeof(cx.tx));
    u32 n = 17;
    cx.tx[n++] = cx.mode;
    cx.tx[n++] = ' ';
    for (u32 i = 0; cx.text[i]; ++i) {
        u8 c = cx.text[i];
        cx.tx[n++] = codex_hex[c >> 4];
        cx.tx[n++] = codex_hex[c & 15];
    }
    cx.tx[n++] = '\n';
    cx.tx_len = n;
    cx.text[0] = 0;
    cx.state = CX_ACK;
    cx.deadline = platform_ticks_ms() + 25000;
}

static void cmd_codex(int argc, char **argv)
{
    if (argc < 2 || str_eq_ci(argv[1], "help") || str_eq_ci(argv[1], "--help")) {
        term_println("Administrator only. Prompts go to the host Codex service. Keep secrets out.");
        term_println("codex [ask] QUESTION        Ask with or without quotes");
        term_println("codex review FILE [QUESTION]  Include one VibeFS text file (8 KiB total)");
        term_println("codex new NAME.c PROMPT     Save new C source under /home/user");
        term_println("codex new NAME.vibe PROMPT  Save new Vibe source under /home/user");
        term_println("codex status                Check the host bridge on COM2");
        term_println("codex cancel                Stop the pending request");
        return;
    }
    if (account_current() != 0) {
        term_println("Codex uses the host account. Sign in as the VibeOS administrator.");
        return;
    }
    if (shell_script_depth || shell_output_capture) {
        term_println("Codex requires an interactive Terminal command.");
        return;
    }
    if (str_eq_ci(argv[1], "cancel")) {
        if (cx.state == CX_IDLE) term_println("Codex: no pending request.");
        else { codex_reset(); term_println("Codex: cancelled."); }
        return;
    }
    if (cx.state != CX_IDLE) {
        term_println("Codex: request pending. Use codex cancel to stop.");
        return;
    }
    int review = str_eq_ci(argv[1], "review");
    int create = str_eq_ci(argv[1], "new");
    int status = str_eq_ci(argv[1], "status");
    int first = review || create ? 3 : str_eq_ci(argv[1], "ask") || status ? 2 : 1;
    if ((status && argc != 2) || argc < first || (create && argc == 3)) {
        term_println("Codex: check the arguments with codex help.");
        return;
    }
    shell_join(cx.text, CODEX_INPUT + 1, argc, argv, first);
    cx.mode = status ? 'P' : 'Q';
    if (create) {
        cx.mode = codex_destination(argv[2]);
        if (!cx.mode) {
            codex_stop("Codex: choose a .c or .vibe file under /home/user in an existing directory.");
            return;
        }
        if (fs_resolve(cx.path) >= 0) {
            codex_stop("Codex: file exists. Choose a new name.");
            return;
        }
    }
    if (review && !codex_review(argv[2])) {
        codex_stop("Codex: use a readable nonempty text file. Limit 8 KiB including the prompt.");
        return;
    }
    if (!status && !*cx.text) { codex_stop("Codex: enter a question or prompt."); return; }
    if (!codex_uart_init()) {
        codex_stop("Codex: COM2 unavailable. Start VibeOS with the Codex bridge enabled.");
        return;
    }
    if (status) term_println("Codex: checking the host bridge...");
    else {
        term_print("Codex: sending your prompt");
        if (review) { term_print(" and "); term_print(argv[2]); }
        term_println(" to the host Codex service...");
    }
    codex_start();
}

static int codex_frame(void)
{
    if (cx.line_len < 17) return 0;
    for (int i = 0; i < 17; ++i)
        if (cx.line[i] != cx.header[i]) return 0; /* stale request */
    char *token = cx.line + 17;
    if (cx.tx_pos < cx.tx_len) goto malformed;
    if (cx.state == CX_ACK && str_eq_ci(token, "ACK")) {
        cx.state = CX_REPLY;
        cx.deadline = platform_ticks_ms() + (cx.mode == 'P' ? 6000 : 130000);
        return 0;
    }
    char *data = token;
    while (*data && *data != ' ') ++data;
    if (!*data) goto malformed;
    *data++ = 0;
    int more = str_eq_ci(token, "MORE"), error = str_eq_ci(token, "ERR");
    if (cx.state == CX_ACK || (!more && !error && !str_eq_ci(token, "OK"))) goto malformed;
    int n = k_strlen(data);
    if (n > 2 * CODEX_CHUNK || (n & 1) || (more && !n)) goto malformed;
    for (int i = 0; i < n; i += 2) {
        int a = codex_nibble(data[i]), b = codex_nibble(data[i + 1]);
        if (a < 0 || b < 0 || cx.size >= CODEX_OUTPUT) goto malformed;
        u8 c = a * 16 + b;
        if (!codex_text_byte(c)) goto malformed;
        cx.text[cx.size++] = (char)c;
    }
    cx.text[cx.size] = 0;
    if (more) {
        cx.state = CX_MORE;
        cx.deadline = platform_ticks_ms() + 8000;
        str_copy(cx.tx, cx.header, sizeof(cx.tx));
        append_str(cx.tx, sizeof(cx.tx), "NEXT\n");
        cx.tx_pos = 0;
        cx.tx_len = k_strlen(cx.tx);
        return 0;
    }
    if (!cx.size) goto malformed;
    if (!error && cx.mode == 'P') {
        if (!str_eq_ci(cx.text, "pong")) goto malformed;
        return codex_stop("Codex: host bridge online.");
    }
    if (term_col) term_putc('\n');
    if (!error && (cx.mode == 'C' || cx.mode == 'V')) {
        int result = x64_save_file(cx.path, (u8 *)cx.text, cx.size);
        if (result > 0) {
            term_print("Codex: saved "); term_println(cx.path);
            return codex_stop(cx.mode == 'V'
                ? "Review with edit first. Check with vibe check FILE.vibe"
                : "Review with edit first. Build with cc FILE.c /home/user/program");
        }
        term_println("Codex: could not create the file. Showing the source instead.");
    } else term_println(error ? "Codex error:" : "Codex:");
    cx.state = CX_PRINT;
    return 1;
malformed:
    return codex_stop("Codex: invalid bridge reply. No file saved.");
}

static int codex_poll(void)
{
    if (cx.state == CX_IDLE) return 0;
    u32 now = platform_ticks_ms();
    if (cx.state == CX_PRINT) {
        for (u32 i = 0; i < 128; ++i) {
            term_putc(cx.text[cx.printed++]);
            if (cx.printed == cx.size) {
                if (term_col) term_putc('\n');
                codex_clear();
                break;
            }
            if (now != platform_ticks_ms()) break;
        }
        return 1;
    }
    if ((int)(now - cx.deadline) >= 0) {
        if (cx.state == CX_CANCEL) { codex_clear(); return 0; }
        return codex_stop(cx.state == CX_ACK ?
            "Codex: no reply. Check the host bridge and COM2." : "Codex: host request timed out.");
    }
    for (u32 budget = 0; budget < 256;) {
        u8 lsr = inb(CODEX_UART + 5);
        if (lsr & 0x1e) {
            if (cx.state == CX_CANCEL) { codex_clear(); return 0; }
            return codex_stop("Codex: COM2 transfer error. Please retry.");
        }
        if (cx.tx_pos < cx.tx_len) {
            if (!(lsr & 0x20)) break;
            for (u32 i = 0; i < cx.fifo && cx.tx_pos < cx.tx_len; ++i) {
                outb(CODEX_UART, cx.tx[cx.tx_pos++]);
                ++budget;
            }
            if (cx.tx_pos == cx.tx_len) {
                if (cx.state == CX_CANCEL) { codex_clear(); return 0; }
                if (cx.state == CX_ACK) cx.deadline = now + 6000;
            }
        } else if (lsr & 1) {
            char c = inb(CODEX_UART);
            ++budget;
            if (c == '\n') {
                cx.line[cx.line_len] = 0;
                int changed = codex_frame();
                cx.line_len = 0;
                if (changed) return 1;
            } else if (c != '\r') {
                if (c < 32 || c > 126 || cx.line_len + 1 >= sizeof(cx.line))
                    return codex_stop("Codex: invalid bridge frame. No file saved.");
                cx.line[cx.line_len++] = c;
            }
        } else break;
    }
    return 0;
}
