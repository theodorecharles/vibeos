# Codex in VibeOS Terminal

The optional bridge connects the guest's second serial port to a signed-in
Codex CLI on a Linux host. The guest needs no API key or network connection.
The host needs Python 3.10 or newer, a compatible Codex CLI and Internet
access for actual questions. Check the host account with `codex login status`.

Sign in as the **VibeOS administrator** (the first account created). Only
that account can use the bridge from an interactive Terminal. Other accounts
can read `codex help`. Scripts and redirected commands cannot submit requests.

Enable the bridge only for a guest you trust. The host relies on the guest
to enforce the administrator check. Anyone controlling the VM or able to
connect as your host user can submit prompts against your host account.
Prompts and any text explicitly included for review go to the Codex service.
Keep passwords, tokens and confidential source out of prompts.

## Launch Workstation with Codex

From the checkout on a Linux host with VMware Workstation installed, run
`make run-codex`. For an existing, powered-off VM use the launcher directly.

```sh
python3 scripts/run-workstation.py build/accelerated/vibeos.vmx --codex
```

Keep the host terminal open. **Ctrl+C** disconnects the bridge and leaves
the guest running. Use `make run-workstation` to launch without the bridge.

## Use Terminal

Check the local serial link first.

```text
codex status
```

A successful ping prints `Codex: host bridge online.` It uses no model request.
Try a short question, ask for a program or review a file.

```text
codex ask How does a loop work?
codex new dot.vibe Draw a dot on the canvas. Move it on clicks and quit on q.
codex new demo.c Print the sum of the integers from 1 to 5
codex review /home/user/demo.c Is the sum correct?
```

Wait for each command to finish. Each request starts a fresh thread.
`codex review` sends the named guest text file and its path along with the
question. `codex new` saves source in an existing directory under
`/home/user` and refuses to overwrite files. A bare name goes directly in
`/home/user`. The filename extension selects the generator. Both languages
can draw in the Terminal's 640 × 360 canvas.

**Vibe** uses `.vibe` files. Review the source in Editor before using it.
Press **Esc** to return to Terminal, check it with the guest compiler, then
run it in memory.

```text
edit /home/user/dot.vibe
vibe check /home/user/dot.vibe
vibe run /home/user/dot.vibe
```

**C** uses `.c` files and the [VibeCC subset](VIBECC.md). Review the source,
then compile it to a new executable and launch that file.

```text
edit /home/user/demo.c
cc /home/user/demo.c /home/user/demo
run /home/user/demo
```

The bridge checks for the requested language's entry point. The guest
compiler checks the syntax. Generated programs can contain mistakes, so
review what the code does. Press **Esc** to cancel a canvas app.

Use `codex cancel` to stop a pending turn. Locking the guest also cancels
outstanding work and discards any incomplete reply. Cancellation cannot
retract an already transmitted prompt. The bridge handles one connection
and one request at a time, with a limit of six Codex requests per minute.
Input is limited to 8 KiB including any source, and output to 16 KiB. The
host times out after 100 seconds. The bridge never builds or runs an answer
automatically.

## Manual QEMU or VMware serial setup

Start the bridge first. Use a short, user-owned private directory. The bridge
creates the final directory with mode 0700 if absent and binds a mode 0600
Unix stream socket. It refuses existing files, sockets and shared directories.

```sh
python3 scripts/codex-bridge.py --socket "$XDG_RUNTIME_DIR/vibeos/com2.sock"
```

Wait for `VibeOS Codex bridge ready`. Leave that process running until the VM
shuts down, then press **Ctrl+C**. Use a short path under `$HOME` if your host
doesn't set `XDG_RUNTIME_DIR`. The Linux socket path limit is 107 bytes.

For QEMU keep the existing COM1 serial argument first and append these
arguments to the VM command line.

```sh
-chardev socket,id=codex,path="$XDG_RUNTIME_DIR/vibeos/com2.sock" -serial chardev:codex
```

For VMware Workstation on Linux, use a second serial port configured as the
client end of a named pipe connected to an application. Supply the same
absolute socket path as the host bridge. Keep COM1 assigned to the boot log.
Start the VM only after the socket is listening.

## Host isolation and troubleshooting

The bridge starts `codex app-server --stdio` in a fresh read-only scratch
directory for each question, review or source request. Its experimental
`isolatedDynamicTools` mode excludes inherited instructions, MCP servers
and built-in tools. The bridge supplies no tools or execution environments.
It verifies the CLI's confirmation of isolation, ephemeral state, OpenAI
provider, empty instruction sources and read-only sandbox with tool network
access disabled **before** sending prompt text. It declines approval requests
and forwards only the final answer or a fixed local error message. Credentials
stay with the host CLI. Host account usage and normal service policies apply.

* If `codex status` times out, check the socket and the COM2 device order.
  A plain VM launch without the bridge cannot answer a ping.
* If the link works but a question fails, check the host's sign-in, network
  and selected account. The isolation handshake was checked with Codex CLI
  0.180.0. A CLI missing the required fields is rejected.
* If the host reports an address in use, choose another private socket path.
  The bridge leaves existing listeners alone.

## Offline verification

Run `python3 tests/test_codex_bridge.py` from the checkout. Tests use a local
stub and require no account or network access. To exercise the guest serial
link without a live account, start the bridge with the same socket argument
plus `--codex "$PWD/tests/codex_stub.py"`. The fixture returns
`VibeOS bridge online` for a question. Test both source formats in Terminal
using `codex new demo.c hello` and `codex new hello.vibe hello`. Replace the
prompt `hello` with `canvas` to generate a graphical test program in either
language. Use a new filename each time. The canvas examples quit on **q**.

The wire format is a newline-delimited ASCII frame,
`VIBECX1 <8-hex-digit-id> <verb> [hex-encoded UTF-8]`. The guest sends
`P` for a ping, `Q` for a question or review, `C` for C source and `V` for
Vibe source. The host sends `ACK`, then sends at most 32 decoded bytes
at a time. Each `MORE` frame waits for a matching `NEXT` before the final
`OK` or `ERR`. `CANCEL` aborts a pending request. Hex encoding preserves
line breaks across the serial link. Socket permissions control access.
