#!/bin/sh
# cpuflags.sh - the processor and the coprocessor as Windows reports them
# (GetWinFlags, __WINFLAGS, DPMI 0400h and 0E00h: probe TK88,
# tests/apps/tk88.c) on w16's tree against Windows 3.1 on the same
# emulated machine, in Standard and 386 Enhanced mode.
#
#   usage: tests/cpuflags.sh -o OUTDIR MACHINE ...
# MACHINE, for DOSBox-X (tests/dropin.sh -p):
#   386 486 pentium pentium_mmx ppro_slow pentium_ii pentium_iii ...
#              DOSBox-X's cputype=, with a coprocessor
#   NAME-nofpu the same without one (fpu=false: a 486SX, a 386 alone)
# and, for QEMU (tests/qemu.sh: MS-DOS 4.00 and HIMEM.SYS on a hard disk
# image; KVM when /dev/kvm can be opened, else TCG):
#   qemu-MODEL QEMU's -cpu MODEL (pentium, pentium2, pentium3, qemu32,
#              Nehalem, host ...; host needs KVM)
# and, for a DOS box (tests/dpmirun.sh 1: DPMIPRB, a DPMI client, in a
# box under Microsoft's WIN386 and under w16's, on Microsoft's KRNL386):
#   box-CPU    DOSBox-X's cputype=CPU (box-CPU-nofpu: without a
#              coprocessor): INT 2Fh 1687h, INT 31h 0400h and 0E00h as
#              the box's client sees them must be 3.1's
#              (OUTDIR/box-CPU-{ref,w16}.log)
# Four boots each (box-CPU: two): Windows 3.1's own files (Microsoft's WIN.COM, DOSX,
# WIN386, KRNL386) with /S and /3, w16's tree (build/w16, its WIN.COM,
# DOSX, WIN386 and KRNL386) with /S and /3; TK88 is the shell. Each of
# w16's logs must be the reference's for the same mode, line for line
# (OUTDIR/MACHINE-{ref,w16}-{S,3}.log). Prints one line per machine,
# "ok" or "FAIL", with GetWinFlags of each run ("skip" for -cpu host
# without KVM); exit status the failures.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
out=
while getopts o: opt; do
    case $opt in
    o) out=$OPTARG ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ -n "$out" ] && [ $# -gt 0 ] || { sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2; }
mkdir -p "$out"
probe=$root/build/dos/TK88.EXE
[ -f "$probe" ] || { echo "missing $probe (make)" >&2; exit 2; }
[ -f "$root/build/w16/WIN.COM" ] || { echo "missing build/w16 (make)" >&2; exit 2; }

# run MACHINE SIDE MODE: one boot, its TK.LOG's OBS lines in
# $out/MACHINE-SIDE-MODE.log (the whole log beside it, .tk)
run() {
    _m=$1 _s=$2 _md=$3 _n=$out/$1-$2-$3
    rm -rf "$_n"
    case $_m in
    qemu-*)
        if [ "$_s" = ref ]; then
            QEMU_CPU=${_m#qemu-} QEMU_MODE=/$_md "$root/tests/qemu.sh" "$probe" > "$_n.out" 2>&1 || true
        else
            QEMU_CPU=${_m#qemu-} QEMU_MODE=/$_md QEMU_TREE="$root/build/w16" \
                "$root/tests/qemu.sh" "$probe" > "$_n.out" 2>&1 || true
        fi
        tr -d '\r' < "$_n.out" > "$_n.tk" ;;
    *)
        _cpu=${_m%-nofpu} _fpu=true
        [ "$_cpu" = "$_m" ] || _fpu=false
        if [ "$_s" = ref ]; then
            set -- -r -3 -c "WIN /$_md" -W WINDOWS/TK.LOG
            _lg=WINDOWS/TK.LOG
        else
            set -- -T "$root/build/w16" -3 -c "WIN /$_md" -W W16/TK.LOG
            _lg=W16/TK.LOG
        fi
        DROPIN_FPU=$_fpu "$root/tests/dropin.sh" -t 120 -p "$_cpu" -o "$_n" \
            -f "$probe=TK88.EXE" -i 'boot:shell=C:\TK88.EXE' "$@" > "$_n.out" 2>&1 || true
        tr -d '\r' < "$_n/c/$_lg" > "$_n.tk" 2>/dev/null || : > "$_n.tk"
        rm -rf "$_n" ;;
    esac
    grep '^OBS [^~]' "$_n.tk" > "$_n.log" || true
}

val() { sed -n "s/^OBS $2=//p" "$1" | head -1; }

# box MACHINE SIDE: DPMIPRB's lines for 1687h, 0400h and 0E00h in
# $out/MACHINE-SIDE.log
box() {
    _c=${1#box-} _f=true _n=$out/$1-$2
    case $_c in *-nofpu) _c=${_c%-nofpu} _f=false ;; esac
    rm -rf "$_n"
    DROPIN_CPUTYPE=$_c DROPIN_FPU=$_f sh "$root/tests/dpmirun.sh" "$_n" 1 "$([ "$2" = ref ] && echo ms || echo w16)" \
        > "$_n.out" 2>&1 || true
    grep '^1687 \|^0400\|^0E00' "$_n/DPA.LOG" > "$_n.log" 2>/dev/null || : > "$_n.log"
    rm -rf "$_n/c"
}

fails=0
for m in "$@"; do
    case $m in
    box-*)
        box "$m" ref & box "$m" w16 &
        wait
        a=$out/$m-ref.log b=$out/$m-w16.log
        if ! grep -q '^0400' "$a"; then
            echo "FAIL cpuflags $m: no reference result ($out/$m-ref.out)"; fails=$((fails + 1))
        elif ! cmp -s "$a" "$b"; then
            echo "FAIL cpuflags $m: $(diff "$a" "$b" | grep '^>' | sed 's/^> //' | tr '\n' ';')(3.1: $(diff "$a" "$b" | grep '^<' | sed 's/^< //' | tr '\n' ';'))"
            fails=$((fails + 1))
        else
            echo "ok   cpuflags $m: a DOS box's DPMI client sees 3.1's processor ($(tr '\n' ';' < "$a"))"
        fi
        continue ;;
    esac
    for s in ref w16; do
        for md in S 3; do
            run "$m" $s $md &
        done
    done
    wait
    if grep -q '^skip' "$out/$m-ref-3.out" 2>/dev/null; then
        echo "skip cpuflags $m: $(grep -m1 '^skip' "$out/$m-ref-3.out" | sed 's/^skip qemu.sh: //')"
        continue
    fi
    r=ok sum=
    for md in S 3; do
        a=$out/$m-ref-$md.log b=$out/$m-w16-$md.log
        sum="$sum /$md $(val "$a" GetWinFlags)/$(val "$b" GetWinFlags)"
        if ! grep -q '^OBS GetWinFlags=' "$a"; then
            [ "$r" != ok ] || r="no reference result for /$md ($out/$m-ref-$md.out)"
        elif ! grep -q '^OBS cpu extended family=' "$b"; then
            [ "$r" != ok ] || r="TK88 did not finish on w16's tree with /$md ($out/$m-w16-$md.out)"
        elif ! cmp -s "$a" "$b"; then
            [ "$r" != ok ] || r="/$md: $(diff "$a" "$b" | grep '^>' | sed 's/^> OBS //' | tr '\n' ' ')(3.1: $(diff "$a" "$b" | grep '^<' | sed 's/^< OBS //' | tr '\n' ' '| sed 's/ $//'))"
        fi
    done
    fam=$(val "$out/$m-ref-S.log" 'cpu family')
    case $fam in 000F) fam="$fam+$(val "$out/$m-ref-S.log" 'cpu extended family')" ;; esac
    if [ "$r" = ok ]; then
        echo "ok   cpuflags $m: as 3.1 (family ${fam:-none}; GetWinFlags 3.1/w16:$sum)"
    else
        echo "FAIL cpuflags $m: $r"
        fails=$((fails + 1))
    fi
done
exit $fails
