#!/bin/bash
# kvmprobes.sh - w16 on a processor that checks segment limits: probe
# programs as the shell of w16's tree on QEMU's PC, 386 Enhanced mode, each
# once with KVM (the real processor) and once with TCG (QEMU's own, which
# checks no limits; nor does DOSBox). A read or push past a segment's end
# passes every other test and ends the program on a real PC (GitHub issue
# 13). Boot-test case kvmprobes.
#
#   usage: tests/kvmprobes.sh [-j JOBS] [-s SECS] OUTDIR [PROBE...]
#     PROBE  a program in build/dos that ends by itself and writes TK.LOG
#            (default: every one of the list below)
# A probe passes when its log with KVM is the one with TCG, but for the
# lines that are never alike (addresses, selectors, times: "~"), and w16
# wrote no crash report (W16CRASH.TXT) that TCG did not get too. TK94 and
# US27 pass bad pointers on purpose: their faults differ, and they pass when
# no answer is unlike 3.1's (a FAIL line) that TCG's log has not too. Prints
# "ok PROBE", "FAIL PROBE: ..." or "none PROBE" (no log in SECS seconds,
# default 180, with either); one that has not ended by then fails. The
# exit status is 1 after a FAIL. Without /dev/kvm or QEMU: "skip".
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
jobs=8 secs=180
while getopts j:s: o; do
    case $o in j) jobs=$OPTARG ;; s) secs=$OPTARG ;; *) exit 2 ;; esac
done
shift $((OPTIND - 1))
[ $# -ge 1 ] || { sed -n '9,20p' "$0"; exit 2; }
out=$1; shift
command -v qemu-system-i386 >/dev/null && [ -r /dev/kvm ] && [ -w /dev/kvm ] ||
    { echo "skip kvmprobes: no QEMU with KVM"; exit 0; }
mkdir -p "$out"; out=$(cd "$out" && pwd)
# all that run to their end as the shell, without keys or files of their
# own, and whose logs hold nothing that changes from run to run
probes=${*:-TK94 US27
CM1 FN12 GD5 GD6 GD8 GD14 GD15 GD16 GD17 TK1 TK2 TK4 TK6N TK7 TK9 TK10 TK12
TK13 TK17 TK17A TK19 TK20 TK21 TK23 TK24 TK25 TK26 TK27 TK28 TK29 TK30 TK31
TK32 TK33 TK36 TK37 TK38 TK39 TK41 TK42 TK43 TK46 TK47 TK48 TK50 TK51 TK52
TK53 TK54 TK55 TK55X TK57 TK58 TK60 TK64M TK64O TK64P TK66F TK66I TK66L
TK66R TK66S TK73 TK74 TK76 TK81 TK83 TK84 TK86 TK88 TK93 TK102 TK103 TK106
TK107 US2 US6 US8 US10 US11 US12 US16 US16A US20 US23 US24 US28 US30 US37
US38 US39 US40 US41 US42 US44 US45 US46 US48 US50 US55 US56 US57 US61 US61N
US63 US64 US65 US66 TK3}
for ((i = 0; i < secs; i++)); do echo 'sleep 1'; done > "$out/keys"
one() {
    p=$1
    for a in kvm tcg; do
        o=$out/$p-$a; rm -rf "$o"; mkdir -p "$o/W16"
        python3 -I "$root/tests/qemubox.py" -o "$o" -T "$root/build/w16" -a $a -t $((secs + 30)) \
            -F "$root/build/dos/$p.EXE=$p.EXE" -i "boot:shell=C:\\$p.EXE" \
            -g W16/TK.LOG -g W16/W16CRASH.TXT "$out/keys" > "$o.out" 2>&1
        cat "$o/W16/TK.LOG" 2>/dev/null | tr -d '\r' | grep -av '~' > "$o.log" 2>/dev/null
        grep -a '^w16: exception' "$o/W16/W16CRASH.TXT" 2>/dev/null | sed 's/ at .*(\(.*\) base.*/ in \1/' > "$o.crash"
    done
    k=$out/$p-kvm t=$out/$p-tcg
    case $p in TK94|US27)
        for l in "$k" "$t"; do grep -a '^FAIL' "$l.log" > "$l.fail"; done
        if [ ! -s "$k.log" ]; then echo "FAIL $p: no log"
        elif grep -avxF -f "$t.fail" "$k.fail" > "$k.new" || { [ ! -s "$t.fail" ] && cp "$k.fail" "$k.new"; [ -s "$k.new" ]; }; then
            echo "FAIL $p: $(wc -l < "$k.new") answers unlike 3.1's, first $(head -1 "$k.new")"
        else echo "ok $p"; fi
        return ;;
    esac
    if [ ! -s "$k.log" ] && [ ! -s "$t.log" ]; then echo "none $p"
    elif grep -q running "$k/result.txt" "$t/result.txt" 2>/dev/null; then echo "FAIL $p: ran out of time ($secs s)"
    elif ! cmp -s "$k.crash" "$t.crash"; then echo "FAIL $p: crash reports: $(diff "$t.crash" "$k.crash" | grep '^[<>]' | head -2 | tr '\n' ' ')"
    elif ! cmp -s "$k.log" "$t.log"; then echo "FAIL $p: $(diff "$t.log" "$k.log" | grep -ac '^[<>]') lines differ, first $(diff "$t.log" "$k.log" | grep -a '^[<>]' | head -1 | cut -c1-100)"
    else echo "ok $p"; fi
}
export -f one; export out root secs
printf '%s\n' $probes | xargs -P "$jobs" -I{} bash -c 'one {}' | tee "$out/result.txt"
! grep -q '^FAIL' "$out/result.txt"
