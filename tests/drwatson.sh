#!/bin/sh
# w16's Dr. Watson (shell/drwatson) against Windows 3.1's: the same programs
# fail (tests/apps/dwt.c), on Windows 3.1 in QEMU with KVM (DOSBox and QEMU's
# own processor let a program read through selector 0). Compared are the logs
# and what a program has after Ignore; the screens are there to be looked at
# (ARCHITECTURE.md 15.35).
#   usage: tests/drwatson.sh [-T TREE] OUTDIR [SESSION...]
#     -T TREE  w16's on this install tree (build/w16), not on Windows 3.1
# A session: WIN's mode, the cases, the answers to each case's boxes (c:
# Close, i: Ignore, 1: one box, no choice; 0: none; then n: a note, e: Escape,
# -: no notes asked), settings.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
tree=
[ "$1" = -T ] && { tree=$2; shift 2; }
mkdir -p "$1"
out=$(cd "$1" && pwd); shift
sessions=${*:-plain details traps standard ignore quiet short $([ -n "$tree" ] || echo params) own}
d=$root/build/dos
define() {
    ini=
    case $1 in
    plain) mode=/3 cases=adb answers='cn ce ce' ;;
    details) mode=/3 cases=mn answers='ce ce' ini='showinfo=dis,loc mod par;dislen=10;DisStack=3' ;;
    traps) mode=/3 cases=ghe answers='1e ce ce' ini='trapzero=1' ;;
    standard) mode=/S cases=cfk answers='ce ce ce' ;;
    ignore) mode=/3 cases=bho answers='ie ie ie' ini='skipinfo=inf;trapzero=1' ;;
    quiet) mode=/S cases=k answers='i-' ini='GPContinue=3' ;;
    short) mode=/3 cases=an answers='c- c-' ini='skipinfo=reg 32b inf sta tas sum tim clu;logfile=short.txt' ;;
    params) mode=/S cases=p answers='0-' ini='showinfo=par;skipinfo=inf seg' ;;
    # (w16's alone: 3.1's lets no program go on behind the first three, and
    # is silent about another program's failure after an Ignore)
    own) mode=/3 cases=ijlb answers='i- i- i- i-' ini='skipinfo=clu inf' ;;
    *) echo "no session $1" >&2; exit 2 ;;
    esac
}
script() {
    echo 'ready 200'
    n=0
    for a in $answers; do
        n=$((n + 1))
        # (the case waits 1.5 s, the next one 3 s at least)
        echo 'sleep 6'
        case $a in
        c?) printf 'shot %s-%s-box\nkey ret\nsleep 2\nshot %s-%s-end\nkey ret\nsleep 3\n' $s $n $s $n ;;
        1?) printf 'shot %s-%s-end\nkey ret\nsleep 3\n' $s $n ;;
        i?) printf 'shot %s-%s-box\nkey i\nsleep 3\n' $s $n ;;
        esac
        case $a in
        ?n) printf 'type what I did\nsleep 1\nshot %s-%s-clues\nkey ret\n' $s $n ;;
        ?e) printf 'shot %s-%s-clues\nkey esc\n' $s $n ;;
        esac
    done
    echo 'waitfile DWTOUT.TXT end 60'
    echo 'sleep 1'
    echo "shot $s-last"
}
one() {     # WHO, options
    w=$1; shift
    o=$out/$s-$w
    rm -rf "$o"
    mkdir -p "$o"
    script > "$o.keys"
    printf '%s\r\n' "$cases" > "$o.in"
    set -- "$@" -F "$d/DWT.EXE=DWT.EXE" -f "$d/DWTF.EXE=DWTF.EXE" -F "$o.in=DWT.TXT" \
        -i 'WIN.INI:windows:load=DRWATSON.EXE' -i 'WIN.INI:windows:run=C:\DWT.EXE'
    while [ -n "$ini" ]; do
        set -- "$@" -i "WIN.INI:Dr. Watson:${ini%%;*}"
        case $ini in *\;*) ini=${ini#*;} ;; *) ini= ;; esac
    done
    python3 -I "$root/tests/qemubox.py" -o "$o" -a "${QEMU_ACCEL:-kvm}" -w "$mode" -t 400 -C "$o/c" "$@" "$o.keys" > "$o.txt" 2>&1 || true
    f=$(find "$o/c" -iname drwatson.log -o -iname short.txt | head -n 1)
    [ -z "$f" ] || cp "$f" "$o.log"
    f=$(find "$o/c" -iname dwtout.txt | head -n 1)
    [ -z "$f" ] || cp "$f" "$o.out"
    rm -rf "$o/c"
}
for s in $sessions; do
    define "$s"
    [ $s = own ] || one ms -R "$root/.tools/ref/win31/cdrive" &
    if [ -n "$tree" ]; then one w16 -T "$tree" & else one w16 -f "$d/DRWATSON.EXE=DRWATSON.EXE" & fi
done
wait
rc=0
for s in $sessions; do
    if [ $s = own ]; then
        if [ "$(tr -d '\r' < "$out/own-w16.out")" = "i ax 0000 cx 0000 si 555b di 666c es 0 sp 0
j ax 0000 cx 0000 si 5555 di 6663 es 0 sp 0
l ax 0000 cx 0003 si 5555 di 6666 es 0 sp 0
b ax 1111 cx 0003 si 5555 di 6666 es 0 sp 0
end" ]; then echo 'ok   own'
        else echo "FAIL own: $(cat "$out/own-w16.out")"; rc=1; fi
        continue
    fi
    python3 -I "$root/tests/drwatsoncmp.py" ${tree:+-T} "$out/$s-ms" "$out/$s-w16" || rc=1
done
exit $rc
