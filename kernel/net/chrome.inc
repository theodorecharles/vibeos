/* One set of control rectangles drives drawing, hover and pointer dispatch.
 * The page always begins 76 pixels below the title bar, including on compact
 * layouts. No bookmarks, history entries or suggested links load on their own. */
#define CHROME_MARKS 12
enum ChromeAction {
    CH_BACK = 1, CH_NEXT, CH_RELOAD, CH_DOWNLOAD, CH_FILES, CH_MODE,
    CH_NEW, CH_GUIDE, CH_MARKS, CH_HISTORY, CH_ADDR, CH_GO, CH_BOOKMARK,
    CH_DISMISS, CH_UP, CH_DOWN, CH_SEARCH,
    CH_TAB = 20, CH_CLOSE = CH_TAB + BROWSER_TABS,
    CH_ENTRY = CH_CLOSE + BROWSER_TABS, CH_REMOVE = CH_ENTRY + (BROWSER_HISTORY > CHROME_MARKS ? BROWSER_HISTORY : CHROME_MARKS)
};

static int chrome_panel, chrome_item, chrome_first, chrome_count, chrome_loaded, chrome_inbar;
static char chrome_marks[CHROME_MARKS][WEB_URL_MAX];
static int chrome_recall;
static char chrome_draft[WEB_URL_MAX];

static int chrome_same(const char *a, const char *b)
{
    int n = k_strlen(a);
    return k_strlen(b) == n && !__builtin_memcmp(a, b, (unsigned)n);
}

static int chrome_valid(const char *url)
{
    if (!browser_remote(url) && !browser_scheme(url, "file:///") && !str_eq_ci(url, "about:vibeos")) return 0;
    for (const char *p = url; *p; ++p) if ((u8)*p < 32 || *p == 127) return 0;
    return 1;
}

/* Read the legacy one-bookmark file only until a list has been written. */
static void chrome_reset(void)
{
    chrome_panel = chrome_item = chrome_first = chrome_inbar = chrome_recall = 0;
    if (chrome_loaded) return;
    chrome_loaded = 1;
    unsigned size;
    if (fs_resolve("/etc/web.bookmarks") < 0) {
        if (fs_read_file("/etc/web.favorite", (u8 *)chrome_marks[0], WEB_URL_MAX - 1, &size)) {
            chrome_marks[0][size] = 0;
            chrome_count = chrome_valid(chrome_marks[0]);
        }
        return;
    }
    if (!fs_read_file("/etc/web.bookmarks", (u8 *)chrome_marks, sizeof chrome_marks, &size) ||
        size % WEB_URL_MAX) return;
    for (unsigned i = 0; i < size / WEB_URL_MAX; ++i) {
        if (chrome_marks[i][WEB_URL_MAX - 1] || !chrome_valid(chrome_marks[i])) return;
    }
    chrome_count = (int)(size / WEB_URL_MAX);
}

static int chrome_saved(void)
{
    for (int i = 0; i < chrome_count; ++i)
        if (chrome_same(tab->url, chrome_marks[i])) return i;
    return -1;
}

/* Build the replacement separately. On a failed VibeFS commit, both the
 * visible list and the previous on-disk version remain unchanged. */
static void chrome_commit(int add, int skip)
{
    if (add && (browser_response()->state != WEB_DONE || !chrome_valid(tab->url))) {
        str_copy(tab->notice, "Load a page before bookmarking it.", sizeof tab->notice);
        return;
    }
    if (add && skip < 0 && chrome_count == CHROME_MARKS) {
        str_copy(tab->notice, "Bookmarks full. Open Ctrl+Shift+B and remove a page.", sizeof tab->notice);
        return;
    }
    char (*next)[WEB_URL_MAX] = (char (*)[WEB_URL_MAX])file_buf;
    k_memset(next, 0, sizeof(chrome_marks));
    int count = 0;
    if (add) str_copy(next[count++], tab->url, WEB_URL_MAX);
    for (int i = 0; i < chrome_count; i++)
        if (i != skip) str_copy(next[count++], chrome_marks[i], WEB_URL_MAX);
    if (!fs_write_file("/etc/web.bookmarks", (u8 *)next, count * WEB_URL_MAX)) {
        str_copy(tab->notice, "Unable to save bookmarks. Check disk space.", sizeof tab->notice);
        return;
    }
    k_memcpy(chrome_marks, next, sizeof(chrome_marks));
    chrome_count = count;
    if (chrome_panel == CH_MARKS && chrome_item >= count) chrome_item = count ? count - 1 : 0;
    str_copy(tab->notice, add ? "Bookmark saved. Ctrl+B opens it." : "Bookmark removed.", sizeof tab->notice);
}

static void browser_bookmark(int save)
{
    if (save) chrome_commit(1, chrome_saved());
    else if (chrome_count) browser_go(chrome_marks[0]);
    else str_copy(tab->notice, "No bookmarks yet. Press Ctrl+D to add a page.", sizeof tab->notice);
}

static int chrome_length(void)
{
    return chrome_panel == CH_MARKS ? chrome_count : tab->history_count;
}

static void chrome_select(int item)
{
    int n = chrome_length();
    chrome_item = item < 0 || !n ? 0 : item >= n ? n - 1 : item;
}

static int chrome_wheel(int steps)
{
    if (!chrome_panel) return 0;
    chrome_select(chrome_item + steps);
    return 1;
}

static void chrome_show(int panel)
{
    chrome_panel = chrome_panel == panel ? 0 : panel;
    chrome_first = chrome_item = 0;
    edit_form = -1;
    find_edit = 0;
    tab->address_focus = !chrome_panel && !tab->url[0];
    tab->notice[0] = 0;
}

static void chrome_open(int item)
{
    if (item < 0 || item >= chrome_length()) return;
    if (chrome_panel == CH_HISTORY) browser_walk(tab->history_count - 1 - item - tab->history_index);
    else browser_go(chrome_marks[item]);
}

static int chrome_key(int key)
{
    if (key == 2 && keyboard_shift) { chrome_show(CH_MARKS); return 1; }
    if (key == 25) { chrome_show(CH_HISTORY); return 1; }
    if (chrome_panel) {
        if (key == KEY_ESC) { chrome_show(0); return 1; }
        if (key == KEY_ENTER) { chrome_open(chrome_item); return 1; }
        if (key == KEY_UP || key == KEY_DOWN || (key == KEY_TAB && !keyboard_ctrl)) {
            return chrome_wheel(key == KEY_UP || (key == KEY_TAB && keyboard_shift) ? -1 : 1);
        }
        if (key == KEY_HOME || key == KEY_END) {
            chrome_select(key == KEY_HOME ? 0 : chrome_length());
            return 1;
        }
        if (key == KEY_DELETE && !keyboard_ctrl) {
            if (chrome_panel == CH_MARKS && chrome_count) chrome_commit(0, chrome_item);
            return 1;
        }
        if (key >= 32 && key <= 126) return 1;
        chrome_reset();
    }
    if (key == 12) chrome_inbar = 1;
    if (key != KEY_UP && key != KEY_DOWN) chrome_recall = 0;
    if (tab->address_focus && edit_form < 0 && !find_edit) {
        /* Recall local URLs without issuing a request. Down past the most
         * recent entry restores the draft that was in the address field. */
        if (key == KEY_UP || key == KEY_DOWN) {
            if (!chrome_recall) str_copy(chrome_draft, tab->address, sizeof chrome_draft);
            if (key == KEY_UP && chrome_recall < tab->history_count) ++chrome_recall;
            if (key == KEY_DOWN && chrome_recall > 0) --chrome_recall;
            const char *address = chrome_recall ? tab->history[tab->history_count - chrome_recall] : chrome_draft;
            str_copy(tab->address, address, sizeof tab->address);
            tab->cursor = k_strlen(tab->address);
            tab->selected = 0;
            return 1;
        }
        if (key == KEY_HOME || key == KEY_END) {
            tab->cursor = key == KEY_HOME ? 0 : k_strlen(tab->address);
            tab->selected = 0;
            return 1;
        }
        if (key == KEY_DELETE && !keyboard_ctrl) {
            if (tab->selected) tab->address[0] = tab->cursor = 0;
            else for (int i = tab->cursor; tab->address[i]; i++) tab->address[i] = tab->address[i+1];
            tab->selected = 0;
            return 1;
        }
    }
    return 0;
}

/* Toolbar glyphs use a 13x13 grid. Keeping their geometry independent of
 * font size gives a readable icon-only toolbar even at 320 pixels wide. */
enum ChromeIcon {
    CI_BACK, CI_NEXT, CI_RELOAD, CI_CLOSE, CI_NEW, CI_HOME, CI_SAVE, CI_FILES,
    CI_BOOK, CI_CLOCK, CI_STAR, CI_FILLED, CI_FIND, CI_LOCK, CI_WEB, CI_GO,
    CI_UP, CI_DOWN, CI_READER, CI_PLAY, CI_STOP
};

static void chrome_icon(int kind, int x, int y, u32 ink)
{
    static const u16 shapes[][13] = {
        [CI_BACK]   = {0,64,96,48,24,12,4094,12,24,48,96,64},
        [CI_NEXT]   = {0,64,192,384,768,1536,4094,1536,768,384,192,64},
        [CI_RELOAD] = {0,124,1414,1794,1921,1,1,1,1026,1414,508},
        [CI_CLOSE]  = {0,0,1542,780,408,240,96,240,408,780,1542},
        [CI_NEW]    = {0,96,96,96,96,2046,2046,96,96,96,96},
        [CI_HOME]   = {64,224,432,792,1548,3078,8191,1028,1252,1188,1188,1188,1980},
        [CI_SAVE]   = {96,96,96,96,876,504,240,96,0,2049,2049,4095},
        [CI_FILES]  = {0,62,98,4034,2050,4094,2050,2050,2050,2050,2050,4094},
        [CI_BOOK]   = {0,1022,1026,1026,1026,1026,1026,1026,1122,1170,1290,1542,1026},
        [CI_CLOCK]  = {496,1548,2050,4161,4161,4161,4289,4353,4097,4097,2050,1548,496},
        [CI_STAR]   = {64,160,160,272,7951,2050,1028,520,520,584,680,1300,1028},
        [CI_FILLED] = {64,224,224,496,8191,4094,2044,1016,1016,1016,952,1820,1028},
        [CI_FIND]   = {120,390,258,513,513,513,513,258,902,1656,3072,6144,4096},
        [CI_LOCK]   = {224,272,520,520,520,2046,1026,1090,1090,1026,1026,2046},
        [CI_WEB]    = {496,1676,2322,4897,4385,4385,8191,4385,4385,4897,2322,1676,496},
        [CI_GO]     = {0,64,192,384,768,1536,4094,1536,768,384,192,64},
        [CI_UP]     = {0,0,0,64,224,432,792,1548,3078},
        [CI_DOWN]   = {0,0,0,3078,1548,792,432,224,64},
        [CI_READER] = {0,4095,2049,2049,2553,2049,2553,2049,2169,2049,2049,4095},
        [CI_PLAY]   = {0,4,28,124,508,2044,4092,2044,508,124,28,4},
        [CI_STOP]   = {0,0,1020,1020,1020,1020,1020,1020,1020,1020}
    };
    for (int j = 0; j < 13; ++j)
        for (int i = 0; i < 13; ++i) if (shapes[kind][j] & (1 << i)) put_pixel(x+i-6, y+j-6, ink);
}

struct ChromeBox { int id, x, y, w, h; };
struct ChromeView {
    int count;
    struct ChromeBox boxes[48];
};

static void chrome_box(struct ChromeView *v, int id, int x, int y, int w, int h)
{
    if (w > 0 && h > 0 && v->count < (int)(sizeof v->boxes / sizeof v->boxes[0]))
        v->boxes[v->count++] = (struct ChromeBox){id, x, y, w, h};
}

static void chrome_geometry(struct Window *w, struct ChromeView *v)
{
    v->count = 0;
    int x = w->x + 10, y = w->y + TITLEBAR_H, width = w->w - 20, edge = x + width;
    int ntabs = 0;
    for (int i = 0; i < BROWSER_TABS; ++i) ntabs += tabs[i].used != 0;
    int tw = (width - 85) / (ntabs ? ntabs : 1);
    if (tw > 208) tw = 208;
    int left = x;
    for (int i = 0; i < BROWSER_TABS; i++) if (tabs[i].used) {
        chrome_box(v, CH_TAB+i, left, y+5, tw-2, 25);
        chrome_box(v, CH_CLOSE+i, left+tw-26, y+6, 22, 22);
        left += tw;
    }
    chrome_box(v, CH_NEW, left+2, y+5, 24, 24);
    chrome_box(v, CH_MARKS, edge-52, y+5, 24, 24);
    chrome_box(v, CH_HISTORY, edge-25, y+5, 24, 24);

    int step = width >= 510 ? 32 : 24;
    left = x;
    chrome_box(v, CH_BACK, left, y+37, step-2, 28); left += step;
    chrome_box(v, CH_NEXT, left, y+37, step-2, 28); left += step;
    chrome_box(v, CH_RELOAD, left, y+37, step-2, 28); left += step;
    if (width >= 394) { chrome_box(v, CH_GUIDE, left, y+37, step-2, 28); left += step; }
    int right = edge;
    if (browser_actions() == 6) {
        int mode = width >= 570 ? 84 : step;
        right -= mode;
        chrome_box(v, CH_MODE, right+2, y+37, mode-2, 28);
    }
    right -= step;
    chrome_box(v, CH_FILES, right+2, y+37, step-2, 28);
    right -= step;
    chrome_box(v, CH_DOWNLOAD, right+2, y+37, step-2, 28);
    right -= step;
    chrome_box(v, CH_BOOKMARK, right+2, y+37, step-2, 28);
    chrome_box(v, CH_ADDR, left+5, y+36, right-left-10, 30);
    chrome_box(v, CH_GO, right-32, y+37, 26, 28);

    int h = w->h - TITLEBAR_H - 102;
    y += 76;
    if (h < 25 || width < 140) return;
    if (chrome_panel) {
        int compact = h < 67, heading = compact ? 20 : 34, step_y = compact ? 22 : 32;
        int rows = (h-heading) / step_y;
        int n = chrome_length();
        int first = chrome_first;
        if (first > n - rows) first = n - rows;
        if (chrome_item >= first + rows) first = chrome_item - rows + 1;
        if (first > chrome_item) first = chrome_item;
        if (first < 0) first = 0;
        chrome_box(v, CH_DISMISS, edge-30, y+1, 24, heading-2);
        if (n > rows && rows > 0) {
            chrome_box(v, CH_UP, edge-86, y+1, 24, heading-2);
            chrome_box(v, CH_DOWN, edge-58, y+1, 24, heading-2);
        }
        for (int i = first; i < n && i < first+rows; i++) {
            int row = y+heading+(i-first)*step_y;
            chrome_box(v, CH_ENTRY+i, x+8, row, width-16, step_y-1);
            if (chrome_panel == CH_MARKS) chrome_box(v, CH_REMOVE+i, edge-38, row+2, 24, step_y-5);
        }
    } else if (!tab->url[0]) {
        int sw = width < 580 ? width-28 : 552;
        int sx = x+(width-sw)/2, sy = y + (h-36)/2;
        int gap = sw < 360 ? 5 : 10, chip = (sw-2*gap)/3;
        if (h >= 46) {
            chrome_box(v, CH_SEARCH, sx, sy, sw, 36);
            chrome_box(v, CH_GO, sx+sw-38, sy+3, 34, 30);
        }
        if (sy+80 <= y+h) {
            chrome_box(v, CH_GUIDE, sx, sy+48, chip, 30);
            chrome_box(v, CH_MARKS, sx+chip+gap, sy+48, chip, 30);
            chrome_box(v, CH_HISTORY, sx+2*(chip+gap), sy+48, chip, 30);
        }
    }
}

static struct ChromeBox *chrome_hit(struct ChromeView *v, int x, int y)
{
    /* Later rectangles include the close glyphs and the Go button, which
     * sit on their tab or address field respectively. */
    for (int i = v->count; i; --i) {
        struct ChromeBox *b = &v->boxes[i-1];
        if (point_in_rect(x, y, b->x, b->y, b->w, b->h)) return b;
    }
    return NULL;
}

static int chrome_hover(struct Window *w, int x, int y)
{
    if (y >= w->y+TITLEBAR_H+76 && !chrome_panel && tab->url[0]) return 0;
    struct ChromeView v;
    chrome_geometry(w, &v);
    struct ChromeBox *b = chrome_hit(&v, x, y);
    return b ? b->id : 0;
}

static int chrome_offset(int width)
{
    int cols = (width - 54) / FONT_W;
    if (cols < 1) cols = 1;
    return tab->address_focus && !tab->selected && tab->cursor >= cols ? tab->cursor - cols + 1 : 0;
}

static int chrome_click(struct Window *w, int px, int py)
{
    struct ChromeView v;
    chrome_geometry(w, &v);
    struct ChromeBox *b = chrome_hit(&v, px, py);
    if (!b) return chrome_panel || !tab->url[0] || py < w->y + TITLEBAR_H + 76;
    int id = b->id;
    if (id >= CH_REMOVE) {
        chrome_commit(0, id-CH_REMOVE);
    } else if (id >= CH_ENTRY) chrome_open(id-CH_ENTRY);
    else if (id >= CH_CLOSE) {
        int index = id-CH_CLOSE;
        if (&tabs[index] == tab) browser_close_tab();
        else {
            sound_web_stop(&tabs[index]);
            browser_cancel(&tabs[index]);
            tabs[index].used = 0;
            browser_store_history();
        }
    } else if (id >= CH_TAB) {
        if (&tabs[id-CH_TAB] != tab) browser_select(&tabs[id-CH_TAB]);
        else chrome_reset();
    } else if (id == CH_DISMISS) chrome_show(0);
    else if (id == CH_UP || id == CH_DOWN) chrome_wheel(id == CH_UP ? -1 : 1);
    else if (id == CH_MARKS || id == CH_HISTORY) chrome_show(id);
    else if (id == CH_NEW) browser_new_tab();
    else if (id == CH_GUIDE) browser_go("about:vibeos");
    else if (id == CH_GO) {
        if (tab->address[0]) browser_go(tab->address);
    } else if (id == CH_ADDR || id == CH_SEARCH) {
        int len = k_strlen(tab->address);
        int pos = (px - b->x - 23) / FONT_W + chrome_offset(b->w);
        tab->selected = !tab->address_focus || (!tab->url[0] && chrome_inbar != (id == CH_ADDR));
        tab->cursor = tab->selected || pos > len ? len : pos < 0 ? 0 : pos;
        edit_form = -1;
        find_edit = 0;
        tab->address_focus = 1;
        chrome_reset();
        chrome_inbar = id == CH_ADDR;
    } else if (id == CH_BOOKMARK) {
        int saved = chrome_saved();
        chrome_reset();
        if (saved >= 0) { chrome_show(CH_MARKS); chrome_select(saved); }
        else browser_bookmark(1);
    } else {
        chrome_reset();
        if ((id != CH_DOWNLOAD || (browser_response()->state == WEB_DONE &&
            browser_response()->http_code / 100 == 2)) && (id != CH_RELOAD || tab->url[0]))
            browser_action(id-CH_BACK);
    }
    return 1;
}

static const char *chrome_hint(int id)
{
    if (id >= CH_REMOVE) return "Remove this bookmark";
    if (id >= CH_ENTRY) {
        int n = id - CH_ENTRY;
        if (n >= chrome_length()) return NULL;
        return chrome_panel == CH_MARKS ? chrome_marks[n] : tab->history[tab->history_count-1-n];
    }
    if (id >= CH_CLOSE) return "Close tab   Ctrl+W";
    if (id >= CH_TAB) return tabs[id-CH_TAB].url;
    switch (id) {
    case CH_BACK: return "Go back   Alt+Left";
    case CH_NEXT: return "Go forward   Alt+Right";
    case CH_RELOAD: return browser_busy() ? "Stop loading" : "Reload   Ctrl+R";
    case CH_DOWNLOAD: return "Save in Downloads   Ctrl+S";
    case CH_FILES: return "Open Downloads in Files";
    case CH_MODE: return libweb_page() ? "Switch page reader   Ctrl+P" : "Play or stop audio   Ctrl+P";
    case CH_GUIDE: return "Open offline guide   Ctrl+H";
    case CH_HISTORY: return "Show this tab's history   Ctrl+Y";
    case CH_MARKS: return "Show bookmarks   Ctrl+Shift+B";
    case CH_BOOKMARK: return chrome_saved() >= 0 ? "Show saved bookmark" : "Save bookmark   Ctrl+D";
    case CH_NEW: return "New tab   Ctrl+T";
    case CH_GO: return "Visit address or search   Enter";
    case CH_DISMISS: return "Return to page   Esc";
    default: return NULL;
    }
}

static int chrome_front(struct Window *w)
{
    return !app_menu_open && !tray_open && !session_dialog &&
           top_window_at(ui_hover_x, ui_hover_y) == w-windows;
}

static void chrome_address(struct Window *w, struct ChromeBox *b)
{
    int x = b->x, y = b->y, width = b->w, h = b->h, cy = y+h/2;
    int search = b->id == CH_SEARCH;
    /* One edit buffer and one visible caret. New tabs start in the centre
     * field. Ctrl+L switches to the toolbar, including on a blank page. */
    int show = search == (!tab->url[0] && !chrome_inbar && !chrome_panel &&
                           w->h >= TITLEBAR_H + 148);
    int focus = show && tab->address_focus && active_window == w-windows;
    int tls = browser_response()->state == WEB_DONE && browser_response()->secure &&
              chrome_same(tab->url, tab->address);
    int offset = chrome_offset(width);
    if (offset > k_strlen(tab->address)) offset = 0;
    glass_button(x,y,width,h,h/2,focus ? 0x3073c4 : 0xc5d3e3,256);
    glass_button(x+1,y+1,width-2,h-2,h/2-1,focus || search ? 0xffffff : 0xf0f4fa,256);
    chrome_icon(search || !tab->address[0] ? CI_FIND : tls ? CI_LOCK : CI_WEB,
                x+14, cy, tls ? 0x027860 : 0x577292);
    if (!show || !tab->address[0]) {
        const char *prompt = search && width >= 320 ? "Search DuckDuckGo or enter a URL" :
                             width >= 220 ? "Search or enter URL" : "Search";
        wm_text_fit(x+27,cy-6,width-55,prompt,0x6c8199,GLASS_TEXT);
    } else {
        wm_text_fit(x+27,cy-6,width-54,tab->address+offset,0x122d48,
                    focus && tab->selected ? 0xcfe4fc : GLASS_TEXT);
    }
    if (focus && (!tab->selected || !tab->address[0]))
        fill_rect(x+26+(tab->cursor-offset)*FONT_W,cy-7,1,14,0x1f65bf);
}

static void chrome_tab_label(struct ChromeBox *b)
{
    const struct browser_tab *t = &tabs[b->id - CH_TAB];
    const char *url = t->url;
    const char *name = t->title;
    char host[50] = {0};
    if (!*name) {
        if (!*url) name = "New tab";
        else if (str_eq_ci(url, "about:vibeos")) name = "VibeOS guide";
        else if (browser_scheme(url, "file:///")) {
            name = url;
            for (const char *p = url; *p; ++p) if (*p == '/') name = p+1;
        } else {
            const char *p = url;
            while (*p && *p != ':') ++p;
            if (*p && p[1] == '/' && p[2] == '/') p += 3;
            int i = 0;
            while (i < 49 && p[i] && p[i] != '/' && p[i] != '?' && p[i] != '#') {
                host[i] = p[i]; i++;
            }
            name = *host ? host : url;
        }
    }
    int active = t == tab;
    int x = b->x, y = b->y, width = b->w;
    if (active) {
        glass_button(x,y,width,25,7,0xffffff,256);
        fill_rect(x,y+15,width,10,0xffffff);
        fill_rect(x+10,y,width-20,2,0x2d6ab1);
    }
    int indent = width >= 112 ? 28 : 7;
    if (indent == 28) chrome_icon(CI_WEB,x+14,y+12,active ? 0x2969b7 : 0x5d7491);
    int columns = (width-indent-27) / FONT_W;
    u32 color = active ? 0x142d4b : 0x455d78;
    if (columns > 5 && k_strlen(name) > columns) {
        wm_text_fit(x+indent,y+7,(columns-3)*FONT_W,name,color,GLASS_TEXT);
        draw_text(x+indent+(columns-3)*FONT_W,y+7,"...",color,GLASS_TEXT);
    } else wm_text_fit(x+indent,y+7,columns*FONT_W,name,color,GLASS_TEXT);
}

static void chrome_control(struct Window *w, struct ChromeBox *b, int hot)
{
    int id = b->id;
    int x = b->x, y = b->y, width = b->w, h = b->h;
    int chip = y >= w->y + TITLEBAR_H + 76 && !chrome_panel;
    int icon, enabled = 1;
    const char *label = NULL;
    u32 ink = 0x36516f;
    if (id >= CH_CLOSE) icon = CI_CLOSE;
    else if (id >= CH_TAB) {
        if (hot) glass_button(x,y,width,h,6,0xecf4ff,256);
        chrome_tab_label(b);
        return;
    } else if (id == CH_ADDR || id == CH_SEARCH) { chrome_address(w,b); return; }
    else switch (id) {
    case CH_BACK: icon = CI_BACK; enabled = tab->history_index > 0; break;
    case CH_NEXT: icon = CI_NEXT; enabled = tab->history_index+1 < tab->history_count; break;
    case CH_RELOAD: icon = browser_busy() ? CI_CLOSE : CI_RELOAD; enabled = !!tab->url[0]; break;
    case CH_DOWNLOAD: icon = CI_SAVE; enabled = browser_response()->state == WEB_DONE &&
                                                browser_response()->http_code / 100 == 2; break;
    case CH_FILES: icon = CI_FILES; break;
    case CH_MODE:
        if (libweb_page()) {
            icon = CI_READER;
            label = tab->classic ? "LibWeb" : "Reader";
        } else {
            int playing = sound_web_playing(tab);
            icon = playing ? CI_STOP : CI_PLAY;
            label = playing ? "Stop" : "Play";
        }
        if (width < 68) label = NULL;
        break;
    case CH_NEW: icon = CI_NEW; enabled = 0;
        for (int i = 0; i < BROWSER_TABS; i++) if (!tabs[i].used) enabled = 1;
        break;
    case CH_GUIDE: icon = CI_HOME; if (chip) label = "Guide"; break;
    case CH_HISTORY: icon = CI_CLOCK; if (chip) label = "History"; break;
    case CH_MARKS: icon = CI_BOOK; if (chip) label = "Bookmarks"; break;
    case CH_BOOKMARK:
        icon = chrome_saved() >= 0 ? CI_FILLED : CI_STAR;
        if (icon == CI_FILLED) ink = 0x1363c9;
        enabled = browser_response()->state == WEB_DONE;
        break;
    case CH_GO: icon = CI_GO; enabled = !!tab->address[0]; break;
    case CH_UP: icon = CI_UP; break;
    case CH_DOWN: icon = CI_DOWN; break;
    default: icon = CI_CLOSE; break;
    }
    if (chip && id == CH_GO) {
        glass_button(x+3,y+1,28,28,14,hot && enabled ? 0x154988 : enabled ? 0x1f65b6 : 0xdcebf9,256);
        ink = enabled ? 0xffffff : 0x587695;
    } else if (id == CH_MODE || chip || (chrome_panel && id == chrome_panel) || (hot && enabled))
        glass_button(x+1,y+1,width-2,h-2,7,
            hot ? icon == CI_CLOSE ? 0xf6cdd3 : 0xd2e6ff : chip ? 0xe2edf9 : 0xe6effa,256);
    if (!enabled && !chip) ink = 0xa4b3c6;
    int tw = label ? k_strlen(label)*FONT_W : 0;
    if (tw && tw+34 > width) {
        wm_text_fit(x+(width-tw)/2,y+h/2-6,width,label,ink,GLASS_TEXT);
    } else {
        int cx = x+(width-(tw ? tw+8 : 0))/2;
        chrome_icon(icon,cx,y+h/2,ink);
        if (tw) draw_text(cx+15,y+h/2-6,label,ink,GLASS_TEXT);
    }
}

static void chrome_draw(struct Window *w)
{
    int x = w->x+2, y = w->y+TITLEBAR_H, width = w->w-4;
    fill_rect(x,y,width,30,0xdee8f4);
    fill_rect(x,y+30,width,42,0xffffff);
    fill_rect(x,y+72,width,1,0xc6d6e5);
    struct ChromeView v;
    chrome_geometry(w, &v);
    struct ChromeBox *hot = chrome_front(w) ? chrome_hit(&v,ui_hover_x,ui_hover_y) : NULL;
    for (int i = 0; i < v.count && v.boxes[i].y < y+76; ++i)
        chrome_control(w,&v.boxes[i],hot == &v.boxes[i]);
}

static int chrome_pane(struct Window *w)
{
    if (!chrome_panel && tab->url[0]) return 0;
    int x = w->x+10, y = w->y+TITLEBAR_H+76, width = w->w-20;
    int h = w->h-TITLEBAR_H-102;
    if (h < 25) return 1;
    if (chrome_panel) {
        int hh = h < 67 ? 20 : 32;
        fill_rect(x,y,width,hh,0xeaf1fb);
        draw_text(x+12,y+hh/2-6,chrome_panel == CH_MARKS ? "Bookmarks" : "Tab history",0x1d405f,GLASS_TEXT);
        if (!chrome_length() && h > 62) wm_text_fit(x+12,y+42,width-24,
            chrome_panel == CH_MARKS ? "Press Ctrl+D on a page to save it here." : "This tab has no history.",
            0x527190,GLASS_TEXT);
    } else {
        for (int i = 0; i < h; ++i)
            fill_rect(x,y+i,width,1,glass_mix(0xeff6fc,0xffffff,(unsigned)(i*256/h)));
        if (h >= 170) {
            int left = x + width/2 - 70, top = y+h/2-74;
            static const int bar[] = {10,19,27,17,9};
            glass_button(left,top,38,38,12,0x154a7b,256);
            for (int i = 0; i < 5; ++i) fill_rect(left+8+i*5,top+(38-bar[i])/2,3,bar[i],
                                                   i < 2 ? 0x94e5fc : 0x63e0cc);
            for (int i = 0; i < 6; i++)
                draw_scaled_char(left+49+i*16,top+7,"VibeOS"[i],0x17395d,GLASS_TEXT,1);
        }
    }
    struct ChromeView v;
    chrome_geometry(w,&v);
    struct ChromeBox *hot = chrome_front(w) ? chrome_hit(&v,ui_hover_x,ui_hover_y) : NULL;
    int first = 1;
    for (int i = 0; i < v.count; ++i) {
        struct ChromeBox *b = &v.boxes[i];
        if (b->y < y) continue;
        if (b->id >= CH_ENTRY && b->id < CH_REMOVE) {
            int row = b->id - CH_ENTRY;
            if (first) { chrome_first = row; first = 0; }
            const char *name = chrome_panel == CH_MARKS ? chrome_marks[row] :
                               tab->history[tab->history_count-1-row];
            if (row == chrome_item || b == hot)
                glass_button(b->x,b->y,b->w,b->h,6,b == hot ? 0xe9f3fc : 0xd8eaff,256);
            chrome_icon(chrome_panel == CH_MARKS ? CI_BOOK : CI_WEB,b->x+15,b->y+b->h/2,0x215f9e);
            int end = chrome_panel == CH_MARKS ? 36 : 10;
            wm_text_fit(b->x+33,b->y+b->h/2-6,b->w-33-end,name,0x1b3957,GLASS_TEXT);
        } else chrome_control(w,b,b == hot);
    }
    return 1;
}

static void chrome_status(struct Window *w, const char *status)
{
    const char *help = NULL;
    int x = w->x+10, y = w->y+w->h-18, width = w->w-20;
    char brief[96];
    if (chrome_front(w)) help = chrome_hint(chrome_hover(w,ui_hover_x,ui_hover_y));
    if (edit_form < 0 && !find_edit && !tab->notice[0]) {
        if (help && *help) status = help;
        else if (chrome_panel == CH_MARKS) status = width < 355 ? "Enter opens   Delete removes" :
            "Enter opens   Delete removes   Esc closes";
        else if (chrome_panel == CH_HISTORY) status = width < 570 ? "Enter opens   Esc closes" :
            "Enter opens   Ctrl+Shift+Delete clears history and cookies   Esc closes";
        else if (!tab->url[0]) status = width < 510 ? "Ctrl+L  Address   Ctrl+H  Guide" :
            "Ctrl+L  Address     Ctrl+T  New tab     Ctrl+H  Offline guide";
        else if (browser_response()->state == WEB_DONE && k_strlen(status)*FONT_W > width-10) {
            const struct web_response *r = browser_response();
            str_copy(brief, !r->http_code ? "Local" : r->secure ? "HTTPS " : "HTTP ", sizeof brief);
            if (r->http_code) append_u32(brief, sizeof brief, r->http_code);
            append_str(brief, sizeof brief, "   ");
            append_u32(brief, sizeof brief, r->size);
            append_str(brief, sizeof brief, " bytes");
            if (libweb_page()) append_str(brief, sizeof brief, tab->classic ? "   Reader" : "   LibWeb");
            status = brief;
        }
    }
    fill_rect(x,y-8,width,1,0xd8e4ef);
    wm_text_fit(x+3,y,width-10,status,0x4c6782,GLASS_TEXT);
}
