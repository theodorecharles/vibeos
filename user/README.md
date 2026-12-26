# Native x86-64 applications

Build the user programs alone with `make userland`. The regular image build
also installs them under `/bin` on the read-only AppFS volume. Boot with
`make run` on a 64-bit VM with NX and SSE2. The default 512 MiB guest gives
Terminal applications and the optional LibWeb HTML worker separate address
spaces. Both can run at once, with independent registers, heap and stack.
At 256 MiB they share one execution slot, so only one program runs at a time.
Try these commands in Terminal.

```text
programs
run file /bin/wc /home/user/notes.txt
run wc /home/user/notes.txt /README.TXT
run probe
```

`file` reads up to 512 bytes and reports a likely type and the full byte
length. `wc` counts newlines, whitespace-delimited words and bytes. It
streams through large files in 64 KiB chunks. These applications can read
both VibeFS documents and AppFS resources. `run wc` starts a freestanding
C++ executable. The existing `wc` shell built-in remains available separately.

## Building another program

Create `user/hello.c` or `user/hello.cpp` with the following contents.

```c
#include "vibe.h"

int main(int argc, char **argv) {
    vibe_print("Hello, ");
    vibe_print(argc > 1 ? argv[1] : "VibeOS");
    vibe_print("!\n");
    return 0;
}
```

Add `hello` to `USER_NAMES` in [user.mk](user.mk). Run `make image`, then
boot and enter `run hello Ted`. The compiler and linker produce a static
ELF64 executable with separate executable and writable pages. The entry
stub walks the C++ initializer list, invokes `main` with its arguments and
passes its result to `VIBE_EXIT`. Programs target the VibeOS ABI. They have
no host libc, dynamic loader, C++ exceptions, RTTI or destructor runtime.

[The user header](vibe.h) wraps [the system calls](../kernel/x64/abi.h).
Most calls return a nonnegative count or result on success and a negative
error on failure. `vibe_alloc` returns a page-aligned pointer to zeroed
memory or null. Allocations last until the program exits. `vibe_save_file`
can create a new VibeFS file under `/home/user`. It refuses to overwrite
an existing file. `vibe_sleep(ms)` suspends only the calling application
for up to 10,000 milliseconds. A zero delay yields the current turn.

## Drawing and input

Terminal programs can open a 640×360 canvas. Each `vibe_show()` presents
the drawing and starts a blank frame. This example displays a circle until
the user clicks, presses a key or waits five seconds.

```c
#include "vibe.h"

int main(int argc, char **argv) {
    (void)argc;
    (void)argv;
    if (vibe_canvas() < 0) return 1;
    vibe_color(0x14213d);
    vibe_rect(0, 0, 640, 360);
    vibe_color(0xffbf69);
    vibe_circle(320, 160, 72);
    vibe_color(0xffffff);
    vibe_text(228, 260, "Click or press any key");
    if (vibe_show() < 0) return 1;
    for (unsigned i = 0; i < 250; ++i) {
        if (vibe_click() > 0 || vibe_key() > 0) break;
        vibe_sleep(20);
    }
    return 0;
}
```

Use `vibe_color(0xRRGGBB)` to set the drawing color. Positions, widths,
heights and radii accept unsigned 16-bit values. `vibe_text(x, y, text)`
uses 8×12 cells and accepts up to 80 printable ASCII characters followed
by a NUL byte. Opening, drawing and showing a frame return zero on success.
Drawing before opening returns `-VIBE_EINVAL`. Exceeding the 512-command
frame limit returns `-VIBE_ENOSPC`. A task without canvas access receives
`-VIBE_ENOSYS`.

`vibe_key()` reads and consumes one ASCII key. Escape cancels the program.
`vibe_click()` returns one when it consumes a click. Read its coordinates
with `vibe_mouse_x()` and `vibe_mouse_y()`. Both event readers return zero
when no input is waiting.

## Isolation tests

Run `make test-user` to exercise the programs on a disposable disk snapshot.
For a software-emulated CPU, run
`python3 scripts/test-user.py build/vibeos.img --accel tcg`.
With the Ladybird source present, `make test-libweb-dual` verifies both
address spaces on the 512 MiB guest, cancels each application separately,
then checks that the 256 MiB guest can reuse its single slot.

* `run probe` checks argument passing, BSS, memory allocation, the clock,
  SSE2 state and syscall argument validation. `run probe -o` writes a
  nine-line test pattern with one call. A new path under `/home/user` also
  creates an 8193-byte test file and verifies readback and overwrite refusal.
* `run probe -w` sleeps in 40 ms intervals for eight seconds and checks
  memory and SSE2 state after each wakeup. Use `stop` to cancel it early.
* `run fault`, `run fault write` and `run fault x` deliberately attempt
  a supervisor-page read, code modification and execution from the stack.
  Each should terminate only the application with page fault 14.
* `run spin` loops without calling the kernel. Timer interrupts keep the
  desktop responsive and enforce the CPU budget.
