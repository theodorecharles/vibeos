# Terminal and scripts

## Read the prompt

Open Terminal from F1. Type a command and press Enter. Try `help`, then `pwd`. The prompt stays the same as you move between folders. Use `pwd` whenever you need to check your current folder. Files and Terminal can be in different places.

Commands and VibeFS paths ignore letter case. Start a path with `/` to work from the root. Other paths start in the folder shown by `pwd`. A single dot means the current folder and two dots mean its parent. `cd` alone returns to the root.

## Edit a command

- Left and Right move the caret. Ctrl+A or Home goes to the beginning. Ctrl+E or End goes to the end. Backspace deletes to the left.
- Tab completes a command or an unquoted path. Type more letters when there are several matches.
- Up and Down recall recent commands. Down past the newest entry returns to your draft. `history` lists up to 16 commands.
- Ctrl+U or Ctrl+C clears the pending line. To stop a running native program use `stop`.
- Ctrl+L or `clear` clears output. The mouse wheel and Page Up or Page Down scroll through up to 256 retained rows.
- Ctrl+Shift+C copies the current command or, if it is empty, the retained output. Ctrl+V pastes one line. Review the entire line before pressing Enter.

Each command line holds 127 characters and up to 32 arguments per command. If a paste would exceed the line limit, shorten it first. Use Browser's address bar for long URLs.

## Try a small project

Use an unused folder name. Enter one line at a time. These commands create two files, search for text and compare their word counts.

```
mkdir /home/user/project
cd /home/user/project
write notes.txt "Monday\nTuesday\n"
grep -i tue notes.txt
cp notes.txt draft.txt
echo Wednesday >> draft.txt
wc notes.txt
wc draft.txt
open .
```

The first file contains two lines. The second contains three. `open .` shows this same folder in Files. Open `draft.txt`, change a word, save with Ctrl+S, then return to Terminal and run `cat draft.txt`.

## Quotes and output

Put names with spaces in quotes, for example `cat "my notes.txt"`. A backslash can escape an unquoted space. Single quotes preserve literal text. Double quotes recognize `\n` for a newline, `\r` for carriage return and `\t` for a tab.

Unquoted `;` separates commands on one line. Each runs in sequence even if an earlier command reports an error. Use separate lines when the next step depends on success. An unquoted `#` starting a word begins a comment. Quote a URL containing special characters.

End a command with `> FILE` to replace a file with the command's printed output. Use `>> FILE` to append. Output may include diagnostic messages, so check the result. Output larger than the 64 KiB file limit is rejected. A command such as `write` changes its own target directly. Redirecting it captures its status message too.

```
pwd; ls
ls /home/user > /home/user/list.txt
echo "End of list" >> /home/user/list.txt
```

Use one output destination per command. Pipes, input redirection and `&` for background execution are unavailable. Native programs started by `run` send output directly to Terminal and cannot be redirected.

## Run a script

Create `/home/user/report.txt` in Editor. Type these lines, then save.

```
# Report for this session
uname
uptime
df
ls /home/user
```

Return to Terminal and run `source /home/user/report.txt`. The shorter spelling is `. /home/user/report.txt`. To keep the printed report, run `source /home/user/report.txt > /home/user/status.txt`.

A script runs in the same shell. It can change your working folder, launch apps or remove files. Read a script with `cat` before running it. Each line has the normal 127-character limit. A line that is too long stops that script. Scripts can call other scripts up to four levels deep.

See the [command reference](07-commands.md) and [native programs](08-programs.md).
