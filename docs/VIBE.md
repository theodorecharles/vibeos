# Vibe 0.1

Vibe is a small, statically typed language for writing native VibeOS applications inside the guest. The compiler shares VibeCC's x86-64 code generator. Its output uses the VibeOS executable format and system calls. It does not require an installed Rust toolchain, host compiler or network connection inside the VM.

For a guided tutorial with runnable examples, see [the in-guest Vibe chapter](help/19-vibe.md) or open Help in VibeOS and search for **The Vibe language**. For C programs, use [VibeCC](VIBECC.md).

## Start in Terminal

On the host, start a prepared VibeOS checkout with `make run-workstation`. For QEMU, `make run-ladybird` selects the accelerated desktop. Sign in and open Terminal from F1. The remaining commands in this guide run in the guest. Type one command at a time and wait for each task to exit.

```text
programs
vibe help
vibe init hello
vibe check /home/user/hello.vibe
vibe run /home/user/hello.vibe
```

Look for `/bin/vibe` in the program list. A 64-bit guest with NX and at least 256 MiB of RAM is required for native programs. The supplied 512 MiB configuration lets one Terminal program and one browser worker run concurrently.

## Edit, check and build

To try a new application, enter `edit /home/user/report.vibe`. Type the following into Editor. Save with Ctrl+S. Press Escape to return to Terminal.

```vibe
fn above(data: &Buffer, limit: i32) -> i32 {
    let mut count = 0;
    for i in 0..data.len() {
        if data.get(i) > limit {
            count += 1;
        }
    }
    count
}

fn main() {
    let mut samples = Buffer::new(6);
    for i in 0..samples.len() {
        samples.set(i, i * i);
    }
    let count = above(&samples, 8);
    println!("{} readings above 8", count);
}
```

```text
vibe check /home/user/report.vibe
vibe build /home/user/report.vibe
run file /home/user/report
run /home/user/report
```

The compiler creates `/home/user/report`. The `file` utility should identify an x86-64 ELF executable. The application counts 9, 16 and 25 and prints `3 readings above 8`. The saved executable can run after restarting the guest. Editing the source has no effect on an earlier executable.

| Guest command | Effect |
| --- | --- |
| `vibe help` | Show compiler usage. |
| `vibe init NAME` | Create `/home/user/NAME.vibe` with starter source. |
| `vibe check SOURCE` | Parse and check one source file without executing it. |
| `vibe run SOURCE` | Compile and execute in memory without creating an output file. |
| `vibe build SOURCE` | Save an executable under the source name without its `.vibe` suffix. Use this form with source under `/home/user`. |
| `vibe build SOURCE OUTPUT` | Save a new executable at the specified path under `/home/user`. |
| `run /home/user/NAME` | Launch a saved executable directly. |

Source may come from read-only AppFS or your VibeFS volume. Creation commands refuse to overwrite existing files. To try another version, supply a different output name or use `vibe run`. Both source and saved output must fit in 64 KiB each. Run `df` before saving if VibeFS has few free slots. Terminal lines are limited to 127 characters. Editor can hold much longer programs.

## Syntax and types

Every program has one `fn main()` entry point taking no arguments. A function without a return annotation produces unit, written `()` when discussing its type. Main may return `i32` as an exit status. Define each function before calling it. A function can call itself.

```vibe
fn odd(n: i32) -> bool {
    n % 2 != 0
}

fn main() -> i32 {
    for i in 0..4 {
        println!("{} odd = {}", i, odd(i));
    }
    return 0;
}
```

The last expression in a value-returning function can supply its result. A trailing semicolon would end that expression as a statement. The other spelling is an explicit `return expression;`. Use `return;` to leave a unit function early.

| Type | Values and use |
| --- | --- |
| `i32` | Signed 32-bit integers with wrapping arithmetic. Use decimal, hexadecimal or an ASCII character such as `'q'`. |
| `bool` | `true` or `false`. Conditions must be boolean. There is no implicit integer-to-boolean conversion. |
| `Buffer` | Owned sequence of between 1 and 4,096 integers. |
| `&Buffer` | Shared, read-only borrow of an owned buffer. |
| `&mut Buffer` | Exclusive borrow that permits reads and writes. |

Declare and initialize a binding with `let n = 4;`. Type annotations are optional on local declarations, for example `let ready: bool = n == 4;`. Write `let mut n = 4;` to allow reassignment. A parameter may also be mutable, as in `fn step(mut n: i32) -> i32`. Names are scoped to blocks. An inner block may introduce its own binding with the same name.

Use braces for blocks. Simple statements require semicolons. Line comments begin with `//`. Block comments use `/* ... */`.

### Expressions and control flow

Use parentheses when combining different operators. The common operators are listed from higher to lower precedence.

| Operators | Meaning |
| --- | --- |
| `!` and unary `-` | Negation |
| `* / %` | Multiply, divide and take the remainder |
| `+ -` | Add and subtract |
| `<< >>` | Bit shifts |
| `&`, then `^`, then `\|` | Bitwise AND, XOR and OR |
| `== != < <= > >=` | Comparisons |
| `&&`, then `\|\|` | Boolean AND and OR |

Assignment is a statement. Mutate a binding with `=`, `+=`, `-=`, `*=`, `/=` or `%=`. Use `==` for equality. The language supports `if`, `else if` and `else` blocks, `while`, `loop` and half-open `for i in start..end` ranges. A range includes the first value and excludes the last. `break;` exits the nearest loop. `continue;` starts its next pass.

### Ownership and borrowing

Integers and booleans copy by value. Assigning a Buffer to a second binding moves ownership and makes the earlier name unavailable. Use shared borrows for helpers that inspect a buffer and exclusive borrows for helpers that change it.

```vibe
fn fill(data: &mut Buffer, value: i32) {
    for i in 0..data.len() {
        data.set(i, value);
    }
}

fn main() {
    let mut b = Buffer::new(4);
    fill(&mut b, 7);
    {
        let view = &b;
        println!("first = {}", view.get(0));
    }
    b.set(0, 10);
    let moved = b;
    println!("now = {}", moved.get(0));
}
```

A direct argument borrow lasts for the call. A reference in a local binding lasts until the end of its block. The inner braces in the example allow the shared borrow to end before the next write. Several shared readers are allowed. An exclusive borrow prevents any competing access to the owner.

Take borrows of named owners. The language has no explicit lifetime parameters or general pointer types. References and buffers cannot be returned from functions. To produce a series of results, allocate a buffer in the caller and pass `&mut` access to the helper. Moving an outer buffer in a loop is rejected. Conditional moves may make the owner unavailable after the branch.

### Text and data

- `print!("x = {}", x);` writes text and values. `println!` adds a newline. Each `{}` consumes an integer or boolean argument. Use `{{` and `}}` for literal braces. Boolean output is `true` or `false`.
- `Buffer::new(n)` creates a sequence. `data.len()` returns its length. `data.get(i)` reads an integer at a zero-based index and `data.set(i, value)` writes one. Writes require mutable ownership or exclusive access.
- `file_size("/README.TXT")` returns the byte length. `read_byte("/README.TXT", i)` returns a byte at offset `i`. Check for negative results on missing data or read failure.
- Text arguments are literals. There are no general string variables, imports or external crates.

## Draw and interact

Try the [Orbit example](../user/samples/orbit.vibe) in Terminal.

```text
vibe run /share/orbit.vibe
```

Click the star controls or press 1, 2 or 3 to change colors. S changes the speed. Space pauses or resumes. Q leaves the example. To save the application, run `vibe build /share/orbit.vibe /home/user/orbit`, then `run /home/user/orbit`.

The canvas takes over Terminal's content area. Focus Terminal to deliver clicks and keys. F5 maximizes or restores it. F6 minimizes. Alt+Tab switches windows. Escape, Ctrl+C or closing Terminal stops a running canvas app.

```vibe
fn main() {
    canvas();
    let mut bright = false;
    loop {
        if key() == 'q' { break; }
        if click() { bright = !bright; }
        clear(0x162d43);
        rect(250, 82, 140, 150, 0x31516c);
        if bright {
            circle(320, 158, 44, 0xffdb64);
        } else {
            circle(320, 158, 44, 0x132537);
        }
        text(226, 270, "Click to toggle the lamp", 0xffffff);
        show();
        sleep(16);
    }
}
```

The logical drawing area is 640 by 360, with origin at the upper left. X increases rightward and Y downward. Colors are packed 24-bit RGB integers. A frame can contain up to 512 drawing operations. A text label holds up to 80 printable ASCII bytes.

| Function | Behavior |
| --- | --- |
| `canvas()` | Open the drawing area once before the frame loop. |
| `clear(color)` | Fill the background. |
| `rect(x, y, w, h, color)` | Fill a rectangle starting at its upper-left corner. |
| `circle(x, y, r, color)` | Fill a circle centered at the given point. |
| `text(x, y, "label", color)` | Draw literal text. |
| `show()` | Present the frame. Redraw the full scene into the new empty frame. |
| `key()` | Consume one ASCII code or return zero. |
| `click()` | Consume one left-button press and report a boolean. |
| `mouse_x()` and `mouse_y()` | Read the coordinates recorded by the last successful `click()`. |
| `clock_ms()` | Get a millisecond counter as `i32`. |
| `sleep(ms)` | Yield while waiting. Use a small delay in animation loops. |

## Optional Codex assistance

With [the host bridge](CODEX-BRIDGE.md) enabled, the guest administrator can request a new Vibe source file. On the Linux host, `make run-codex` launches a prepared Workstation build with that bridge. Prompts and explicitly reviewed text go to the host account's Codex service. Keep private information out of requests.

```text
codex status
codex new scene.vibe Draw a sunrise and stop on q
edit /home/user/scene.vibe
```

Check the source before execution. The generator saves a new file and leaves compilation and execution to you. To request feedback, `codex review /home/user/scene.vibe Explain the event loop` sends the path, source and question. To check and run locally, use the guest compiler.

```text
vibe check /home/user/scene.vibe
vibe run /home/user/scene.vibe
```

## Diagnose a failure

- **Source error**. Start at the line reported by `vibe` and check the preceding statement too. Look for an unclosed delimiter, a missing semicolon, a result of the wrong type or an implicitly immutable binding.
- **Ownership error**. Use a borrow for a helper that only needs temporary access. Finish a shared borrow before the next write. Avoid moving an outer binding inside a loop.
- **Compiler limits**. Keep to 64 functions and eight parameters per function. A program's emitted machine code can exceed the output limit even when its source is small.
- **Runtime failure**. Buffer bounds, invalid lengths, allocation failure, division by zero and excessive recursion are checked during execution. Use `0..data.len()` for valid indexes. A successful check cannot predict every runtime value.
- **Busy or timed out**. Terminal runs one native application at once. Wait for exit or use `stop` for a console task. A canvas has its own exit keys. The kernel enforces time and system-call budgets. See [native application support](../user/README.md) for details.

