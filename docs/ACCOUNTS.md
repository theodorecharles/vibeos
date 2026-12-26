# Local accounts

On first boot, choose a username, enter your password twice, and select
**Create account**. The first account becomes the administrator and inherits
the disk's original VibeFS files. If you upgrade an existing VM, back up its
disk first and complete this step yourself.

- Usernames contain 1–20 ASCII letters, digits, underscores, periods or
  hyphens. Start with a letter or digit. Names must be unique regardless of case.
- Passwords contain 8–64 printable ASCII characters, including spaces.
  Capitalization matters. Save your password somewhere safe. VibeOS has
  no password reset, account deletion or account renaming.
- After an incorrect password, the delay before the next attempt doubles
  from one second up to 32 seconds. The delay applies to that account and
  resets on a successful login or reboot.

## Add, lock or switch users

Open Terminal and run `whoami` to see your account. As administrator, run
`adduser` and fill in the on-screen form. Enter passwords only in the
sign-in form. Command history and scripts can retain anything you type
into Terminal. The administrator stays signed in after adding a user.
One disk supports up to three accounts.

Press **Ctrl+Alt+L** or run `lock` to lock your desktop. Only your password
can reopen that session. To change accounts, save your work, restart,
and use **Up** or **Down** on the sign-in screen.

Each account sees its own VibeFS files and settings at the same paths,
including `/home/user`. Installed AppFS applications and the DOOM game
and save areas are shared. The desktop and built-in apps share kernel
memory. Treat this VM as a single trusted computer.

## Storage and protection

**The disk is unencrypted.** Anyone with access to the host image can read
files or alter the image. Keep backups and VM snapshots private. The
account checksums detect accidental damage. They cannot authenticate an
image supplied by someone else.

The kernel stores a 32-byte PBKDF2-HMAC-SHA256 verifier for each password,
using 600,000 iterations and a separate 32-byte salt. Salt generation mixes
RDRAND when available with guest timing and account data. On VMs without
RDRAND the timing fallback is for public salt uniqueness only.

The following ranges use inclusive 512-byte sector numbers in a raw image.

| Account | VibeFS metadata | File banks | Credential | Commit marker |
| --- | --- | --- | --- | --- |
| Administrator | 2048–2056 | 212992–229375 | 3584 | 3711 |
| Second | 2600–2608 | 229376–245759 | 3585 | 3710 |
| Third | 2609–2617 | 245760–262143 | 3586 | 3709 |

Only the administrator volume can read legacy file data at 2057–2568.
The entire range 3584–3711 is reserved for account records and their
commit markers. Each credential sector includes its sequence number, the
preceding record's checksum, a username, a salt, a verifier and a SHA-256
checksum. The kernel flushes and reads back that sector before writing and
verifying its marker. Damaged records or unmatched markers block sign-in.

## An interruption during account creation

Use this procedure **only if you know the VM stopped during account
creation** and the next boot reports that sign-in is unavailable. If
you forgot a password, this procedure cannot recover or change it.
A known-good backup is the safest option for other storage errors.

1. Power off the VM completely and close the hypervisor. Preserve the
   original disk and all snapshots. Work on a private, independent copy
   of the current raw disk image in a separate directory. A suspended VM,
   a VMDK descriptor, a snapshot chain or a link to the live image is
   unsuitable.
2. On a Linux host, from the repository root, explicitly run the tool
   with the path to your copy and a new output name.

   ```sh
   python3 scripts/account-repair.py \
     --offline-copy /private/recovery/copy.img \
     --output /private/recovery/recovered.img
   ```

3. If successful, test the new image in a separate VM and sign in with
   the password entered during creation. Retain the original backup.
   If the tool refuses the image, preserve it and restore a known-good
   backup. Deleting account sectors can expose existing files or make
   other accounts inaccessible.

The tool accepts a complete checksum-verified chain of account records
with only the newest marker missing or partially written. A partial
marker must match the beginning of the expected marker followed by zeros.
It checks the boot layout, the reserved account area and any AppFS
extension. It cannot check the contents of user files. It changes only
that marker in a fresh image, leaves both credentials and the input copy
untouched, and refuses to replace existing output. No startup or build
step runs this repair.
