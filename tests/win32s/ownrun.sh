#!/bin/sh
# A Win32 program on w16's own Win32s under QEMU: w16's install tree
# (build/w16) with w16's W32SYS.DLL, WIN32S16.DLL, WIN32S.EXE, W32SKRNL.DLL
# and its Win32 DLLs (USER32, GDI32, SHELL32, ADVAPI32, COMDLG32, LZ32,
# VERSION, WINMM, the OLEs, COMCTL32, WINSPOOL.DRV, NETAPI32, CRTDLL, OLEDLG,
# RICHED32, WSOCK32, MPR: the
# own32 list below; no file of Microsoft's), the W32S device line, the
# program started from WIN.INI [windows] run=. Kept in OUTDIR: com1.txt (the VMM's
# trace, with [w16] vmmtrace=1 the W32S device's too), screen.ppm (the
# screen at the end), regs.txt (the CPU's registers then, when it still
# ran), and the files named after the program (in C:\).
#   usage: tests/win32s/ownrun.sh OUTDIR PROGRAM.EXE [ARGS] [-- FILE...]
# OWNRUN_NET=1 (a network card: see below), OWNRUN_SECS (default 120), OWNRUN_SYSINI="SEC:KEY=VAL ..." (SYSTEM.INI),
# OWNRUN_OLE2=1 (Microsoft's 16-bit OLE 2 from the reference install),
# OWNRUN_SHARE=1 (the DOS's SHARE loaded first: OLE 2's compound files),
# OWNRUN_MSW32S=1 (Microsoft's Win32s files on w16's tree, for comparison),
# OWNRUN_REF=1 (the Win32s reference install instead; OWNRUN_W16FONTS=1:
# with w16's fonts; OWNRUN_DROPIN="FILE ...": w16's drivers over those of the same
# names in its SYSTEM directory, for every machine a test starts), OWNRUN_WININI (WIN.INI), OWNRUN_KEYS="SECS:KEY,KEY ..." (keys sent then,
# QEMU's sendkey names), OWNRUN_MON="SECS:CMD|CMD ..." (QEMU monitor
# commands then, '+' for a space), OWNRUN_QEMU (more QEMU options, e.g.
# -machine pc,i8042=off), OWNRUN_STOP=FILE (ends when FILE is there), QEMU_ACCEL/QEMU_CPU (default kvm/host), OWNRUN_MEM
# (megabytes, default 64).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only
root=$(cd "$(dirname "$0")/../.." && pwd)
dos=$root/build/msdos/src
out=$1 prog=$2
shift 2
args=
while [ $# -gt 0 ] && [ "$1" != -- ]; do args="$args $1"; shift; done
[ $# -gt 0 ] && shift
mkdir -p "$out"
out=$(cd "$out" && pwd)
own32="W32SKRNL.DLL USER32.DLL GDI32.DLL SHELL32.DLL ADVAPI32.DLL COMDLG32.DLL LZ32.DLL VERSION.DLL WINMM.DLL OLECLI32.DLL OLESVR32.DLL OLE32.DLL OLEAUT32.DLL COMCTL32.DLL WINSPOOL.DRV NETAPI32.DLL CRTDLL.DLL OLEDLG.DLL RICHED32.DLL WSOCK32.DLL MPR.DLL"
for f in W32SYS.DLL WIN32S16.DLL WIN32S.EXE $own32; do
    # (always asked of make: these are not in make all, and a run
    # directory kept from an earlier run would otherwise use old copies)
    "$root/tests/mk.sh" "build/dos/$f" >/dev/null
done
for f in build/hdd/MBR.BIN build/dos/POWEROFF.COM; do
    [ -f "$root/$f" ] || "$root/tests/mk.sh" "$f" >/dev/null
done
[ -f "$root/build/w16/SYSTEM/USER.EXE" ] || "$root/tests/mk.sh" install-tree >/dev/null
base=$out/tree
rm -rf "$base"
mkdir -p "$base"
if [ -n "${OWNRUN_REF:-}" ]; then
    # OWNRUN_REF=1: the Win32s reference install instead (Windows 3.1 with
    # Microsoft's Win32s, .tools/ref/win31s; W16_WIN32S_REF), for comparison
    wd=WINDOWS
    cp -r "${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}/WINDOWS" "$base/$wd"
    chmod -R u+w "$base"
    for f in ${OWNRUN_DROPIN:-}; do cp "$f" "$base/$wd/SYSTEM/$(basename "$f")"; done
    if [ -n "${OWNRUN_W16FONTS:-}" ]; then
        # OWNRUN_W16FONTS=1: w16's raster fonts (build/fonts, Microsoft's
        # file names) in for Microsoft's, so that the reference's text is
        # w16's and screens compare to the pixel (COMCTL32's W32CC)
        for f in "$root"/build/fonts/*.FON; do
            [ -f "$base/$wd/SYSTEM/$(basename "$f")" ] && cp "$f" "$base/$wd/SYSTEM/"
        done
    fi
    ini() { python3 -I "$root/tests/scripts/iniset.py" "$base/$wd/$1" "$2"; }
else
    wd=W16
    cp -r "$root/build/w16" "$base/W16"
    chmod -R u+w "$base"
    mkdir -p "$base/W16/SYSTEM/WIN32S"
    if [ -n "${OWNRUN_MSW32S:-}" ]; then
        # OWNRUN_MSW32S=1: Microsoft's Win32s (the reference install's
        # W32SYS.DLL, WIN32S16.DLL and WIN32S directory, W32S.386 with it)
        # on w16's tree: a program's Win32s part compared with w16's own
        # on the same 16-bit system (Photoshop 4.0.1 on SVGA.DRV, which
        # Windows 3.1's own drivers cannot give it under QEMU)
        ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}/WINDOWS
        cp "$ref/SYSTEM/W32SYS.DLL" "$ref/SYSTEM/WIN32S16.DLL" "$base/W16/SYSTEM/"
        cp "$ref/SYSTEM/WIN32S/"* "$base/W16/SYSTEM/WIN32S/"
        [ -f "$ref/SYSTEM/WIN32S.INI" ] && cp "$ref/SYSTEM/WIN32S.INI" "$base/W16/SYSTEM/"
        chmod -R u+w "$base/W16/SYSTEM"
    else
        cp "$root/build/dos/W32SYS.DLL" "$root/build/dos/WIN32S16.DLL" "$base/W16/SYSTEM/"
        cp "$root/build/dos/WIN32S.EXE" "$base/W16/SYSTEM/WIN32S/"
        for f in $own32; do cp "$root/build/dos/$f" "$base/W16/SYSTEM/WIN32S/"; done
    fi
    ini() { python3 -I "$root/tests/scripts/iniset.py" "$base/W16/$1" "$2"; }
    ini SYSTEM.INI '386Enh:+device=C:\W16\SYSTEM\WIN32S\W32S.386'
    if [ -n "${OWNRUN_OLE2:-}" ]; then
        # OWNRUN_OLE2=1: Microsoft's 16-bit OLE 2, which Win32s's Setup
        # installs and w16's own OLE32 calls, from the reference install
        # (with its REG.DAT, OLE 2's registrations merged in)
        ref=${W16_WIN32S_REF:-$root/.tools/ref/win31s/cdrive}/WINDOWS
        for f in COMPOBJ.DLL STORAGE.DLL OLE2.DLL OLE2DISP.DLL OLE2NLS.DLL OLE2PROX.DLL \
                 OLE2CONV.DLL TYPELIB.DLL STDOLE.TLB; do
            cp "$ref/SYSTEM/$f" "$base/W16/SYSTEM/"
        done
        cp "$ref/REG.DAT" "$base/W16/REG.DAT"
        chmod u+w "$base/W16/SYSTEM/"*.DLL "$base/W16/REG.DAT"
    fi
fi
for kv in ${OWNRUN_SYSINI:-}; do ini SYSTEM.INI "$kv"; done
# OWNRUN_NETCARD=LIST: SYSTEM.INI's [network drivers] netcard=, for more than one card
[ -z "${OWNRUN_NETCARD:-}" ] || ini SYSTEM.INI "network drivers:netcard=$OWNRUN_NETCARD"
# OWNRUN_TRANSPORT=LIST: and transport= ("none": empty)
[ -z "${OWNRUN_TRANSPORT:-}" ] || ini SYSTEM.INI "network drivers:transport=${OWNRUN_TRANSPORT#none}"
name=$(basename "$prog" | tr a-z A-Z)
ini WIN.INI "windows:run=C:\\$name$args"
for kv in ${OWNRUN_WININI:-}; do ini WIN.INI "$kv"; done
# the XMS driver for WIN /3: w16's HIMEM.SYS, or $W16_XMS
xms=${W16_XMS:-$root/build/dos/HIMEM.SYS}
xname=$(basename "$xms" | tr a-z A-Z)
printf 'FILES=30\r\nBUFFERS=20\r\nDEVICE=C:\\%s\r\n' "$xname" > "$base/CONFIG.SYS"
# OWNRUN_CONFIG="LINE|LINE...": more CONFIG.SYS lines (e.g. STACKS=0,0)
if [ -n "${OWNRUN_CONFIG:-}" ]; then
    printf '%s\r\n' "$(echo "$OWNRUN_CONFIG" | sed 's/|/\r\n/g')" >> "$base/CONFIG.SYS"
fi
# OWNRUN_NET=1: a network card (QEMU's ne2k_isa at 300h, IRQ 3, on its
# user-mode network: DHCP, DNS) for a reference with WfW's networking and
# TCP/IP-32 (W16_WIN32S_REF=.tools/ref/wfw311t/cdrive, tests/wfwnetsetup.sh):
# LASTDRIVE=Z as its Network Setup left it, IFSHLP.SYS, no logon box.
# OWNRUN_HOSTFWD=tcp:127.0.0.1:PORT-:139 lets the host reach the guest
# (QEMU's hostfwd: tests/smb/smbrun.sh, WfW's file server);
# OWNRUN_GUESTFWD="ADDRESS:PORT-cmd:COMMAND" lets the guest reach a program
# there, started for each connection (no blanks in it), and nothing else
# outside (tests/smb/clirun.sh)
net= netq=
if [ -n "${OWNRUN_NET:-}" ]; then
    # (and IFSHLP.SYS, which WfW's network needs and its Setup, run in
    # DOSBox-X, left out of CONFIG.SYS)
    # (OWNRUN_NOHELPER=1: without it)
    [ -n "${OWNRUN_NOHELPER:-}" ] || printf 'DEVICE=C:\\%s\\IFSHLP.SYS\r\n' "$wd" >> "$base/CONFIG.SYS"
    printf '%sLASTDRIVE=Z\r\n' "${OWNRUN_IFSLOG:+DEVICE=C:\IFSLOG.SYS$(printf '\r\n_')}" | tr -d _ >> "$base/CONFIG.SYS"
    # (no NET START: its drivers all protected-mode ones, LoadRMDrivers=No,
    # Windows starts the network itself; NET START would ask who logs on)
    netq="-netdev user,id=n0${OWNRUN_HOSTFWD:+,hostfwd=$OWNRUN_HOSTFWD}${OWNRUN_GUESTFWD:+,restrict=on,guestfwd=$OWNRUN_GUESTFWD} -device ne2k_isa,netdev=n0,iobase=0x300,irq=3"
    # OWNRUN_NETDEV: QEMU's network options instead (tests/smb/lan.py: a
    # private network of several guests)
    [ -z "${OWNRUN_NETDEV:-}" ] || netq=$OWNRUN_NETDEV
    ini SYSTEM.INI "network:AutoLogon=${OWNRUN_LOGON:-No}"
fi
# OWNRUN_DOSBAT=FILE: no Windows but these batch lines (WfW's real-mode
# network, tests/smb/dosnet.sh): SYSTEM.INI has NET START load its drivers
start='WIN /3\r\n'
if [ -n "${OWNRUN_DOSBAT:-}" ]; then
    ini SYSTEM.INI "network drivers:LoadRMDrivers=Yes"
    sed 's/\r*$/\r/' "$OWNRUN_DOSBAT" > "$base/DOSBAT.BAT"
    start='CALL C:\DOSBAT.BAT\r\n' dosbat=$base/DOSBAT.BAT
fi
share= sharef=
if [ -n "${OWNRUN_SHARE:-}" ]; then
    if [ "${W16_DOS:-tddos}" = tddos ]; then
        sharef=$dos/CMD/SHARE/SHARE.EXE share='C:\SHARE.EXE\r\n'
    else
        sharef=${W16_FREEDOS:-$root/.tools/freedos/bin}/SHARE.COM share='C:\SHARE.COM\r\n'
    fi
    [ -f "$sharef" ] || { echo "no $sharef (make msdos, tools/freedos-fetch.sh)"; exit 2; }
fi
# OWNRUN_PRE="COMMAND": a line of AUTOEXEC.BAT's before WIN
[ -z "${OWNRUN_PRE:-}" ] || net="$net$(printf %s "$OWNRUN_PRE" | sed 's/\\/\\\\/g')\r\n"
printf "@ECHO OFF\r\n$share$net"'PATH C:\\%s\r\nCD \\%s\r\n'"$start"'CD \\\r\nC:\\POWEROFF.COM\r\n' "$wd" "$wd" > "$base/AUTOEXEC.BAT"
img=$out/hdd.img
rm -f "$img"
python3 "$root/tools/mkhdd.py" "$img" --mbr "$root/build/hdd/MBR.BIN" \
    --os "${W16_DOS:-tddos}" \
    "$base/CONFIG.SYS" "$base/AUTOEXEC.BAT" \
    "$root/build/dos/POWEROFF.COM" "$xms" $sharef ${dosbat:-} "$prog" "$base/$wd=$wd" "$@" > "$out/mkhdd.txt" 2>&1
accel=${QEMU_ACCEL:-} cpu=${QEMU_CPU:-}
if [ -z "$accel" ]; then
    if [ -r /dev/kvm ] && [ -w /dev/kvm ]; then accel=kvm; else accel=tcg; fi
fi
[ -n "$cpu" ] || { [ "$accel" = kvm ] && cpu=host || cpu=qemu32; }
mon=$out/mon.sock
rm -f "$mon" "$out/com1.txt" "$out/screen.ppm"
qemu-system-i386 -accel "$accel" -cpu "$cpu" -m "${OWNRUN_MEM:-64}" -machine pc -vga std -display none \
    -no-reboot -parallel none -serial "file:$out/com1.txt" \
    -monitor "unix:$mon,server,nowait" \
    -drive file="$img",format=raw,if=ide,index=0 $netq ${OWNRUN_QEMU:-} > "$out/qemu.txt" 2>&1 &
pid=$!
secs=${OWNRUN_SECS:-120}
i=0
while [ $i -lt "$secs" ] && kill -0 $pid 2>/dev/null && [ ! -e "${OWNRUN_STOP:-/nonexistent}" ]; do
    sleep 1
    i=$((i + 1))
    # OWNRUN_KEYS="SECS:KEY,KEY ...": QEMU's sendkey names, at those seconds
    for kv in ${OWNRUN_KEYS:-}; do
        [ "${kv%%:*}" = "$i" ] || continue
        python3 -I - "$mon" "${kv#*:}" 2> /dev/null <<'PY' || :    # (the machine may have ended by then)
import socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
time.sleep(0.2)
s.recv(65536)
for k in sys.argv[2].split(','):
    s.sendall(b'sendkey ' + k.encode() + b'\n')
    time.sleep(0.3)
PY
    done
    # OWNRUN_MON="SECS:CMD|CMD ...": QEMU monitor commands at those seconds,
    # '+' for a space in each (e.g. 20:mouse_move+10+0|mouse_button+1)
    for kv in ${OWNRUN_MON:-}; do
        [ "${kv%%:*}" = "$i" ] || continue
        python3 -I - "$mon" "${kv#*:}" 2> /dev/null <<'PY' || :    # (the machine may have ended by then)
import socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
time.sleep(0.2)
s.recv(65536)
for c in sys.argv[2].split('|'):
    s.sendall(c.replace('+', ' ').encode() + b'\n')
    time.sleep(0.2)
PY
    done
done
if kill -0 $pid 2>/dev/null; then
    # still running at the end: the screen and the CPU's registers (five
    # samples, OUTDIR/regs.txt: where a hang loops), then QEMU stopped
    python3 -I - "$mon" "$out/screen.ppm" "$out/regs.txt" <<'PY'
import socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.connect(sys.argv[1])
time.sleep(0.3)
s.recv(65536)
s.sendall(b'screendump ' + sys.argv[2].encode() + b'\n')
time.sleep(1)
s.recv(65536)
regs = b''
for i in range(5):
    s.sendall(b'info registers\n')
    time.sleep(0.3)
    regs += s.recv(65536)
open(sys.argv[3], 'wb').write(regs)
s.sendall(b'quit\n')
time.sleep(0.5)
PY
    sleep 1
    kill $pid 2>/dev/null || true
    echo "ownrun: still running after $secs s (screen.ppm)"
fi
wait $pid 2>/dev/null || true
export MTOOLS_SKIP_CHECK=1
stem=$(echo "$name" | sed 's/\.EXE$//')
for f in $(mdir -b -i "$img@@32256" :: 2>/dev/null | tr -d '\r' | grep -i "/$stem\." || true); do
    b=$(basename "$f")
    [ "$b" = "$name" ] || mcopy -n -i "$img@@32256" "::$b" "$out/$b" 2>/dev/null || true
done
ls "$out" | grep -v '^tree$\|^hdd.img$' | tr '\n' ' '
echo
