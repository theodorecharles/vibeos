# Compile C and use Codex

## Write your first program

For the Vibe language, open [the Vibe guide](19-vibe.md). The VibeCC compiler runs locally. You can write and compile a small program offline. In Terminal enter `edit /home/user/demo.c`. Choose an unused name if you already have a demo. Type this program in Editor, save it with Ctrl+S, then return to Terminal.

```
int square(int n) {
    return n * n;
}

int main(void) {
    int total = 0;
    for (int i = 1; i <= 5; i++) {
        total += square(i);
    }
    printf("Sum of squares = %d\n", total);
    return 0;
}
```

## Compile and run

Type each command in Terminal and wait for it to finish before typing the next.

```
cc /home/user/demo.c /home/user/demo
run file /home/user/demo
run /home/user/demo
```

The compiler creates a native ELF64 executable. The second command identifies the file. The last runs it and prints `Sum of squares = 55`. The executable stays on disk after a restart. You can also invoke the compiler as `run cc SOURCE OUTPUT`.

The output must be a new file under `/home/user`. Use a new name such as `demo2` for the next build. The source and output each have a 64 KiB limit. A compiler error includes a line number. Fix it in Editor and save before compiling again. Check `df` for a free slot if output cannot be created.

## C language limits

VibeCC accepts a subset of C. Use local signed 32-bit `int` variables, an `int main(void)` entry point, and integer functions defined before you call them. It supports arithmetic, comparisons, logical and bitwise operators, assignments, if and else, while, for, break, continue and return. Keep to eight parameters per function, 64 functions and 128 active variables.

Use decimal or hexadecimal integers, single-quoted characters and double-quoted strings. Variables declared without an initializer start at zero. Statements may use `//` and `/* ... */` comments. Arithmetic wraps at 32 bits. Division discards the fractional part toward zero.

## Print and inspect data

- `puts("hello")` and `print("hello")` print a literal line. `print(42)` prints a signed number. `putchar('A')` writes one byte.
- `printf` accepts `%d` and `%i` for signed integers, `%u` for unsigned integers, `%x` for hexadecimal, `%c` for a byte, `%s` for a string literal and `%%` for percent. Use `vibe_print` or `vibe_print_uint` for text or an unsigned number without a newline.
- `vibe_clock_ms()` reads uptime in milliseconds. `vibe_sleep(100)` sleeps for 100 milliseconds. A single call can request up to 10,000 milliseconds.
- `vibe_file_size("/bin/cc")` returns a byte count or a negative error. `read_byte("/bin/cc", 0)` reads the first byte. A missing byte returns -1.
- `vibe_exit(2)` stops the program with status 2. A division by zero or a call beyond 128 active functions stops generated code with status 70.

Arrays, pointers, floating point, global variables, structures, general libraries and line input from Terminal are unavailable. The compiler produces VibeOS applications. Run them with [the native loader](08-programs.md).

## Draw in a window

The supplied Palette example is an animated landscape with four color schemes. Use `programs` to check that `/share/palette.c` is on the application volume. Compile it in Terminal and wait for the compiler to exit before running the result.

```
cc /share/palette.c /home/user/palette
run /home/user/palette
```

The canvas occupies Terminal while the program runs. Focus that window to send clicks and keys. Click a palette card or press 1 through 4 to change the colors. Press Space to pause or resume the animation. Q quits the example.

Drag the window edges to resize it. F5 maximizes or restores the window, F6 minimizes it, and Alt+Tab switches to another app. Press Escape or Ctrl+C in the canvas to stop the running app. Closing its Terminal window also stops it.

To make your own small window, enter `edit /home/user/circle.c`. Type this code, save with Ctrl+S and return to Terminal. Each click moves a yellow circle.

```
int main(void) {
    int x = 320;
    int y = 180;
    canvas();
    while (key() != 'q') {
        if (click()) {
            x = mouse_x();
            y = mouse_y();
        }
        color(0x183451);
        rect(0, 0, 640, 360);
        color(0xffce58);
        circle(x, y, 28);
        color(0xffffff);
        text(20, 20, "Click to move. Q quits.");
        show();
        vibe_sleep(16);
    }
    return 0;
}
```

Compile with `cc /home/user/circle.c /home/user/circle`, then enter `run /home/user/circle`. Click inside the drawing. Press lowercase Q to leave the example, or Escape to end a graphical app.

## Canvas reference

- `canvas()` sets up a drawing surface. Logical coordinates run from 0 to 639 across and 0 to 359 down, starting at the upper left.
- `color(0xRRGGBB)` changes drawing color. Replace each letter pair with the hexadecimal value for red, green and blue.
- `rect(x, y, w, h)` fills a rectangle. `circle(x, y, radius)` draws a circle centered on the supplied point. `text(x, y, "Hello")` draws a literal string of up to 80 printable ASCII characters.
- `show()` presents the drawing. The next frame starts with an empty list. Redraw any background, shapes and labels you want to keep. Limit each frame to 512 drawing commands.
- `key()` consumes the next ASCII key or returns zero. `click()` consumes a left click and returns one when available. Read `mouse_x()` and `mouse_y()` after that click for its coordinates.
- `vibe_sleep(16)` lets other work proceed for about 16 milliseconds between drawings. The actual frame rate depends on drawing time and the desktop target.

## Build a panel with VibeUI

VibeUI arranges controls for you inside Terminal. The program keeps the values between frames. Enter `edit /home/user/goal.c`. Save this example and compile it with `cc /home/user/goal.c /home/user/goal`. Then enter `run /home/user/goal`.

```
int main(void) {
    int goal = 25;
    int complete = 0;
    while (1) {
        if (ui_begin("Reading goal") < 0) return 1;
        ui_label("How much have you read?");
        goal = ui_slider("Percent", goal);
        complete = ui_check("Finished", complete);
        if (complete) ui_progress(100);
        else ui_progress(goal);
        ui_row(2);
        if (ui_button("Start over")) {
            goal = 0;
            complete = 0;
        }
        int quit = ui_button("Close");
        ui_end();
        if (quit) break;
        vibe_sleep(16);
    }
    return 0;
}
```

Click a control or press Tab to advance focus. Use Left and Right on the slider. Space or Enter activates the focused button or checkbox. Escape stops the program. Check Finished to fill the meter, or click Start over to clear the state.

- `ui_begin("Title")` starts a panel frame with a single column. It opens the drawing area for you. `ui_end()` presents the result.
- `ui_label("Caption")` adds text. Use literal titles and labels of up to 80 printable ASCII characters.
- `ui_slider("Percent", value)` returns the updated value from 0 to 100. `ui_check("Finished", state)` returns the current checkbox state as 0 or 1. Save those results each frame.
- `ui_progress(value)` displays a bar from 0 to 100. `ui_row(columns)` arranges the following controls in one to four columns.
- `ui_button("Close")` returns 1 on the frame the button is activated. A negative status from a C panel call signals a problem.

## Optional Codex connection

The guest administrator can use Codex from Terminal. Check your account with `whoami`. Codex uses a host connection on the guest's second serial port. It requires a trusted VM and a signed-in compatible Codex CLI on the Linux host. The host needs Internet access for questions. Guest networking is separate.

From a prepared host checkout with VMware Workstation, use `make run-codex` to launch with the bridge. Keep that host terminal open. A regular `make run-workstation` launch leaves the bridge off. In the guest, enter `codex status` to check the local link without sending a model request.

> Your prompts and any file you explicitly review go to the host's Codex service and use the host account. Keep passwords, tokens and confidential material out of requests. Use the bridge only with a trusted guest and protect access to that account.

## Ask and review

Use an interactive Terminal, one request at a time. Each question starts a fresh conversation. The service sees what you submit. It cannot inspect the rest of your desktop or run the answer.

```
codex help
codex ask How does a for loop work?
codex review /home/user/demo.c Explain the total
codex new count.c Print the numbers 1 through 10
```

`codex QUESTION` is a shorter way to ask. Review sends the path and contents of one text file with an optional question. New creates an unused `.c` or `.vibe` source file under `/home/user`. For Vibe, see [generating a Vibe app](19-vibe.md#ask-codex-for-source). Inspect the result with `edit /home/user/count.c`. Compile and run it yourself only after checking it. Generated code can have errors.

Use `codex cancel` to stop waiting. This cannot retract material already sent. Scripts and output redirection cannot submit requests. The bridge accepts six requests per minute. It limits input to 8 KiB including the source, replies to 16 KiB and host waiting time to 100 seconds. For connection problems see [troubleshooting](17-recovery.md).
