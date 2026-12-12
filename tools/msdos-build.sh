#!/bin/sh
# Build MS-DOS 4.00 from Microsoft's MIT-licensed source, vendored in
# msdos/ (microsoft/MS-DOS, v4.0; msdos/README.w16), for the test machines:
# a real DOS for QEMU, 86Box and Windows/386 2.11 runs (tests/qemu.sh,
# tests/86box.sh, tests/w386run.sh, tests/inputrun.sh INPUTRUN_HDD=1).
# Uses the build tools shipped in that release, run in DOSBox. Output:
# build/msdos/src/{BIOS/IO.SYS,DOS/MSDOS.SYS,CMD/COMMAND/COMMAND.COM,
# BOOT/MSBOOT.BIN} and CMD/SHARE/SHARE.EXE (file sharing, which OLE 2's
# compound files need: tests/win32s/ownrun.sh OWNRUN_SHARE=1). Run by
# `make msdos` (part of `make`). Test tooling only; nothing from it is in
# w16's install tree.
#
# The GitHub copy was converted to UTF-8 with LF line endings, which the
# 1988 tools cannot read; the working copy is converted back to CP437 and
# CRLF. The build stops at the first C utility (its C library headers are
# not in the release), after the files above are made; SHARE, which is
# assembly, is built after it on its own.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
src=$root/msdos
d=$root/build/msdos
[ -d "$src/src" ] || { echo "msdos-build.sh: no $src/src" >&2; exit 1; }
command -v dosbox >/dev/null || { echo "msdos-build.sh: dosbox is not installed" >&2; exit 2; }
mkdir -p "$root/build"
rm -rf "$d"
cp -r "$src" "$d"
rm -f "$d/README.w16"
python3 -I - "$d/src" <<'PY'
import os, sys
skip = ('.exe', '.com', '.obj', '.lib', '.bin', '.sys', '.cpi', '.hlp', '.dll', '.err')
for top, _, files in os.walk(sys.argv[1]):
    for f in files:
        if f.lower().endswith(skip):
            continue
        p = os.path.join(top, f)
        raw = open(p, 'rb').read()
        try:
            data = raw.decode('utf-8').encode('cp437', 'replace')
        except UnicodeDecodeError:
            data = raw
        data = data.replace(b'\r\n', b'\n').replace(b'\n', b'\r\n')
        if data != raw:
            open(p, 'wb').write(data)
PY
# w16's name for the DOS it builds: Talamar TD-DOS. The version strings
# that the built files show (COMMAND.COM's banner and VER, IO.SYS's and
# MSDOS.SYS's "version" messages, VDISK's and FDISK's titles) say TD-DOS;
# Microsoft's copyright lines stay, and the banner gains w16's. The
# vendored source itself stays as upstream has it (msdos/README.w16); the
# copy is changed here, each string exactly once (the build stops if one
# is not found). File names (IO.SYS, MSDOS.SYS) stay: the boot sector
# loads them by name.
python3 -I - "$d/src" <<'PY'
import os, sys
src = sys.argv[1]
edits = [
    ('MESSAGES/USA-MS.MSG',
     b'0464 U 0001 CR,LF,CR,LF,"Microsoft(R) MS-DOS(R) Version 4.00",CR,LF\r\n'
     b'\t"             (C)Copyright Microsoft Corp 1981-1988",CR,LF\r\n',
     b'0464 U 0001 CR,LF,CR,LF,"Talamar TD-DOS Version 4.00",CR,LF\r\n'
     b'\t"             (C)Copyright Microsoft Corp 1981-1988",CR,LF\r\n'
     b'\t"             Copyright (C) 2026 Kirn Gill II",CR,LF\r\n'),
    ('MESSAGES/USA-MS.MSG', b'1040 U 0000 "MS-DOS Version %1.%2"', b'1040 U 0000 "TD-DOS Version %1.%2"'),
    ('MESSAGES/USA-MS.MSG', b'0003 U 0000 "MS-DOS Version 4.00, VDISK', b'0003 U 0000 "TD-DOS Version 4.00, VDISK'),
    ('MESSAGES/USA-MS.MSG', b'1001 U 0000 "MS-DOS Version 4.00"', b'1001 U 0000 "TD-DOS Version 4.00"'),
    ('BIOS/SYSINIT2.ASM', b'BOOTMES DB\t13,10,"MS-DOS version "', b'BOOTMES DB\t13,10,"TD-DOS version "'),
    ('DOS/MS_TABLE.ASM', b'        DB      13,10,"MS-DOS version "', b'        DB      13,10,"TD-DOS version "'),
]
for name, old, new in edits:
    p = os.path.join(src, name)
    data = open(p, 'rb').read()
    if data.count(old) != 1:
        sys.exit('msdos-build.sh: %s: the string to rename is not there once: %r' % (name, old[:40]))
    open(p, 'wb').write(data.replace(old, new, 1))
PY
cat > "$root/build/msdos.conf" <<CONF
[dosbox]
memsize=16
[cpu]
core=dynamic
cputype=386
cycles=max
[mixer]
nosound=true
[autoexec]
mount d "$d"
d:
cd \\src
call setenv.bat
nmake > D:\\BUILD.LOG
rem (from the root: DOS has one current directory, and the build's own
rem cd commands leave it wherever the last one went)
cd \\src\\cmd\\share
nmake > D:\\SHARE.LOG
exit
CONF
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 900 dosbox -conf "$root/build/msdos.conf" -noconsole >/dev/null 2>&1 || true
for f in BIOS/IO.SYS DOS/MSDOS.SYS CMD/COMMAND/COMMAND.COM BOOT/MSBOOT.BIN CMD/SHARE/SHARE.EXE; do
    [ -f "$d/src/$f" ] || { echo "missing $f (see $d/BUILD.LOG)" >&2; exit 1; }
done
echo "TD-DOS (MS-DOS 4.00) built in $d/src"
