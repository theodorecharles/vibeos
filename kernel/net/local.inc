/* Local documents enter the same reader as HTTP responses. Only an explicit
 * user navigation can read a path. Page links, forms and redirects are
 * constrained to HTTP(S), even in the classic reader. */
static int browser_scheme(const char *url, const char *prefix)
{
    while (*prefix) if (upper_char(*url++) != upper_char(*prefix++)) return 0;
    return 1;
}

static int browser_remote(const char *url)
{
    return browser_scheme(url, "https://") || browser_scheme(url, "http://");
}

static int browser_page_link(const char *href, char *out)
{
    if (browser_remote(href)) {
        if (k_strlen(href) >= WEB_URL_MAX) return 0;
        str_copy(out, href, WEB_URL_MAX);
        return 1;
    }
    return browser_remote(tab->url) && reader_resolve(tab->url, href, out) && browser_remote(out);
}

static int browser_local(const char *url)
{
    int guide = str_eq_ci(url, "about:vibeos");
    if (!guide && !browser_scheme(url, "file:///")) return 0;
    browser_cancel(tab);
    struct web_response *r = &tab->response;
    k_memset(r, 0, __builtin_offsetof(struct web_response, body));
    if (guide) {
        static const char html[] =
            "<!doctype html><html><head><title>VibeOS guide</title><style>"
            "body{font-size:15px;line-height:135%;color:#30435c;background:#f3f7fb;margin:16px}"
            "h1,h2,p{margin:0}h1{font-size:30px;line-height:120%;margin:8px 0;color:#ffffff}"
            "h2{font-size:18px;color:#1e3552;margin-bottom:7px}"
            "a{color:#1156ae;font-weight:bold}.intro{background:#183451;color:#dae9fc;padding:20px;border-radius:12px}"
            ".kicker{font-size:12px;text-transform:uppercase;color:#56ddc5;font-weight:bold}"
            ".row{display:flex;gap:12px;margin-top:12px}"
            ".tip{background:#ffffff;border:1px solid #d9e3ed;border-radius:10px;padding:15px}"
            ".hint{font-size:13px;color:#55718e;margin-top:8px}"
            ".demo{background:#dff5ef;padding:15px;margin-top:12px;border-radius:10px}"
            ".demo h2{color:#125b50}button{background:#126854;color:white;border-radius:6px;padding:7px 12px}"
            "#reply{color:#125b50;margin-top:6px}"
            "</style></head><body>"
            "<header class=intro><p class=kicker>VibeOS / Offline guide</p>"
            "<h1>Welcome to VibeOS</h1>"
            "<p>Press Ctrl+L to search or enter an address. Use Ctrl+T to open another tab.</p></header>"
            "<main><div class=row><section class=tip><h2>Visit a page</h2>"
            "<p>Open <a href='https://example.com/'>Example Domain</a> or read "
            "<a href='https://www.rfc-editor.org/rfc/rfc768.txt'>the UDP specification</a>.</p>"
            "<p class=hint>Tab selects a link. Enter follows it.</p></section>"
            "<section class=tip><h2>Keep a page</h2>"
            "<p>Use Ctrl+D to bookmark a page or Ctrl+S to save it in Downloads.</p>"
            "<p class=hint>Ctrl+Shift+B opens your bookmarks.</p></section></div>"
            "<section class=demo><h2>Try JavaScript</h2>"
            "<button type=button onclick=\"clicks=clicks+1;document.getElementById('reply').textContent='Times clicked: '+clicks;\">"
            "Count a click</button><p id=reply>This button runs in the LibWeb view.</p>"
            "<script>var clicks=0;</script></section>"
            "<p class=hint>Ctrl+F finds text. Press + to enlarge it or - to return to normal size.</p>"
            "</main></body></html>";
        k_memcpy(r->body, html, sizeof html);
        r->size = sizeof html - 1;
    } else if (!html_path(url) || !fs_read_file(url + 7, r->body, WEB_DATA_MAX, &r->size)) {
        r->state = WEB_ERROR;
        r->status = "Cannot open this local HTML file. Check its path and extension.";
        return 1;
    }
    r->body[r->size] = 0;
    r->is_html = r->is_text = 1;
    r->state = WEB_DONE;
    r->status = guide ? "Offline guide" : "Local HTML file";
    return 1;
}
