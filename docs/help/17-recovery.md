# Troubleshooting

## Cannot sign in

Check the selected account with Up or Down at startup. A locked desktop accepts only its current user. Check letter case and the US keyboard layout. Wait after a failed attempt. The retry delay grows to 32 seconds. Forgotten passwords have no reset command. A storage error calls for a disk check on the host. Avoid formatting a disk to solve a login problem.

## A file will not save

Keep your draft open. Run `df` to check free slots and `ls /home/user` to check the destination. Trash still occupies slots. A file cannot exceed 64 KiB even with many free slots. For an Editor conflict, save to an unused name with `saveas /home/user/recovered.txt` in Terminal. For a Files conflict, rename an item before retrying. See [recovering a trashed file](04-files.md#trash-and-restore).

If changes vanish after restart, check that you started the same disk, signed in to the same account and used a persistent VM. If the guest reports storage unavailable, power off, preserve the disk and check the IDE attachment and host permissions. Restore a complete known-good backup if necessary.

## Missing window or blank display

Press F11 to restore a hidden desktop. Choose the app again with F1 or use System and choose Windows to switch across desks. F5 maximizes a selected window. If a screen-size preview turns unreadable, wait 12 seconds for automatic rollback.

When accelerated QEMU cannot open its display, confirm the host supports GL and VirGL or try [standard VGA](11-display.md#choose-a-display-driver). A low idle frame rate is normal. Use `bench 60` to measure motion.

## Browser cannot open a page

1. Open Browser and press Ctrl+H. If the offline page loads, check the connection with `net` in Terminal.
2. Check the VM's E1000 adapter and NAT service. Use `net auto` to return to DHCP if an old fixed address is wrong.
3. If only HTTPS fails, check the VM clock, host name, RDRAND and server TLS support. Certificate errors stop the request.
4. If a page is incomplete, try Ctrl+P on HTML to switch readers. Some sites exceed the response limit or depend on unsupported scripts or third-party assets.
5. If a file cannot be saved, check for a name collision in Downloads, a response larger than 64 KiB or a full VibeFS volume.

## No audio

Run `sound`, `sound unmute`, `sound 40` and `sound test`. Check the virtual HD Audio device and host mixer. A silent QEMU backend suppresses output. If only one file fails, check [format support](12-media.md#supported-sound).

## Program will not start

Check `programs` for the expected executable. Use a full path for a locally compiled file. Wait for a previous task to finish or use `stop` to cancel it. For a missing application volume, check the complete disk image. ELF64 needs a suitable 64-bit processor with NX and enough guest memory. The supplied 512 MiB setup supports two execution slots.

## Codex cannot connect

Use the guest administrator account and run `codex status`. If it fails, check that the host launched this VM with the optional bridge, COM2 is connected and the bridge terminal is still open. If the link works but a request fails, check the host's Codex sign-in and Internet connection. Wait before retrying after a rate limit. See [Codex setup](14-tools.md#optional-codex-connection).

## Collect a report

Open System, check Events and press Ctrl+C. Paste into a new document and add the action that failed, the message you saw and whether restarting changed anything. Copy any files you need before using a recovery operation that could replace your disk.
