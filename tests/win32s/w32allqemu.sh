#!/bin/sh
# W32ALL (tests/win32s/w32all.c, every KERNEL32, USER32 and GDI32 function
# called once with zeroed arguments) on QEMU instead of DOSBox-X, to compare
# the two: w16's install tree with Win32s's files from the reference install
# (as tests/win32s/w32allrun.sh's W32ALL_TREE=1), or with W32ALL_REF=1 the
# reference install itself, on an MS-DOS hard disk image (as tests/qemu.sh);
# OUTDIR/w32all.log, lines as w32allrun.sh's. A run that hangs ends at its
# time limit and the next goes on after the last function logged (one
# further if it logged nothing new).
#   usage: tests/win32s/w32allqemu.sh OUTDIR
# W32ALL_FROM, W32ALL_TO (the table's indexes to start at and stop before),
# W32ALL_TRIES (runs, default 40), W32ALL_SECS (per run, default 600),
# QEMU_ACCEL, QEMU_CPU (default kvm and host when /dev/kvm can be used),
# QEMU_MEM (default 64); W32ALL_SYSINI="SEC:KEY=VAL ..." more SYSTEM.INI
# settings (e.g. w16:vmmtrace=1 for the W32S device's trace); W32ALL_SERIAL
# a file for COM1 (the VMM's trace), one per run (FILE.1, FILE.2 ...).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
dos=$root/build/msdos/src
out=$1; shift
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
[ -f "$dos/BIOS/IO.SYS" ] || { echo "w32allqemu.sh: MS-DOS 4.00 not built (make msdos)" >&2; exit 2; }
for f in build/hdd/MBR.BIN build/dos/POWEROFF.COM; do
    [ -f "$root/$f" ] || make -C "$root" "$f" >/dev/null
done
"$root/tests/win32s/w32allrun.sh" -b "$out"
out=$(cd "$out" && pwd)
accel=${QEMU_ACCEL:-} cpu=${QEMU_CPU:-}
if [ -z "$accel" ]; then
    if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then accel=kvm; else accel=tcg; fi
fi
[ -n "$cpu" ] || { [ "$accel" = kvm ] && cpu=host || cpu=qemu32; }
# the disk's Windows directory, made once
base=$out/qbase
rm -rf "$base"
mkdir -p "$base"
if [ -n "${W32ALL_REF:-}" ]; then
    wdir=WINDOWS
    cp -r "$ref/WINDOWS" "$base/$wdir"
    chmod -R u+w "$base"
else
    wdir=W16
    [ -f "$root/build/w16/SYSTEM/USER.EXE" ] || make -C "$root" install-tree >/dev/null
    cp -r "$root/build/w16" "$base/$wdir"
    chmod -R u+w "$base"
    mkdir -p "$base/$wdir/SYSTEM/WIN32S"
    for f in W32SYS.DLL WIN32S16.DLL WINMM16.DLL WIN32S.INI; do
        cp "$ref/WINDOWS/SYSTEM/$f" "$base/$wdir/SYSTEM/$f"
    done
    cp "$ref/WINDOWS/SYSTEM/WIN32S/"* "$base/$wdir/SYSTEM/WIN32S/"
    python3 -I "$root/tests/scripts/iniset.py" "$base/$wdir/SYSTEM.INI" \
        '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386'
    python3 -I "$root/tests/scripts/iniset.py" "$base/$wdir/SYSTEM.INI" \
        'boot:drivers=mmsystem.dll winmm16.dll'
fi
# W32ALL_COPY="SRC=DEST ...": files over the Windows directory's (DEST
# under it; e.g. a reference USER.EXE to see whose fault a hang is)
for f in ${W32ALL_COPY:-}; do
    cp "${f%%=*}" "$base/$wdir/${f#*=}"
done
for kv in ${W32ALL_SYSINI:-}; do
    python3 -I "$root/tests/scripts/iniset.py" "$base/$wdir/SYSTEM.INI" "$kv"
done
python3 -I "$root/tests/scripts/iniset.py" "$base/$wdir/WIN.INI" 'windows:run=C:\W32ALL.EXE'
python3 -I "$root/tests/scripts/iniset.py" "$base/$wdir/WIN.INI" 'w32all:exit=1'
printf 'FILES=30\r\nBUFFERS=20\r\nDEVICE=C:\\HIMEM.SYS\r\n' > "$base/CONFIG.SYS"
printf '@ECHO OFF\r\nPATH C:\\%s\r\nCD \\%s\r\nWIN /3\r\nCD \\\r\nC:\\POWEROFF.COM\r\n' \
    "$wdir" "$wdir" > "$base/AUTOEXEC.BAT"
from=${W32ALL_FROM:-0} try=0 log=$out/w32all.log
[ "$from" != 0 ] && [ -f "$log" ] || : > "$log"
img=$out/hdd.img at="$out/hdd.img@@32256"
export MTOOLS_SKIP_CHECK=1
while [ $try -lt "${W32ALL_TRIES:-40}" ]; do
    try=$((try + 1))
    python3 -I "$root/tests/scripts/iniset.py" "$base/$wdir/WIN.INI" "w32all:from=$from"
    python3 -I "$root/tests/scripts/iniset.py" "$base/$wdir/WIN.INI" "w32all:to=${W32ALL_TO:-0}"
    cp "$log" "$out/W32ALL.LOG"
    rm -f "$img"
    python3 "$root/tools/mkhdd.py" "$img" --mbr "$root/build/hdd/MBR.BIN" \
        --boot "$dos/BOOT/MSBOOT.BIN" --io "$dos/BIOS/IO.SYS" --dos "$dos/DOS/MSDOS.SYS" \
        "$dos/CMD/COMMAND/COMMAND.COM" "$base/CONFIG.SYS" "$base/AUTOEXEC.BAT" \
        "$ref/WINDOWS/HIMEM.SYS" "$root/build/dos/POWEROFF.COM" \
        "$out/W32ALL.EXE" "$out/W32ALL.LOG" "$base/$wdir=$wdir" > "$out/mkhdd$try.txt" 2>&1
    ser=none
    [ -n "${W32ALL_SERIAL:-}" ] && ser="file:$W32ALL_SERIAL.$try"
    timeout -k 10 "${W32ALL_SECS:-600}" qemu-system-i386 \
        -accel "$accel" -cpu "$cpu" -m "${QEMU_MEM:-64}" -machine pc \
        -vga std -display none -no-reboot -monitor none -parallel none \
        -serial "$ser" \
        -drive file="$img",format=raw,if=ide,index=0 > "$out/qemu$try.txt" 2>&1 || true
    mtype -i "$at" ::W32ALL.LOG 2>/dev/null | tr -d '\r' > "$log.new" || break
    [ -s "$log.new" ] || [ ! -s "$log" ] || break
    mv "$log.new" "$log"
    mtype -i "$at" ::W32ALL.END >/dev/null 2>&1 && break
    last=$(grep -E '^[0-9A-F]{8} ' "$log" | tail -1 | cut -d' ' -f1)
    if [ -n "$last" ] && [ $(( 0x$last + 1 )) -gt "$from" ]; then
        from=$(( 0x$last + 1 ))
    else
        from=$(( from + 1 ))
    fi
    echo "run $try: hung at $(grep -E '^[0-9A-F]{8} ' "$log" | tail -1 | cut -d' ' -f2); on from $from"
    printf 'hung\n' >> "$log"
done
echo "$(grep -cE '^[0-9A-F]{8} ' "$log") functions logged ($log); $(grep -E '^[0-9A-F]{8} ' "$log" | grep -vc ' absent$') present; $try runs"
