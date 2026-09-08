#!/bin/sh
set -eu

image=$1
outdir=$2
monitor_log="$outdir/monitor.log"
serial_log="$outdir/serial.log"

rm -rf "$outdir"
mkdir -p "$outdir"
TMPDIR=$outdir
export TMPDIR

(
    type_text()
    {
        text=$1
        while [ -n "$text" ]; do
            char=${text%"${text#?}"}
            text=${text#?}
            case "$char" in
                " ") key=spc ;;
                "/") key=slash ;;
                ".") key=dot ;;
                "-") key=minus ;;
                [a-z0-9]) key=$char ;;
                *) echo "unsupported screenshot key: $char" >&2; exit 1 ;;
            esac
            printf 'sendkey %s\n' "$key"
            sleep 0.08
        done
        printf 'sendkey ret\n'
        sleep 0.6
    }

    sleep 1
    printf 'screendump %s/boot.ppm\n' "$outdir"

    printf 'sendkey f1\n'
    sleep 1
    printf 'screendump %s/menu.ppm\n' "$outdir"

    printf 'sendkey s\n'
    sleep 0.2
    printf 'sendkey ret\n'
    sleep 1
    printf 'screendump %s/files.ppm\n' "$outdir"

    printf 'sendkey esc\n'
    sleep 0.2
    type_text "tree /"
    sleep 1
    printf 'screendump %s/tree.ppm\n' "$outdir"

    type_text "mkdir projects"
    type_text "write projects/note hello"
    type_text "cat projects/note"
    type_text "cp projects/note projects/copy"
    type_text "mv projects/copy projects/moved"
    type_text "rm projects/note"
    type_text "ls projects"
    sleep 1
    printf 'screendump %s/fileops.ppm\n' "$outdir"

    type_text "edit /home/user/notes.txt"
    sleep 1
    printf 'screendump %s/editor.ppm\n' "$outdir"

    printf 'sendkey x\n'
    sleep 0.2
    printf 'sendkey f4\n'
    sleep 0.8
    printf 'screendump %s/editor-save.ppm\n' "$outdir"

    printf 'sendkey esc\n'
    sleep 0.3
    type_text "settings"
    sleep 1
    printf 'screendump %s/settings.ppm\n' "$outdir"

    printf 'quit\n'
) | qemu-system-i386 \
    -m 128 \
    -vga std \
    -drive "file=$image,format=raw,if=ide" \
    -serial "file:$serial_log" \
    -display none \
    -monitor stdio \
    -snapshot \
    -no-reboot \
    > "$monitor_log" 2>&1

if command -v magick >/dev/null 2>&1; then
    for ppm in "$outdir"/*.ppm; do
        magick "$ppm" "${ppm%.ppm}.png"
    done
elif command -v pnmtopng >/dev/null 2>&1; then
    for ppm in "$outdir"/*.ppm; do
        pnmtopng "$ppm" > "${ppm%.ppm}.png"
    done
fi

echo "Screenshots written to $outdir"
