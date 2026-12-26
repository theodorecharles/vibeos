/* First boot, sign in, lock and add-user screens. The login loop routes
 * input here before any shortcut, application or desktop clipboard handler.
 * A lock always returns to the current user's session, never a different one. */
enum LoginControl {
    LOGIN_NAME = 0, LOGIN_PASSWORD, LOGIN_CONFIRM, LOGIN_SUBMIT, LOGIN_CANCEL,
    LOGIN_PREV, LOGIN_NEXT, LOGIN_NONE
};
static struct {
    int create, locked, adding, user, users, field, cursor, selected, hot;
    int busy, overflow;
    char value[3][ACCOUNT_PASSWORD_MAX+1];
    const char *error;
} login;

static void login_present(void);

static int login_switchable(void)
{
    return login.users > 1 && !login.create && !login.locked;
}

static void login_begin(int mode)
{
    account_wipe(&login, sizeof login);
    login_active = frame_invalid = 1;
    login.users = account_count();
    login.locked = mode == 1;
    login.adding = mode == 2;
    login.create = login.adding || (!mode && !login.users);
    login.hot = LOGIN_NONE;
    login.field = login.create ? LOGIN_NAME : LOGIN_PASSWORD;
    if (login.locked) {
        login.user = account_current();
        account_lock();
        if (login.user < 0 || login.user >= login.users) login.users = -1;
    }
}

static void login_announce(void)
{
    if (login.users < 0) serial_puts("Login: storage error\n");
    else serial_puts(login.create ? "Login: create account\n" : "Login: password\n");
}

static void login_finish(void)
{
    account_wipe(&login, sizeof login);
    login_active = 0;
    frame_invalid = 1;
}

static void login_focus(int field)
{
    login.field = field;
    login.selected = 0;
    login.cursor = field < LOGIN_SUBMIT ? k_strlen(login.value[field]) : 0;
}

static void login_switch(int step)
{
    if (!login_switchable()) return;
    login.user = (login.user + step + login.users) % login.users;
    account_wipe(login.value, sizeof login.value);
    login_focus(LOGIN_PASSWORD);
    login.error = NULL;
    login.overflow = 0;
}

static int login_check_name(void)
{
    const char *name = login.value[LOGIN_NAME];
    if (account_valid_name(name)) return 1;
    login.error = !*name ? "Enter a username." :
        (*name == '.' || *name == '-' || *name == '_') ?
        "Start with a letter or digit." : "Use letters, digits, dash, dot or _.";
    login_focus(LOGIN_NAME);
    return 0;
}

static void login_accept(void)
{
    if (login.overflow) {
        for (int i = LOGIN_NAME; i <= LOGIN_CONFIRM; ++i)
            if (login.overflow & (1 << i)) { login_focus(i); return; }
    }
    if (login.create && !login_check_name()) return;
    const char *password = login.value[LOGIN_PASSWORD];
    int length = k_strlen(password);
    if (!length || (login.create && length < ACCOUNT_PASSWORD_MIN)) {
        login.error = login.create ? "Use at least 8 characters." : "Enter your password.";
        login_focus(LOGIN_PASSWORD);
        return;
    }
    if (login.create && (length != k_strlen(login.value[LOGIN_CONFIRM]) ||
        __builtin_memcmp(password, login.value[LOGIN_CONFIRM], length))) {
        login.error = "Passwords do not match. Try again.";
        account_wipe(login.value[LOGIN_CONFIRM], sizeof login.value[LOGIN_CONFIRM]);
        login_focus(LOGIN_CONFIRM);
        return;
    }
    login.error = NULL;
    login.busy = 1;
    login_present();
    const char *error = login.create ? account_create(login.value[LOGIN_NAME], password)
                                     : account_sign_in(login.user, password);
    account_wipe(login.value[LOGIN_PASSWORD], sizeof login.value[LOGIN_PASSWORD]);
    account_wipe(login.value[LOGIN_CONFIRM], sizeof login.value[LOGIN_CONFIRM]);
    login.busy = 0;
    if (error) {
        serial_puts("Login: access denied\n");
        login.error = error;
        login_focus(login.create ? LOGIN_NAME : LOGIN_PASSWORD);
        return;
    }
    login_finish();
    serial_puts("Login: welcome\n");
}

static void login_key(int key)
{
    if (login.users < 0 || login.busy) return;
    int field = login.field;
    if (key == KEY_ESC) {
        if (login.adding) { login_finish(); return; }
        account_wipe(login.value, sizeof login.value);
        login.error = NULL;
        login.overflow = 0;
        login_focus(login.create ? LOGIN_NAME : LOGIN_PASSWORD);
    } else if (key == KEY_ENTER || (key == ' ' && field >= LOGIN_SUBMIT)) {
        if (field == LOGIN_NAME && !login_check_name()) return;
        if (field == LOGIN_CANCEL) login_finish();
        else if (login.create && field < LOGIN_CONFIRM) login_focus(field + 1);
        else login_accept();
    } else if (!login.create && (key == KEY_UP || key == KEY_DOWN)) {
        login_switch(key == KEY_UP ? -1 : 1);
    } else if (key == KEY_TAB || key == KEY_UP || key == KEY_DOWN) {
        int order[] = { LOGIN_NAME, LOGIN_PASSWORD, LOGIN_CONFIRM, LOGIN_SUBMIT, LOGIN_CANCEL };
        int count = login.adding ? 5 : 4;
        if (!login.create) { order[0] = LOGIN_PASSWORD; order[1] = LOGIN_SUBMIT; count = 2; }
        int step = key == KEY_UP || (key == KEY_TAB && keyboard_shift) ? -1 : 1;
        for (int i = 0; i < count; ++i)
            if (order[i] == field) { login_focus(order[(i+count+step)%count]); break; }
    } else if (field < LOGIN_SUBMIT) {
        char *s = login.value[field];
        int n = k_strlen(s), pos = login.cursor;
        if (key == 1) { login.selected = n != 0; return; }
        if (key == KEY_LEFT || key == KEY_RIGHT || key == KEY_END || key == KEY_HOME) {
            if (key == KEY_HOME || (key == KEY_LEFT && login.selected)) pos = 0;
            else if (key == KEY_END || (key == KEY_RIGHT && login.selected)) pos = n;
            else if (key == KEY_LEFT && pos) pos--;
            else if (key == KEY_RIGHT && pos < n) pos++;
        } else if (key == KEY_DELETE || key == KEY_BACKSPACE || (key >= 32 && key <= 126)) {
            if (login.selected) { account_wipe(s, sizeof login.value[field]); n = pos = 0; }
            if (key == KEY_DELETE || key == KEY_BACKSPACE) {
                if (key == KEY_BACKSPACE && pos) --pos;
                else if (key == KEY_BACKSPACE && !login.selected) return;
                for (int i = pos; i < n; ++i) s[i] = s[i + 1];
            } else {
                if (n >= (field == LOGIN_NAME ? ACCOUNT_NAME_MAX : ACCOUNT_PASSWORD_MAX)) {
                    login.overflow |= 1 << field;
                    login.error = field == LOGIN_NAME ? "Use at most 20 characters." : "Use at most 64 characters.";
                    return;
                }
                for (int i = n; i >= pos; --i) s[i + 1] = s[i];
                s[pos++] = (char)key;
            }
            login.overflow &= ~(1 << field);
            if (!login.overflow) login.error = NULL;
        } else return;
        login.cursor = pos;
        login.selected = 0;
    }
}

/* One layout for paint, hit testing and field scrolling. The smallest
 * fallback VGA mode keeps every action and drops the decorative header. */
struct LoginLayout {
    int x, y, w, h, left, width, radius, top, title, compact, tiny;
    int row, step, height, button, status, size;
};

static struct LoginLayout login_layout(void)
{
    struct LoginLayout l;
    int w = screen_w, h = screen_h;
    l.tiny = h < 430 || w < 420;
    l.compact = h < 620 || w < 500;
    l.w = l.tiny ? w-12 : l.compact ? 406 : 458;
    if (l.w > 458) l.w = 458;
    l.h = l.tiny ? (h < 260 ? h-8 : 248) :
          login.create ? (l.compact ? 384 : 536) : (l.compact ? 328 : 416);
    if (l.h > h-10) l.h = h-10;
    l.x = (w-l.w)/2;
    l.y = (h-l.h)/2 + (h-l.h < 92 && !l.tiny ? 10 : 0);
    int inset = l.tiny ? 12 : l.compact ? 30 : 39;
    l.left = l.x+inset;
    l.width = l.w-2*inset;
    l.radius = l.tiny ? 0 : login.create ? (l.compact ? 30 : 43) : (l.compact ? 38 : 53);
    l.top = l.y+(l.compact ? 18 : 30);
    l.title = l.tiny ? l.y+8 : l.top+2*l.radius+(l.compact ? 10 : 16);
    l.size = l.tiny ? 12 : l.compact ? 14 : 16;
    l.height = l.tiny ? (l.h < 230 ? 24 : 30) : l.compact ? 38 : 44;
    l.step = l.tiny ? l.height+5 : l.compact ? 46 : 73;
    l.button = l.y + l.h - l.height - (l.tiny ? 28 : l.compact ? 49 : 62);
    l.status = l.button+l.height+(l.tiny ? 7 : l.compact ? 13 : 17);
    l.row = l.button - (login.create ? 2*l.step : 0) - l.height - (l.tiny ? 8 : l.compact ? 16 : 24);
    return l;
}

static int login_row(const struct LoginLayout *l, int id)
{
    return l->row + (login.create ? id*l->step : 0);
}

static int login_hit(const struct LoginLayout *l, int x, int y)
{
    if (login.users < 0) return LOGIN_NONE;
    if (login_switchable()) {
        int cx = (int)screen_w/2, cy = l->tiny ? l->title+9 : l->top+l->radius;
        int dx = l->tiny ? l->width/2-15 : l->radius+41;
        if (point_in_rect(x,y,cx-dx-16,cy-16,32,32)) return LOGIN_PREV;
        if (point_in_rect(x,y,cx+dx-16,cy-16,32,32)) return LOGIN_NEXT;
    }
    for (int i = login.create ? LOGIN_NAME : LOGIN_PASSWORD; i <= (login.create ? LOGIN_CONFIRM : LOGIN_PASSWORD); ++i)
        if (point_in_rect(x,y,l->left,login_row(l,i),l->width,l->height)) return i;
    if (point_in_rect(x,y,l->left,l->button,l->width,l->height))
        return login.adding && x < l->left + l->width/3 ? LOGIN_CANCEL : LOGIN_SUBMIT;
    return LOGIN_NONE;
}

static int login_advance(char c, int size)
{
#ifdef WEB_FACE_ADDRESS
    return web_advance((u8)c, size, 0);
#else
    (void)c;
    return size >= 22 ? 16 : 8;
#endif
}

static int login_length(const char *s, int size)
{
    int width = 0;
    while (*s) width += login_advance(*s++,size);
    return width;
}

static void login_text(int x, int y, int width, const char *s, int size, int bold, u32 ink, int center)
{
    while (size > 12 && login_length(s,size) > width) --size;
    if (center && login_length(s,size) < width) x += (width-login_length(s,size))/2;
    int left = width;
    while (*s) {
        int step = login_advance(*s,size);
        if (step > left) break;
#ifdef WEB_FACE_ADDRESS
        web_glyph(x,y,(u8)*s,size,bold,ink);
#else
        (void)bold;
        draw_scaled_char(x,y+(size >= 22 ? 0 : (size-12)/2),*s,ink,GLASS_TEXT,size >= 22);
#endif
        left -= step;
        x += step;
        ++s;
    }
}

static int login_offset(const struct LoginLayout *l, int field)
{
    int step = field == LOGIN_NAME ? login_advance('W',l->size) : l->size*2/3;
    int cols = (l->width-(l->tiny ? 24 : 60))/step;
    return login.field == field && login.cursor > cols ? login.cursor-cols : 0;
}

static int login_pointer(int x, int y, int pressed)
{
    struct LoginLayout l = login_layout();
    int id = login_hit(&l,x,y);
    int redraw = id != login.hot;
    login.hot = id;
    if (pressed && id != LOGIN_NONE) {
        if (id == LOGIN_PREV || id == LOGIN_NEXT) login_switch(id == LOGIN_PREV ? -1 : 1);
        else if (id == LOGIN_CANCEL) login_finish();
        else if (id == LOGIN_SUBMIT) login_accept();
        else {
            int index = login_offset(&l,id);
            login_focus(id);
            int end = login.cursor, tx = l.left + (l.tiny ? 10 : 42);
            while (index < end) {
                int advance = id == LOGIN_NAME ? login_advance(login.value[id][index],l.size) : l.size*2/3;
                if (x < tx+advance/2) break;
                tx += advance;
                ++index;
            }
            login.cursor = index;
        }
        redraw = 1;
    }
    return redraw ? DIRTY_FULL : 0;
}

/* Personal landscape medallions. Work in a 256-unit disc, then filter a
 * 2x2 grid so the mountain crests and crescent keep their edges at 60px. */
static u32 login_landscape(int x, int y, int index)
{
    static const struct { u32 sky, horizon, sun, far, mid, near, water; } palette[] = {
        {0x24468f,0x9ee9ec,0xfff4bd,0x6880cc,0x4250a4,0x1c256c,0x66ecdc},
        {0x934278,0xffbe86,0xffeca9,0xc35d7d,0x763a79,0x3c285d,0xff927f},
        {0x101243,0x43acae,0xf7ffeb,0x488495,0x155270,0x092d44,0x4ecebe}
    };
    int i = index % 3;
    const typeof(*palette) *p = &palette[i];
    int dx = x-(i == 1 ? -37 : 38), dy = y+(i == 1 ? 29 : 44);
    int sunset = y < 24 ? (y+128)*256/152 : 256;
    u32 rgb = glass_mix(p->sky,p->horizon,sunset);
    if (dx*dx + dy*dy < (i == 1 ? 44*44 : 29*29) &&
        (i != 2 || (dx-13)*(dx-13)+(dy+11)*(dy+11) > 26*26)) rgb = p->sun;
    if (i != 1) {
        static const signed char points[][2] = {{-32,-79},{-71,-47},{12,-101},{79,-21},{61,-75},{-5,-51}};
        for (unsigned j = 0; j < sizeof points / sizeof points[0]; ++j) {
            int a = x-points[j][0], b = y-points[j][1];
            if (a*a + b*b < 6 || (j < 2 && ((a == 0 && b*b < 52) || (b == 0 && a*a < 40))))
                rgb = 0xf2ffff;
        }
    }
    if (y > 36) {
        int wave = (y-36)*2;
        rgb = glass_mix(p->water,p->mid,wave);
        int glint = ((y/5)*43%17) - 8;
        int half = 27-(y-36)/4;
        if (y%5 <= 1 && dx-glint < half && dx-glint > -half) rgb = glass_mix(rgb,p->sun,174);
        if (y > 97 + x/3 || y > 108 - x/2) rgb = p->near;
    } else {
        int peak = x+38;
        if (y > (peak < 0 ? -peak : peak)*2/3-32) rgb = peak < 0 ? p->far : p->mid;
        if (i == 0 && y > (peak < 0 ? -peak : peak)*2/3-32 && y < -16+(x/5)%3)
            rgb = peak < 0 ? 0xe5faff : 0xc5d8f9;
        if (y > 31-x/2 || y > 64 + x/2) rgb = p->mid;
        if (y > 77 - x/2 || y > 71 + x/2) rgb = p->near;
    }
    return rgb;
}

static void login_avatar(int cx, int cy, int r, int index)
{
    for (int y = -r-3; y < r+3; ++y) for (int x = -r-3; x < r+3; ++x) {
        unsigned count = 0, red = 0, green = 0, blue = 0;
        for (int v = 1; v < 4; v += 2) for (int u = 1; u < 4; u += 2) {
            int dx = x*4+u, dy = y*4+v, d = dx*dx + dy*dy;
            if (d > 16*(r+2)*(r+2)) continue;
            u32 rgb = d < 16*r*r ? login_landscape(dx*32/r,dy*32/r,index) : 0xcaecff;
            red += rgb >> 16; green += (rgb >> 8) & 255; blue += rgb & 255; ++count;
        }
        if (count) glass_span(cx+x,cy+y,1,RGB(red/count,green/count,blue/count),count*64);
    }
}

static void login_icon(int cx, int cy, int id, u32 ink)
{
    static const u16 icon[][16] = {
        [LOGIN_NAME] = {0x03c0,0x0c30,0x0810,0x0810,0x0810,0x0c30,0x03c0,0,
                        0x0ff0,0x300c,0x2004,0x4002,0x4002,0x7ffe},
        [LOGIN_PASSWORD] = {0x03c0,0x0420,0x0810,0x0810,0x0810,0x3ffc,0x4002,0x4002,
                            0x4182,0x4182,0x4182,0x4002,0x4002,0x3ffc},
        [LOGIN_CONFIRM] = {0,0,0x2000,0x3000,0x1800,0x0c00,0x0606,0x030c,0x0198,0x00f0,0x0060},
        [LOGIN_SUBMIT] = {0,0,0x0100,0x0300,0x0600,0x0c00,0x1ffe,0x1ffe,0x0c00,0x0600,0x0300,0x0100},
        [LOGIN_PREV] = {0,0,0x0200,0x0300,0x0180,0x00c0,0x0060,0x0030,0x0060,0x00c0,0x0180,0x0300,0x0200},
        [LOGIN_NEXT] = {0,0,0x0040,0x00c0,0x0180,0x0300,0x0600,0x0c00,0x0600,0x0300,0x0180,0x00c0,0x0040}
    };
    for (int j = 0; j < 16; ++j) for (int i = 0; i < 16; ++i)
        if (icon[id][j] & (1 << i)) put_pixel(cx+i-8,cy+j-7,ink);
}

static void login_header(void)
{
    if (screen_h < 430 || screen_w < 420) return;
    int cx = screen_w < 650 || screen_h < 500 ? 23 : 36;
    int cy = screen_h < 500 ? 20 : 34;
    static const u8 heights[] = {10,19,28,18,8};
    for (int i = 0; i < 5; ++i)
        glass_button(cx-11+i*5,cy-heights[i]/2,3,heights[i],1,i < 2 ? 0x91eaff : 0x62f4d7,256);
    login_text(cx+23,cy-9,110,"VibeOS",20,1,0xffffff,0);
    char clock[12];
    format_clock(clock,sizeof clock);
    int left = (int)screen_w - cx - login_length(clock,21);
    login_text(left,cy-9,100,clock,21,1,0xffffff,0);
    if (keyboard_caps) {
        int w = login_length("Caps Lock",14)+28;
        glass_button(left-w-18,cy-13,w,26,13,0xffdd90,256);
        login_text(left-w-18,cy-6,w,"Caps Lock",14,1,0x492e24,1);
    }
}

static void login_field(const struct LoginLayout *l, int id)
{
    int x = l->left, y = login_row(l,id), w = l->width, h = l->height;
    int cy = y+h/2, ty = cy-l->size/2+1;
    int active = !login.busy && login.field == id;
    u32 stroke = active ? 0x77edeb : login.hot == id ? 0xa8cfe4 : 0x8197be;
    int r = l->tiny ? 6 : 11;
    if (!l->compact) login_text(x+2,y-19,w,id == LOGIN_NAME ? "Username" :
        id == LOGIN_PASSWORD ? "Password" : "Confirm password",14,0,0xe1efff,0);
    if (active) glass_button(x-2,y-2,w+4,h+4,r+2,0x70f0f1,36);
    glass_button(x,y,w,h,r,stroke,active ? 256 : 146);
    glass_button(x+1,y+1,w-2,h-2,r-1,0x061327,active ? 244 : 213);
    if (!l->tiny) login_icon(x+22,cy,id,active ? 0x85f0ef : 0xc0d0eb);
    int left = x + (l->tiny ? 10 : 42), right = x+w-10;
    const char *text = login.value[id];
    if (!*text) {
        const char *placeholder = id == LOGIN_NAME ? (l->compact ? "Username" : "Choose a username") :
            id == LOGIN_CONFIRM ? "Repeat your password" :
            login.create ? (l->compact ? "Password (8-64 characters)" : "8 to 64 characters") :
            "Enter your password";
        login_text(left+2,ty,right-left-3,placeholder,l->size,0,0xa5b8d7,0);
    }
    int start = login_offset(l,id), caret = left;
    for (int i = start; text[i]; ++i) {
        int step = id == LOGIN_NAME ? login_advance(text[i],l->size) : l->size*2/3;
        if (left+step > right) break;
        if (active && login.selected) fill_rect(left,ty-2,step,l->size+3,0x3269a4);
        if (id == LOGIN_NAME) {
            char character[] = {text[i],0};
            login_text(left,ty,step,character,l->size,0,0xffffff,0);
        } else {
            int dot = l->tiny ? 4 : 6;
            glass_button(left+(step-dot)/2,cy-dot/2,dot,dot,dot/2,0xf0fcff,256);
        }
        left += step;
        if (i < login.cursor) caret += step;
    }
    if (active && !login.selected) fill_rect(caret-1,ty-2,1,l->size+3,0x95faff);
}

static void login_buttons(const struct LoginLayout *l)
{
    int x = l->left, y = l->button, w = l->width, h = l->height;
    int radius = l->tiny ? 6 : 11;
    if (login.adding) {
        int cancel = w/3;
        glass_button(x,y,cancel-6,h,radius,0xe0f5ff,
                     login.field == LOGIN_CANCEL || login.hot == LOGIN_CANCEL ? 74 : 32);
        login_text(x,y+(h-l->size)/2+1,cancel-6,"Cancel",l->size,0,0xffffff,1);
        x += cancel; w -= cancel;
    }
    int hot = login.hot == LOGIN_SUBMIT || login.field == LOGIN_SUBMIT;
    if (hot) glass_button(x-2,y-2,w+4,h+4,radius+2,0xf4fcff,197);
    for (int i = 0; i < h; ++i) {
        int inset = glass_inset(i < h/2 ? i : h-1-i,radius);
        u32 color = glass_mix(hot ? 0xbbfff1 : 0x86fbe8, hot ? 0x6ee8fb : 0x49cde5, i*256/h);
        glass_span(x+inset,y+i,w-2*inset,color,login.busy ? 164 : 256);
    }
    const char *action = login.busy ? (login.create ? "Creating account..." : "Checking password...") :
        login.create ? (login.adding ? "Add user" : "Create account") : login.locked ? "Unlock" : "Sign in";
    login_text(x,y+(h-l->size)/2+1,w,action,l->size,1,0x052740,1);
    if (!login.busy) login_icon(x+w-23,y+h/2,LOGIN_SUBMIT,0x073654);
}

static void login_draw(void)
{
    struct LoginLayout l = login_layout();
    int cx = screen_w/2;
    draw_wallpaper();
    for (int y = 0; y < (int)screen_h; ++y) {
        int shade = 46;
        if (y < 120) shade += (120-y)*85/120;
        if (y > (int)screen_h-130) shade += (130+y-(int)screen_h)*66/130;
        glass_span(0,y,screen_w,0x040d2b,shade);
    }
    login_header();
    int corner = l.tiny ? 12 : 26;
    for (int i = 15; i > 0; --i) {
        int h = l.h+2*i;
        for (int y = 0; y < h; ++y) {
            int inset = glass_inset(y < h/2 ? y : h-1-y,corner+i);
            int py = l.y+7-i+y, left = l.x-i+inset, right = l.x+l.w+i-inset;
            /* Only shade pixels outside the glass. The middle rows need
             * two narrow spans regardless of panel width. */
            if (py < l.y || py >= l.y+l.h)
                glass_span(left,py,right-left,0x02091d,16-i);
            else {
                int edge = glass_inset(py-l.y,corner)+glass_inset(l.y+l.h-1-py,corner);
                int span = l.x+edge-left;
                glass_span(left,py,span,0x02091d,16-i);
                glass_span(right-span,py,span,0x02091d,16-i);
            }
        }
    }
    glass_panel(l.x,l.y,l.w,l.h,corner,corner,0x091934,184);
    if (login.users < 0) {
        login_text(l.left,l.y+l.h/2-35,l.width,"Sign-in unavailable",23,1,0xffffff,1);
        login_text(l.left,l.y+l.h/2+8,l.width,"Check your account storage.",15,0,0xffdab3,1);
        return;
    }
    if (!l.tiny) login_avatar(cx,l.top+l.radius,l.radius,login.create ? login.users : login.user);
    if (login_switchable()) {
        int cy = l.tiny ? l.title+9 : l.top+l.radius;
        int dx = l.tiny ? l.width/2-15 : l.radius+41;
        for (int i = 0; i < 2; ++i) {
            int id = i ? LOGIN_NEXT : LOGIN_PREV, x = i ? cx+dx : cx-dx;
            glass_button(x-16,cy-16,32,32,16,0xebf8ff,login.hot == id ? 80 : 28);
            login_icon(x,cy,id,0xf2fbff);
        }
    }
    const char *title = login.create ? (login.adding ? "Add an account" : "Welcome to VibeOS") :
        account_name(login.user);
    int pad = l.tiny && login_switchable() ? 33 : 0;
    login_text(l.left+pad,l.title,l.width-2*pad,title,l.tiny ? 16 : l.compact ? 22 : 28,1,0xffffff,1);
    if (!l.tiny) {
        const char *subtitle = login.create ? "Create a local account on this computer." :
            login.locked ? "Your desktop is locked." : "Welcome back";
        login_text(l.left,l.title+(l.compact ? 28 : 35),l.width,subtitle,l.compact ? 13 : 15,0,0xc6dafa,1);
    }
    if (login.create) login_field(&l,LOGIN_NAME);
    login_field(&l,LOGIN_PASSWORD);
    if (login.create) login_field(&l,LOGIN_CONFIRM);
    login_buttons(&l);
    if (login.busy) return;
    const char *hint = login.error ? login.error : keyboard_caps ? "Caps Lock is on." :
        login.adding ? "Esc cancels" : login.create ? "Tab moves between fields" :
        login_switchable() ? "Use Up or Down to switch users" : "Press Enter to continue";
    login_text(l.left,l.status,l.width,hint,l.tiny ? 12 : 14,0,
               login.error ? 0xffc4b5 : keyboard_caps ? 0xffe0a8 : 0xd3e6ff,1);
}
