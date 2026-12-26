// Build in VibeOS: cc /share/ui_demo.c /home/user/ui_demo
// Then launch:     run /home/user/ui_demo
//
// Interactive VibeUI sample demonstrating title headers, multi-column rows,
// labels, buttons, checkboxes, sliders, live progress calculation, keyboard
// shortcuts and clean summary reporting on exit.
#include "vibe.h"

int clamp_pct(int value) {
    if (value < 0) return 0;
    if (value > 100) return 100;
    return value;
}

int compute_progress(int level, int count, int boost) {
    return clamp_pct(level + count * 2 + boost * 20);
}

int print_summary(int count, int level, int threshold,
                  int boost, int auto_step, int progress) {
    vibe_print("ui_demo: done count=");
    vibe_print_uint(count);
    vibe_print(" level=");
    vibe_print_uint(level);
    vibe_print(" threshold=");
    vibe_print_uint(threshold);
    vibe_print(" boost=");
    vibe_print_uint(boost);
    vibe_print(" auto=");
    vibe_print_uint(auto_step);
    vibe_print(" progress=");
    vibe_print_uint(progress);
    vibe_print("\n");
    return 0;
}

int main(void) {
    int count = 0;
    int level = 40;
    int threshold = 60;
    int boost = 0;
    int auto_step = 0;
    int preset = 0;
    int tick = 0;
    int started = 0;
    int quit = 0;

    while (!quit) {
        if (auto_step) {
            tick++;
            if (tick >= 12) {
                tick = 0;
                level += 2;
                if (level > 100) level = 0;
                preset = 0;
            }
        } else {
            tick = 0;
        }

        if (vibe_ui_begin("VibeUI Control Deck (Tab/Arrows/Click, Q or Esc exits)") < 0) {
            if (!started) {
                vibe_print("ui_demo: VibeUI unavailable\n");
                return 1;
            }
            break;
        }
        started = 1;

        vibe_ui_row(4);
        if (vibe_ui_button("-1") > 0) {
            if (count > 0) count--;
            preset = 0;
        }
        if (vibe_ui_button("+1") > 0) {
            if (count < 50) count++;
            preset = 0;
        }
        if (vibe_ui_button("+10") > 0) {
            count += 10;
            if (count > 50) count = 50;
            preset = 0;
        }
        if (vibe_ui_button("Reset") > 0) {
            count = 0;
            level = 40;
            threshold = 60;
            boost = 0;
            auto_step = 0;
            preset = 0;
        }

        vibe_ui_row(3);
        if (vibe_ui_button("Preset: Eco") > 0) {
            level = 25;
            threshold = 50;
            boost = 0;
            count = 0;
            preset = 1;
        }
        if (vibe_ui_button("Preset: Balanced") > 0) {
            level = 50;
            threshold = 60;
            boost = 0;
            count = 5;
            preset = 2;
        }
        if (vibe_ui_button("Preset: Turbo") > 0) {
            level = 85;
            threshold = 70;
            boost = 1;
            count = 5;
            preset = 3;
        }

        vibe_ui_row(2);
        int next_boost = vibe_ui_check("Boost +20%", boost);
        if (next_boost >= 0 && next_boost != boost) {
            boost = next_boost;
            preset = 0;
        }
        int next_auto = vibe_ui_check("Auto-Advance", auto_step);
        if (next_auto >= 0) auto_step = next_auto;

        int next_level = vibe_ui_slider("Output Level", level);
        if (next_level >= 0 && next_level != level) {
            level = next_level;
            preset = 0;
        }
        int next_threshold = vibe_ui_slider("Threshold", threshold);
        if (next_threshold >= 0 && next_threshold != threshold) {
            threshold = next_threshold;
            preset = 0;
        }

        vibe_ui_row(1);
        int progress = compute_progress(level, count, boost);
        if (progress >= 100) {
            vibe_ui_label("Meter: PEAK (100%) - Maximum output reached");
        } else if (progress >= threshold) {
            vibe_ui_label("Meter: ACTIVE - Output meets target threshold");
        } else if (auto_step) {
            vibe_ui_label("Meter: AUTO - Sweeping output level...");
        } else {
            vibe_ui_label("Meter: STANDBY - Raise level or boost to reach target");
        }
        vibe_ui_progress(progress);

        vibe_ui_row(2);
        if (preset == 1) {
            vibe_ui_label("Profile: Eco (25 / 50)");
        } else if (preset == 2) {
            vibe_ui_label("Profile: Balanced (50 / 60)");
        } else if (preset == 3) {
            vibe_ui_label("Profile: Turbo (85 / 70 + Boost)");
        } else {
            vibe_ui_label("Profile: Custom");
        }
        if (vibe_ui_button("Quit") > 0) quit = 1;

        if (vibe_ui_end() < 0) break;

        int ch = vibe_key();
        if (ch == 'q' || ch == 'Q') {
            quit = 1;
        } else if (ch == 'r' || ch == 'R') {
            count = 0;
            level = 40;
            threshold = 60;
            boost = 0;
            auto_step = 0;
            preset = 0;
        } else if (ch == '1') {
            level = 25;
            threshold = 50;
            boost = 0;
            count = 0;
            preset = 1;
        } else if (ch == '2') {
            level = 50;
            threshold = 60;
            boost = 0;
            count = 5;
            preset = 2;
        } else if (ch == '3') {
            level = 85;
            threshold = 70;
            boost = 1;
            count = 5;
            preset = 3;
        } else if (ch == '+' || ch == '=') {
            if (count < 50) count++;
            preset = 0;
        } else if (ch == '-') {
            if (count > 0) count--;
            preset = 0;
        }

        if (!quit) vibe_sleep(16);
    }

    int final_progress = compute_progress(level, count, boost);
    print_summary(count, level, threshold, boost, auto_step, final_progress);
    return 0;
}
