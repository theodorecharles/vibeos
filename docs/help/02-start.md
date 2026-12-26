# Startup and accounts

## Start the VM

VibeOS runs as a guest on a virtual computer. The host is the computer running QEMU or VMware. Commands beginning with `make` in this chapter run on the host, in the VibeOS source folder. Use the guest Terminal for commands such as `whoami` and `net`.

From a prepared source checkout on a Linux host with VMware Workstation, open a host terminal in the source directory and run the following.

```
make run-workstation
```

To enable the optional Codex bridge for the guest administrator, launch with `make run-codex` instead and keep that host terminal open. Check [what the bridge shares](14-tools.md#optional-codex-connection) first.

For a packaged VM, extract the entire archive to a writable folder. Keep `vibeos.img`, `vibeos.vmdk` and `vibeos.vmx` together. Open the VMX in VMware Workstation or follow the QEMU launch instructions in `START-HERE.txt`. Workstation and QEMU use the same disk contents. Run only one instance at a time.

From a prepared source checkout, `make run-ladybird` launches the accelerated QEMU build. It needs an x86-64 guest, QEMU with VirGL and SDL, and a working host graphics device. If that display fails, use [the VGA fallback](11-display.md#choose-a-display-driver). To prepare a new checkout, follow the host README first.

## Create your first account

The first account becomes the administrator. On an upgraded VM it takes over the original VibeFS documents and preferences. Use a password you can keep safely. There is no password recovery, account removal or reset command.

1. Type a username, then press Enter. Use 1 to 20 ASCII letters or digits, with a dot, dash or underscore permitted after the first character. Account names ignore case.
2. Type an 8 to 64 character password and press Enter. Printable ASCII characters, including spaces, are accepted. Uppercase and lowercase matter.
3. Type the same password again and press Enter. Wait for the disk operation to finish.

Tab and Shift+Tab change fields. Ctrl+A selects the current entry. Home, End, Left and Right move the caret. Backspace and Delete correct text. If the passwords differ, check the keyboard layout and retype them.

## Sign in and lock

On later boots choose the account with Up or Down, enter its password and press Enter. After a failed attempt, wait before trying again. Repeated failures increase the wait from one second to a maximum of 32 seconds.

Enter `whoami` in Terminal to check your account. Press Ctrl+Alt+L or Ctrl+Shift+L, choose Lock in Quick settings or run `lock` before stepping away. If Workstation intercepts Ctrl+Alt, the Ctrl+Shift shortcuts also open Help with H and lock with L. Unlocking returns to the same account's open session. To change accounts, save your work and restart. Locking pauses desktop tasks and ends any pending Codex request.

## Add a user

Sign in as the administrator and enter `adduser` in Terminal. Fill in the new name, password and confirmation. Press Escape to cancel before submission. There are three account slots in total. The administrator stays signed in after creating an account. The other two users have separate VibeFS storage. A path like `/home/user/notes.txt` refers to the currently signed-in user's volume.

Game saves and installed programs sit outside individual desktop volumes. The lock protects access through the desktop. The virtual disk itself is unencrypted. Anyone who controls the host or has a raw disk copy can access its data. Keep VM files and backups private. An account password belongs in the sign-in screen only.

## Restart and shut down

Save open work, including your game. From F1 choose Power, then Restart or Shut down. In Terminal, `reboot` and `shutdown` request those actions directly. In the dialog use Left, Right or Tab to choose an action, Enter to confirm, or Escape to cancel.

If Editor has unsaved text, choose Save to write it, Discard to lose it, or Cancel to keep working. A failed save returns you to Editor. Use [Save As](05-editor.md#save-or-keep-both-versions) to keep a second copy when necessary.

## Back up the VM

After the VM powers off, copy its complete folder to a separate safe location. The small VMDK descriptor points to the raw image. Copying just the descriptor leaves out your documents. Keep the VM stopped while making or restoring a copy, rebuilding the disk or changing game data. A build cleanup can delete the whole build directory, including the disk.

If you use a temporary VM snapshot, the changes you see during the session may disappear when the VM closes. Use a persistent writable disk for work you intend to keep.
