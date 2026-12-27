#!/bin/bash
# himem.sh - w16's HIMEM.SYS against Windows 3.1's: the same CONFIG.SYS
# lines (below) in MS-DOS 4.00 under QEMU, and what XMPROBE.EXE
# (tests/dos/xmprobe.c) then sees must be the same but for what same()
# leaves out. Cases without a reference ("own") must have the lines given.
#   usage: tests/himem.sh OUTDIR [NAME...]
# HIMEM_REF=DIR: the reference's logs are kept there and used again.
# HIMEM_JOBS: at once (6). One line per case; exit code = failures.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
dos=$root/.tools/ref/win31/cdrive/WINDOWS       # HIMEM.SYS, EMM386.EXE, run only
# NAME;MEGABYTES;OWN;ARGUMENTS OF THE PROBE;LINES (@: the driver)
list() { cat <<'LIST'
m4;4;;;@
m2;2;;;@
m16;16;;;@
m32;32;;;@
m64;64;;;@
hmamin;8;;;@ /HMAMIN=32
handles;8;;;@ /NUMHANDLES=64
handles128;8;;;@ /NUMHANDLES=128
handles3;8;own;;@ /numhandles=3
int15;8;;;@ /INT15=1024
at;8;;;@ /MACHINE:AT
emm;16;;;@|DEVICE=C:\EMM386.EXE 2048 RAM FRAME=D000
m128;128;own;;@
m1g;1024;own;;@
m3g;3500;own;;@
ps2;8;own;;@ /MACHINE:PS2
bios;8;own;;@ /MACHINE:BIOS
none;1;own;;@
twice;8;own;;@|@
stress;8;own;stress;@
stressat;8;own;stress;@ /MACHINE:AT
stressemm;16;own;timer;@|DEVICE=C:\EMM386.EXE 2048 RAM FRAME=D000
LIST
}
# one run: DRIVER LOG LINES MEMORY ARGUMENTS
run() {
    DOSSYS_ARGS=$5 DOSSYS_ACCEL=tcg DOSSYS_SECS=${HIMEM_SECS:-150} DOSSYS_MEM=$4 "$root/tests/dossys.sh" "$2" "$root/build/dos/XMPROBE.EXE" XMPROBE.LOG "$3" \
        "$1" "$dos/EMM386.EXE"
}
# what may differ is behind a # in the log: the handle table, which 3.1's
# driver does not give, the XMS 3.0 answers it leaves out, its odd ones
same() { sed -E 's/ *#.*//; /^$/d' "$1"; }
if [ "$1" = -one ]; then
    out=$2 ref=$3 name=$4 mem=$5 own=$6 args=$7 lines=$(printf '%s' "$8" | sed 's/@/DEVICE=C:\\HIMEM.SYS/g')
    run "$root/build/dos/HIMEM.SYS" "$out/$name.log" "$lines" "$mem" "$args" > "$out/$name.txt" 2>&1
    if [ -n "$own" ]; then
        if [ ! -s "$out/$name.log" ]; then echo "FAIL $name: no result"
        elif grep -q 'CHANGED\|INTERRUPTS OFF\|DIRECTION\|[1-9][0-9]* failed\|came: 0' "$out/$name.log" || grep '^#* *\(by [0-9]* \)\?wrong' "$out/$name.log" | sed 's/by [0-9]*//' | grep -q ' [1-9]'; then echo "FAIL $name: ($out/$name.log)"
        else echo "ok   $name: $(wc -l < "$out/$name.log") lines"; fi
        exit 0
    fi
    [ -s "$ref/$name.log" ] || run "$dos/HIMEM.SYS" "$ref/$name.log" "$lines" "$mem" "$args" > "$out/$name.ref.txt" 2>&1
    if [ ! -s "$ref/$name.log" ]; then echo "FAIL $name: no result of the reference's"
    elif diff <(same "$ref/$name.log") <(same "$out/$name.log") > "$out/$name.diff"; then echo "ok   $name: $(wc -l < "$out/$name.log") lines"
    else echo "FAIL $name: $(grep -c '^[<>]' "$out/$name.diff") lines differ ($out/$name.diff)"; fi
    exit 0
fi
out=$1; shift
mkdir -p "$out"; out=$(cd "$out" && pwd)
ref=${HIMEM_REF:-$out/ref}; mkdir -p "$ref"
make -s -C "$root" build/dos/HIMEM.SYS build/dos/XMPROBE.EXE build/dos/POWEROFF.COM build/hdd/MBR.BIN > /dev/null
list | while IFS=';' read -r name mem own args lines; do
    [ $# = 0 ] || case " $* " in *" $name "*) ;; *) continue ;; esac
    printf '%s\0%s\0%s\0%s\0%s\0' "$name" "$mem" "$own" "$args" "$lines"
done | xargs -0 -n 5 -P "${HIMEM_JOBS:-6}" "$root/tests/himem.sh" -one "$out" "$ref" | tee "$out/results.txt"
exit "$(grep -c '^FAIL' "$out/results.txt")"
