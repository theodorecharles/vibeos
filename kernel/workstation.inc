/* Single-screen Workstation console integration. The VMX protocol is the
 * register-based message transport documented by VMware open-vm-tools. */
struct VmChannel { u16 id; u32 cookie_high, cookie_low; };
struct VmReply { u32 status, value, type; };
static struct VmChannel toolbox;
static int toolbox_open, fit_available;
static u32 toolbox_last_poll;

static struct VmReply vm_message(struct VmChannel *channel, u32 operation, u32 value)
{
    u32 ax = VMMOUSE_MAGIC, cx = 30 | (operation << 16);
    u32 dx = ((u32)channel->id << 16) | VMMOUSE_PORT, si = channel->cookie_high, di = channel->cookie_low;
    __asm__ volatile ("inl %%dx, %%eax" : "+a"(ax), "+b"(value), "+c"(cx), "+d"(dx), "+S"(si), "+D"(di) : : "memory","cc");
    if (!operation && (cx & 0x10000)) {
        channel->id = dx >> 16; channel->cookie_high = si; channel->cookie_low = di;
    }
    return (struct VmReply){cx >> 16, value, dx >> 16};
}

static int vm_open(struct VmChannel *channel, u32 protocol)
{
    *channel = (struct VmChannel){0};
    return vm_message(channel, 0, protocol | 0x80000000).status & 1;
}

static int vm_send(struct VmChannel *channel, const char *data)
{
    unsigned size = k_strlen(data);
    if (!(vm_message(channel, 1, size).status & 1)) return 0;
    for (unsigned i = 0; i < size; i += 4) {
        u32 word = 0;
        k_memcpy(&word, data + i, size - i >= 4 ? 4 : size - i);
        if (!(vm_message(channel, 2, word).status & 1)) return 0;
    }
    return 1;
}

static int vm_receive(struct VmChannel *channel, char *out, unsigned cap)
{
    struct VmReply r = vm_message(channel, 3, 0);
    out[0] = 0;
    if (!(r.status & 1)) return 0;
    if (!(r.status & 2)) return 1;
    unsigned size = r.value;
    if (r.type != 1 || size >= cap) return 0;
    for (unsigned i = 0; i < size; i += 4) {
        r = vm_message(channel, 4, 1);
        if (!(r.status & 1) || r.type != 2) return 0;
        k_memcpy(out + i, &r.value, size - i >= 4 ? 4 : size - i);
    }
    out[size] = 0;
    return vm_message(channel, 5, 1).status & 1;
}

static int vm_capability(const char *request)
{
    struct VmChannel channel;
    char reply[128];
    if (!vm_open(&channel, 0x49435052)) return 0; /* RPCI, guest -> host */
    int ok = vm_send(&channel, request) && vm_receive(&channel, reply, sizeof(reply)) && reply[0] == '1';
    vm_message(&channel, 6, 0);
    return ok;
}

static int vm_dimension(const char **p, unsigned *n)
{
    while (**p == ' ') (*p)++;
    if (**p < '0' || **p > '9') return 0;
    *n = 0;
    while (**p >= '0' && **p <= '9') {
        *n = *n * 10 + (unsigned)(*(*p)++ - '0');
        if (*n > 16384) return 0;
    }
    return 1;
}

static int workstation_poll(void)
{
    static const char *reply = "";
    if (display_device != DISPLAY_VMWARE) return 0;
    u32 now = platform_ticks_ms();
    if (now - toolbox_last_poll < (toolbox_open ? 100u : 1000u)) return 0;
    toolbox_last_poll = now;
    if (!toolbox_open) {
        if (!vm_open(&toolbox, 0x4f4c4354)) return 0; /* TCLO, host -> guest */
        toolbox_open = 1; reply = "";
    }
    char request[512];
    if (!vm_send(&toolbox, reply) || !vm_receive(&toolbox, request, sizeof(request))) {
        vm_message(&toolbox, 6, 0);
        toolbox_open = fit_available = 0;
        return 0;
    }
    reply = "";
    if (!*request) return 0;
    char *args = request;
    while (*args && *args != ' ') args++;
    if (*args) *args++ = 0;
    if (str_eq_ci(request, "reset")) reply = "OK ATR toolbox";
    else if (str_eq_ci(request, "ping")) reply = "OK ";
    else if (str_eq_ci(request, "Capabilities_Register")) {
        fit_available = vm_capability("tools.capability.resolution_set 1") &&
                        vm_capability("tools.capability.resolution_server toolbox 1");
        vm_capability("tools.set.version 2147483647"); /* An independently managed guest service. */
        reply = "OK ";
        if (fit_available) serial_puts("Workstation console resize registered\n");
    } else if (str_eq_ci(request, "Resolution_Set")) {
        const char *p = args;
        unsigned width, height;
        reply = "ERROR size unavailable";
        if (vm_dimension(&p, &width) && vm_dimension(&p, &height) &&
            width >= 640 && height >= 480 && width <= MAX_SCREEN_W && height <= MAX_SCREEN_H) {
            if (width == screen_w && height == screen_h) reply = "OK ";
            else if (session_dialog != SESSION_PREVIEW && session_dialog != SESSION_DISPLAY && display_apply(width, height)) {
                reply = "OK ";
                return 1;
            }
        }
    } else reply = "ERROR Unsupported guest command";
    return 0;
}

static void host_clipboard(const char *direction)
{
    if (display_device != DISPLAY_VMWARE || !toolbox_open) {
        term_println("Host clipboard needs a connected Workstation console.");
        return;
    }
    if (str_eq_ci(direction, "get")) {
        u32 len = vmware_call(6, 0, NULL, NULL, NULL);
        if (!len || len > 65436) { term_println("No transferable host text. Copy text on the host and retry."); return; }
        for (u32 i = 0; i < len; i += 4) {
            u32 piece = vmware_call(7, 0, NULL, NULL, NULL);
            k_memcpy(desktop_clipboard + i, &piece, len - i < 4 ? len - i : 4);
        }
        desktop_clipboard[len] = 0;
        term_println("Host text copied. Ctrl+V pastes in a VibeOS app.");
    } else if (str_eq_ci(direction, "put")) {
        u32 len = k_strlen(desktop_clipboard);
        if (!len) { term_println("Copy text in VibeOS first."); return; }
        if (len > 65436) { term_println("Selection exceeds the Workstation clipboard limit."); return; }
        vmware_call(8, len, NULL, NULL, NULL);
        for (u32 i = 0; i < len; i += 4) {
            u32 piece = 0;
            k_memcpy(&piece, desktop_clipboard + i, len - i < 4 ? len - i : 4);
            vmware_call(9, piece, NULL, NULL, NULL);
        }
        term_println("Text sent to the Workstation console.");
    } else term_println("Usage: HOSTCLIP GET or HOSTCLIP PUT");
}
