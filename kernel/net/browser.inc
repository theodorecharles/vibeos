/* Guest desktop adapter for the cooperative HTTP reader. */
#include "document.h"

#define BROWSER_TABS 3
#define BROWSER_HISTORY 12
struct browser_tab {
    char title[100], post_body[WEB_POST_MAX + 1];
    int post, posted;
    u32 clicks[64];
    unsigned click_count;
    char address[WEB_URL_MAX], url[WEB_URL_MAX];
    char history[BROWSER_HISTORY][WEB_URL_MAX];
    char saved[80], notice[120];
    int history_count, history_index, redirects;
    int address_focus, selected, cursor, scroll, scroll_px, queued, used;
    int classic;
    struct web_response response;
};
static struct browser_tab tabs[BROWSER_TABS];
static struct browser_tab *tab = &tabs[0], *transfer_tab;
static int browser_cols, browser_rows, browser_line_count;
static unsigned browser_line[WEB_DATA_MAX + 1];
static unsigned seen_revision, painted_bytes, progress_tick, transfer_started;
static const char *seen_network;
static int edit_form = -1, find_edit, field_selected;
static int focused_link = -1, page_anchor = -1, page_cursor = -1;
static char field_text[128];
static struct picture web_picture;
static int browser_zoom, reload_picture, seen_audio_playing;
static int text_zoom = 1;
static int sound_web_playing(const void *owner);

#include "resources.inc"
#include "rich.inc"
#include "libweb.inc"

/* Only navigation entries are stored. Restoring a tab never issues a request
 * until the user chooses Reload, Back or Forward. */
static u8 session_urls[5 + BROWSER_TABS * (3 + BROWSER_HISTORY * WEB_URL_MAX)];

static int browser_store_history(void)
{
    unsigned pos = 5;
    k_memcpy(session_urls, "VBS1", 4);
    session_urls[4] = (u8)(tab - tabs);
    for (int i = 0; i < BROWSER_TABS; i++) {
        struct browser_tab *t = &tabs[i];
        session_urls[pos++] = t->used;
        session_urls[pos++] = t->used ? t->history_count : 0;
        session_urls[pos++] = t->used ? t->history_index + 1 : 0;
        for (int j = 0; t->used && j < t->history_count; j++) {
            unsigned n = k_strlen(t->history[j]) + 1;
            k_memcpy(session_urls + pos, t->history[j], n);
            pos += n;
        }
    }
    if (fs_write_file("/etc/browser.session", session_urls, pos)) return 1;
    str_copy(tab->notice, "Storage error. Browser history was only updated in memory.", sizeof(tab->notice));
    return 0;
}

static int browser_restore_history(void)
{
    unsigned size, pos = 5, offsets[BROWSER_TABS];
    if (!fs_read_file("/etc/browser.session", session_urls, sizeof(session_urls), &size) ||
        size < 5 || __builtin_memcmp(session_urls, "VBS1", 4) || session_urls[4] >= BROWSER_TABS)
        return 0;
    for (int i = 0; i < BROWSER_TABS; i++) {
        offsets[i] = pos;
        if (size - pos < 3) return 0;
        int used = session_urls[pos++], count = session_urls[pos++], current = session_urls[pos++];
        if (used > 1 || (!used && count) || count > BROWSER_HISTORY ||
            current > count || (count && !current)) return 0;
        for (int j = 0; j < count; j++) {
            unsigned start = pos;
            while (pos < size && session_urls[pos]) pos++;
            if (pos == size || pos == start || pos - start >= WEB_URL_MAX) return 0;
            pos++;
        }
    }
    if (pos != size || !session_urls[offsets[session_urls[4]]]) return 0;
    tab = &tabs[session_urls[4]];
    for (int i = 0; i < BROWSER_TABS; i++) {
        struct browser_tab *t = &tabs[i];
        pos = offsets[i];
        t->used = session_urls[pos++];
        t->history_count = session_urls[pos++];
        t->history_index = (int)session_urls[pos++] - 1;
        t->address_focus = t->selected = 1;
        t->response.status = "Enter a website address or search terms";
        for (int j = 0; j < t->history_count; j++) {
            char *url = (char *)session_urls + pos;
            str_copy(t->history[j], url, WEB_URL_MAX);
            pos += k_strlen(url) + 1;
        }
        if (t->history_index >= 0) {
            str_copy(t->url, t->history[t->history_index], WEB_URL_MAX);
            str_copy(t->address, t->url, WEB_URL_MAX);
            t->cursor = k_strlen(t->url);
            t->response.status = "Restored tab. Choose Reload or press Ctrl+R to visit.";
        }
    }
    return 1;
}

static void chrome_reset(void);
static void browser_init(void)
{
    rich_available = memory_usable(0x07900000u, 0x07c00000u);
    tabs[0].used = tabs[0].address_focus = tabs[0].selected = 1;
    u8 saved;
    unsigned size;
    if (fs_read_file("/etc/web.zoom", &saved, 1, &size) && size == 1 && saved == '2') text_zoom = 2;
    tabs[0].history_index = -1;
    tabs[0].response.status = "Enter a website address or search terms";
    browser_restore_history(); chrome_reset();
}

static const struct web_response *browser_response(void)
{
    return tab == transfer_tab ? &web : &tab->response;
}
static void browser_load_view(void)
{
    libweb_cancel();
    rich_reset();
    k_memset(libweb_headings, 0, sizeof libweb_headings);
    const struct web_response *r = browser_response();
    focused_link = page_anchor = page_cursor = -1;
    edit_form = -1;
    find_edit = 0;
    document.forms = document.size = document.count = 0;
    document.text[0] = 0;
    picture_release(&web_picture);
    reload_picture = browser_zoom = 0;
    if (libweb_page() && !tab->classic) { resources_begin(); libweb_start(); }
    else if (r->state == WEB_DONE && r->is_text) reader_parse(r->body, r->size, r->is_html);
    else if (r->state == WEB_DONE && r->is_image) {
        const char *error = picture_decode(r->body, r->size, &web_picture);
        if (error) str_copy(tab->notice, error, sizeof(tab->notice));
    }
    browser_cols = 0;
}
static void browser_schedule(struct browser_tab *target)
{
    if (transfer_tab == target) {
        web_stop();
        transfer_tab = NULL;
    }
    target->queued = 1;
    target->response.state = WEB_DNS;
    target->response.status = "Waiting for another tab";
    target->response.size = 0;
}
static void browser_cancel(struct browser_tab *target)
{
    if (transfer_tab == target) { web_stop(); transfer_tab = NULL; }
    target->queued = target->post = target->posted = 0;
    k_memset(target->post_body, 0, sizeof target->post_body);
    target->response.state = WEB_IDLE;
    target->response.status = "Stopped";
    target->response.size = 0;
}
static void browser_window_closed(void)
{
    if (libweb_owner) {
        libweb_cancel();
        reload_picture = 1;
    } else reload_picture = web_picture.pixels != NULL || paint_active;
    rich_reset();
    chrome_reset();
    picture_release(&web_picture);
    for (int i = 0; i < BROWSER_TABS; i++) {
        sound_web_stop(&tabs[i]);
        if (tabs[i].queued || transfer_tab == &tabs[i]) browser_cancel(&tabs[i]);
    }
}
static void browser_select(struct browser_tab *next)
{
    if (next && next->used) {
        tab = next; chrome_reset();
        browser_load_view();
        browser_store_history();
    }
}
static void browser_new_tab(void)
{
    for (int i = 0; i < BROWSER_TABS; i++) if (!tabs[i].used) {
        struct browser_tab *next = &tabs[i];
        k_memset(next, 0, sizeof(*next));
        next->used = next->address_focus = next->selected = 1;
        next->history_index = -1;
        next->response.status = "Enter a website address or search terms";
        browser_select(next);
        return;
    }
    str_copy(tab->notice, "Three tabs are open; close one to open another", sizeof(tab->notice));
}
static void browser_close_tab(void)
{
    sound_web_stop(tab);
    browser_cancel(tab);
    tab->used = 0;
    for (int i = 0; i < BROWSER_TABS; i++) if (tabs[i].used) { browser_select(&tabs[i]); return; }
    browser_new_tab();
}

static int browser_busy(void)
{
    enum web_state state = browser_response()->state;
    return state == WEB_CONNECT || state == WEB_DNS || state == WEB_RECEIVE;
}
#include "local.inc"
static void browser_go(const char *url);
static void browser_form_post(const char *url, const char *body);
static void form_reveal(unsigned id);
#include "forms.inc"
#include "paint.inc"
static void form_reveal(unsigned id)
{
    for (unsigned i = 0; i < paint_count; ++i) {
        struct paint_cmd *c = &paint_commands[i];
        if (c->kind == PAINT_FIELD && c->id == id) {
            paint_reveal_y(c->y);
            rich_focus = (int)i;
            break;
        }
    }
}

static void browser_navigate(const char *address, int remember)
{
    char url[WEB_URL_MAX];
    if (address[0] == 0) return;
    chrome_reset();
    libweb_cancel();
    rich_reset();
    tab->title[0] = tab->click_count = tab->post = tab->posted = 0;
    k_memset(tab->post_body, 0, sizeof tab->post_body);
    sound_web_stop(tab);
    str_copy(url, address, sizeof(url));
    str_copy(tab->address, url, sizeof(tab->address));
    str_copy(tab->url, url, sizeof(tab->url));
    tab->cursor = k_strlen(url);
    if (remember && (tab->history_index < 0 || !str_eq_ci(tab->history[tab->history_index], url) ||
                    __builtin_memcmp(tab->history[tab->history_index], url, (unsigned)tab->cursor))) {
        tab->history_count = tab->history_index + 1;
        if (tab->history_count == BROWSER_HISTORY) {
            for (int i = 0; i < BROWSER_HISTORY - 1; i++) str_copy(tab->history[i], tab->history[i + 1], WEB_URL_MAX);
            tab->history_count--;
        }
        tab->history_index = tab->history_count++;
        str_copy(tab->history[tab->history_index], url, WEB_URL_MAX);
    }
    tab->address_focus = tab->selected = 0;
    scroll_cancel();
    tab->scroll = tab->scroll_px = browser_cols = 0;
    tab->saved[0] = tab->notice[0] = 0;
    focused_link = page_anchor = page_cursor = -1;
    edit_form = -1;
    find_edit = 0;
    document.forms = document.size = document.count = 0;
    document.text[0] = 0;
    picture_release(&web_picture);
    if (browser_local(url)) browser_load_view();
    else browser_schedule(tab);
    browser_store_history();
}
static void browser_go(const char *url)
{
    char target[WEB_URL_MAX];
    if (str_eq_ci(url, "about:vibeos")) str_copy(target, "about:vibeos", sizeof target);
    else if (!reader_address(url, target)) {
        str_copy(tab->notice, "Enter a shorter address or search phrase", sizeof(tab->notice));
        return;
    }
    tab->redirects = 0;
    browser_navigate(target, 1);
}
static void browser_form_post(const char *url, const char *body)
{
    if (!resource_same_origin(tab->url, url) || k_strlen(body) > WEB_POST_MAX) {
        str_copy(tab->notice, "Only same-origin form posts are supported", sizeof tab->notice);
        return;
    }
    tab->redirects = 0;
    browser_navigate(url, 1);
    tab->post = 1;
    str_copy(tab->post_body, body, sizeof tab->post_body);
}
static void browser_walk(int step)
{
    int index = tab->history_index + step;
    if (index >= 0 && index < tab->history_count) {
        tab->history_index = index;
        tab->redirects = 0;
        browser_navigate(tab->history[index], 0);
    }
}
static int browser_update(void)
{
    const char *network = net_status();
    int changed = seen_network != network ? 2 : 0;
    if (changed) activity_note(network);
    seen_network = network;
    int playing = sound_web_playing(tab);
    if (playing != seen_audio_playing) {
        changed |= 1;
        if (!playing && str_eq_ci(tab->notice, "Audio started")) str_copy(tab->notice, "Playback ended", sizeof(tab->notice));
    }
    seen_audio_playing = playing;
    if (reload_picture && window_visible(&windows[window_for_app(APP_BROWSER)])) {
        browser_load_view();
        changed |= 1;
    }
    if (transfer_tab && seen_revision != web.revision) {
        struct browser_tab *owner = transfer_tab;
        changed |= 1;
        seen_revision = web.revision;
        if (web.state == WEB_DONE || web.state == WEB_ERROR || web.state == WEB_IDLE) {
            char info[96] = "Browser: ";
            if (web.state == WEB_DONE) {
                append_str(info, sizeof(info), web.secure ? "HTTPS verified " : "HTTP ");
                append_u32(info, sizeof(info), (unsigned)web.http_code);
                append_str(info, sizeof(info), ", bytes ");
                append_u32(info, sizeof(info), web.size);
                append_str(info, sizeof(info), ", elapsed ms ");
                append_u32(info, sizeof(info), platform_ticks_ms() - transfer_started);
            } else append_str(info, sizeof(info), web.status);
            if (web.state == WEB_ERROR) { activity_note(info); changed |= 2; }
            serial_puts(info);
            serial_puts("\n");
            /* Copy only the received bytes; bytes past size are never consumed. */
            k_memcpy(&owner->response, &web, __builtin_offsetof(struct web_response, body) + web.size + 1);
            transfer_tab = NULL;
            if (web.state == WEB_DONE && web.http_code / 100 == 3 && web.location[0]) {
                char url[WEB_URL_MAX];
                if (owner->posted && (web.http_code == 307 || web.http_code == 308)) {
                    str_copy(owner->notice, "Redirect requires resubmission. Stopped.", sizeof owner->notice);
                } else if (owner->redirects++ >= 6 || !reader_resolve(owner->url, web.location, url) || !browser_remote(url)) {
                    str_copy(owner->notice, "Redirect failed or limit reached", sizeof(owner->notice));
                } else if (web.secure && (k_strlen(url) < 8 || upper_char(url[4]) != 'S')) {
                    str_copy(owner->notice, "Server redirected HTTPS to an insecure address; stopped", sizeof(owner->notice));
                } else {
                    str_copy(owner->url, url, sizeof(owner->url));
                    str_copy(owner->address, url, sizeof(owner->address));
                    owner->cursor = k_strlen(url);
                    if (owner->history_index >= 0) str_copy(owner->history[owner->history_index], url, WEB_URL_MAX);
                    browser_schedule(owner);
                    browser_store_history();
                }
            }
            if (owner == tab) browser_load_view();
        }
    }
    if (resources_tick()) { rich_schedule(0); changed |= 1; }
    if (paint_active && !libweb_owner && !rich_scheduled &&
        (rich_width != rich_viewport() || rich_zoom != text_zoom)) rich_schedule(90);
    if (rich_scheduled && !libweb_owner && (int)(platform_ticks_ms() - rich_deadline) >= 0 &&
        libweb_page() && !tab->classic) libweb_start();
    if (!transfer_tab && !resources_busy()) for (int i = 0; i < BROWSER_TABS; i++) if (tabs[i].queued) {
        transfer_tab = &tabs[i];
        transfer_tab->queued = 0;
        transfer_started = platform_ticks_ms();
        transfer_tab->posted = transfer_tab->post;
        if (transfer_tab->post) {
            web_start_post(transfer_tab->url, transfer_tab->post_body);
            k_memset(transfer_tab->post_body, 0, sizeof transfer_tab->post_body);
            transfer_tab->post = 0;
        } else web_start(transfer_tab->url);
        changed |= 1;
        break;
    }
    if (transfer_tab && web.size != painted_bytes && platform_ticks_ms() - progress_tick >= 150) {
        changed |= 1;
        progress_tick = platform_ticks_ms();
        painted_bytes = web.size;
    }
    return changed;
}
static int browser_inset(void)
{
    return libweb_page() && !tab->classic ? 16 : 6;
}
static int browser_pitch(void)
{
    return (FONT_H + (libweb_page() && !tab->classic ? 5 : 0)) * text_zoom;
}
static void browser_layout(struct Window *w)
{
    if (paint_active) { paint_layout(w->w - 20, w->h - TITLEBAR_H - 102); return; }
    int cols = (w->w - 22 - 2 * browser_inset()) / (FONT_W * text_zoom);
    if (cols < 1) cols = 1;
    browser_rows = (w->h - TITLEBAR_H - 104 - (browser_inset() - 6)) / browser_pitch();
    if (browser_rows < 1) browser_rows = 1;
    if (browser_cols != cols) {
        browser_cols = cols;
        browser_line_count = 0;
        unsigned start = 0;
        while (start < document.size) {
            browser_line[browser_line_count++] = start;
            unsigned p = start, last_space = start;
            while (p < document.size && p - start < (unsigned)cols && document.text[p] != '\n') {
                if (document.text[p++] == ' ') last_space = p;
            }
            if (p < document.size && document.text[p] == '\n') p++;
            else if (p < document.size && last_space > start) p = last_space;
            start = p;
        }
        browser_line[browser_line_count] = document.size;
    }
    int max = browser_line_count - browser_rows;
    if (tab->scroll > max) tab->scroll = max;
    if (tab->scroll < 0) tab->scroll = 0;
}
static void browser_download(void)
{
    if (browser_response()->state != WEB_DONE || browser_response()->http_code < 200 || browser_response()->http_code >= 300) {
        str_copy(tab->notice, "Only complete, successful responses can be saved", sizeof(tab->notice));
        return;
    }
    if (browser_response()->size > FS_FILE_MAX) {
        str_copy(tab->notice, "Download exceeds the ", sizeof(tab->notice));
        append_u32(tab->notice, sizeof(tab->notice), FS_FILE_MAX);
        append_str(tab->notice, sizeof(tab->notice), "-byte file limit");
        return;
    }
    int dir = fs_resolve("/Downloads");
    if (dir < 0 && fs_mkdir_path("/Downloads")) dir = fs_resolve("/Downloads");
    if (!fs_is_dir(dir)) {
        str_copy(tab->notice, "Cannot create Downloads; check storage", sizeof(tab->notice));
        return;
    }
    const char *path = tab->url;
    while (*path && *path != ':') path++;
    if (*path && path[1] == '/' && path[2] == '/') path += 3;
    while (*path && *path != '/' && *path != '?' && *path != '#') path++;
    const char *name = NULL, *end = path;
    for (; *end && *end != '?' && *end != '#'; end++) if (*end == '/') name = end + 1;
    char filename[FS_NAME_MAX + 1];
    int length = 0;
    if (name) for (; name < end && length < FS_NAME_MAX; name++) {
        unsigned char c = *name;
        filename[length++] = (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') ||
            (c >= 'a' && c <= 'z') || c == '.' || c == '-' || c == '_' ? (char)c : '_';
    }
    filename[length] = 0;
    if (!fs_valid_name(filename)) str_copy(filename, browser_response()->is_html ? "page.html" : browser_response()->is_text ? "page.txt" : "download.bin", sizeof(filename));
    char full[80] = "/Downloads/";
    append_str(full, sizeof(full), filename);
    if (fs_resolve(full) >= 0) {
        str_copy(tab->notice, "File already exists in Downloads; rename it in Files first", sizeof(tab->notice));
        return;
    }
    if (!fs_write_file(full, browser_response()->body, browser_response()->size)) {
        if (fs_resolve(full) >= 0) fs_delete(full);
        str_copy(tab->notice, "Save failed; check disk space and retry", sizeof(tab->notice));
        return;
    }
    str_copy(tab->saved, full, sizeof(tab->saved));
    str_copy(tab->notice, "Saved ", sizeof(tab->notice));
    append_str(tab->notice, sizeof(tab->notice), full);
    activity_note(tab->notice);
    serial_puts(tab->notice);
    serial_puts("\n");
}
static void browser_files(void)
{
    int dir = fs_resolve("/Downloads");
    if (!fs_is_dir(dir)) {
        str_copy(tab->notice, "Downloads is created when you save your first file", sizeof(tab->notice));
        return;
    }
    files_show_folder(dir, fs_resolve(tab->saved));
    open_app(APP_FILES);
}

static int browser_actions(void)
{
    if (libweb_page()) return 6;
    return browser_response()->is_audio && browser_response()->state == WEB_DONE && browser_response()->http_code / 100 == 2 ? 6 : 5;
}
static void browser_action(int action)
{
    switch (action) {
    case 0: browser_walk(-1); break;
    case 1: browser_walk(1); break;
    case 2:
        if (browser_busy()) browser_cancel(tab);
        else { tab->redirects = 0; browser_navigate(tab->url, 0); }
        break;
    case 3: browser_download(); break;
    case 4: browser_files(); break;
    case 5:
        if (libweb_page()) {
            tab->classic = !tab->classic;
            tab->notice[0] = 0;
            tab->scroll = tab->scroll_px = 0;
            browser_load_view();
            break;
        }
        if (sound_web_playing(tab)) {
            sound_web_stop(tab);
            str_copy(tab->notice, "Audio stopped", sizeof(tab->notice));
        } else {
            const struct web_response *r = browser_response();
            const char *error = sound_web_play(r->body, r->size, "Browser audio", tab);
            str_copy(tab->notice, error ? error : "Audio started", sizeof(tab->notice));
        }
        break;
    }
}
static void browser_draw_picture(int x, int y, int width, int height)
{
    if (width <= 0 || height <= 0) return;
    int dw = web_picture.w, dh = web_picture.h;
    if (browser_zoom) { dw *= browser_zoom; dh *= browser_zoom; }
    else if (width * dh < height * dw) { dh = width * dh / dw; dw = width; }
    else { dw = height * dw / dh; dh = height; }
    if (dw < 1) dw = 1;
    if (dh < 1) dh = 1;
    int left = x + (width - dw) / 2, top = y + (height - dh) / 2;
    int x1 = left < x ? x : left, y1 = top < y ? y : top;
    int x2 = left + dw > x + width ? x + width : left + dw;
    int y2 = top + dh > y + height ? y + height : top + dh;
    if (x1 < clip_x) x1 = clip_x;
    if (x2 > clip_right) x2 = clip_right;
    if (y1 < clip_y) y1 = clip_y;
    if (y2 > clip_bottom) y2 = clip_bottom;
    for (int py = y1; py < y2; py++) {
        const unsigned *row = web_picture.pixels + (py-top)*web_picture.h/dh*web_picture.w;
        for (int px = x1; px < x2; px++) put_pixel(px, py, row[(px-left)*web_picture.w/dw]);
    }
}
#include "chrome.inc"
static void draw_browser_content(struct Window *w)
{
    int x = w->x + 10, y = w->y + TITLEBAR_H + 6, width = w->w - 20;
    u32 ink = RGB(32, 49, 61), paper = RGB(255, 255, 255);
    chrome_draw(w); y += 70;
    int pane_h = w->y + w->h - y - 26;
    fill_rect(x, y, width, pane_h, paper);
    browser_layout(w);
    int first_link = 0, first_form = 0;
    if (chrome_pane(w)) {}
    else if (paint_active) paint_page(x, y, width, pane_h);
    else if (web_picture.pixels) browser_draw_picture(x, y, width, pane_h);
    else if (document.size) {
        int inset = browser_inset(), pitch = browser_pitch();
        for (int row = 0; row < browser_rows && row + tab->scroll < browser_line_count; row++) {
            int line = tab->scroll + row;
            unsigned start = browser_line[line];
            for (unsigned pos = start; pos < browser_line[line + 1] && pos - start < (unsigned)browser_cols; pos++) {
                if (document.text[pos] == '\n') break;
                while (first_link < document.count && document.links[first_link].end <= pos) first_link++;
                int is_link = first_link < document.count && document.links[first_link].start <= pos;
                while (first_form < document.forms && document.form[first_form].end <= pos) first_form++;
                int is_form = first_form < document.forms && document.form[first_form].start <= pos;
                int xx = x + inset + (int)(pos - start) * FONT_W * text_zoom;
                int yy = y + inset - 2 + row * pitch;
                int selected = page_cursor >= 0 && page_anchor >= 0 &&
                    ((page_anchor <= (int)pos && (int)pos < page_cursor) || (page_cursor <= (int)pos && (int)pos < page_anchor));
                u32 bg = selected || (is_link && first_link == focused_link) ? RGB(196, 222, 243) : paper;
                int heading = libweb_headings[pos >> 3] & (1u << (pos & 7));
                u32 fg = is_link || is_form ? RGB(24, 90, 159) : heading ? RGB(17, 84, 105) : ink;
                draw_scaled_char(xx, yy, document.text[pos], fg, bg, text_zoom == 2);
                if (heading) draw_scaled_char(xx + 1, yy, document.text[pos], fg, GLASS_TEXT, text_zoom == 2);
                if (is_link) fill_rect(xx, yy + FONT_H * text_zoom - 1, FONT_W * text_zoom, 1, RGB(66, 128, 180));
            }
        }
    } else {
        const char *message = browser_response()->state == WEB_IDLE && !tab->url[0] ? "Press Ctrl+H for the offline guide." :
            browser_response()->state == WEB_DONE && !browser_response()->is_text ? "File received. Choose Save to keep a copy." : browser_response()->status;
        if (libweb_owner) message = "Parsing HTML in the LibWeb worker...";
        wm_text_fit(x + 6, y + 8, width - 12, message, ink, paper);
        if (!tab->url[0] && pane_h >= 82) {
            wm_text_fit(x + 6, y + 30, width - 12, "Type an address or search phrase and press Enter.", ink, paper);
            wm_text_fit(x + 6, y + 49, width - 12, "Ctrl+L Address   Ctrl+T New tab   Ctrl+F Find", ink, paper);
            wm_text_fit(x + 6, y + 67, width - 12, "Ctrl+D Bookmark   Ctrl+B Open bookmark   Ctrl+G Form", ink, paper);
        }
    }
    char status[180] = "";
    if (edit_form >= 0 || find_edit) {
        append_str(status, sizeof(status), find_edit ? "Find: " : document.form[edit_form].name);
        if (edit_form >= 0) append_str(status, sizeof(status), ": ");
        append_str(status, sizeof(status), field_text);
        append_str(status, sizeof(status), "_   Enter / Esc");
    } else if (tab->notice[0]) str_copy(status, tab->notice, sizeof(status));
    else if (browser_response()->state == WEB_DONE) {
        if (!browser_response()->http_code) append_str(status, sizeof(status), browser_response()->status);
        else {
            append_str(status, sizeof(status), "HTTP ");
            append_u32(status, sizeof(status), (unsigned)browser_response()->http_code);
        }
        append_str(status, sizeof(status), "   ");
        append_u32(status, sizeof(status), browser_response()->size);
        append_str(status, sizeof(status), " bytes");
        if (browser_response()->http_code)
            append_str(status, sizeof(status), browser_response()->secure ? "   Verified TLS 1.2" : "   Unencrypted");
        if (libweb_page()) append_str(status, sizeof(status),
            tab->classic ? "   Reader   Ctrl+P LibWeb" : "   Ladybird LibWeb HTML   Ctrl+P Reader");
        if (web_picture.pixels) append_str(status, sizeof(status), "   0 Fit   1 Actual   2 Double");
    } else if (browser_busy()) {
        append_str(status, sizeof(status), browser_response()->status);
        append_str(status, sizeof(status), "   ");
        append_u32(status, sizeof(status), browser_response()->size);
        append_str(status, sizeof(status), " bytes");
    } else str_copy(status, browser_response()->state == WEB_ERROR ? browser_response()->status : net_status(), sizeof(status));
    chrome_status(w, status);
}
static void rich_action(unsigned action)
{
    if (tab->click_count >= sizeof(tab->clicks) / sizeof(tab->clicks[0])) {
        str_copy(tab->notice, "Script event limit reached. Reload to continue.", sizeof tab->notice);
        return;
    }
    tab->clicks[tab->click_count++] = action;
    serial_puts("LibWeb: click "); serial_put_u32(action); serial_puts("\n");
    rich_schedule(0);
}

static int browser_click(struct Window *w, int px, int py)
{
    form_blur();
    rich_focus = focused_link = -1;
    if (chrome_click(w, px, py)) return 1;
    int x=w->x+10,y=w->y+TITLEBAR_H+29;
    tab->address_focus = 0;
    int body_x = x + browser_inset(), body_y = y + 45 + browser_inset();
    browser_layout(w);
    if (paint_active) {
        struct paint_hit hit = paint_hit(px - x, py - y - 47);
        if (hit.form >= 0) { form_click(hit.form); return 1; }
        if (hit.pos >= 0) {
            page_cursor = hit.pos;
            if (!keyboard_shift || page_anchor < 0) page_anchor = hit.pos;
            if (keyboard_shift) { page_cursor = hit.end; return 1; }
        }
        if (hit.action > 0) rich_action(hit.action);
        else if (hit.link >= 0 && hit.link < document.count) {
            char url[WEB_URL_MAX];
            if (browser_page_link(document.links[hit.link].target, url)) {
                if (keyboard_ctrl) {
                    struct browser_tab *original = tab;
                    browser_new_tab();
                    if (original == tab) return 1;
                }
                browser_go(url);
            }
        }
        return 1;
    }
    if (!point_in_rect(px, py, body_x, body_y, browser_cols * FONT_W * text_zoom, browser_rows * browser_pitch())) return 1;
    int row = tab->scroll + (py - body_y) / browser_pitch();
    if (row >= browser_line_count) return 1;
    unsigned pos = browser_line[row] + (px - body_x) / (FONT_W * text_zoom);
    if (pos >= browser_line[row + 1]) return 1;
    page_cursor = (int)pos;
    if (!keyboard_shift || page_anchor < 0) page_anchor = page_cursor;
    if (keyboard_shift) { page_cursor++; return 1; }
    for (int i = 0; i < document.forms; i++) if (document.form[i].start <= pos && pos < document.form[i].end) {
        if (!document.form[i].supported) str_copy(tab->notice, "This form requires unsupported controls or a POST request", sizeof(tab->notice));
        else {
            edit_form = i; field_selected = 1; find_edit = 0;
            str_copy(field_text, document.form[i].value, sizeof(field_text));
        }
        return 1;
    }
    for (int i = 0; i < document.count; i++) {
        if (pos >= document.links[i].start && pos < document.links[i].end) {
            char url[WEB_URL_MAX];
            if (browser_page_link(document.links[i].target, url)) {
                if (keyboard_ctrl) {
                    struct browser_tab *original = tab;
                    browser_new_tab();
                    if (original == tab) return 1;
                }
                browser_go(url);
            }
            else str_copy(tab->notice, "Cannot resolve this link", sizeof(tab->notice));
            break;
        }
    }
    return 1;
}
static void browser_find(void)
{
    if (!field_text[0]) return;
    int n = k_strlen(field_text);
    unsigned begin = paint_active && page_cursor >= 0 ? (unsigned)page_cursor : 0;
    /* Start on the following line and wrap once, enabling repeated searches. */
    if (!paint_active && tab->scroll + 1 < browser_line_count) begin = browser_line[tab->scroll + 1];
    for (unsigned step = 0; step < document.size; step++) {
        unsigned pos = (begin + step) % document.size;
        int j = 0;
        while (j < n && pos + (unsigned)j < document.size && upper_char(document.text[pos+j]) == upper_char(field_text[j])) j++;
        if (j == n) {
            if (paint_active) {
                page_anchor = pos;
                page_cursor = pos + n;
                paint_reveal(pos);
            } else {
                int line = 0;
                while (line + 1 < browser_line_count && browser_line[line + 1] <= pos) line++;
                tab->scroll = line;
            }
            str_copy(tab->notice, "Found: ", sizeof(tab->notice));
            append_str(tab->notice, sizeof(tab->notice), field_text);
            return;
        }
    }
    str_copy(tab->notice, "No match on this page", sizeof(tab->notice));
}
static int browser_field_key(int key)
{
    if (key == KEY_ESC) { edit_form = -1; find_edit = 0; return 1; }
    if (key == KEY_ENTER) {
        if (find_edit) { browser_find(); find_edit = 0; }
        else {
            char url[WEB_URL_MAX];
            if (reader_form_url(tab->url, &document.form[edit_form], field_text, url) && browser_remote(url)) {
                if (browser_response()->secure && (k_strlen(url) < 8 || upper_char(url[4]) != 'S'))
                    str_copy(tab->notice, "Form submits to an insecure address; stopped", sizeof(tab->notice));
                else browser_go(url);
            } else str_copy(tab->notice, "Form submission exceeds the address limit", sizeof(tab->notice));
            edit_form = -1;
        }
        return 1;
    }
    if (key == 1) { field_selected = 1; return 1; }
    int len = field_selected ? 0 : k_strlen(field_text);
    if (key == KEY_BACKSPACE) {
        field_text[len ? len - 1 : 0] = 0;
    } else if (key == 22 || (key >= 32 && key <= 126)) {
        char character[2] = {(char)key, 0};
        const char *value = key == 22 ? desktop_clipboard : character;
        if (len + k_strlen(value) >= (int)sizeof(field_text)) return 1;
        str_copy(field_text + len, value, sizeof(field_text) - len);
    } else return 0;
    field_selected = 0;
    return 1;
}
static int handle_browser_key(int key)
{
    if (chrome_key(key)) return 1;
    if (paint_active && key != KEY_TAB && form_key(key)) return 1;
    if (keyboard_alt && !keyboard_ctrl && (key == KEY_LEFT || key == KEY_RIGHT)) {
        browser_action(key == KEY_LEFT ? 0 : 1);
        return 1;
    }
    if ((edit_form >= 0 || find_edit) && browser_field_key(key)) return 1;
    if (key == 8 && keyboard_ctrl) { browser_go("about:vibeos"); return 1; }
    if (key == 4 || key == 2) { browser_bookmark(key == 4); return 1; }
    if (key == 6) { find_edit = 1; edit_form = -1; field_selected = 1; tab->address_focus = 0; return 1; }
    if (key == 7) {
        for (int i = 0; i < document.forms; i++) if (document.form[i].supported && document.form[i].has_text) {
            edit_form = i; field_selected = 1; find_edit = tab->address_focus = 0;
            str_copy(field_text, document.form[i].value, sizeof(field_text));
            return 1;
        }
        str_copy(tab->notice, "No supported text form on this page", sizeof(tab->notice));
        return 1;
    }
    if (key == KEY_DELETE && keyboard_ctrl && keyboard_shift) {
        web_clear_cookies();
        for (int i = 0; i < BROWSER_TABS; i++) {
            k_memset(tabs[i].history, 0, sizeof(tabs[i].history));
            tabs[i].history_count = 0;
            tabs[i].history_index = -1;
        }
        if (browser_store_history()) str_copy(tab->notice, "Navigation history cleared", sizeof(tab->notice));
        return 1;
    }
    if (key == 20) { browser_new_tab(); return 1; }
    if (key == 23) { browser_close_tab(); return 1; }
    if (key == KEY_TAB && keyboard_ctrl) {
        for (int delta = 1; delta <= BROWSER_TABS; delta++) {
            int next = ((int)(tab - tabs) + delta) % BROWSER_TABS;
            if (tabs[next].used) { browser_select(&tabs[next]); break; }
        }
        return 1;
    }
    if (key == 12) { tab->address_focus = tab->selected = 1; tab->cursor = k_strlen(tab->address); return 1; }
    if (key == 18) { browser_action(2); return 1; }
    if (key == 19) { browser_download(); return 1; }
    if (key == 16 && browser_actions() == 6) { browser_action(5); return 1; }
    if (key == 3) {
        const char *s = tab->address_focus ? tab->address : document.text;
        int n = k_strlen(s);
        if (!tab->address_focus && page_cursor >= 0 && page_anchor >= 0 && page_anchor != page_cursor) {
            int start = page_cursor < page_anchor ? page_cursor : page_anchor;
            n = page_cursor < page_anchor ? page_anchor - page_cursor : page_cursor - page_anchor;
            s += start;
        }
        clipboard_set(s, n);
        str_copy(tab->notice, n > (int)FS_FILE_MAX ? "Copied up to the clipboard limit" : "Copied to clipboard", sizeof(tab->notice));
        return 1;
    }
    if (!tab->address_focus) {
        if (document.size && (key == '+' || key == '=' || key == '-')) {
            text_zoom = key == '-' ? 1 : 2;
            browser_cols = 0;
            u8 saved = (u8)('0' + text_zoom);
            str_copy(tab->notice, fs_write_file("/etc/web.zoom", &saved, 1) ?
                (text_zoom == 2 ? "Text zoom: 200%" : "Text zoom: 100%") : "Zoom changed; saving failed", sizeof(tab->notice));
            return 1;
        }
        if (web_picture.pixels && key >= '0' && key <= '2') { browser_zoom = key - '0'; return 1; }
        if (key == 1) { page_anchor = 0; page_cursor = (int)document.size; return 1; }
        if ((key == KEY_LEFT || key == KEY_RIGHT) && document.size) {
            if (page_cursor < 0) page_cursor = 0;
            if (page_anchor < 0) page_anchor = page_cursor;
            if (key == KEY_LEFT && page_cursor > 0) {
                do page_cursor--; while (page_cursor && ((u8)document.text[page_cursor] & 0xc0) == 0x80);
            }
            if (key == KEY_RIGHT && page_cursor < (int)document.size) {
                do page_cursor++; while (page_cursor < (int)document.size && ((u8)document.text[page_cursor] & 0xc0) == 0x80);
            }
            if (paint_active) paint_reveal(page_cursor);
            if (!keyboard_shift) page_anchor = page_cursor;
            return 1;
        }
        if (key == KEY_HOME || key == KEY_END || key == KEY_PGUP || key == KEY_PGDOWN) {
            int page = browser_rows > 1 ? browser_rows - 1 : 1;
            tab->scroll_px = 0;
            if (key == KEY_HOME) tab->scroll = 0;
            else if (key == KEY_END) tab->scroll = browser_line_count;
            else tab->scroll += key == KEY_PGDOWN ? page : -page;
            return 1;
        }
        if (paint_active && key == KEY_TAB) {
            form_blur();
            int index = rich_focus, last = focused_link;
            if (index < 0 && keyboard_shift) index = paint_count;
            for (unsigned i = 0; i < paint_count; ++i) {
                index = (index + (keyboard_shift ? (int)paint_count - 1 : 1)) % (int)paint_count;
                const struct paint_cmd *c = &paint_commands[index];
                if (c->kind == PAINT_FIELD) { if (!form_focus(c->id)) continue; }
                else if ((!c->link || c->link == last + 1) && !c->action) continue;
                rich_focus = index;
                focused_link = c->link - 1;
                paint_reveal_y(c->y);
                break;
            }
            return 1;
        }
        if (paint_active && key == KEY_ENTER && (unsigned)rich_focus < paint_count &&
            paint_commands[rich_focus].action) {
            rich_action(paint_commands[rich_focus].action);
            return 1;
        }
        if (key == KEY_TAB && document.count) {
            focused_link = (focused_link + (keyboard_shift ? document.count - 1 : 1)) % document.count;
            if (focused_link < 0) focused_link = document.count - 1;
            unsigned pos = document.links[focused_link].start;
            int line = 0;
            while (line + 1 < browser_line_count && browser_line[line + 1] <= pos) line++;
            if (line < tab->scroll || line >= tab->scroll + browser_rows) tab->scroll = line;
            return 1;
        }
        if (key == KEY_ENTER && focused_link >= 0) {
            char url[WEB_URL_MAX];
            if (browser_page_link(document.links[focused_link].target, url)) browser_go(url);
            return 1;
        }
        if (key == KEY_DOWN || key == KEY_UP) {
            tab->scroll_px = 0;
            tab->scroll += key == KEY_DOWN ? 2 : -2;
            return 1;
        }
        if (key == KEY_ENTER) { tab->address_focus = tab->selected = 1; return 1; }
        return 0;
    }
    int len = k_strlen(tab->address);
    if (key == KEY_ENTER) { browser_go(tab->address); return 1; }
    if (key == 1) { tab->selected = 1; return 1; }
    if (key == KEY_LEFT || key == KEY_RIGHT) {
        if (tab->selected) tab->cursor = key == KEY_LEFT ? 0 : len;
        else if (key == KEY_LEFT && tab->cursor) tab->cursor--;
        else if (key == KEY_RIGHT && tab->cursor < len) tab->cursor++;
        tab->selected = 0;
        return 1;
    }
    if (key != KEY_BACKSPACE && key != 22 && (key < 32 || key > 126)) return 0;
    const char *insert = NULL;
    char character[2] = {(char)key, 0};
    if (key == 22) insert = desktop_clipboard;
    else if (key != KEY_BACKSPACE) insert = character;
    int n = insert ? k_strlen(insert) : 0;
    if ((tab->selected ? 0 : len) + n >= WEB_URL_MAX) {
        str_copy(tab->notice, "Address exceeds 511 characters", sizeof(tab->notice));
        return 1;
    }
    if (tab->selected) {
        len = tab->cursor = tab->selected = 0;
        tab->address[0] = 0;
    } else if (key == KEY_BACKSPACE && tab->cursor) {
        for (int i = tab->cursor; i <= len; i++) tab->address[i - 1] = tab->address[i];
        tab->cursor--;
    }
    if (n) {
        for (int i = len; i >= tab->cursor; i--) tab->address[i+n] = tab->address[i];
        k_memcpy(tab->address + tab->cursor, insert, n);
        tab->cursor += n;
    }
    return 1;
}
