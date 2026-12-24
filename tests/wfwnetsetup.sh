#!/bin/sh
# Build a networked variant of the WfW 3.11 Win32s reference: a scratch
# copy of .tools/ref/wfw311s/cdrive with WfW's own Network Setup (WINSETUP
# /Z) run in headless DOSBox-X to install the Microsoft Windows Network on
# an NE2000 (I/O 300h, IRQ 3: what QEMU's ne2k_isa is then given) and
# Microsoft TCP/IP-32 3.11b (the user's copy, .tools/tcpip32) with DHCP,
# for network testing (Windows Sockets: tests/win32s/w32wsrun.sh). WfW's
# files come from .tools/ref/wfw311a/src (drive D:), TCP/IP-32's disk is
# drive E:. Test-only (ARCHITECTURE.md 3): everything Setup writes is
# Microsoft's, used in this scratch drive only, never committed; .tools is
# never modified. Black-box: Setup is run and screenshotted only.
#
#   usage: tests/wfwnetsetup.sh OUTDIR
# OUTDIR/c is the C: drive (stored as .tools/ref/wfw311t/cdrive: WfW 3.11,
# Win32s, TCP/IP-32), OUTDIR/shot-*.png each step's screen, OUTDIR/steps.log
# the steps. WFWNETSETUP_STEPS=FILE: another steps file (tests/win32ssetup.sh's
# language). WFWNETSETUP_FILES=DIR: TCP/IP-32's disk with these files in
# place of its own (assets/tcpip: w16's OEMSETUP.INF and tables).
#
# The steps (each screen in OUTDIR/shot-*): Network Setup; Networks...,
# Install Microsoft Windows Network; Drivers..., Add Adapter..., NE2000
# Compatible (the seventh N), interrupt 3 (Setup warns of COM2: No, keep
# it), I/O 300h; Add Protocol..., Unlisted or Updated Protocol, E:\,
# Microsoft TCP/IP-32 3.11b (NetBEUI and IPX/SPX come with the adapter);
# Close, OK; the names as given (w16refer, WORKGROUP); the files copy from
# D: without a prompt; TCP/IP: Enable Automatic DHCP Configuration (Yes),
# OK; CONFIG.SYS, AUTOEXEC.BAT and SYSTEM.INI changed (the old ones .000);
# Continue (no restart), Windows ended.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
out=${1:?usage: tests/wfwnetsetup.sh OUTDIR}
ref=${WFWNETSETUP_REF:-$root/.tools/ref/wfw311s/cdrive}       # (another start: an earlier run's c)
src=$root/.tools/ref/wfw311a/src
tcp=$(find "$root/.tools/tcpip32" -name OEMSETUP.INF -printf '%h\n' 2>/dev/null | head -1)
[ -f "$ref/WINDOWS/WIN.COM" ] || { echo "no WfW reference at $ref" >&2; exit 2; }
[ -n "$tcp" ] || { echo "no TCP/IP-32 disk below .tools/tcpip32" >&2; exit 2; }
[ -e "$out" ] && { echo "$out exists; choose a new directory" >&2; exit 2; }
mkdir -p "$out"
out=$(cd "$out" && pwd)
if [ -n "${WFWNETSETUP_FILES:-}" ]; then
    mkdir "$out/tcp"
    for f in "$tcp"/*; do cp "$f" "$out/tcp/$(basename "$f" | tr a-z A-Z)"; done
    cp "$WFWNETSETUP_FILES"/* "$out/tcp/"
    tcp=$out/tcp
fi
c=$out/c
cp -r "$ref" "$c"
# WFWNETSETUP_ADD=DIR: these files into its Windows directory first
[ -z "${WFWNETSETUP_ADD:-}" ] || cp "$WFWNETSETUP_ADD"/* "$c/WINDOWS/"
: > "$out/fd.img"
cat > "$out/dosbox.conf" <<EOF
[sdl]
output=surface
[dosbox]
quit warning=false
memsize=16
[cpu]
core=normal
cputype=486
cycles=max
[mixer]
nosound=true
[speaker]
pcspeaker=false
[autoexec]
mount c "$c"
mount d "$src"
mount e "$tcp"
c:
cd \\WINDOWS
@CMD@
exit
EOF
steps=${WFWNETSETUP_STEPS:-}
if [ -z "$steps" ]; then
    steps=$out/steps.txt
    cat > "$steps" <<'EOF'
session 1 WIN WINSETUP.EXE /Z
sleep 20
settle 120 6
key alt+n
settle 30 3
shot 2-networks
key alt+i
sleep 1
key Return
settle 60 4
shot 3-after-networks
key alt+d
settle 60 4
shot 4-drivers
key alt+a
settle 60 4
shot 5-adapters
key n
settle 20 2
shot 6-n1
key n
settle 20 2
shot 7-n2
key n
settle 20 2
shot 8-n3
key n
settle 20 2
shot 9-n4
key n
settle 20 2
shot 10-n5
key n
settle 20 2
shot 11-n6
key n
settle 20 2
shot 12-ne2000
key Return
settle 60 4
shot 13-after-adapter
key Return
settle 60 4
shot 14-irqwarn
key alt+n
settle 60 4
shot 15-next
key Return
settle 60 4
shot 16-drivers
key alt+p
settle 60 4
shot 17-protocols
key Return
settle 60 4
shot 18-unlisted
type E:\
key Return
settle 60 4
shot 19-tcpip
key Return
settle 60 4
shot 20-after-tcpip
key Return
settle 60 4
shot 21-netsetup2
key Return
settle 60 4
shot 22-names
key Return
sleep 5
settle 120 6
shot 23-copy
key alt+e
settle 30 3
shot 24-dhcp
key Return
settle 60 4
shot 25-after-dhcp
key Return
sleep 5
settle 120 6
shot 26-end
key Return
settle 60 4
shot 27-restart
key alt+c
settle 60 4
key alt+F4
settle 30 3
shot 28-exit
key Return
waitexit 120
EOF
fi
"$root/tests/xvfb.sh" "$root/tests/win32ssetup.sh" --run "$out" "$steps" > "$out/run.out" 2>&1 || true
[ -f "$c/WINDOWS/WINSOCK.DLL" ] && [ -f "$c/WINDOWS/SYSTEM/VTCP.386" ] || {
    echo "wfwnetsetup: Setup did not finish (no WINSOCK.DLL or VTCP.386; $out/shot-*.png)" >&2; exit 1; }
rm -f "$c/WINDOWS/WIN386.SWP"
echo "wfwnetsetup: done ($c)"
