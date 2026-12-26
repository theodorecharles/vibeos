# Build a native program inside VibeOS

VibeCC is the guest's small C compiler. It reads one source file and writes a
static x86-64 ELF executable. You can edit, compile and run the program in
VibeOS, then launch the saved executable again after reboot.

## First program

Use a 64-bit VM with NX and at least 256 MiB of RAM. Open Terminal and enter
`edit /home/user/demo.c`. Type this program in Editor.

```c
int square(int n) {
    return n * n;
}

int main(void) {
    int sum = 0;
    for (int i = 1; i <= 5; i++) {
        sum += square(i);
    }
    printf("Sum of squares = %d\n", sum);
    printf("ELF magic = %x\n", read_byte("/bin/cc", 0));
    return 0;
}
```

Press **Ctrl+S** to save and **Esc** to return to Terminal. Enter these
commands one at a time. Wait for the previous command to exit.

```text
run cc /home/user/demo.c /home/user/demo
run file /home/user/demo
run /home/user/demo
```

The first command creates the executable. Terminal also accepts the shorter
`cc /home/user/demo.c /home/user/demo`. The second command checks the file
type. The program prints two lines.

```text
Sum of squares = 55
ELF magic = 7f
```

VibeCC can only create a **new** file under `/home/user`. To keep the
previous build, give the next one another name such as `/home/user/demo2`.
Keep each VibeFS file or directory name within 27 bytes. A failed compilation
leaves existing files untouched. If a program loops, enter `stop` in Terminal.

## Draw an interactive app

Try the bundled [Palette sample](../user/samples/palette.c). It paints
an animated landscape inside the Terminal window.

```text
cc /share/palette.c /home/user/palette
run /home/user/palette
```

Press **1** through **4** or click a color card to change the scene.
**Space** pauses and resumes the animation. **Q** exits normally.
**Esc** cancels the running app and restores Terminal.

For a smaller example, save this as `/home/user/dot.c` and compile it
with `cc /home/user/dot.c /home/user/dot`. Enter `run /home/user/dot`
and click inside the canvas to move the circle.

```c
int main(void) {
    int x = 320, y = 180, redraw = 1;
    if (canvas() < 0) return 1;
    while (key() != 'q') {
        if (click()) {
            x = mouse_x();
            y = mouse_y();
            redraw = 1;
        }
        if (redraw) {
            color(0x14213d);
            rect(0, 0, 640, 360);
            color(0xfca311);
            circle(x, y, 24);
            color(0xffffff);
            text(16, 16, "Click to move the dot. Press q to quit.");
            show();
            redraw = 0;
        }
        vibe_sleep(16);
    }
    return 0;
}
```

The canvas uses 640 × 360 logical pixels. Its origin is the upper left.
The desktop scales it down for smaller windows. Call `canvas()` once,
draw a complete frame and call `show()` to display it. The previous
frame stays visible until the next presentation or program exit.

| Call | Effect |
| --- | --- |
| `canvas()` | Prepare a black drawing surface with white as the initial ink color. |
| `color(0xRRGGBB)` | Set the 24-bit RGB ink color. |
| `rect(x, y, width, height)` | Fill a rectangle starting at its upper left. |
| `circle(x, y, radius)` | Fill a circle centered at the given coordinates. |
| `text(x, y, "label")` | Draw a literal of up to 80 printable ASCII bytes. |
| `show()` | Present the frame and clear the next drawing surface to black. |
| `key()` | Consume one queued ASCII key, returning zero when empty. |
| `click()` | Consume a queued press and return 1, or return 0 when empty. |
| `mouse_x()`, `mouse_y()` | Read the position of the last press consumed by `click()`. |

All canvas calls return integers. Negative results indicate errors.
The `vibe_` names from [vibe.h](../user/vibe.h) also work, for example
`vibe_show()`. Coordinates and dimensions must be between 0 and 65,535.
Shapes are clipped to the drawing surface. Each frame supports up to 512
rectangle, circle or text calls. The input queues hold 32 keys and 16
presses. Use `vibe_sleep(16)` between frames to give the desktop time to
present the drawing and collect input.

## Build a panel with VibeUI

VibeUI lays out buttons, checkboxes and sliders inside the Terminal window.
Call `ui_begin` once per frame to open the panel and `ui_end` to present
it. Keep the control values in local variables and pass them back on the
next frame. This example needs no separate `canvas()` call.

```c
int main(void) {
    int enabled = 1, level = 50;
    while (1) {
        if (ui_begin("Level meter") < 0) return 1;
        ui_label("Move the slider to fill the meter.");
        enabled = ui_check("Enabled", enabled);
        level = ui_slider("Level", level);
        ui_progress(enabled * level);
        ui_row(2);
        if (ui_button("Reset")) level = 50;
        int done = ui_button("Close");
        ui_end();
        if (done) break;
        vibe_sleep(16);
    }
    return 0;
}
```

Click a control or press **Tab** to move focus. **Enter** or **Space**
activates a button or checkbox. **Left** and **Right** adjust a focused
slider. **Esc** stops the app.

| Call | Effect |
| --- | --- |
| `ui_begin("Title")` | Start a frame with a title and a single column. |
| `ui_label("Caption")` | Display a line of text. |
| `ui_button("Reset")` | Return 1 on the frame when the button is activated. |
| `ui_check("On", checked)` | Return the updated state, 0 or 1. |
| `ui_slider("Level", value)` | Return the updated value from 0 to 100. |
| `ui_progress(value)` | Display a progress bar from 0 to 100. |
| `ui_row(columns)` | Use one to four columns for subsequent controls. |
| `ui_end()` | Present the frame. Sleep separately between frames. |

Use literal titles and labels up to 80 printable ASCII bytes. The
`vibe_ui_` names from [vibe.h](../user/vibe.h) also work. Negative
return values indicate errors.

## Supported C subset

- Define `int main(void)` or `int main()`. Other functions take up to eight
  named `int` parameters and return an `int`. Define them before use.
  Self-recursion works. Reaching the closing brace returns zero.
- Declare local `int` variables inside braces and in a `for` initializer.
  A declaration without an initializer sets the variable to zero. Blocks
  introduce a scope, so an inner declaration can shadow an outer one.
- Use `if`, `else`, `while`, `for`, `break`, `continue` and `return`.
  Both `//` and `/* ... */` comments work.
- Integer literals are decimal or hexadecimal. Single quotes denote one
  byte. Strings and characters accept `\n`, `\t`, `\r`, `\0`, `\\`, `\"`,
  `\'` and `\xHH` with exactly two hexadecimal digits.
- Expressions use parentheses, unary `+`, `-`, `!`, `~`, arithmetic
  `+ - * / %`, comparisons `== != < <= > >=`, short-circuit `&& ||`,
  bitwise `& | ^` and shifts `<< >>`. Variables support assignment
  `= += -= *= /= %=` and prefix or postfix `++` and `--`.
- All arithmetic uses 32-bit integers. Results wrap to 32 bits. Comparisons,
  division and right shifts are signed. Division truncates toward zero.
  Shift counts use their low five bits.
- The built-ins below need no header. A line beginning with `#include`
  is skipped. Other preprocessor directives, external libraries, prototypes,
  globals, arrays, pointers, structs, floating point, command-line arguments
  and Terminal line input are outside this subset.

## Output and guest services

Use the output calls as statements. String arguments must be literals.

| Call | Effect |
| --- | --- |
| `puts("hello")` | Write a string and newline. |
| `print(42)`, `print("hello")` | Write a signed number or string and newline. |
| `printf("%d %x %c\n", -1, 255, 'X')` | Format signed `%d` or `%i`, unsigned `%u`, lowercase hex `%x`, byte `%c`, string literal `%s` or percent `%%`. |
| `putchar('A')` | Write one byte. |
| `vibe_print("hello")`, `vibe_print_uint(42)` | Write a string or unsigned integer without adding a newline. |
| `vibe_file_size("/bin/cc")` | Return the file length in bytes or a negative error. |
| `read_byte("/bin/cc", offset)` | Return a byte from VibeFS or AppFS, or `-1` at EOF or on error. |
| `vibe_clock_ms()` | Read the low 32 bits of guest uptime in milliseconds. |
| `vibe_sleep(100)` | Suspend the current program for 100 ms. Accepts 0 to 10,000 ms. |
| `vibe_exit(2)` | End the entire program with status 2. |

## Limits and diagnostics

Input and generated ELF files each have a 64 KiB limit. A short source
that expands to many machine instructions can exceed the output limit.
There are at most 64 functions, 128 active variables per function including
parameters, and 96 nested parser calls. A single expression can use
several parser calls. Source files cannot contain raw NUL bytes.

The compiler exits with status 1 on failure and gives a line number for
syntax errors. Generated programs exit with status 70 on division or
remainder by zero, or when a call would exceed 128 active functions.
The kernel limits programs to 2,000 CPU timer ticks and 100,000 system
calls. Terminal programs have a ten-second time budget excluding requested
sleep. Visible canvas programs renew their CPU and syscall budgets every
ten seconds and can remain open while they stay within those limits.

[The compiler](../user/cc.c) emits machine code and literal data in one
read-only, executable segment. Local variables live on the separate
non-executable stack. The embedded runtime issues the
[VibeOS system calls](../kernel/x64/abi.h) directly.

For automated verification, run `make test-vibecc` on the host. The test
edits, compiles and launches
[the example](../tests/vibecc/demo.c) on a disposable disk, checks failure
recovery and runs the saved program after a second boot.
Run `make test-canvas` to check the animated sample, keyboard and mouse
input, normal exit and cancellation.
