#!/bin/sh
# How long WIN.COM's start-up logo takes and what it draws (WIN.COM's
# audit, docs/notes/win-audit-triage.md P1, in git history; ARCHITECTURE.md 9.5).
#
# Each WIN.COM given runs "WIN /S" in headless DOSBox-X at a fixed cycle
# count, in a scratch copy of the reference install with WCV.COM
# (tests/dos/wcv.asm) as WSWAP.EXE: WCV T right before WIN records the BIOS
# tick count, WCV as WSWAP records it again and dumps the screen WIN.COM
# left (palette, DAC, the four planes of mode 12h). Printed per file: the
# ticks from WIN's start to WSWAP's (18.2 a second, emulated time), the
# video mode WSWAP found and the dump's SHA-256 (equal dumps: the same
# pixels). Run WIN.CNF (no logo) too for the time WIN.COM needs without it.
#
#   usage: tests/wclogo.sh [-c CYCLES] [-k DIR] WIN.COM...
#     -c N    DOSBox-X cycles=fixed N (default 1500: an 80286 of 8-10 MHz,
#             in DOSBox's instructions a millisecond)
#     -k DIR  keep the dumps there (DIR/N.bin, N the file's position)
#     -m M    DOSBox-X machine=M (default svga_s3; e.g. ega)
# Needs dosbox-x and `make dos wcprobes`.
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/.." && pwd)
ref=$root/.tools/ref/win31/cdrive
dos=$root/build/dos
cycles=1500 keep= machine=svga_s3
while getopts c:k:m: opt; do
    case $opt in
    c) cycles=$OPTARG ;;
    k) keep=$OPTARG; mkdir -p "$keep" ;;
    m) machine=$OPTARG ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -gt 0 ] || { sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2; }
[ -f "$ref/WINDOWS/WIN.COM" ] || { echo "no reference install at $ref" >&2; exit 2; }
[ -f "$dos/WCV.COM" ] || { echo "missing $dos/WCV.COM (make wcprobes)" >&2; exit 2; }
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT
n=0
for f in "$@"; do
    n=$((n + 1))
    d=$work/$n
    mkdir -p "$d"
    cp -r "$ref" "$d/c"
    chmod -R u+w "$d/c"
    cp "$f" "$d/c/WINDOWS/WIN.COM"
    cp "$dos/WCV.COM" "$d/c/WCV.COM"
    cp "$dos/WCV.COM" "$d/c/WINDOWS/SYSTEM/WSWAP.EXE"
    {
        printf '[sdl]\noutput=surface\n[dosbox]\nquit warning=false\nmachine=%s\nmemsize=16\n' "$machine"
        printf '[cpu]\ncore=normal\ncputype=386\ncycles=fixed %s\n' "$cycles"
        printf '[mixer]\nnosound=true\n[speaker]\npcspeaker=false\n'
        printf '[autoexec]\nmount c "%s/c"\nc:\ncd \\WINDOWS\nCLS\n' "$d"
        printf 'C:\\WCV T\nWIN /S\nexit\n'
    } > "$d/dosbox.conf"
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 300 \
        dosbox-x -nogui -fastlaunch -conf "$d/dosbox.conf" >/dev/null 2>&1 || true
    if [ ! -f "$d/c/WCV.TXT" ]; then
        echo "$f: no WCV.TXT"
        continue
    fi
    tr -d '\r' < "$d/c/WCV.TXT" | awk -v f="$f" '
        $1 == "T" { t = strtonum("0x" $2) }
        $1 == "S" { s = strtonum("0x" $2); m = $3 }
        END { printf "%s: %d ticks (%.2f s) mode %s", f, s - t, (s - t) / 18.2065, m }'
    if [ -f "$d/c/WCV.BIN" ]; then
        printf ' dump %s\n' "$(sha256sum < "$d/c/WCV.BIN" | cut -c1-16)"
        [ -z "$keep" ] || cp "$d/c/WCV.BIN" "$keep/$n.bin"
    else
        echo ' (no dump)'
    fi
done
