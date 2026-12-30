#!/bin/sh
# diecmp.sh - Windows ends for an error: w16's install tree under QEMU with
# VXDI.386 (tests/vxd/vxdi.c), which fails in the way asked for. DOS must be
# back, with the message on the screen, the interrupt vectors, the memory and
# the interrupt controllers as after a normal end (HOW 0; DOSST.EXE), and be able to write to
# the disk; where DOS was busy (5, box), the message must be there and nothing more. The
# disk must be sound.
#   usage: tests/diecmp.sh OUTDIR [HOW...]      (1 to 9; box: as 2, with a DOS box in front)
# DIE_REF=DIR/cdrive: that Windows instead (what Microsoft's does; nothing is
# judged then). One line per way; exit code = failures. OUTDIR/HOW.png: the end.
set -u
root=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
[ $# -gt 0 ] || set -- 1 2 3 4 5 6 7 8 9 box
"$root/tests/mk.sh" build/dos/VXDI.386 build/dos/DOSST.EXE build/dos/SMBCLI.EXE > /dev/null || exit 9
wd=W16; [ -z "${DIE_REF:-}" ] || wd=WINDOWS
one() {
    h=$1 d=$out/$1 how=$1 keys= wait=8000
    [ "$h" != box ] || { how=2 keys=8:ret wait=14000; }    # (Command Prompt, the icon that is selected)
    rm -rf "$d"; mkdir -p "$d"
    printf '%s\r\n' '@ECHO OFF' 'CD \' 'C:\DOSST B' "PATH C:\\$wd" "CD \\$wd" 'WIN /3' 'IF ERRORLEVEL 255 ECHO code 255 > C:\CODE.TXT' \
        'CD \' 'C:\DOSST A' 'COPY C:\CONFIG.SYS C:\AFTER.TXT > NUL' 'ECHO back in DOS' ':HERE' 'GOTO HERE' > "$d/H.BAT"
    # (a program that reads and writes files all the time)
    { i=0; while [ $i -lt 400 ]; do printf 'fill C:\\BUSY.DAT 8000 400 7\r\nsum C:\\BUSY.DAT 400\r\n'; i=$((i + 1)); done; } > "$d/SMBCLI.TXT"
    case $h in 5) ;; 0) printf 'sleep 800\r\n' ;; *) printf 'sleep EA60\r\n' ;; esac > "$d/S"; [ "$h" = 5 ] || mv "$d/S" "$d/SMBCLI.TXT"
    if [ -n "${DIE_REF:-}" ]; then export OWNRUN_REF=1 W16_WIN32S_REF="$DIE_REF"; fi
    OWNRUN_PRE='C:\H.BAT' OWNRUN_SECS=${DIE_SECS:-60} OWNRUN_SYSINI="386Enh:+device=vxdi.386 386Enh:VXDIHow=$how 386Enh:VXDIWait=$wait" OWNRUN_KEYS=$keys \
        "$root/tests/win32s/ownrun.sh" "$d/run" "$root/build/dos/SMBCLI.EXE" -- "$d/SMBCLI.TXT" "$d/H.BAT" \
        "$root/build/dos/DOSST.EXE" "$root/build/dos/VXDI.386=$wd/SYSTEM/VXDI.386" > "$d/txt" 2>&1
    python3 -c "import sys; from PIL import Image; Image.open(sys.argv[1]).save(sys.argv[2])" "$d/run/screen.ppm" "$out/$h.png" 2> /dev/null
    for f in DSB.LOG DSA.LOG CODE.TXT AFTER.TXT; do MTOOLS_SKIP_CHECK=1 mcopy -n -i "$d/run/hdd.img@@32256" "::$f" "$d/$f" 2> /dev/null; done
    tail -c +32257 "$d/run/hdd.img" > "$d/disk"; fsck.fat -n "$d/disk" > "$d/fsck.txt" 2>&1 && disk=sound || disk=damaged
    # (only clusters of a file that was being written)
    [ $disk = sound ] || [ "$(grep -vcE '^(fsck|Reclaimed|Leaving|/|$)' "$d/fsck.txt")" != 0 ] || disk='with an unfinished file'
    rm -f "$d/disk"
    rm -rf "$d/run/tree" "$d/run/hdd.img"
    [ -s "$d/DSB.LOG" ] || { echo "FAIL die:$h: did not start"; return; }
    if [ ! -s "$d/DSA.LOG" ] || [ ! -s "$d/AFTER.TXT" ]; then 
        # (busy: a text screen, 720 by 400, in real mode, and the disk as DOS left it)
        case $h in 5 | box)
            if [ "$(sed -n 2p "$d/run/screen.ppm" | tr -d '\r')" = "720 400" ] && grep -aq 'CR0=00000010' "$d/run/regs.txt"; then echo "ok   die:$h: stopped with its message, disk $disk"; return; fi ;;
        esac
        echo "FAIL die:$h: not back in DOS ($out/$h.png)"; return
    fi
    grep -E '^(VEC|MCB|STRAT|LINK|PIC|XMS|ESP)' "$d/DSB.LOG" > "$d/b"; grep -E '^(VEC|MCB|STRAT|LINK|PIC|XMS|ESP)' "$d/DSA.LOG" > "$d/a"
 [ "$h" != 0 ] || return
    if [ ! -s "$d/CODE.TXT" ]; then echo "FAIL die:$h: another exit code"
    elif [ "$disk" != sound ]; then echo "FAIL die:$h: the disk is damaged ($d/fsck.txt)"
    elif diff "$out/0/a" "$d/a" > "$d/diff"; then echo "ok   die:$h: back in DOS, $(wc -l < "$d/a") lines of its state the same, disk sound"
    else echo "FAIL die:$h: DOS's state differs in $(grep -c '^[<>]' "$d/diff") lines ($d/diff)"; fi
}
one 0
for h; do one "$h" & done > "$out/result.txt"
wait
sort "$out/result.txt"
exit "$(grep -c '^FAIL' "$out/result.txt")"
