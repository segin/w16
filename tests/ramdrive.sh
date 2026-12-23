#!/bin/bash
# ramdrive.sh - w16's RAMDRIVE.SYS against Windows for Workgroups 3.11's:
# the same CONFIG.SYS lines (below) in MS-DOS 4.00 under QEMU, and what
# RDPROBE.EXE (tests/dos/rdprobe.c) then sees must be the same: the
# messages, the volume, the driver's answers, files written and read.
#   usage: tests/ramdrive.sh OUTDIR [NAME...]
# RAMDRIVE_REF=DIR: the reference's logs are kept there and used again.
# RAMDRIVE_JOBS: at once (6). One line per case; exit code = failures.
# Not here: 540 KB of conventional memory, which the reference takes and
# DOS then cannot start COMMAND.COM (w16's leaves 64 KB: "Insufficient
# memory"), and sectors of 1024 bytes, with which MS-DOS 4 stops.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
dos=$root/.tools/ref/win31/cdrive/WINDOWS       # HIMEM.SYS, EMM386.EXE, run only
list() { cat <<'LIST'
def;-;@
c128s;-;@ 60 128 2
c256s;-;@ 100 256 100
c300;-;@ 300
c520;-;@ 520
c560;-;@ 560
c2c;-;@ 300|@ 300
cfill;-;@ 400|@ 120
small;-;@ 3
four;-;@ 4
four1k;-;@ 4 512 1024
four128;-;@ 4 128 200
five;-;@ 5 512 112
badsec;-;@ 64 500
badent;-;@ 64 512 1
badent2;-;@ 64 512 1025
text;-;@ hello
extra;-;@ 64 512 64 7
neg;-;@ -5
comma;-;@ 100,256,32
trail;-;@ 100k
slash;-;@ 100/E
eonly;x;@/E
e;x;@ 1024 /E
elow;x;@ /e
eclampt;x4;@ 3000 /E|@ 100 /E|@ 3 /E
enone;x2;@ 1000 /E|@ 1000 /E
sweep1;x;@ 2036 /E|@ 2037 /E|@ 2038 /E|@ 2039 /E|@ 2040 /E|@ 2041 /E
sweep2;x;@ 2042 /E|@ 2043 /E|@ 2044 /E|@ 2045 /E|@ 2046 /E|@ 2047 /E|@ 2048 /E|@ 2049 /E|@ 2050 /E|@ 2051 /E
sweep3;x;@ 500 128 /E|@ 510 128 /E|@ 511 128 /E|@ 512 128 /E|@ 513 128 /E|@ 514 128 /E|@ 700 128 /E|@ 1021 256 /E|@ 1024 256 /E|@ 1030 256 /E
sweep4;x;@ 300 128 /E|@ 301 128 /E|@ 302 128 /E|@ 303 128 /E|@ 304 128 /E|@ 305 128 /E|@ 306 128 /E|@ 307 128 /E|@ 308 128 /E
sweep5;x;@ 2047 512 1024 /E|@ 2050 512 1024 /E|@ 2060 512 1024 /E|@ 2070 512 1024 /E|@ 3000 512 512 /E
e8k;x;@ 8191 128 /E|@ 8192 128 /E|@ 8192 256 /E|@ 8192 /E
e16k;x;@ 16383 256 /E
e16k2;x;@ 16384 256 /E
ehuge;x;@ 32767 /E
etoo;x;@ 32768 /E
enox;-;@ 1024 /E
both;x;@ 512 /E /A
ex;x;@ 512 /X
twice;x;@ 512 /E /E
first;x;@ /E 512
two;x;@ 512 /E|@ 300 128 32 /E
a;e;@ 512 /A
a256;e;@ 700 256 /A
abig;e;@ 4000 /A
atwo;e;@ 1000 /A|@ 1000 /A|@ 100 /A
anone;x;@ 512 /A
mixed;e;@ 512 /A|@ 512 /E|@ 40
LIST
}
# one run: DRIVER LOG LINES MEMORY
run() {
    DOSSYS_SECS=60 DOSSYS_MEM=$4 "$root/tests/dossys.sh" "$2" "$root/build/dos/RDPROBE.EXE" RDPROBE.LOG "$3" \
        "$1" "$dos/HIMEM.SYS" "$dos/EMM386.EXE"
}
# what may differ: the maker's name; how much memory DOS has left; the
# expanded memory's answer to a request for no sectors
same() { sed -E 's/Microsoft RAMDrive/w16 RAMDrive/; /^#/d; /SHARE should/d; s/none 8102/none 0100/' "$1"; }
if [ "$1" = -one ]; then
    out=$2 ref=$3 name=$4 mm=$5 args=$6
    mem=48 l=
    case $mm in x*) l='DEVICE=C:\HIMEM.SYS|' ;; e) l='DEVICE=C:\HIMEM.SYS|DEVICE=C:\EMM386.EXE 2048 RAM FRAME=D000|' ;; esac
    case $mm in x4) mem=4 ;; x2) mem=2 ;; esac
    l="$l$(printf '%s' "$args" | sed 's/@/DEVICE=C:\\RAMDRIVE.SYS/g')"
    [ -s "$ref/$name.log" ] || run "$root/.tools/ref/wfw311t/cdrive/WINDOWS/RAMDRIVE.SYS" "$ref/$name.log" "$l" "$mem" > "$out/$name.ref.txt" 2>&1
    run "$root/build/dos/RAMDRIVE.SYS" "$out/$name.log" "$l" "$mem" > "$out/$name.txt" 2>&1
    if [ ! -s "$ref/$name.log" ]; then echo "FAIL $name: no result of the reference's"
    elif diff <(same "$ref/$name.log") <(same "$out/$name.log") > "$out/$name.diff"; then echo "ok   $name: $(wc -l < "$out/$name.log") lines"
    else echo "FAIL $name: $(grep -c '^[<>]' "$out/$name.diff") lines differ ($out/$name.diff)"; fi
    exit 0
fi
out=$1; shift
mkdir -p "$out"; out=$(cd "$out" && pwd)
ref=${RAMDRIVE_REF:-$out/ref}; mkdir -p "$ref"
make -s -C "$root" build/dos/RAMDRIVE.SYS build/dos/RDPROBE.EXE build/dos/POWEROFF.COM build/hdd/MBR.BIN > /dev/null
list | while IFS=';' read -r name mm args; do
    [ $# = 0 ] || case " $* " in *" $name "*) ;; *) continue ;; esac
    printf '%s\0%s\0%s\0' "$name" "$mm" "$args"
done | xargs -0 -n 3 -P "${RAMDRIVE_JOBS:-6}" "$root/tests/ramdrive.sh" -one "$out" "$ref" | tee "$out/results.txt"
exit "$(grep -c '^FAIL' "$out/results.txt")"
