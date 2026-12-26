// Build in VibeOS: cc /share/palette.c /home/user/palette
// Then launch:     run /home/user/palette

// Interpolate the red, green and blue channels separately.
int blend(int a, int b, int step) {
    int pixel = 0;
    for (int shift = 0; shift < 24; shift += 8) {
        int from = (a >> shift) & 255;
        int to = (b >> shift) & 255;
        pixel += (from + (to - from) * step / 8) << shift;
    }
    return pixel;
}

// A triangular wave lets ripples drift in both directions.
int drift(int tick) {
    int phase = tick % 128;
    if (phase > 64) phase = 128 - phase;
    return phase - 32;
}

int landscape(int tick, int sky, int horizon, int sun, int far, int near, int sea) {
    for (int band = 0; band < 8; band++) {
        color(blend(sky, horizon, band));
        rect(16, 48 + band * 18, 608, 18);
    }
    int x = 393 + drift(tick / 6) / 4;
    color(blend(horizon, sun, 3));
    circle(x, 134, 53);
    color(sun);
    circle(x, 134, 44);

    // Floating clouds and a small flock of birds.
    int breeze = drift(tick / 2);
    rect(97 + breeze, 87, 60, 2);
    rect(142 + breeze, 92, 47, 2);
    rect(482 - breeze, 108, 39, 2);
    color(far);
    circle(72, 190, 72);
    circle(170, 198, 65);
    circle(247, 208, 54);
    circle(486, 206, 49);
    circle(566, 190, 72);
    color(near);
    circle(57, 205, 57);
    circle(137, 218, 43);
    circle(541, 220, 41);
    circle(594, 210, 45);
    for (int bird = 0; bird < 3; bird++) {
        int bx = 252 + bird * 24 + breeze;
        int by = 96 + (bird * 13) % 19;
        rect(bx, by, 5, 2);
        rect(bx + 5, by + 2, 4, 2);
        rect(bx + 9, by, 5, 2);
    }

    // Water masks the lower half of the hills.
    color(sea);
    rect(16, 192, 608, 72);
    color(blend(sun, sea, 2));
    for (int i = 0; i < 8; i++) {
        int half = 42 - i * 4;
        int wave = drift(tick + i * 37) * (i + 1) / 10;
        rect(x - half + wave, 194 + i * 9, half * 2, 3);
    }
    color(blend(sun, sea, 6));
    rect(72 + breeze, 219, 63, 2);
    rect(213 - breeze, 238, 46, 2);
    rect(506 + breeze, 229, 52, 2);
    color(0x111b30);
    rect(0, 48, 16, 216);
    rect(624, 48, 16, 216);
    return 0;
}

int card(int id, int selected, int light, int dark) {
    int x = 16 + (id - 1) * 154;
    if (id == selected) color(0x354766);
    else color(0x1e2c45);
    rect(x, 280, 146, 64);
    color(dark);
    circle(x + 26, 312, 14);
    if (id == selected) rect(x, 280, 146, 3);
    color(light);
    circle(x + 39, 312, 11);
    color(0xf4f6ff);
    if (id == 1) text(x + 60, 306, "1  Ember");
    if (id == 2) text(x + 60, 306, "2  Lagoon");
    if (id == 3) text(x + 60, 306, "3  Iris");
    if (id == 4) text(x + 60, 306, "4  Dusk");
    return 0;
}

int frame(int id, int tick, int paused) {
    color(0x111b30);
    rect(0, 0, 640, 360);
    color(0xf4f6ff);
    text(16, 18, "P A L E T T E");
    color(0xadc2e2);
    text(145, 18, "Choose a scene");
    if (paused) text(416, 18, "SPACE  Resume     Q  Quit");
    else text(416, 18, "SPACE  Pause      Q  Quit");
    if (id == 1) landscape(tick, 0xda5d76, 0xffb36a, 0xffedaa, 0xb34668, 0x562a58, 0xd85f54);
    if (id == 2) landscape(tick, 0x248ca6, 0x88ecd4, 0xfff6ba, 0x277f85, 0x154557, 0x087d86);
    if (id == 3) landscape(tick, 0x6350b3, 0xf6b7e6, 0xffdbc4, 0x76519c, 0x352a62, 0x935abb);
    if (id == 4) landscape(tick, 0x152557, 0x5295c9, 0xc9ecff, 0x234375, 0x101e41, 0x245194);
    card(1, id, 0xffedaa, 0xe76472);
    card(2, id, 0x88ecd4, 0x249ab2);
    card(3, id, 0xf6b7e6, 0x9072de);
    card(4, id, 0xc9ecff, 0x527fd3);
    show();
    return 0;
}

int main(void) {
    int id = 1, tick = 0, paused = 0;
    canvas();
    while (1) {
        int ch = key();
        if (ch == 'q' || ch == 'Q') break;
        if (ch >= '1' && ch <= '4') id = ch - '0';
        if (ch == ' ') paused = !paused;
        int pressed = click();
        if (pressed) {
            int x = mouse_x() - 16;
            int y = mouse_y();
            if (x >= 0 && x < 608 && x % 154 < 146 && y >= 280 && y < 344) {
                id = x / 154 + 1;
            }
        }
        if (!paused || ch || pressed) frame(id, tick, paused);
        if (!paused) tick = (tick + 1) % 768;
        vibe_sleep(16);
    }
    return 0;
}
