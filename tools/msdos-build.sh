#!/bin/sh
# Build MS-DOS 4.00 from Microsoft's MIT-licensed source, vendored in
# msdos/ (microsoft/MS-DOS, v4.0; msdos/README.w16), for the test machines:
# a real DOS for QEMU, 86Box and Windows/386 2.11 runs (tests/qemu.sh,
# tests/86box.sh, tests/w386run.sh, tests/inputrun.sh INPUTRUN_HDD=1).
# Uses the build tools shipped in that release, run in DOSBox. Output:
# build/msdos/src/{BIOS/IO.SYS,DOS/MSDOS.SYS,CMD/COMMAND/COMMAND.COM,
# BOOT/MSBOOT.BIN}. Run by `make msdos` (part of `make`). Test tooling
# only; nothing from it is in w16's install tree.
#
# The GitHub copy was converted to UTF-8 with LF line endings, which the
# 1988 tools cannot read; the working copy is converted back to CP437 and
# CRLF. The build stops at the first C utility (its C library headers are
# not in the release), after the files above are made.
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
exit
CONF
SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout 900 dosbox -conf "$root/build/msdos.conf" -noconsole >/dev/null 2>&1 || true
for f in BIOS/IO.SYS DOS/MSDOS.SYS CMD/COMMAND/COMMAND.COM BOOT/MSBOOT.BIN; do
    [ -f "$d/src/$f" ] || { echo "missing $f (see $d/BUILD.LOG)" >&2; exit 1; }
done
echo "MS-DOS 4.00 built in $d/src"
