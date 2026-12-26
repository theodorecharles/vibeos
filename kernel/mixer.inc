/* Multi-Channel Audio Mixer: persistent /etc/mixer.cfg, /proc/mixer snapshot,
 * interactive `mixer` shell command, and graphical VibeUI mixer console widget.
 * Keeps static BSS well under 1 KiB (172 bytes). */

#define MIXER_CFG_PATH    "/etc/mixer.cfg"
#define MIXER_AUDIO_PATH  "/etc/audio.cfg"
#define MIXER_CFG_VERSION 1u
#define MIXER_CFG_SIZE    32u

static int mixer_sel;
static int mixer_save_err;
static u32 mixer_filebuf_mask;
static char mixer_status[64];
static char mixer_track_label[AUDIO_TRACKS][24];

static void mixer_set_status(const char *msg)
{
    str_copy(mixer_status, msg ? msg : "", (int)sizeof(mixer_status));
}

static void mixer_append_i32(char *dst, int cap, int v)
{
    if (v < 0) {
        append_str(dst, cap, "-");
        append_u32(dst, cap, (u32)(-(v + 1)) + 1u);
    } else {
        append_u32(dst, cap, (u32)v);
    }
}

static u16 mixer_cfg_checksum(const u8 *rec, unsigned len)
{
    u32 sum = 0x5a3cu;
    for (unsigned i = 0; i < len; i++) {
        sum = ((sum << 3) ^ (sum >> 5) ^ rec[i]) & 0xffffu;
    }
    return (u16)sum;
}

static void mixer_load_cfg(void)
{
    u8 rec[MIXER_CFG_SIZE];
    u32 size = 0;
    if (!fs_read_file(MIXER_CFG_PATH, rec, sizeof(rec), &size) ||
        size != MIXER_CFG_SIZE) {
        return;
    }
    if (rec[0] != 'V' || rec[1] != 'M' || rec[2] != 'I' || rec[3] != 'X' ||
        rec[4] != MIXER_CFG_VERSION || rec[5] != AUDIO_BUS_COUNT) {
        return;
    }
    u16 expected = mixer_cfg_checksum(rec, MIXER_CFG_SIZE - 2u);
    u16 stored = (u16)rec[MIXER_CFG_SIZE - 2u] | ((u16)rec[MIXER_CFG_SIZE - 1u] << 8);
    if (stored != expected) return;

    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        const u8 *p = &rec[6 + b * 4];
        if (p[0] > 100u || p[1] > 1u || p[2] > 1u || p[3] > 200u) return;
    }
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        const u8 *p = &rec[6 + b * 4];
        audio_bus_set(b, (int)p[0], (int)p[1], (int)p[2], (int)p[3] - 100);
    }
}

static int mixer_save_cfg(void)
{
    u8 rec[MIXER_CFG_SIZE];
    k_memset(rec, 0, sizeof(rec));
    rec[0] = 'V';
    rec[1] = 'M';
    rec[2] = 'I';
    rec[3] = 'X';
    rec[4] = MIXER_CFG_VERSION;
    rec[5] = AUDIO_BUS_COUNT;
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        int vol = 100, mut = 0, sol = 0, pan = 0;
        audio_bus_get(b, &vol, &mut, &sol, &pan);
        u8 *p = &rec[6 + b * 4];
        p[0] = (u8)vol;
        p[1] = (u8)(mut ? 1 : 0);
        p[2] = (u8)(sol ? 1 : 0);
        p[3] = (u8)(pan + 100);
    }
    u16 csum = mixer_cfg_checksum(rec, MIXER_CFG_SIZE - 2u);
    rec[MIXER_CFG_SIZE - 2u] = (u8)(csum & 0xffu);
    rec[MIXER_CFG_SIZE - 1u] = (u8)((csum >> 8) & 0xffu);
    int ok = fs_write_file(MIXER_CFG_PATH, rec, sizeof(rec));
    mixer_save_err = !ok;
    if (!ok) mixer_set_status("Failed to save /etc/mixer.cfg");
    return ok;
}

static int mixer_set_master_persist(int vol, int mute)
{
    audio_set_master(vol, mute);
    u8 rec[3];
    rec[0] = 1u;
    rec[1] = (u8)audio_volume();
    rec[2] = (u8)audio_muted();
    int ok = fs_write_file(MIXER_AUDIO_PATH, rec, sizeof(rec));
    if (!ok) mixer_set_status("Failed to save /etc/audio.cfg");
    return ok;
}

static int mixer_any_solo(void)
{
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        int sol = 0;
        audio_bus_get(b, NULL, NULL, &sol, NULL);
        if (sol) return 1;
    }
    return 0;
}

static void mixer_clear_all_solo(void)
{
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        int vol = 100, mut = 0, sol = 0, pan = 0;
        audio_bus_get(b, &vol, &mut, &sol, &pan);
        if (sol) audio_bus_set(b, vol, mut, 0, pan);
    }
    mixer_save_cfg();
    mixer_set_status("All solos cleared");
}

static void mixer_play_chord(void)
{
    if (!audio_available()) {
        mixer_set_status(audio_output());
        return;
    }
    /* 4-voice Cmaj7 chord spread simultaneously across 4 distinct buses */
    audio_synth_play(0, AUDIO_BUS_SYNTH,  262u, AUDIO_WAVE_SINE,  65, 1400u);
    audio_synth_play(1, AUDIO_BUS_MUSIC,  330u, AUDIO_WAVE_CHIME, 65, 1400u);
    audio_synth_play(2, AUDIO_BUS_SYSTEM, 392u, AUDIO_WAVE_SINE,  60, 1400u);
    audio_synth_play(3, AUDIO_BUS_NATIVE, 494u, AUDIO_WAVE_CHIME, 60, 1400u);
    mixer_set_status("Playing 4-voice chord (Synth/Music/Sys/Native)");
}

static void mixer_stop_all_sources(void)
{
    audio_track_stop_all();
    audio_synth_stop_all();
    audio_native_clear();
    mixer_filebuf_mask = 0;
    for (int t = 0; t < AUDIO_TRACKS; t++) mixer_track_label[t][0] = 0;
    mixer_set_status("Stopped all tracks & synth voices");
}

static void mixer_reset_defaults(void)
{
    mixer_set_master_persist(70, 0);
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        audio_bus_set(b, 100, 0, 0, 0);
    }
    mixer_save_cfg();
    mixer_set_status("Mixer reset to defaults");
}

/* Format live mixer telemetry for /proc/mixer. Returns byte length written. */
static int mixer_proc_format(char *buf, int cap)
{
    if (!buf || cap <= 0) return 0;
    buf[0] = 0;
    int mpl = 0, mpr = 0;
    audio_master_peak(&mpl, &mpr);
    unsigned amask = audio_bus_active_mask();

    append_str(buf, cap, "output="); append_str(buf, cap, audio_output()); append_str(buf, cap, "\n");
    append_str(buf, cap, "available="); append_u32(buf, cap, (u32)(audio_available() ? 1 : 0)); append_str(buf, cap, "\n");
    append_str(buf, cap, "master_vol="); append_u32(buf, cap, (u32)audio_volume()); append_str(buf, cap, "\n");
    append_str(buf, cap, "master_muted="); append_u32(buf, cap, (u32)(audio_muted() ? 1 : 0)); append_str(buf, cap, "\n");
    append_str(buf, cap, "master_peak_l="); append_u32(buf, cap, (u32)mpl); append_str(buf, cap, "\n");
    append_str(buf, cap, "master_peak_r="); append_u32(buf, cap, (u32)mpr); append_str(buf, cap, "\n");
    append_str(buf, cap, "active_sources="); append_u32(buf, cap, (u32)audio_active_tracks()); append_str(buf, cap, "\n");
    append_str(buf, cap, "synth_active="); append_u32(buf, cap, (u32)audio_synth_active()); append_str(buf, cap, "\n");
    append_str(buf, cap, "native_queued="); append_u32(buf, cap, audio_native_queued()); append_str(buf, cap, "\n");

    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        int vol = 0, mut = 0, sol = 0, pan = 0, pl = 0, pr = 0;
        audio_bus_get(b, &vol, &mut, &sol, &pan);
        audio_bus_peak(b, &pl, &pr);
        append_str(buf, cap, "bus "); append_u32(buf, cap, (u32)b);
        append_str(buf, cap, " name=\""); append_str(buf, cap, audio_bus_name(b));
        append_str(buf, cap, "\" vol="); append_u32(buf, cap, (u32)vol);
        append_str(buf, cap, " muted="); append_u32(buf, cap, (u32)mut);
        append_str(buf, cap, " solo="); append_u32(buf, cap, (u32)sol);
        append_str(buf, cap, " pan="); mixer_append_i32(buf, cap, pan);
        append_str(buf, cap, " peak_l="); append_u32(buf, cap, (u32)pl);
        append_str(buf, cap, " peak_r="); append_u32(buf, cap, (u32)pr);
        append_str(buf, cap, " active="); append_u32(buf, cap, (amask & (1u << (unsigned)b)) ? 1u : 0u);
        append_str(buf, cap, "\n");
    }

    for (int t = 0; t < AUDIO_TRACKS; t++) {
        append_str(buf, cap, "track "); append_u32(buf, cap, (u32)t);
        append_str(buf, cap, " active="); append_u32(buf, cap, (u32)(audio_track_active(t) ? 1 : 0));
        append_str(buf, cap, " bus="); mixer_append_i32(buf, cap, audio_track_bus(t));
        append_str(buf, cap, "\n");
    }
    return k_strlen(buf);
}

static int mixer_parse_i32(const char *s, int *out)
{
    if (!s || !*s) return 0;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    else if (*s == '+') { s++; }
    if (!*s) return 0;
    int v = 0;
    while (*s) {
        if (*s < '0' || *s > '9') return 0;
        if (v > 100000) return 0;
        v = v * 10 + (*s - '0');
        s++;
    }
    *out = neg ? -v : v;
    return 1;
}

static int mixer_parse_bool(const char *s, int *out)
{
    if (str_eq_ci(s, "on") || str_eq_ci(s, "1") || str_eq_ci(s, "yes") || str_eq_ci(s, "true")) {
        *out = 1;
        return 1;
    }
    if (str_eq_ci(s, "off") || str_eq_ci(s, "0") || str_eq_ci(s, "no") || str_eq_ci(s, "false")) {
        *out = 0;
        return 1;
    }
    return 0;
}

/* Returns 0..AUDIO_BUS_COUNT-1 for a bus, or -1 if invalid. */
static int mixer_parse_bus(const char *arg)
{
    if (!arg || !*arg) return -1;
    int num = -1;
    if (mixer_parse_i32(arg, &num)) {
        return (num >= 0 && num < AUDIO_BUS_COUNT) ? num : -1;
    }
    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        if (str_eq_ci(arg, audio_bus_name(b))) return b;
    }
    if (str_eq_ci(arg, "music") || str_eq_ci(arg, "player")) return AUDIO_BUS_MUSIC;
    if (str_eq_ci(arg, "sfx") || str_eq_ci(arg, "doom_sfx") || str_eq_ci(arg, "doomsfx"))
        return AUDIO_BUS_DOOM_SFX;
    if (str_eq_ci(arg, "doom_mus") || str_eq_ci(arg, "doommus") ||
        str_eq_ci(arg, "midi") || str_eq_ci(arg, "doom"))
        return AUDIO_BUS_DOOM_MUS;
    if (str_eq_ci(arg, "system") || str_eq_ci(arg, "sys") || str_eq_ci(arg, "alerts"))
        return AUDIO_BUS_SYSTEM;
    if (str_eq_ci(arg, "synth") || str_eq_ci(arg, "studio")) return AUDIO_BUS_SYNTH;
    if (str_eq_ci(arg, "native") || str_eq_ci(arg, "apps") || str_eq_ci(arg, "app"))
        return AUDIO_BUS_NATIVE;
    return -1;
}

static void mixer_pad_to(char *buf, int cap, int target_len)
{
    int len = k_strlen(buf);
    while (len < target_len && len + 1 < cap) {
        buf[len++] = ' ';
    }
    buf[len] = 0;
}

static void mixer_print_bus_line(int b)
{
    int vol = 0, mut = 0, sol = 0, pan = 0, pl = 0, pr = 0;
    audio_bus_get(b, &vol, &mut, &sol, &pan);
    audio_bus_peak(b, &pl, &pr);
    unsigned amask = audio_bus_active_mask();
    char line[96];
    line[0] = 0;
    append_str(line, (int)sizeof(line), "  [");
    append_u32(line, (int)sizeof(line), (u32)b);
    append_str(line, (int)sizeof(line), "] ");
    append_str(line, (int)sizeof(line), audio_bus_name(b));
    mixer_pad_to(line, (int)sizeof(line), 21);
    append_u32(line, (int)sizeof(line), (u32)vol);
    append_str(line, (int)sizeof(line), "%");
    mixer_pad_to(line, (int)sizeof(line), 27);
    append_str(line, (int)sizeof(line), mut ? "M" : "-");
    append_str(line, (int)sizeof(line), sol ? "S" : "-");
    append_str(line, (int)sizeof(line), "  pan=");
    mixer_append_i32(line, (int)sizeof(line), pan);
    mixer_pad_to(line, (int)sizeof(line), 42);
    append_str(line, (int)sizeof(line), "VU:");
    append_u32(line, (int)sizeof(line), (u32)pl);
    append_str(line, (int)sizeof(line), "/");
    append_u32(line, (int)sizeof(line), (u32)pr);
    if (amask & (1u << (unsigned)b)) append_str(line, (int)sizeof(line), " *");
    term_println(line);
}

static void mixer_print_status(void)
{
    int mpl = 0, mpr = 0;
    audio_master_peak(&mpl, &mpr);
    char line[96];
    term_print("Audio: ");
    term_println(audio_output());

    line[0] = 0;
    append_str(line, (int)sizeof(line), "Master: ");
    append_u32(line, (int)sizeof(line), (u32)audio_volume());
    append_str(line, (int)sizeof(line), "%");
    if (audio_muted()) append_str(line, (int)sizeof(line), " (MUTED)");
    if (mixer_any_solo()) append_str(line, (int)sizeof(line), " [SOLO]");
    append_str(line, (int)sizeof(line), "  VU=");
    append_u32(line, (int)sizeof(line), (u32)mpl);
    append_str(line, (int)sizeof(line), "/");
    append_u32(line, (int)sizeof(line), (u32)mpr);
    append_str(line, (int)sizeof(line), "  active=");
    append_u32(line, (int)sizeof(line), (u32)audio_active_tracks());
    term_println(line);

    for (int b = 0; b < AUDIO_BUS_COUNT; b++) {
        mixer_print_bus_line(b);
    }

    int any_track = 0;
    for (int t = 0; t < AUDIO_TRACKS; t++) {
        if (!audio_track_active(t)) continue;
        any_track = 1;
        line[0] = 0;
        append_str(line, (int)sizeof(line), "  Track ");
        append_u32(line, (int)sizeof(line), (u32)t);
        append_str(line, (int)sizeof(line), " -> ");
        append_str(line, (int)sizeof(line), audio_bus_name(audio_track_bus(t)));
        if (mixer_track_label[t][0]) {
            append_str(line, (int)sizeof(line), " (");
            append_str(line, (int)sizeof(line), mixer_track_label[t]);
            append_str(line, (int)sizeof(line), ")");
        }
        term_println(line);
    }
    if (!any_track && audio_native_queued() > 0) {
        line[0] = 0;
        append_str(line, (int)sizeof(line), "  Native ring queued: ");
        append_u32(line, (int)sizeof(line), audio_native_queued());
        append_str(line, (int)sizeof(line), " frames");
        term_println(line);
    }
}

static void mixer_print_usage(void)
{
    term_println("Usage: mixer [status | set <bus|master> <0..100> |");
    term_println("              mute <bus|master> [on|off] | solo <bus> [on|off] |");
    term_println("              pan <bus> <-100..100> | test [bus] | chord |");
    term_println("              track <0..3> <path> [loop] | stop [0..3|all] | reset]");
    term_println("Buses: 0:music 1:sfx 2:doom_mus 3:system 4:synth 5:native");
}

static void mixer_shell_cmd(int argc, char **argv)
{
    if (argc <= 1 || (argc == 2 && str_eq_ci(argv[1], "status"))) {
        mixer_print_status();
        return;
    }

    if (str_eq_ci(argv[1], "set") && argc == 4) {
        int val = 0;
        if (!mixer_parse_i32(argv[3], &val) || val < 0 || val > 100) {
            term_println("mixer: volume must be 0..100");
            return;
        }
        if (str_eq_ci(argv[2], "master")) {
            mixer_set_master_persist(val, audio_muted());
            mixer_print_status();
            return;
        }
        int b = mixer_parse_bus(argv[2]);
        if (b < 0) { term_println("mixer: unknown bus"); return; }
        int vol = 0, mut = 0, sol = 0, pan = 0;
        audio_bus_get(b, &vol, &mut, &sol, &pan);
        audio_bus_set(b, val, mut, sol, pan);
        mixer_save_cfg();
        mixer_print_bus_line(b);
        return;
    }

    if (str_eq_ci(argv[1], "mute") && (argc == 3 || argc == 4)) {
        int flag = 0, has_flag = 0;
        if (argc == 4) {
            if (!mixer_parse_bool(argv[3], &flag)) {
                term_println("mixer: expected on or off");
                return;
            }
            has_flag = 1;
        }
        if (str_eq_ci(argv[2], "master")) {
            int next = has_flag ? flag : !audio_muted();
            mixer_set_master_persist(audio_volume(), next);
            term_println(next ? "Master muted." : "Master unmuted.");
            return;
        }
        int b = mixer_parse_bus(argv[2]);
        if (b < 0) { term_println("mixer: unknown bus"); return; }
        int vol = 0, mut = 0, sol = 0, pan = 0;
        audio_bus_get(b, &vol, &mut, &sol, &pan);
        int next = has_flag ? flag : !mut;
        audio_bus_set(b, vol, next, sol, pan);
        mixer_save_cfg();
        mixer_print_bus_line(b);
        return;
    }

    if (str_eq_ci(argv[1], "solo") && (argc == 3 || argc == 4)) {
        int b = mixer_parse_bus(argv[2]);
        if (b < 0) { term_println("mixer: unknown bus"); return; }
        int flag = 0, has_flag = 0;
        if (argc == 4) {
            if (!mixer_parse_bool(argv[3], &flag)) {
                term_println("mixer: expected on or off");
                return;
            }
            has_flag = 1;
        }
        int vol = 0, mut = 0, sol = 0, pan = 0;
        audio_bus_get(b, &vol, &mut, &sol, &pan);
        int next = has_flag ? flag : !sol;
        audio_bus_set(b, vol, mut, next, pan);
        mixer_save_cfg();
        mixer_print_bus_line(b);
        return;
    }

    if (str_eq_ci(argv[1], "pan") && argc == 4) {
        int b = mixer_parse_bus(argv[2]);
        if (b < 0) { term_println("mixer: unknown bus"); return; }
        int pan_val = 0;
        if (str_eq_ci(argv[3], "left") || str_eq_ci(argv[3], "l")) pan_val = -100;
        else if (str_eq_ci(argv[3], "center") || str_eq_ci(argv[3], "c")) pan_val = 0;
        else if (str_eq_ci(argv[3], "right") || str_eq_ci(argv[3], "r")) pan_val = 100;
        else if (!mixer_parse_i32(argv[3], &pan_val) || pan_val < -100 || pan_val > 100) {
            term_println("mixer: pan must be -100..100 (or left/center/right)");
            return;
        }
        int vol = 0, mut = 0, sol = 0, old_pan = 0;
        audio_bus_get(b, &vol, &mut, &sol, &old_pan);
        audio_bus_set(b, vol, mut, sol, pan_val);
        mixer_save_cfg();
        mixer_print_bus_line(b);
        return;
    }

    if (str_eq_ci(argv[1], "test") && (argc == 2 || argc == 3)) {
        if (!audio_available()) {
            term_println(audio_output());
            return;
        }
        int b = AUDIO_BUS_SYSTEM;
        if (argc == 3) {
            b = mixer_parse_bus(argv[2]);
            if (b < 0) { term_println("mixer: unknown bus"); return; }
        }
        audio_test_bus(b);
        term_print("Auditioning bus: ");
        term_println(audio_bus_name(b));
        return;
    }

    if (str_eq_ci(argv[1], "chord") && argc == 2) {
        if (!audio_available()) {
            term_println(audio_output());
            return;
        }
        mixer_play_chord();
        term_println("Playing 4-voice Cmaj7 chord across Synth, Music, System, Native.");
        return;
    }

    if (str_eq_ci(argv[1], "track") && (argc == 4 || argc == 5)) {
        int track = -1;
        if (!mixer_parse_i32(argv[2], &track) || track < 0 || track >= AUDIO_TRACKS) {
            term_println("mixer: track must be 0..3");
            return;
        }
        int loop = 0;
        if (argc == 5) {
            if (str_eq_ci(argv[4], "loop") || str_eq_ci(argv[4], "1")) loop = 1;
            else if (!str_eq_ci(argv[4], "once") && !str_eq_ci(argv[4], "0")) {
                term_println("mixer: expected optional 'loop'");
                return;
            }
        }
        if (!audio_available()) {
            term_println(audio_output());
            return;
        }
        /* Stop any track still pointing directly into shared file_buf before reading */
        for (int t = 0; t < AUDIO_TRACKS; t++) {
            if (mixer_filebuf_mask & (1u << (unsigned)t)) {
                audio_track_stop(t);
                mixer_filebuf_mask &= ~(1u << (unsigned)t);
            }
        }
        u32 size = 0;
        if (!fs_read_file(argv[3], file_buf, FS_FILE_MAX, &size) || !size) {
            term_println("mixer: file not found or unreadable");
            return;
        }
        int ok;
        if (size <= AUDIO_TRACK_POOL_MAX) {
            ok = audio_track_play_copy(track, AUDIO_BUS_MUSIC, file_buf, size, loop);
        } else {
            /* Keep PIT IRQ audio off shared file_buf to avoid aliasing on shell I/O. */
            term_println("mixer: track WAV exceeds 16 KiB pool limit (use play for large WAVs)");
            return;
        }
        if (!ok) {
            term_println("mixer: invalid WAV (use 8/16-bit mono or stereo PCM WAV)");
            return;
        }
        /* Save basename for compact status readout */
        const char *base = argv[3];
        for (const char *p = argv[3]; *p; p++) if (*p == '/') base = p + 1;
        str_copy(mixer_track_label[track], base, (int)sizeof(mixer_track_label[track]));
        char msg[80];
        msg[0] = 0;
        append_str(msg, (int)sizeof(msg), "Playing track ");
        append_u32(msg, (int)sizeof(msg), (u32)track);
        append_str(msg, (int)sizeof(msg), ": ");
        append_str(msg, (int)sizeof(msg), mixer_track_label[track]);
        if (loop) append_str(msg, (int)sizeof(msg), " (loop)");
        term_println(msg);
        return;
    }

    if (str_eq_ci(argv[1], "stop") && (argc == 2 || argc == 3)) {
        if (argc == 2 || str_eq_ci(argv[2], "all")) {
            mixer_stop_all_sources();
            term_println("All tracks and synth voices stopped.");
            return;
        }
        int track = -1;
        if (!mixer_parse_i32(argv[2], &track) || track < 0 || track >= AUDIO_TRACKS) {
            term_println("mixer: stop expects 0..3 or all");
            return;
        }
        audio_track_stop(track);
        mixer_filebuf_mask &= ~(1u << (unsigned)track);
        mixer_track_label[track][0] = 0;
        char msg[40];
        msg[0] = 0;
        append_str(msg, (int)sizeof(msg), "Track ");
        append_u32(msg, (int)sizeof(msg), (u32)track);
        append_str(msg, (int)sizeof(msg), " stopped.");
        term_println(msg);
        return;
    }

    if (str_eq_ci(argv[1], "reset") && argc == 2) {
        mixer_reset_defaults();
        term_println("Mixer reset to defaults.");
        mixer_print_status();
        return;
    }

    mixer_print_usage();
}

/* ---------------- Graphical VibeUI Mixer Console Widget ---------------- */

struct MixerRowLayout {
    int rx, ry, rw, rh;
    int label_w;
    int mid_x, mid_w;
    int fader_y, fader_h;
    int vu_y, vu_h;
    int vol_x, vol_w;
    int m_x, s_x, p_x, t_x;
    int btn_y, btn_h;
    int m_w, s_w, p_w, t_w;
};

static void mixer_toolbar_rects(int ox, int oy, int ow,
                                int *chord_x, int *stop_x, int *reset_x, int *by)
{
    *by = oy + 3;
    *reset_x = ox + ow - 6 - 48;
    *stop_x = *reset_x - 4 - 40;
    *chord_x = *stop_x - 4 - 48;
}

static int mixer_row_height(int oh)
{
    int body = oh - 26 - 18 - 2;
    int rh = body / (AUDIO_BUS_COUNT + 1);
    if (rh < 26) rh = 26;
    if (rh > 44) rh = 44;
    return rh;
}

static void mixer_row_layout(int ox, int oy, int ow, int oh, int row,
                             struct MixerRowLayout *L)
{
    int rh = mixer_row_height(oh);
    L->rx = ox + 6;
    L->rw = ow - 12;
    if (L->rw < 180) L->rw = 180;
    L->ry = oy + 26 + row * rh;
    L->rh = rh;

    L->m_w = 20;
    L->s_w = 20;
    L->p_w = 28;
    L->t_w = 20;
    L->btn_h = rh >= 32 ? 20 : 18;
    L->btn_y = L->ry + (rh - L->btn_h) / 2;

    L->t_x = L->rx + L->rw - L->t_w - 2;
    L->p_x = L->t_x - 3 - L->p_w;
    L->s_x = L->p_x - 3 - L->s_w;
    L->m_x = L->s_x - 3 - L->m_w;

    L->vol_w = 34;
    L->vol_x = L->m_x - 4 - L->vol_w;

    L->label_w = L->rw >= 480 ? 116 : (L->rw >= 350 ? 96 : 74);
    L->mid_x = L->rx + L->label_w + 4;
    L->mid_w = L->vol_x - 6 - L->mid_x;
    if (L->mid_w < 36) {
        int deficit = 36 - L->mid_w;
        L->label_w -= deficit;
        if (L->label_w < 44) L->label_w = 44;
        L->mid_x = L->rx + L->label_w + 4;
        L->mid_w = L->vol_x - 6 - L->mid_x;
        if (L->mid_w < 20) L->mid_w = 20;
    }

    L->fader_h = 11;
    L->vu_h = 9;
    int block_h = L->fader_h + 3 + L->vu_h;
    L->fader_y = L->ry + (rh - block_h) / 2;
    if (L->fader_y < L->ry + 2) L->fader_y = L->ry + 2;
    L->vu_y = L->fader_y + L->fader_h + 3;
}

static void mixer_format_pan(int pan, char *out, int cap)
{
    out[0] = 0;
    if (pan == 0) {
        str_copy(out, "C", cap);
    } else if (pan <= -95) {
        str_copy(out, "L", cap);
    } else if (pan >= 95) {
        str_copy(out, "R", cap);
    } else if (pan < 0) {
        append_str(out, cap, "L");
        append_u32(out, cap, (u32)((-pan + 5) / 10));
    } else {
        append_str(out, cap, "R");
        append_u32(out, cap, (u32)((pan + 5) / 10));
    }
}

static void mixer_draw_vu_strip(int x, int y, int w, int h, int level, int dimmed)
{
    if (w <= 2 || h <= 0) return;
    fill_rect(x, y, w, h, RGB(24, 30, 36));
    if (level < 0) level = 0;
    if (level > 100) level = 100;
    int lit = (w * level + 50) / 100;
    if (lit > w) lit = w;
    if (lit > 0) {
        int g_end = (w * 65) / 100;
        int y_end = (w * 85) / 100;
        int gw = lit < g_end ? lit : g_end;
        if (gw > 0) {
            fill_rect(x, y, gw, h, dimmed ? RGB(82, 108, 92) : RGB(38, 198, 98));
        }
        if (lit > g_end) {
            int yw = (lit < y_end ? lit : y_end) - g_end;
            if (yw > 0) {
                fill_rect(x + g_end, y, yw, h, dimmed ? RGB(130, 118, 76) : RGB(240, 186, 36));
            }
        }
        if (lit > y_end) {
            int rw = lit - y_end;
            if (rw > 0) {
                fill_rect(x + y_end, y, rw, h, dimmed ? RGB(144, 82, 82) : RGB(228, 56, 56));
            }
        }
    }
    /* Subtle LED meter scale ticks at 25%, 50%, 75% */
    if (w >= 40) {
        fill_rect(x + w / 4, y, 1, h, RGB(14, 18, 22));
        fill_rect(x + w / 2, y, 1, h, RGB(14, 18, 22));
        fill_rect(x + (w * 3) / 4, y, 1, h, RGB(14, 18, 22));
    }
}

static void mixer_draw_small_btn(int x, int y, int w, int h, const char *label,
                                 u32 bg, u32 fg, u32 border)
{
    fill_rect(x, y, w, h, bg);
    draw_rect(x, y, w, h, border);
    int tw = k_strlen(label) * FONT_W;
    int tx = x + (w - tw) / 2;
    if (tx < x + 1) tx = x + 1;
    int ty = y + (h - FONT_H) / 2;
    if (ty < y + 1) ty = y + 1;
    wm_text_fit(tx, ty, w - 2, label, fg, bg);
}

static void mixer_draw(struct Window *w, int ox, int oy, int ow, int oh)
{
    (void)w;
    if (ow < 160 || oh < 100) return;
    if (mixer_sel < 0 || mixer_sel > AUDIO_BUS_COUNT) mixer_sel = 0;

    u32 page_bg = a11y_bg(RGB(240, 244, 247));
    u32 ink = a11y_ink(RGB(20, 42, 58));
    u32 accent = accent_color();

    fill_rect(ox, oy, ow, oh, page_bg);

    /* Top toolbar: title + availability badge + Chord/Stop/Reset */
    fill_rect(ox, oy, ow, 24, a11y_bg(RGB(228, 235, 240)));
    ui_hline(ox, oy + 23, ow, RGB(194, 206, 214));
    int chord_x, stop_x, reset_x, by;
    mixer_toolbar_rects(ox, oy, ow, &chord_x, &stop_x, &reset_x, &by);

    int title_max = chord_x - (ox + 8) - 4;
    if (title_max > 0) {
        wm_text_fit(ox + 8, oy + 6, title_max, "AUDIO MIXER", ink, a11y_bg(RGB(228, 235, 240)));
    }
    if (title_max >= 140) {
        int avail = audio_available();
        int any_s = mixer_any_solo();
        const char *tag = !avail ? "NO HW" : (any_s ? "SOLO" : (audio_active_tracks() ? "LIVE" : "48kHz"));
        u32 tbg = !avail ? RGB(180, 188, 194) : (any_s ? RGB(224, 152, 24) : (audio_active_tracks() ? RGB(34, 168, 88) : accent));
        ui_badge(ox + 104, oy + 4, tag, tbg, RGB(255, 255, 255));
    }

    ui_button(chord_x, by, 48, 18, "Chord", 0, point_in_rect(ui_hover_x, ui_hover_y, chord_x, by, 48, 18));
    ui_button(stop_x,  by, 40, 18, "Stop",  0, point_in_rect(ui_hover_x, ui_hover_y, stop_x,  by, 40, 18));
    ui_button(reset_x, by, 48, 18, "Reset", 0, point_in_rect(ui_hover_x, ui_hover_y, reset_x, by, 48, 18));

    int any_solo = mixer_any_solo();
    unsigned amask = audio_bus_active_mask();
    int total_rows = AUDIO_BUS_COUNT + 1;

    for (int r = 0; r < total_rows; r++) {
        struct MixerRowLayout L;
        mixer_row_layout(ox, oy, ow, oh, r, &L);
        if (L.ry + L.rh > oy + oh - 18) break;

        int is_master = (r == 0);
        int bus = r - 1;
        int selected = (r == mixer_sel);

        int vol = 0, mut = 0, sol = 0, pan = 0, pl = 0, pr = 0;
        int active_src = 0;
        if (is_master) {
            vol = audio_volume();
            mut = audio_muted();
            audio_master_peak(&pl, &pr);
            active_src = audio_active_tracks() > 0;
        } else {
            audio_bus_get(bus, &vol, &mut, &sol, &pan);
            audio_bus_peak(bus, &pl, &pr);
            active_src = (amask & (1u << (unsigned)bus)) != 0;
        }
        int silenced = mut || (!is_master && any_solo && !sol);

        u32 row_bg = selected ? a11y_bg(RGB(224, 236, 246))
                   : is_master ? a11y_bg(RGB(232, 239, 244))
                   : (r & 1) ? a11y_bg(RGB(248, 250, 252))
                             : a11y_bg(RGB(242, 246, 249));
        u32 row_border = selected ? accent : RGB(204, 214, 222);

        fill_rect(L.rx, L.ry, L.rw, L.rh - 2, row_bg);
        draw_rect(L.rx, L.ry, L.rw, L.rh - 2, row_border);
        if (selected) {
            fill_rect(L.rx + 1, L.ry + 1, 3, L.rh - 4, accent);
        } else if (is_master) {
            fill_rect(L.rx + 1, L.ry + 1, 3, L.rh - 4, RGB(44, 92, 134));
        }

        /* Activity LED dot + channel name */
        u32 led = !audio_available() ? RGB(166, 174, 182)
                : silenced ? RGB(206, 74, 70)
                : active_src ? RGB(38, 194, 96)
                : RGB(178, 190, 198);
        fill_rect(L.rx + 7, L.ry + (L.rh - 8) / 2, 5, 5, led);
        const char *name = is_master ? "Master" : audio_bus_name(bus);
        u32 name_fg = silenced ? RGB(126, 136, 144) : ink;
        wm_text_fit(L.rx + 15, L.ry + (L.rh - FONT_H) / 2, L.label_w - 16, name, name_fg, row_bg);

        /* Clickable Volume Fader */
        fill_rect(L.mid_x, L.fader_y + 2, L.mid_w, L.fader_h - 4, RGB(202, 212, 220));
        draw_rect(L.mid_x, L.fader_y + 2, L.mid_w, L.fader_h - 4, RGB(158, 172, 182));
        int fill_w = ((L.mid_w - 2) * vol) / 100;
        u32 bar_col = silenced ? RGB(150, 160, 168)
                    : is_master ? ui_shade(accent, -10)
                    : accent;
        if (fill_w > 0) {
            fill_rect(L.mid_x + 1, L.fader_y + 3, fill_w, L.fader_h - 6, bar_col);
        }
        int knob_x = L.mid_x + ((L.mid_w - 6) * vol) / 100;
        fill_rect(knob_x, L.fader_y, 6, L.fader_h, RGB(255, 255, 255));
        draw_rect(knob_x, L.fader_y, 6, L.fader_h, selected ? accent : RGB(84, 98, 110));

        /* Live Dual Stereo Peak VU Meters (Top = L, Bottom = R) */
        mixer_draw_vu_strip(L.mid_x, L.vu_y, L.mid_w, 4, pl, silenced);
        fill_rect(L.mid_x, L.vu_y + 4, L.mid_w, 1, RGB(12, 16, 20));
        mixer_draw_vu_strip(L.mid_x, L.vu_y + 5, L.mid_w, 4, pr, silenced);

        /* Volume percentage readout */
        char vtxt[12];
        vtxt[0] = 0;
        if (mut) {
            str_copy(vtxt, "MUTE", (int)sizeof(vtxt));
        } else {
            append_u32(vtxt, (int)sizeof(vtxt), (u32)vol);
            append_str(vtxt, (int)sizeof(vtxt), "%");
        }
        wm_text_fit(L.vol_x, L.ry + (L.rh - FONT_H) / 2, L.vol_w, vtxt,
                    mut ? RGB(196, 52, 48) : ink, row_bg);

        /* M (Mute) button */
        int m_hov = point_in_rect(ui_hover_x, ui_hover_y, L.m_x, L.btn_y, L.m_w, L.btn_h);
        u32 m_bg = mut ? RGB(208, 56, 52) : (m_hov ? RGB(222, 232, 240) : RGB(246, 248, 250));
        u32 m_fg = mut ? RGB(255, 255, 255) : ink;
        mixer_draw_small_btn(L.m_x, L.btn_y, L.m_w, L.btn_h, "M",
                             m_bg, m_fg, mut ? RGB(156, 34, 30) : RGB(166, 178, 188));

        /* S (Solo) button (on Master: clears all solos if active) */
        int s_hov = point_in_rect(ui_hover_x, ui_hover_y, L.s_x, L.btn_y, L.s_w, L.btn_h);
        if (is_master) {
            u32 s_bg = any_solo ? RGB(232, 162, 24) : RGB(234, 239, 243);
            u32 s_fg = any_solo ? RGB(255, 255, 255) : RGB(150, 160, 168);
            mixer_draw_small_btn(L.s_x, L.btn_y, L.s_w, L.btn_h, any_solo ? "S" : "-",
                                 s_bg, s_fg, any_solo ? RGB(176, 114, 12) : RGB(194, 204, 212));
        } else {
            u32 s_bg = sol ? RGB(232, 162, 24) : (s_hov ? RGB(222, 232, 240) : RGB(246, 248, 250));
            u32 s_fg = sol ? RGB(255, 255, 255) : ink;
            mixer_draw_small_btn(L.s_x, L.btn_y, L.s_w, L.btn_h, "S",
                                 s_bg, s_fg, sol ? RGB(176, 114, 12) : RGB(166, 178, 188));
        }

        /* Pan button (on Master: shows active source count) */
        int p_hov = point_in_rect(ui_hover_x, ui_hover_y, L.p_x, L.btn_y, L.p_w, L.btn_h);
        if (is_master) {
            char ch_txt[8];
            ch_txt[0] = 0;
            append_u32(ch_txt, (int)sizeof(ch_txt), (u32)audio_active_tracks());
            append_str(ch_txt, (int)sizeof(ch_txt), "ch");
            mixer_draw_small_btn(L.p_x, L.btn_y, L.p_w, L.btn_h, ch_txt,
                                 RGB(234, 240, 244), RGB(66, 82, 94), RGB(188, 198, 206));
        } else {
            char ptxt[8];
            mixer_format_pan(pan, ptxt, (int)sizeof(ptxt));
            u32 p_bg = pan != 0 ? RGB(214, 232, 248) : (p_hov ? RGB(222, 232, 240) : RGB(246, 248, 250));
            u32 p_fg = pan != 0 ? RGB(24, 72, 122) : ink;
            mixer_draw_small_btn(L.p_x, L.btn_y, L.p_w, L.btn_h, ptxt,
                                 p_bg, p_fg, pan != 0 ? accent : RGB(166, 178, 188));
        }

        /* T (Test audition) button */
        int t_hov = point_in_rect(ui_hover_x, ui_hover_y, L.t_x, L.btn_y, L.t_w, L.btn_h);
        u32 t_bg = t_hov ? accent : RGB(246, 248, 250);
        u32 t_fg = t_hov ? RGB(255, 255, 255) : ink;
        mixer_draw_small_btn(L.t_x, L.btn_y, L.t_w, L.btn_h, "T",
                             t_bg, t_fg, t_hov ? ui_shade(accent, -25) : RGB(166, 178, 188));
    }

    /* Bottom status bar */
    const char *left = mixer_status[0] ? mixer_status : audio_output();
    const char *right = ow >= 420 ? "UP/DN SEL  L/R VOL  M/S/P/T" : "M/S/P/T  C:CHORD";
    ui_statusbar(ox, oy + oh - 18, ow, left, right);
}

static int mixer_cycle_pan(int pan)
{
    if (pan < -50) return -50;
    if (pan < 0) return 0;
    if (pan < 50) return 50;
    if (pan < 100) return 100;
    return -100;
}

static int mixer_click(struct Window *w, int ox, int oy, int ow, int oh, int mx, int my)
{
    (void)w;
    if (!point_in_rect(mx, my, ox, oy, ow, oh)) return 0;

    int chord_x, stop_x, reset_x, by;
    mixer_toolbar_rects(ox, oy, ow, &chord_x, &stop_x, &reset_x, &by);
    if (point_in_rect(mx, my, chord_x, by, 48, 18)) {
        mixer_play_chord();
        damage_all();
        return 1;
    }
    if (point_in_rect(mx, my, stop_x, by, 40, 18)) {
        mixer_stop_all_sources();
        damage_all();
        return 1;
    }
    if (point_in_rect(mx, my, reset_x, by, 48, 18)) {
        mixer_reset_defaults();
        damage_all();
        return 1;
    }

    int total_rows = AUDIO_BUS_COUNT + 1;
    for (int r = 0; r < total_rows; r++) {
        struct MixerRowLayout L;
        mixer_row_layout(ox, oy, ow, oh, r, &L);
        if (L.ry + L.rh > oy + oh - 18) break;
        if (!point_in_rect(mx, my, L.rx, L.ry, L.rw, L.rh)) continue;

        mixer_sel = r;
        int is_master = (r == 0);
        int bus = r - 1;

        /* Volume fader click */
        if (point_in_rect(mx, my, L.mid_x - 2, L.fader_y - 2, L.mid_w + 4, L.fader_h + 6)) {
            int dx = mx - L.mid_x;
            if (dx < 0) dx = 0;
            if (dx > L.mid_w) dx = L.mid_w;
            int pct = L.mid_w > 0 ? (dx * 100 + L.mid_w / 2) / L.mid_w : 0;
            if (pct > 100) pct = 100;
            if (is_master) {
                mixer_set_master_persist(pct, 0);
                mixer_set_status("Master volume updated");
            } else {
                int vol = 0, mut = 0, sol = 0, pan = 0;
                audio_bus_get(bus, &vol, &mut, &sol, &pan);
                audio_bus_set(bus, pct, 0, sol, pan);
                mixer_save_cfg();
                mixer_set_status(audio_bus_name(bus));
            }
            damage_all();
            return 1;
        }

        /* Mute button */
        if (point_in_rect(mx, my, L.m_x, L.btn_y, L.m_w, L.btn_h)) {
            if (is_master) {
                int next = !audio_muted();
                mixer_set_master_persist(audio_volume(), next);
                mixer_set_status(next ? "Master muted" : "Master unmuted");
            } else {
                int vol = 0, mut = 0, sol = 0, pan = 0;
                audio_bus_get(bus, &vol, &mut, &sol, &pan);
                audio_bus_set(bus, vol, !mut, sol, pan);
                mixer_save_cfg();
                mixer_set_status(!mut ? "Bus muted" : "Bus unmuted");
            }
            damage_all();
            return 1;
        }

        /* Solo button */
        if (point_in_rect(mx, my, L.s_x, L.btn_y, L.s_w, L.btn_h)) {
            if (is_master) {
                if (mixer_any_solo()) mixer_clear_all_solo();
            } else {
                int vol = 0, mut = 0, sol = 0, pan = 0;
                audio_bus_get(bus, &vol, &mut, &sol, &pan);
                audio_bus_set(bus, vol, mut, !sol, pan);
                mixer_save_cfg();
                mixer_set_status(!sol ? "Solo enabled" : "Solo disabled");
            }
            damage_all();
            return 1;
        }

        /* Pan button */
        if (point_in_rect(mx, my, L.p_x, L.btn_y, L.p_w, L.btn_h)) {
            if (!is_master) {
                int vol = 0, mut = 0, sol = 0, pan = 0;
                audio_bus_get(bus, &vol, &mut, &sol, &pan);
                int next_pan = mixer_cycle_pan(pan);
                audio_bus_set(bus, vol, mut, sol, next_pan);
                mixer_save_cfg();
                char msg[40];
                msg[0] = 0;
                append_str(msg, (int)sizeof(msg), audio_bus_name(bus));
                append_str(msg, (int)sizeof(msg), " pan ");
                mixer_append_i32(msg, (int)sizeof(msg), next_pan);
                mixer_set_status(msg);
            }
            damage_all();
            return 1;
        }

        /* Test audition button */
        if (point_in_rect(mx, my, L.t_x, L.btn_y, L.t_w, L.btn_h)) {
            if (!audio_available()) {
                mixer_set_status(audio_output());
            } else if (is_master) {
                audio_test();
                mixer_set_status("Testing Master (System Alerts)");
            } else {
                audio_test_bus(bus);
                char msg[48];
                msg[0] = 0;
                append_str(msg, (int)sizeof(msg), "Testing ");
                append_str(msg, (int)sizeof(msg), audio_bus_name(bus));
                mixer_set_status(msg);
            }
            damage_all();
            return 1;
        }

        damage_all();
        return 1;
    }

    return 1;
}

static int mixer_key(int key)
{
    int total_rows = AUDIO_BUS_COUNT + 1;
    if (mixer_sel < 0 || mixer_sel >= total_rows) mixer_sel = 0;
    int is_master = (mixer_sel == 0);
    int bus = mixer_sel - 1;

    if (key == KEY_UP) {
        mixer_sel = (mixer_sel + total_rows - 1) % total_rows;
        damage_all();
        return 1;
    }
    if (key == KEY_DOWN) {
        mixer_sel = (mixer_sel + 1) % total_rows;
        damage_all();
        return 1;
    }
    if (key == KEY_LEFT || key == '-' || key == KEY_RIGHT || key == '=' || key == '+') {
        int delta = (key == KEY_LEFT || key == '-') ? -5 : 5;
        if (is_master) {
            mixer_set_master_persist(audio_volume() + delta, audio_muted());
        } else {
            int vol = 0, mut = 0, sol = 0, pan = 0;
            audio_bus_get(bus, &vol, &mut, &sol, &pan);
            audio_bus_set(bus, vol + delta, mut, sol, pan);
            mixer_save_cfg();
        }
        damage_all();
        return 1;
    }
    if (key == 'm' || key == 'M') {
        if (is_master) {
            mixer_set_master_persist(audio_volume(), !audio_muted());
        } else {
            int vol = 0, mut = 0, sol = 0, pan = 0;
            audio_bus_get(bus, &vol, &mut, &sol, &pan);
            audio_bus_set(bus, vol, !mut, sol, pan);
            mixer_save_cfg();
        }
        damage_all();
        return 1;
    }
    if (key == 's' || key == 'S') {
        if (is_master) {
            if (mixer_any_solo()) mixer_clear_all_solo();
        } else {
            int vol = 0, mut = 0, sol = 0, pan = 0;
            audio_bus_get(bus, &vol, &mut, &sol, &pan);
            audio_bus_set(bus, vol, mut, !sol, pan);
            mixer_save_cfg();
        }
        damage_all();
        return 1;
    }
    if (key == 'p' || key == 'P' || key == '[' || key == ']') {
        if (!is_master) {
            int vol = 0, mut = 0, sol = 0, pan = 0;
            audio_bus_get(bus, &vol, &mut, &sol, &pan);
            int next_pan = (key == '[') ? pan - 25 : (key == ']') ? pan + 25 : mixer_cycle_pan(pan);
            audio_bus_set(bus, vol, mut, sol, next_pan);
            mixer_save_cfg();
        }
        damage_all();
        return 1;
    }
    if (key == 't' || key == 'T' || key == KEY_ENTER || key == ' ') {
        if (audio_available()) {
            if (is_master) audio_test();
            else audio_test_bus(bus);
        }
        damage_all();
        return 1;
    }
    if (key == 'c' || key == 'C') {
        mixer_play_chord();
        damage_all();
        return 1;
    }
    if (key == 'x' || key == 'X') {
        mixer_stop_all_sources();
        damage_all();
        return 1;
    }
    if (key == 'r' || key == 'R') {
        mixer_reset_defaults();
        damage_all();
        return 1;
    }
    return 0;
}
