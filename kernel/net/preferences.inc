/* The on-disk preference is either "auto" or four whitespace-separated IPv4 values. */
static void net_prefs_load(void)
{
    char saved[80], *parts[4];
    unsigned size;
    if (!fs_read_file("/etc/network.conf", (u8 *)saved, sizeof(saved)-1, &size)) return;
    saved[size] = 0;
    if (str_eq_ci(saved, "auto")) return;
    int count = 0;
    char *p = saved;
    while (*p && count < 4) {
        while (*p == ' ') p++;
        if (!*p) break;
        parts[count++] = p;
        while (*p && *p != ' ') p++;
        if (*p) *p++ = 0;
    }
    const char *error = count == 4 && !*p ? net_configure(parts[0], parts[1], parts[2], parts[3]) : "Invalid saved configuration";
    if (error) { serial_puts("Network settings: "); serial_puts(error); serial_puts("\n"); }
}
static void cmd_network(int argc, char **argv)
{
    if (argc == 1) {
        char details[180];
        net_details(details, sizeof(details));
        term_println(details);
        term_println("net auto  |  net manual IP MASK GATEWAY DNS");
        return;
    }
    char saved[80] = "auto";
    const char *error;
    if (argc == 2 && str_eq_ci(argv[1], "auto")) error = net_configure(NULL, NULL, NULL, NULL);
    else if (argc == 6 && str_eq_ci(argv[1], "manual")) {
        saved[0] = 0;
        for (int i = 2; i < 6; i++) {
            if (k_strlen(argv[i]) >= 16) { term_println("IPv4 address too long"); return; }
            if (i > 2) append_str(saved, sizeof(saved), " ");
            append_str(saved, sizeof(saved), argv[i]);
        }
        error = net_configure(argv[2], argv[3], argv[4], argv[5]);
    } else { term_println("Usage: net auto | net manual IP MASK GATEWAY DNS"); return; }
    if (error) term_println(error);
    else term_println(fs_write_file("/etc/network.conf", (u8 *)saved, k_strlen(saved)) ?
        "Network configuration saved" : "Network changed for this session; saving failed");
}
