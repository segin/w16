#!/bin/sh
# A program's faults and Windows' Application Error box: probe TK85
# (tests/apps/tk85.c) as the shell, its cases run one by one with real
# keys (tests/inputrun.sh): for each case an n starts it, and then for
# each key of the answers (default "Return Return": a 386 Enhanced mode
# GP fault has two boxes, others one; a Return with no box up goes to
# TK85's own window, which ignores it) the screen is taken
# (NN-x-1.png, NN-x-2.png, ...) and the key typed; then the screen after
# it (NN-x-after.png). TK85's log is OUTDIR/tk85.log.
#
#   usage: tests/faultbox.sh [-a KEYS] [-t SECS] OUTDIR CASES [dropin.sh options...]
#     CASES  TK85's case letters (tests/apps/tk85.c), e.g. "guz"; a first
#            '+' also registers a TOOLHELP interrupt callback, '0' no
#            TOOLHELP; a last X: the shell faults after the cases (99-X-1.png
#            its box, 99-X-2.png the next; Return closes each and Windows
#            ends)
#     -a     the answers, e.g. "i Return" (i: Ignore)
#     -t     the run's time limit (default 180 + 120 a case)
#     -E DIR another run's OUTDIR (3.1's): each screen is taken once it
#            equals that run's (inputrun.sh's match), at most 30 s
#     -k     keep the scratch drive (OUTDIR/run/work)
# OUTDIR also gets KERNEL's output (out.txt) and w16's crash log
# (w16crash.txt) when there is one.
#   e.g. tests/faultbox.sh /tmp/fb guz -r            (3.1, KRNL386, Standard)
#        tests/faultbox.sh /tmp/fb guz -r -p 286     (3.1, KRNL286)
#        tests/faultbox.sh /tmp/fb guz -r -3 -c 'WIN /3 /B'
#        tests/faultbox.sh /tmp/fb guz -T build/w16  (w16's tree)
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/.." && pwd)
ans='Return Return' limit= ref= keep=
while getopts a:t:E:k opt; do
    case $opt in
    a) ans=$OPTARG ;;
    t) limit=$OPTARG ;;
    E) ref=$OPTARG ;;
    k) keep=1 ;;
    *) sed -n '2,22p' "$0"; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ $# -ge 2 ] || { sed -n '2,22p' "$0"; exit 2; }
out=$1 cases=$2; shift 2
rm -rf "$out"
mkdir -p "$out"
d=$root/build/dos
printf '%s' "$cases" > "$out/TK85.ARG"
s=$out/tk85.txt
: > "$s"
n=0 i=0
letters=$(printf '%s' "$cases" | sed 's/^[+0]//; s/X$//')
while [ $i -lt ${#letters} ]; do
    c=$(printf '%s' "$letters" | cut -c$((i + 1)))
    n=$((n + 1)); nn=$(printf '%02d' $n)
    {
        echo "settle 15 1"
        echo "key n"
        echo "sleep 3"
        k=0
        for a in $ans; do
            k=$((k + 1))
            echo "match $nn-$c-$k 30 3"
            echo "shot $nn-$c-$k"
            echo "key $a"
            echo "sleep 1"
        done
        echo "match $nn-$c-after 30 3"
        echo "shot $nn-$c-after"
    } >> "$s"
    i=$((i + 1))
done
case $cases in
*X) { echo "settle 15 1"; echo "key n"; echo "sleep 3"; } >> "$s"
    # (Return for each box: in 386 Enhanced mode the shell's general
    # protection fault has two)
    k=0
    for a in $ans; do
        k=$((k + 1))
        { echo "match 99-X-$k 30 3"; echo "shot 99-X-$k"; echo "key Return"; echo "sleep 1"; } >> "$s"
    done
    echo "waitexit 60" >> "$s" ;;
esac
[ -n "$limit" ] || limit=$((180 + 120 * n))
rc=0
set -- ${ref:+-E "$ref"} -s -b 60 -t "$limit" "$s" "$out/run" "$@"
"$root/tests/inputrun.sh" "$@" \
    -f "$d/TK85.EXE=TK85.EXE" -f "$d/TK85A.EXE=TK85A.EXE" -f "$d/TK85D.DLL=TK85D.DLL" \
    -f "$d/TK85L.DLL=TK85L.DLL" -f "$d/TK85W.DLL=TK85W.DLL" -f "$out/TK85.ARG=TK85.ARG" \
    -i 'boot:shell=C:\TK85.EXE' > "$out/run.txt" 2>&1 || rc=$?
tr -d '\r' < "$out/run/work/c/TK85.LOG" > "$out/tk85.log" 2>/dev/null || : > "$out/tk85.log"
for f in "$out"/run/*.png; do
    [ -f "$f" ] && mv "$f" "$out/"
done
c=$out/run/work/c
tr -d '\r' < "$c/OUT.TXT" > "$out/out.txt" 2>/dev/null || true
for f in "$c/W16/W16CRASH.TXT" "$c/WINDOWS/W16CRASH.TXT"; do
    [ -f "$f" ] && tr -d '\r' < "$f" > "$out/w16crash.txt"
done
[ -n "$keep" ] || rm -rf "$out/run/work"
cat "$out/tk85.log"
exit $rc
