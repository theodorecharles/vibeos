# The Vibe language

Vibe lets you write a program in Editor, check its types and run native x86-64 code without leaving VibeOS. It is a small language inspired by Rust. The compiler runs locally. You can build a game, draw a graph or process bytes from a file while offline.

## Run your first program

Open Terminal from F1. Enter one command at a time and wait for each to finish. If you already have a file called `hello.vibe`, choose another short name and change the paths below to match.

```
vibe help
vibe init hello
vibe check /home/user/hello.vibe
vibe run /home/user/hello.vibe
```

Init creates a starter file. Check reports source errors without running the program. Run compiles the source in memory and starts it without saving an executable. You can repeat the last two commands after every edit.

To see an installed graphics example, try `vibe run /share/orbit.vibe`. A graphical program draws inside Terminal. Focus its window to send clicks or keyboard input. In Orbit, use the right panel or press 1 through 3 to change the star color. S cycles the speed between 1x, 2x and 4x. Space pauses or resumes. Q quits. Escape or Ctrl+C ends a canvas program.

## Save a native application

Use Build to keep a program on disk. With a source under `/home/user`, omitting the output name drops the `.vibe` ending. For the starter, the following commands produce `/home/user/hello` and start that executable.

```
vibe build /home/user/hello.vibe
run /home/user/hello
```

The saved executable still works after restart. Changing the source does not change an earlier build. Use a new output filename when compiling again. For a read-only sample, supply an output path explicitly.

```
vibe build /share/orbit.vibe /home/user/orbit
run /home/user/orbit
```

If a file already exists, choose another name. The compiler refuses to overwrite it. A source and its saved executable need separate slots. Run `df` to check space. You can use `vibe run` to try changes without using another slot.

## Write a function

Enter `edit /home/user/squares.vibe` in Terminal. Type the code below, press Ctrl+S and return to Terminal with Escape. The spelling and capitalization of names matter.

```
fn square(n: i32) -> i32 {
    n * n
}

fn main() {
    let mut total = 0;
    for i in 1..6 {
        total += square(i);
    }
    println!("Sum = {}", total);
}
```

Run `vibe check /home/user/squares.vibe`, then `vibe run /home/user/squares.vibe`. Expect `Sum = 55`. The loop uses 1, 2, 3, 4 and 5. The end of a range is excluded.

Every program starts at `fn main()`. Define helper functions before code that calls them. Each parameter declares its type. The arrow in `-> i32` declares a result. An expression at the end of a function without a semicolon supplies that result. `return n * n;` is the explicit equivalent. Omit the arrow for a function that returns no value. Main can also return an integer exit status.

## Values and changes

- `let count = 4;` creates a binding whose type is inferred. `let count: i32 = 4;` declares the same type explicitly.
- `i32` is a signed 32-bit integer. You can write decimal `42`, hexadecimal `0x2a` or a character code such as `'q'`. Integer arithmetic wraps to 32 bits.
- `bool` holds `true` or `false`. A comparison such as `count > 0` produces a boolean. An integer alone cannot serve as an if or while condition.
- A binding stays fixed unless you declare it mutable. Use `let mut count = 4;` before `count += 1;`. Parameters can be mutable too, as in `fn step(mut x: i32) -> i32`.
- An inner pair of braces defines a scope. You may reuse an outer name inside that scope. The inner binding ends at the closing brace.

Use a semicolon after simple statements. Put conditions before blocks in braces. Start a line comment with `//` or enclose a longer comment in `/*` and `*/`.

## Decisions and loops

Use `if`, `else if` and `else` to choose a block. A `while` loop tests a boolean before each pass. A `loop` repeats until you leave it. Use `continue;` for the next pass, `break;` to leave the loop, or `return;` to leave a function that has no result.

```
fn main() {
    let mut n = 4;
    while n > 0 {
        if n == 2 {
            println!("Almost there");
        } else {
            println!("{}", n);
        }
        n -= 1;
    }
}
```

Use `+ - * / %` for integer arithmetic and remainder. Comparisons use `== != < <= > >=`. Boolean operators are `&&`, `||` and `!`. Bit operations include `& | ^ << >>`. Use parentheses to make the order clear. Assignment uses `=` and also supports `+= -= *= /= %=`. Division by zero stops the program.

## Print a result

`print!` writes without ending the line. `println!` finishes with a newline. The first argument is literal text. Each `{}` inserts one integer or boolean from the arguments that follow. Double braces `{{` and `}}` print literal braces. Use `println!("Ready = {}", true);` to print `Ready = true`. A quoted string can be supplied to supported functions. Vibe has no general String variables.

## Store several numbers

A Buffer owns a series of 1 to 4,096 integers. Indexes start at zero and end one before `len()`. Use `get` to read a value and `set` to write one. Keep indexes within the buffer or the program stops.

```
fn fill(data: &mut Buffer) {
    for i in 0..data.len() {
        data.set(i, i * i);
    }
}

fn sum(data: &Buffer) -> i32 {
    let mut total = 0;
    for i in 0..data.len() {
        total += data.get(i);
    }
    total
}

fn main() {
    let mut values = Buffer::new(5);
    fill(&mut values);
    println!("Total = {}", sum(&values));
}
```

This prints `Total = 30`. The first call borrows the buffer to write five squares. Its exclusive access ends when the call finishes. The next function borrows the same buffer to read it.

## Ownership and borrowing

Copying an integer or boolean leaves the original available. Assigning a Buffer to another binding transfers ownership. After `let second = first;` use `second` for that buffer. If you only need to inspect the data, borrow it instead.

- `&values` is a shared borrow for reading. Several readers can coexist. You cannot write or move the owner during those borrows.
- `&mut values` is an exclusive borrow for reading and writing. The owner must be mutable. While the borrow is active, use that reference for access.
- A borrow passed directly to a function lasts through its argument list and call. A borrow stored with `let` lasts through its block. Put that binding inside a smaller block to release the borrow earlier.
- Borrow a named owner. You cannot borrow a freshly created temporary or return a reference or Buffer from a function. Return an integer or boolean, or pass an exclusive buffer to fill.

The compiler rejects moving an outer buffer from inside a loop. A move in one conditional branch can make the original binding unavailable afterward. Prefer a borrow when another part of the program still needs the data.

## Make a window respond

Enter `edit /home/user/dot.vibe`. Save this example, then use `vibe run /home/user/dot.vibe`. Click to move the dot. Press lowercase Q to leave the loop.

```
fn main() {
    let mut x = 320;
    let mut y = 180;
    canvas();
    loop {
        if key() == 'q' { break; }
        if click() {
            x = mouse_x();
            y = mouse_y();
        }
        clear(0x183451);
        circle(x, y, 28, 0xffce58);
        text(20, 20, "Click to move. Q quits.", 0xffffff);
        show();
        sleep(16);
    }
}
```

The logical canvas is 640 by 360. The upper left is (0, 0). X increases to the right and Y increases downward. A color is three hexadecimal byte pairs for red, green and blue. For example, `0xff0000` is red.

- `canvas()` opens the drawing surface. `clear(color)` paints the background.
- `rect(x, y, width, height, color)` and `circle(x, y, radius, color)` draw filled shapes.
- `text(x, y, "Hello", color)` draws a literal of up to 80 printable ASCII bytes.
- `show()` displays the current frame and starts an empty drawing surface for the next one. Redraw everything you want to keep. Stay within 512 drawing operations per frame.
- `key()` reads one pending ASCII code or returns zero. `click()` consumes a left click and returns a boolean. After a click, `mouse_x()` and `mouse_y()` report the position.
- `clock_ms()` returns a millisecond count. `sleep(16)` gives other work time between frames. The actual frame rate depends on the drawing work and desktop target.

## Read a file

Use `file_size("/README.TXT")` for its length in bytes. Read individual bytes with `read_byte("/README.TXT", 0)`, starting at offset zero. Check for a negative result before using a value. Paths are literal strings. You can inspect files on VibeFS and packaged resources on AppFS.

```
fn main() {
    let size = file_size("/README.TXT");
    if size > 0 {
        println!("Bytes = {}", size);
        println!("First byte = {}", read_byte("/README.TXT", 0));
    }
}
```

## Ask Codex for source

The guest administrator can request a new source file when the optional [Codex bridge](14-tools.md#optional-codex-connection) is connected. The prompt goes to the host account's Codex service. Keep private material out of prompts and reviews.

```
codex status
codex new dots.vibe Draw three colored circles until I press q
edit /home/user/dots.vibe
```

Read the code before using it. Generated code can be wrong. If you choose `codex review /home/user/dots.vibe Explain this code`, that sends the named text file and question to the service. Check and run locally when ready.

```
vibe check /home/user/dots.vibe
vibe run /home/user/dots.vibe
```

## Limits and errors

Vibe 0.1 compiles one source file at a time. Keep source and saved executables within the 64 KiB file limit. Use up to 64 functions and eight arguments per function. It supports direct self-recursion with a runtime depth limit. There is no direct memory access, general reference system or external package manager.

- A diagnostic starting with `vibe: line` points to a source line. Check that line and the statement just before it. Look for a missing semicolon, an unmatched brace or incompatible types.
- For a mutability error, mark only the binding you intend to change with `mut`. For a borrow error, finish the earlier read or write before taking a new exclusive borrow.
- For an index error, use `0..data.len()`. The index `data.len()` itself is outside the buffer. Invalid lengths, allocation failures, division by zero and excessive recursion can also stop a running program.
- If the compiler cannot start, look for `/bin/vibe` in `programs`. See [native program requirements](08-programs.md). If the executable name is taken, try a fresh name or use `vibe run`.
