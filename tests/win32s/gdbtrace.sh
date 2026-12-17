#!/bin/sh
# Watch Win32s's start of a Win32 program with QEMU + gdb (tools/gdbtrace.py):
# the Win32s reference install (.tools/ref/win31s/cdrive: Windows 3.1 with
# Win32s 1.30c, Microsoft's KERNEL, WIN386 and Win32s files) booted from
# MS-DOS 4.00 on a QEMU hard disk image (as tests/qemu.sh makes it), W32FW
# (tests/win32s/w32f.c, 20 seconds in its message loop) from WIN.INI
# [TK96] exec=, started by the tracer's probe TK96 (tests/apps/tk96.c) from load=. When
# W32SYS.DLL's LoadModule of WIN32S.EXE comes, the tracer watches the
# structure W32SYS hands the new task (ARCHITECTURE.md 12.24) and logs
# every read and write of it: who (MODULE:segment+offset), what value.
# Run-time observation only: registers, addresses and values, never the
# instructions.
#   usage: tests/win32s/gdbtrace.sh OUTDIR [gdbtrace.py options]
#     e.g. --watch code+0:4,struct+0:4
# GDBTRACE_W32SYS=FILE: this W32SYS.DLL instead of Microsoft's (w16's:
# build/dos/W32SYS.DLL); GDBTRACE_PROCS=MOD.ORD,...: the procedures to
# break on (default KERNEL.45, LoadModule, which must come first: the
# watches start from it); GDBTRACE_EXPORTS=MOD,...: the modules whose
# exports TK96 lists, to name calls (--dispatch); GDBTRACE_EXEC=COMMAND:
# the program TK96 starts (default C:\W32FW.EXE; e.g.
# C:\WIN32APP\FREECELL\FREECELL.EXE, from the reference's WIN32APP);
# GDBTRACE_FILES="FILE ...": more files for C:\ (e.g. W32ALL.EXE from
# tests/win32s/w32allrun.sh -b); GDBTRACE_INI="SECTION:KEY=VALUE ...":
# more WIN.INI settings (e.g. w32all:con=1). OUTDIR/trace.log is the log.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/../.." && pwd)
ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}
dos=$root/build/msdos/src
out=$1; shift
[ -f "$ref/WINDOWS/SYSTEM/W32SYS.DLL" ] ||
    { echo "skip: no Win32s reference install at $ref (W16_WIN32S_REF)"; exit 0; }
[ "${W16_DOS:-tddos}" != tddos ] || [ -f "$dos/BIOS/IO.SYS" ] || { echo "gdbtrace.sh: MS-DOS 4.00 not built (make msdos)" >&2; exit 2; }
for f in build/hdd/MBR.BIN build/dos/POWEROFF.COM build/dos/TK96.EXE; do
    [ -f "$root/$f" ] || make -C "$root" "$f" >/dev/null
done
mkdir -p "$out/w32f"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -ecc -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32f/w32f.obj" "$root/tests/win32s/w32f.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/w32f/W32FW.EXE" file "$out/w32f/w32f.obj" \
    option start=_w32fmain library kernel32,user32 libpath "$W/lib386/nt"
work=$out/disk
rm -rf "$work"
mkdir -p "$work"
cp -r "$ref/WINDOWS" "$work/WINDOWS"
[ -d "$ref/WIN32APP" ] && cp -r "$ref/WIN32APP" "$work/WIN32APP"
chmod -R u+w "$work"
[ -n "${GDBTRACE_W32SYS:-}" ] && cp "$GDBTRACE_W32SYS" "$work/WINDOWS/SYSTEM/W32SYS.DLL"
python3 -I "$root/tests/scripts/iniset.py" "$work/WINDOWS/WIN.INI" 'windows:load=C:\TK96.EXE'
python3 -I "$root/tests/scripts/iniset.py" "$work/WINDOWS/WIN.INI" "TK96:exec=${GDBTRACE_EXEC:-C:\\W32FW.EXE}"
# GDBTRACE_SYSINI="SECTION:KEY=VALUE ...": SYSTEM.INI settings (e.g. a
# display driver given with GDBTRACE_FILES)
for kv in ${GDBTRACE_SYSINI:-}; do
    python3 -I "$root/tests/scripts/iniset.py" "$work/WINDOWS/SYSTEM.INI" "$kv"
done
for kv in ${GDBTRACE_INI:-}; do
    python3 -I "$root/tests/scripts/iniset.py" "$work/WINDOWS/WIN.INI" "$kv"
done
[ -n "${GDBTRACE_PROCS:-}" ] &&
    python3 -I "$root/tests/scripts/iniset.py" "$work/WINDOWS/WIN.INI" "TK96:procs=$GDBTRACE_PROCS"
[ -n "${GDBTRACE_EXPORTS:-}" ] &&
    python3 -I "$root/tests/scripts/iniset.py" "$work/WINDOWS/WIN.INI" "TK96:exports=$GDBTRACE_EXPORTS"
printf 'FILES=30\r\nBUFFERS=20\r\nDEVICE=C:\\WINDOWS\\HIMEM.SYS\r\n' > "$work/CONFIG.SYS"
printf '@ECHO OFF\r\nPATH C:\\WINDOWS\r\nCD \\WINDOWS\r\nWIN /3\r\nCD \\\r\nC:\\POWEROFF.COM\r\n' \
    > "$work/AUTOEXEC.BAT"
img=$out/hdd.img
set -- "$@"
python3 "$root/tools/mkhdd.py" "$img" --mbr "$root/build/hdd/MBR.BIN" \
    --os "${W16_DOS:-tddos}" \
    "$work/CONFIG.SYS" "$work/AUTOEXEC.BAT" \
    "$root/build/dos/POWEROFF.COM" "$root/build/dos/TK96.EXE" "$out/w32f/W32FW.EXE" \
    "$work/WINDOWS=WINDOWS" \
    ${GDBTRACE_FILES:-} 2>&1 | grep -v '^$' || true
[ -d "$work/WIN32APP" ] && MTOOLS_SKIP_CHECK=1 mcopy -s -i "$img@@32256" "$work/WIN32APP" ::/ 2>/dev/null || true
python3 "$root/tools/gdbtrace.py" "$img" "$out" "$@"
grep -v '^CON BLK' "$out/trace.log"
