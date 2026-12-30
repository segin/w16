#!/bin/sh
# netcmp.sh - what NET.EXE prints and which code it ends with, in DOS alone
# under QEMU: Windows for Workgroups 3.11's, and w16's when there is one, with
# the same command lines (tests/net/netrun.c carries them out).
#   usage: tests/net/netcmp.sh OUTDIR SCRIPT...     (tests/net/SCRIPT.txt)
# NETCMP_NET=FILE: the other NET.EXE (default build/dos/NET.EXE; without one
# only Microsoft's results are made: OUTDIR/SCRIPT.ms). Beside a script: NAME.fix
# (sed: what is another on purpose), NAME.cut (sed: what of both is compared),
# NAME.want (all of what w16's prints: Microsoft's is not run), NAME.pass (Microsoft's is there, too: NETMS.EXE), NAME.nbf (w16's NetBEUI is, and Microsoft's is not).
# NETCMP_FILES="FILE=PLACE ...": more files on C:.
# NETCMP_DRV=1: w16's NE2000.DOS, PROTMAN.DOS and NDISHLP.SYS for w16's NET.EXE. W16_DOS=FILE.img:
# another DOS. One line per script; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
"$root/tests/mk.sh" build/dos/NETRUN.EXE build/dos/NETRDR.EXE build/dos/NETFULL.EXE build/dos/NETBEUI.EXE build/dos/NETPOP.EXE build/dos/NE2000.DOS build/dos/PROTMAN.DOS build/dos/NDISHLP.SYS > /dev/null
own=${NETCMP_NET:-$root/build/dos/NET.EXE}
run() {                                 # SCRIPT ms|own
    d=$out/$1.$2.d
    rm -rf "$d"; mkdir -p "$d"
    printf '%s\n' 'MD C:\OTHER' 'COPY C:\WINDOWS\NET.EXE C:\OTHER > NUL' \
        'C:\NETRUN.EXE C:\NETRUN.TXT C:\NETRUN.OUT' > "$d/go.bat"
    sed 's/$/\r/' "$root/tests/net/$1.txt" > "$d/NETRUN.TXT"
    set -- "$1" "$2" "$d/NETRUN.TXT"
    n=$1 k=$2; shift 2
    if [ "$k" = own ]; then
        # (NAME.pass: Microsoft's beside w16's, as NETMS.EXE)
        [ ! -f "$root/tests/net/$n.pass" ] || set -- "$@" "$root/.tools/ref/wfw311t/cdrive/WINDOWS/NET.EXE=WINDOWS/NETMS.EXE"
        [ ! -f "$root/tests/net/$n.nbf" ] || set -- "$@" "$root/build/dos/NETBEUI.EXE=WINDOWS/NETBEUI.EXE" "$root/build/dos/NETPOP.EXE=WINDOWS/NETPOP.EXE"
        [ -z "${NETCMP_DRV:-}" ] || for f in NE2000.DOS PROTMAN.DOS NDISHLP.SYS; do set -- "$@" "$root/build/dos/$f=WINDOWS/$f"; done
        set -- "$@" "$own=WINDOWS/NET.EXE" "$root/build/dos/NETRDR.EXE=WINDOWS/NETRDR.EXE" "$root/build/dos/NETFULL.EXE=WINDOWS/NETFULL.EXE"
    fi
    # shellcheck disable=SC2086
    set -- "$@" ${NETCMP_FILES:-}
    OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" OWNRUN_DOSBAT="$d/go.bat" \
        OWNRUN_SECS=${NETCMP_SECS:-120} "$root/tests/win32s/ownrun.sh" "$d/run" "$root/build/dos/NETRUN.EXE" \
        -- "$@" > "$d/run.txt" 2>&1
    tr -d '\r' < "$d/run/NETRUN.OUT" > "$out/$n.$k" 2>/dev/null || : > "$out/$n.$k"
    rm -rf "$d/run/tree" "$d/run/hdd.img"
    grep -q '^# end' "$out/$n.$k"
}
bad=0
for s; do
    if [ -f "$root/tests/net/$s.want" ]; then cp "$root/tests/net/$s.want" "$out/$s.ms"; touch "$out/$s.ms"; fi
    [ -s "$out/$s.ms" ] && [ "$out/$s.ms" -nt "$root/tests/net/$s.txt" ] || run "$s" ms ||
        { echo "FAIL net:$s: Microsoft's did not end ($out/$s.ms)"; bad=$((bad + 1)); continue; }
    if [ ! -f "$own" ]; then echo "     net:$s: $(wc -l < "$out/$s.ms") lines of Microsoft's"; continue; fi
    run "$s" own || true
    want=$out/$s.ms
    if [ -f "$root/tests/net/$s.fix" ]; then sed -E -f "$root/tests/net/$s.fix" "$want" > "$out/$s.want"; want=$out/$s.want; fi
    got=$out/$s.own
    if [ -f "$root/tests/net/$s.cut" ]; then    # (only this part of both is compared)
        sed -E -f "$root/tests/net/$s.cut" "$want" > "$out/$s.want.cut"; want=$out/$s.want.cut
        sed -E -f "$root/tests/net/$s.cut" "$got" > "$out/$s.own.cut"; got=$out/$s.own.cut
    fi
    if [ -n "${NETCMP_DRV:-}" ]; then           # (what Microsoft's card driver says of itself)
        sed -Ez 's/Microsoft NE2000 NDIS Driver\nCopyright 1992 Microsoft Corporation\nAll Rights Reserved Version:  2.0\n\n//g' "$want" > "$out/$s.want.drv"; want=$out/$s.want.drv
    fi
    if diff "$want" "$got" > "$out/$s.diff"; then echo "ok   net:$s: $(wc -l < "$want") lines the same"
    else echo "FAIL net:$s: $(grep -c '^[<>]' "$out/$s.diff") lines differ ($out/$s.diff)"; bad=$((bad + 1)); fi
done
exit $bad
