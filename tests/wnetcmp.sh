#!/bin/sh
# wnetcmp.sh - USER's network functions on Windows 3.1, WfW 3.11 and w16
# (US57, tests/apps/us57.c, with the driver NETT.DRV; ARCHITECTURE.md 10).
#   usage: tests/wnetcmp.sh OUTDIR SIDE...
#          tests/wnetcmp.sh OUTDIR check
# check: w16's four against tests/scripts/wnet/*.want, which were compared
# with the references' by hand; one line each, exit code = failures.
# WNET_UPDATE=1 makes the .want files anew.
# SIDE: 31, wfw (the reference installs), w16 (the install tree); with "-n"
# after it without a network driver, with "-N" with the driver and WIN /N,
# with "-r" with a driver that makes connections again itself (what it is
# asked as Windows starts, and all the program's calls after that).
# OUTDIR/SIDE.log: what the program saw, OUTDIR/SIDE.net: the driver's log.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1; shift
mkdir -p "$out"; out=$(cd "$out" && pwd)
b=$root/build/dos
if [ "$1" = check ]; then
    fails=0
    "$0" "$out" w16 w16-N w16-n w16-r > /dev/null
    for s in w16 w16-N w16-n w16-r; do
        # (how often the timer saw a box is the machine's speed)
        { grep -v '^box' "$out/$s.log" | sed 's/boxes=.*[1-9A-F].*/boxes=some/'; echo '== driver'; uniq "$out/$s.net"; } > "$out/$s.got" 2>/dev/null || true
        w=$root/tests/scripts/wnet/$s.want
        if ! grep -q '^US57 end' "$out/$s.log" 2>/dev/null; then
            echo "FAIL $s: the program did not run to its end ($out/$s.txt)"; fails=$((fails + 1)); continue
        fi
        [ -z "${WNET_UPDATE:-}" ] || cp "$out/$s.got" "$w"
        if diff "$w" "$out/$s.got" > "$out/$s.diff"; then echo "ok   $s: $(wc -l < "$w") lines"
        else echo "FAIL $s: $(grep -c '^[<>]' "$out/$s.diff") lines differ ($out/$s.diff)"; fails=$((fails + 1)); fi
    done
    exit $fails
fi
printf '[ret]\r\nuser=ME\r\nerror=1234\r\n[conn]\r\nLPT1=\\\\SRV\\LASER\r\n[\\\\SRV\\LASER]\r\njobs=0\r\n' > "$out/net.ini"
mkdir -p "$out/r"
{ printf '[caps]\r\n6=003F\r\n'; cat "$out/net.ini"; } > "$out/r/net.ini"
for side; do
    netini=$out/net.ini
    n= drv='boot:network.drv=C:\NETT.DRV'
    case $side in *-N) n=' /N' ;; *-n) drv= ;; *-r) netini=$out/r/net.ini ;; esac
    rm -rf "$out/$side.d"; mkdir -p "$out/$side.d"
    case $side in
    w16*)
        "$root/tests/dropin.sh" -T "$root/build/w16" -3 -c "WIN /3$n" -t "${WNET_SECS:-280}" -o "$out/$side.d/c" \
            -f "$b/US57.EXE=US57.EXE" -f "$b/NETT.DRV=NETT.DRV" -f "$netini=NET.INI" -i 'boot:shell=C:\US57.EXE' ${drv:+-i "$drv"} \
            > "$out/$side.txt" 2>&1 || true
        cp "$out/$side.d/c/c/W16/TK.LOG" "$out/$side.log" 2>/dev/null || cp "$out/$side.d/c/c/TK.LOG" "$out/$side.log" 2>/dev/null || find "$out/$side.d/c" -iname "tk.log"
        cp "$out/$side.d/c/c/NET.LOG" "$out/$side.net" 2>/dev/null || true
        [ -f "$out/$side.log" ] || cp "$out/$side.txt" "$out/$side.log"
        rm -rf "$out/$side.d/c" ;;
    *)
        case $side in wfw*) ref=$root/.tools/ref/wfw311a/cdrive ;; *) ref=$root/.tools/ref/win31/cdrive ;; esac
        REFRUN_FILES="$b/NETT.DRV $netini" REFRUN_INI="$drv" REFRUN_OUT="$out/$side.d" REFRUN_GET=NET.LOG \
            "$root/tests/refrun.sh" "$b/US57.EXE" "/3$n" "$ref" > "$out/$side.log" 2>&1 || true
        cp "$out/$side.d/NET.LOG" "$out/$side.net" 2>/dev/null || true ;;
    esac
    sed -i 's/\r$//' "$out/$side.log" "$out/$side.net" 2>/dev/null || true
    rm -rf "$out/$side.d"
    echo "$side: $(grep -c '^OBS' "$out/$side.log" 2>/dev/null) values, $(grep -c '=' "$out/$side.net" 2>/dev/null) calls, $(tail -1 "$out/$side.log" 2>/dev/null)"
done
