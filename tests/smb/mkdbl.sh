#!/bin/sh
# mkdbl.sh - a hard disk with MS-DOS 6.x and a DoubleSpace drive H:, the file
# C:\DBLSPACE.001, for tests/smb/ifscmp.sh's cases vfatdbl and vfatdblc (W16_DOS). MS-DOS
# formats it and DBLSPACE makes the drive, both under QEMU.
#   usage: tests/smb/mkdbl.sh DISK1.IMG DISK2.IMG OUT.img
# DISK1, DISK2: MS-DOS 6.20's setup disks (3.5", as in build 6.20.1011). The
# clock says 1993: that one's programs refuse to go on later.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
one=$(realpath "$1") two=$(realpath "$2") img=$(realpath -m "$3")
"$root/tests/mk.sh" build/hdd/MBR.BIN build/dos/POWEROFF.COM
export MTOOLS_SKIP_CHECK=1
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cd "$d"
python3 -I - "$root/build/hdd/MBR.BIN" "$img" << 'END'
import struct, sys
chs = lambda s: bytes([s // 63 % 16, s % 63 + 1 | s // 1008 >> 2 & 0xC0, s // 1008 & 255])
total = 130 * 1008
mbr = open(sys.argv[1], 'rb').read()[:446].ljust(446, b'\0')
with open(sys.argv[2], 'wb') as f:
    f.truncate(total * 512)
    f.write(mbr + b'\x80' + chs(63) + b'\6' + chs(total - 1) + struct.pack('<II', 63, total - 63) + bytes(48) + b'\x55\xAA')
END
key() {                                 # KEY...: QEMU's names
    python3 -I - "$@" << 'END'
import socket, sys, time
s = socket.socket(socket.AF_UNIX)
s.connect('mon')
for k in sys.argv[1:]:
    s.sendall(b'sendkey ' + k.encode() + b'\n')
    time.sleep(0.4)
END
}
boot() {                                # QEMU's options: runs in the background
    rm -f mon
    timeout 400 qemu-system-i386 -accel tcg -m 16 -machine pc -vga std -display none -no-reboot \
        -rtc base=1993-09-01T12:00:00 -drive file="$img",format=raw,if=ide,index=0 "$@" -monitor unix:mon,server,nowait > /dev/null 2>&1 &
    qemu=$!
    until [ -S mon ]; do sleep 1; done
}
# the first setup disk, without Setup, with what DoubleSpace needs of the second
cp "$one" a.img
for f in AUTOEXEC.BAT CONFIG.SYS MSAV.EXE MSAV.HL_ MSD.EXE MSAVIRUS.LS_ MSAVHELP.OV_ SETUP.EXE; do
    mattrib -i a.img -r -h -s "::$f"; mdel -i a.img "::$f"
done
for f in DBLSPACE.SY_ DBLSPACE.IN_ DEFRAG.EXE; do mcopy -n -i "$two" "::$f" .; mcopy -i a.img "$f" ::; done
mcopy -i a.img "$root/build/dos/POWEROFF.COM" ::
printf '%s\r\n' 'FORMAT C: /S /U' 'MD C:\DOS' 'COPY A:\*.EXE C:\DOS' 'COPY A:\*.COM C:\DOS' 'COPY A:\*.INI C:\DOS' \
    'EXPAND A:\DBLSPACE.EX_ C:\DOS\DBLSPACE.EXE' 'EXPAND A:\DBLSPACE.SY_ C:\DOS\DBLSPACE.SYS' \
    'EXPAND A:\DBLSPACE.IN_ C:\DOS\DBLSPACE.INF' 'EXPAND A:\XCOPY.EX_ C:\DOS\XCOPY.EXE' 'A:\POWEROFF' > AUTOEXEC.BAT
# (its check of a drive without a question: what is wrong ends it, with a code)
printf '%s\r\n' '[ENVIRONMENT]' 'Display = Auto' 'Mouse = Off' 'Undo = Never' '[CHECKONLY]' 'ErrorList = Off' 'Summary = Off' \
    'Surface = Never' 'CheckHost = Never' 'SaveLog = Off' 'DS_Header = Quit' 'Media_Check = Quit' 'Okay_Entries = Quit' 'Truncated = Quit' \
    'Crosslinks = Quit' 'Boot_Sector = Quit' 'Invalid_MDFAT = Quit' 'DS_Crosslinks = Quit' 'DS_LostClust = Quit' 'DS_Signatures = Quit' \
    'Mismatch_FAT = Quit' 'Bad_Clusters = Quit' 'Bad_Entries = Quit' 'LostClust = Quit' > SCANFIX.INI
mcopy -i a.img AUTOEXEC.BAT SCANFIX.INI ::
boot -boot a -drive file=a.img,format=raw,if=floppy,index=0
sleep 20; key y ret                     # "Proceed with Format?"
sleep 45; key ret                       # the volume's name
wait $qemu || :
# DoubleSpace is loaded when there is a DBLSPACE.INI; it makes the drive with the last letter
printf '%s\r\n' MaxRemovableDrives=2 FirstDrive=D LastDrive=H MaxFileFragments=10 > DBLSPACE.INI
printf '%s\r\n' 'PATH C:\DOS' 'DBLSPACE /CREATE C: /SIZE=20' 'C:\POWEROFF' > AUTOEXEC.BAT
printf '%s\r\n' FILES=30 BUFFERS=20 LASTDRIVE=Z > CONFIG.SYS
for f in DBLSPACE.INI AUTOEXEC.BAT CONFIG.SYS "$root/build/dos/POWEROFF.COM"; do mcopy -i "$img@@32256" "$f" ::; done
boot
wait $qemu || :
mdir -a -b -i "$img@@32256" :: | grep -q 'DBLSPACE.001' || { echo "mkdbl: no DoubleSpace drive made"; exit 1; }
echo "$img: MS-DOS 6.x, H: a DoubleSpace drive"
