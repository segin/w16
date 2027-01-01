#!/bin/sh
# w16's file system manager (win386/ifsmgr, build/win386/IFSMGR.386) against
# Windows for Workgroups 3.11's, in the same reference WfW 3.11 under QEMU,
# with a redirector on it: the same calls of a program (tests/scripts/smbcli,
# SMBCLI.EXE) must have the same results as with Microsoft's drivers, and
# VXX.386 (tests/vxd/vxx.c), a driver, must get the same answers.
#   usage: tests/smb/ifscmp.sh OUTDIR [[REDIRECTOR:]CASE...]
# REDIRECTOR: ms (Microsoft's VREDIR.386 on w16's IFSMGR) or w16 (w16's VREDIR,
# as without). CASE: a script, or vxx. IFSCMP_REF=DIR: Microsoft's results are
# kept there and used again (clicmp.sh's CLICMP_REF does). NAME.w16 beside a
# script: what w16's redirector answers where it differs on purpose; it is
# used with that one only. NAME.ifs: what w16's IFSMGR does on purpose.
# NAME.fix: Microsoft's mistakes put right in its result (sed), which w16's does not make.
# W16_DOS=FILE.img: on another DOS (tools/mkhdd.py), MS-DOS 3.30's for example;
# not the vfat ones there. vfatdbl and vfatdblc, only when asked for: a DoubleSpace
# drive (vfatdblc: C: itself, with Windows), on tests/smb/mkdbl.sh's disk.
# Without any: those of the boot-test case ifsmgr.
# IFSCMP_FILES: more of w16's drivers, as ownrun.sh takes files (FILE=PATH).
# One line per case; exit code = failures.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
dir=$root/tests/scripts/smbcli
# (what differs by itself: addresses in DOS's tables, a name's number, the day of
# the run: a file's date from 2020, 5000h in DOS's form, to 2043; the server's are of 1994)
same() {
    # (Microsoft's has no reason for a search that fails on a disk with 32-bit file access)
    case $1 in *vfat*) none='0|3|18' ;; *) none='0|18' ;; esac
    sed -E '/NUL 0: /s/sum [0-9a-f]+//; s/ [0-9]+-[0-9]+-[2-9][0-9] +[0-9]+:[0-9]+[ap]/ today/; /^net 5f81/s/800[1-9]/80../g; /IFS\$HLP\$ at/s/IFS.*//; / 43=.* 50=/s/ (49|4a|4b|4c|4d|4e)=../ \1=../g
        s/ (b|c|1[0-9a-f]|2f|30|31|32|33|34|35|36)=(NUL|..)/ \1=../g; s/ (d|e|f|10)=../ \1=../g; s/^space C.*/space/; /^space/!s/[0-9]+ bytes free/free/
        s/^ftime (.: ok ).*/ftime \1/; s/^(    .* )[5-7][0-9a-f]{7} /\1today /; s/found, sum [0-9a-f]+, then error ('"$none"')/found/; s/ff then error (0|2)$/ff/; /^temp/s/C:.*//; s/^(parameters ok) .*/\1/' "$1"
}
# (and here the clock's seconds, the order of events, which is another when the machine was busy, and what a new request block has left in it)
vxx() { tr -d '\r' < "$1" | grep -a '^VXX' | grep -v '^VXX 21' | sed -E 's/ same time.*//; s/(event [0-9] fired.*) order [0-9]+/\1/; s/( request( in time)?): .* freed/\1 freed/' |
    awk '/event [0-9] fired/ { print | "sort" ; next } { close("sort"); print }' || :; }
if [ "${1:-}" = -one ]; then            # OUTDIR REFDIR CASE
    out=$2 ref=$3 n=${4#*:} red=w16
    case $4 in ms:*) red=ms ;; ref:*) red=ref ;; esac
    # (a DOS session beside Windows: not with KVM, which loses data the BIOS
    # reads from the disk to a page that is not there: ARCHITECTURE.md 12.52)
    case $n in dosvm | dosend | evvm | vfatdos | vfatsmart | vfatraw) export QEMU_ACCEL=tcg CLIRUN_SECS="${CLIRUN_SECS:-480}" ;; esac
    port=$((21000 + $(printf %s "$out$4" | cksum | cut -d' ' -f1) % 11000))
    run() {                             # NAME FILES: a run
        script=$n files=$2 ini=
        # (32-bit file access, as Control Panel sets it up; QEMU's disk is taken unchecked)
        case $n in vfat*)
            ini='386Enh:-PagingFile= 386Enh:-MaxPagingFileSize= 386Enh:Paging=0 386Enh:+device=*int13 386Enh:+device=vfat.386 386Enh:+device=*wdctrl 386Enh:32BitDiskAccess=on 386Enh:WDCtrlDrive0=on'
            export CLIRUN_KEEP=1 ;;
        esac
        case $n in
        nohelp) export OWNRUN_NOHELPER=1 ;;
        # (Microsoft's keeps Windows from starting with these: compared with it as if there were none)
        badtime | badtime1 | badtime2)
            case $1 in *.ref) ;; *.*) case $n in badtime) t=0 ;; badtime1) t=65536 ;; *) t=abc ;; esac; ini="IfsMgr:PRINTBUFTIME=$t" ;; esac ;;
        vfatlazy | vfatlazy1)           # ForceLazyOff; how VFAT is asked to write (VXN.386)
            ini="$ini 386Enh:ForceLazyOff=xc 386Enh:+device=vxn.386 386Enh:VXNFor=486 386Enh:VXNHook=4 386Enh:VXNLimit=400 386Enh:VXNFrom=1 386Enh:VXNTo=C"
            [ "$n" = vfatlazy ] || ini="$ini 386Enh:ForceLazyOn=C"
            files="$files $root/build/dos/VXN.386=WINDOWS/SYSTEM/VXN.386" ;;
        vfatmap) ini="$ini 386Enh:ForceMapper=C" ;;
        evvm) ini='386Enh:+device=vxx.386 386Enh:VXXLog=4' files="$files $root/build/dos/VXX.386=WINDOWS/SYSTEM/VXX.386 $root/build/dos/EVVM.COM" ;;
        vfatsubst | vfatjoin)           # S: is C:\WINDOWS
            mkdir -p "$out/$1.d"
            how='SUBSTIT.COM s'; [ "$n" = vfatsubst ] || how='SUBSTIT.COM j'
            printf '%s\r\n' "C:\\$how" 'PATH C:\WINDOWS' 'CD \WINDOWS' 'WIN /3' 'C:\POWEROFF.COM' > "$out/$1.d/H.BAT"
            files="$files $root/build/dos/SUBSTIT.COM $out/$1.d/H.BAT"
            export OWNRUN_PRE='CALL C:\H.BAT' ;;
        vfatown)                        # C: has a driver of its own, as with a disk compressor
            mkdir -p "$out/$1.d"
            printf '%s\r\n' 'C:\OWNBLK.COM' 'PATH C:\WINDOWS' 'CD \WINDOWS' 'WIN /3' 'C:\OWNBLK.COM >> C:\SMBCLI.OUT' 'C:\POWEROFF.COM' > "$out/$1.d/H.BAT"
            files="$files $root/build/dos/OWNBLK.COM $out/$1.d/H.BAT"
            export OWNRUN_PRE='CALL C:\H.BAT' ;;
        vfatdbl)                        # a DoubleSpace drive H: (W16_DOS: tests/smb/mkdbl.sh's disk): what DOS finds on it afterwards
            mkdir -p "$out/$1.d"
            printf '%s\r\n' 'PATH C:\WINDOWS;C:\DOS' 'CD \WINDOWS' 'WIN /3' 'C:\NETDOS same C:\TWO.DAT H:\DEEP\THREE.DAT > C:\SMBCLI.OUT' \
                'SCANFIX H: /CHECKONLY > NUL' 'IF ERRORLEVEL 1 ECHO H: damaged >> C:\SMBCLI.OUT' \
                'IF NOT ERRORLEVEL 1 ECHO H: sound >> C:\SMBCLI.OUT' 'DBLSPACE /LIST >> C:\SMBCLI.OUT' 'C:\POWEROFF.COM' > "$out/$1.d/H.BAT"
            files="$files $root/build/dos/NETDOS.EXE $out/$1.d/H.BAT"
            # (no CALL: with one, Windows with 32-bit file access quits at its start there, Microsoft's too)
            export OWNRUN_PRE='C:\H.BAT' OWNRUN_QEMU='-rtc base=1993-09-01T12:00:00' ;;
        vfatdblc)                       # the same disk, all of it put on the DoubleSpace drive first, which is C: after a restart (DBLSPACE.000)
            mkdir -p "$out/$1.d"
            printf '%s\r\n' '@ECHO OFF' 'PATH C:\DOS' 'IF EXIST C:\NOW GOTO NOW' 'ECHO x > H:\NOW' 'C:\WINDOWS\SMARTDRV.EXE C+ 8192 > NUL' 'XCOPY C:\*.* H:\ /S /E > NUL' \
                'C:\WINDOWS\SMARTDRV.EXE /C > NUL' 'DBLSPACE /UNMOUNT H:' 'ATTRIB -R -S -H C:\DBLSPACE.*' 'REN C:\DBLSPACE.001 DBLSPACE.000' 'COPY C:\C.INI C:\DBLSPACE.INI' \
                'ATTRIB +R +S +H C:\DBLSPACE.*' 'C:\WINDOWS\SMARTDRV.EXE /C > NUL' 'C:\AGAIN.COM' ':NOW' 'PATH C:\WINDOWS;C:\DOS' 'CD \WINDOWS' 'WIN /3' \
                'C:\NETDOS same C:\TWO.DAT H:\DEEP\THREE.DAT > C:\SMBCLI.OUT' 'SCANFIX C: /CHECKONLY > NUL' \
                'IF ERRORLEVEL 1 ECHO H: damaged >> C:\SMBCLI.OUT' 'IF NOT ERRORLEVEL 1 ECHO H: sound >> C:\SMBCLI.OUT' \
                'DBLSPACE /LIST >> C:\SMBCLI.OUT' 'COPY C:\SMBCLI.OUT H:\ > NUL' 'COPY C:\SMBCLI.LOG H:\ > NUL' 'C:\POWEROFF.COM' |
                sed 's/ECHO H: /ECHO C: /' > "$out/$1.d/H.BAT"
            printf '%s\r\n' MaxRemovableDrives=2 FirstDrive=D LastDrive=H MaxFileFragments=200 ActivateDrive=H,C0 > "$out/$1.d/C.INI"
            printf '\352\000\000\377\377' > "$out/$1.d/AGAIN.COM"       # (a jump to FFFF:0000)
            files="$files $root/build/dos/NETDOS.EXE $out/$1.d/H.BAT $out/$1.d/C.INI $out/$1.d/AGAIN.COM"
            ini="$ini 386Enh:DisableVFATWarning=TRUE"
            export OWNRUN_PRE='C:\H.BAT' OWNRUN_QEMU='-rtc base=1993-09-01T12:00:00 -action reboot=reset' CLIRUN_SECS="${CLIRUN_SECS:-300}" ;;
        vfatsmart)                      # SMARTDRV loaded: what it says before, in and after Windows
            mkdir -p "$out/$1.d"
            printf '%s\r\n' 'C:\WINDOWS\SMARTDRV.EXE C+ > NUL' 'ECHO before Windows > C:\ST.TXT' 'TYPE C:\ST.TXT > NUL' \
                'C:\SMARTST > C:\S1.TXT' 'PATH C:\WINDOWS' 'CD \WINDOWS' 'WIN /3' 'TYPE C:\S1.TXT >> C:\SMBCLI.OUT' \
                'C:\SMARTST >> C:\SMBCLI.OUT' 'TYPE C:\ST.TXT >> C:\SMBCLI.OUT' 'C:\WINDOWS\SMARTDRV.EXE /C > NUL' \
                'C:\POWEROFF.COM' > "$out/$1.d/H.BAT"
            files="$files $root/build/dos/SMARTST.COM $out/$1.d/H.BAT"
            export OWNRUN_PRE='CALL C:\H.BAT' ;;
        vfatopen | vfatread)
            mkdir -p "$out/$1.d"
            how=w; [ "$n" = vfatopen ] || how=r
            printf 'C:\\HOLDER.COM %s\r\nPATH C:\\WINDOWS\r\nCD \\WINDOWS\r\nWIN /3\r\nC:\\POWEROFF.COM\r\n' $how > "$out/$1.d/H.BAT"
            files="$files $root/build/dos/HOLDER.COM $out/$1.d/H.BAT"
            export OWNRUN_PRE='CALL C:\H.BAT' ;;
        inidrv) ini='network:M:=\\W16HOST\DATA network:N:=\\NOSUCH\DATA' ;;
        badhelp) files="$files $root/build/dos/BADHLP.SYS=WINDOWS/IFSHLP.SYS" ;;
        vfatraw) files="$files $root/build/dos/RAWDISK.COM" ;;
        vfatpt | vfatfs | vfatfs1)      # a second hard disk, a primary partition and one in an extended one
            ini="$ini 386Enh:WDCtrlDrive1=on"
            first=${n#vfat*fs}
            case $n in vfatfs*)         # (that one another file system's)
                files="$files $root/build/dos/VXFS.386=WINDOWS/SYSTEM/VXFS.386"
                ini="$ini 386Enh:+device=vxfs.386 386Enh:VXFSStart=62559 386Enh:VXFSFirst=${first:-0}" ;;
            esac
            mkdir -p "$out/$1.d"
            rm -f "$out/$1.d/disk2.img"
            truncate -s 64512000 "$out/$1.d/disk2.img"
            python3 -I - "$out/$1.d/disk2.img" << 'END'
import struct, sys
def entry(kind, first, sectors, base=0):        # (DOS goes by the cylinders of the BIOS: 16 heads, 63 sectors)
    chs = lambda s: bytes([s // 63 % 16, s % 63 + 1 | s // 1008 >> 2 & 0xC0, s // 1008 & 0xFF])
    return b'\0' + chs(first) + bytes([kind]) + chs(first + sectors - 1) + struct.pack('<II', first - base, sectors)
f = open(sys.argv[1], 'r+b')
half = 62 * 1008
for at, table in (0, entry(6, 63, half - 63) + entry(5, half, half)), (half, entry(6, half + 63, half - 63, half)):
    f.seek(at * 512 + 446)
    f.write(table.ljust(64, b'\0') + b'\x55\xAA')
END
            mkfs.fat -F 16 -a -R 1 -g 16/63 -h 63 --offset 63 -i 12345678 -n FIRST "$out/$1.d/disk2.img" 31216 > /dev/null 2>&1
            printf 'MSDOS4.0' | dd of="$out/$1.d/disk2.img" bs=1 seek=$((63 * 512 + 3)) conv=notrunc 2> /dev/null   # (DOS believes only its own name)
            mkfs.fat -F 16 -a -R 1 -g 16/63 -h 63 --offset 62559 -i 12345679 -n SECOND "$out/$1.d/disk2.img" 31216 > /dev/null 2>&1
            printf 'MSDOS4.0' | dd of="$out/$1.d/disk2.img" bs=1 seek=$((62559 * 512 + 3)) conv=notrunc 2> /dev/null   # (DOS believes only its own name)
            export OWNRUN_QEMU="-drive file=$out/$1.d/disk2.img,format=raw,if=ide,index=1" ;;
        vfatfd)                         # a floppy disk
            mkdir -p "$out/$1.d"
            rm -f "$out/$1.d/disk2.img"
            mkfs.fat -C -i 12345678 -n FLOPPY "$out/$1.d/disk2.img" 1440 > /dev/null 2>&1
            export OWNRUN_QEMU="-drive file=$out/$1.d/disk2.img,format=raw,if=floppy,index=0" ;;
        vfat2)                          # a second hard disk
            ini="$ini 386Enh:WDCtrlDrive1=on"
            mkdir -p "$out/$1.d"
            rm -f "$out/$1.d/disk2.img"
            truncate -s 64512000 "$out/$1.d/disk2.img"
            printf 'label: dos\nstart=63, type=6\n' | sfdisk -q "$out/$1.d/disk2.img" > /dev/null
            mkfs.fat -F 16 -a -R 1 -g 16/63 -h 63 --offset 63 -i 12345678 -n SECOND "$out/$1.d/disk2.img" 62968 > /dev/null 2>&1
            printf 'MSDOS4.0' | dd of="$out/$1.d/disk2.img" bs=1 seek=$((63 * 512 + 3)) conv=notrunc 2> /dev/null   # (DOS believes only its own name)
            export OWNRUN_QEMU="-drive file=$out/$1.d/disk2.img,format=raw,if=ide,index=1" ;;
        esac
        if [ "$n" = vxx ]; then
            script=small ini='386Enh:+device=vxx.386' files="$files $root/build/dos/VXX.386=WINDOWS/SYSTEM/VXX.386"
        fi
        [ "$n" != svcs ] || ini='386Enh:+device=vxx.386 386Enh:VXXLog=4' files="$files $root/build/dos/VXX.386=WINDOWS/SYSTEM/VXX.386"
        CLIRUN_SECS=${CLIRUN_SECS:-110} CLIRUN_PORT=$port CLIRUN_FILES=$files CLIRUN_SYSINI=$ini "$root/tests/smb/clirun.sh" "$out/$1" "$script" > "$out/$1.txt" 2>&1 || :
        [ "$n" != vxx ] || vxx "$out/$1/run/com1.txt" > "$out/$1/SMBCLI.LOG"
        # (whose driver DOS used for the disk)
        [ "$n" != vfatown ] || tr -d '\r' < "$out/$1/run/SMBCLI.OUT" | grep '^C: ' >> "$out/$1/SMBCLI.LOG" || :
        case $n in vfatdbl*) tr -d '\r' < "$out/$1/run/SMBCLI.OUT" | grep -E 'same|different|^no |^[CH]: |Compressed' | sed 's/ [0-9.]* MB//g' >> "$out/$1/SMBCLI.LOG" || : ;; esac
        # (the machine's disk afterwards)
        case $n in vfat*)
            tail -c +32257 "$out/$1/run/hdd.img" > "$out/$1/disk"
            if fsck.fat -n "$out/$1/disk" > "$out/$1/fsck.txt" 2>&1; then echo "disk sound"; else echo "disk damaged"; fi >> "$out/$1/SMBCLI.LOG"
            case $n in vfat2) at=63 ;; vfatpt | vfatfs*) at="63 62559" ;; vfatfd) at=0 ;; *) at= ;; esac
            for s in $at; do            # the other disk's file systems
                dd if="$out/$1.d/disk2.img" of="$out/$1/disk" bs=512 skip="$s" 2> /dev/null
                if fsck.fat -n "$out/$1/disk" >> "$out/$1/fsck.txt" 2>&1; then echo "file system at $s sound"; else echo "file system at $s damaged"; fi >> "$out/$1/SMBCLI.LOG"
            done
            rm -rf "$out/$1/disk" "$out/$1.d" "$out/$1/run/hdd.img" "$out/$1/run/tree" ;;
        esac
        case $n in vfatfs*) tr -d '\r' < "$out/$1/run/com1.txt" | grep -a '^VXFS' >> "$out/$1/SMBCLI.LOG" || : ;; esac
        # (what the driver saw: not what is left in registers, and only how the services end)
        [ "$n" != svcs ] || tr -d '\r' < "$out/$1/run/com1.txt" | grep -aE '^VXX (2[abcd] |0c|drive|own|handler [01])' |
            sed -E 's/ ret [0-9a-f]+//; s/(handler . ).*( ax ....)/\1\2/; s/ (rh|fh|vol|8c|provider) [^ ]+//g; s/ path .*//; s/ (flags|options) [^ ]+//g' | uniq >> "$out/$1/SMBCLI.LOG" || :
        # (the options, +18h of the request, of each write; how many there were is another matter)
        case $n in vfatlazy*) tr -d '\r' < "$out/$1/run/com1.txt" | awk '/^VXN call .* svc F0000201 /{ w[$3] = 1 }
            /^VXN mem .* in block / && $3 in w { print "write options " substr($7, 49, 4) }' | sort -u >> "$out/$1/SMBCLI.LOG" ;; esac
        [ "$n" != evvm ] || tr -d '\r' < "$out/$1/run/com1.txt" | grep -a '^VXX where' | sed -E 's/(event [3-7] runs in) ../\1 any/' | sort >> "$out/$1/SMBCLI.LOG" || :
        # (what became of the file when its virtual machine ended: the server
        # knows; a file that was only read may be closed there before or after)
        [ "$n" != dosend ] || grep -o ': close .*' "$out/$1/srv.log" | sort >> "$out/$1/SMBCLI.LOG" || :
    }
    if [ $red = ref ]; then             # Microsoft's result, if it is not there
        [ "$n" != vfatfs ] || exit 0   # (its IFSMGR stops when one file system refuses a disk and another takes it)
        [ ! -s "$ref/$n.log" ] || [ "$dir/$n.txt" -nt "$ref/$n.log" ] || exit 0
        run "$n.ref" ""
        rm -f "$ref/$n.log"
        grep -q 'did not end' "$out/$n.ref.txt" || cp "$out/$n.ref/SMBCLI.LOG" "$ref/$n.log" 2>/dev/null || :
        exit 0
    fi
    files="$root/build/win386/IFSMGR.386=WINDOWS/SYSTEM/IFSMGR.386 ${IFSCMP_FILES:-}"
    [ $red = ms ] || files="$files $root/build/win386/VREDIR.386=WINDOWS/SYSTEM/VREDIR.386"
    run "$n.$red" "$files"
    touch "$out/$n.$red/SMBCLI.LOG" "$ref/$n.log"
    grep 'did not end' "$out/$n.$red.txt" >> "$out/$n.$red/SMBCLI.LOG" || :
    want=$ref/$n.log
    [ $red = ms ] || [ ! -f "$dir/$n.w16" ] || want=$dir/$n.w16
    [ ! -f "$dir/$n.ifs" ] || want=$dir/$n.ifs
    same "$want" > "$out/$n.$red.want"
    [ ! -f "$dir/$n.fix" ] || sed -E -i -f "$dir/$n.fix" "$out/$n.$red.want"
    same "$out/$n.$red/SMBCLI.LOG" > "$out/$n.$red.got"
    # (what w16's does on purpose was recorded on MS-DOS 4.00: another DOS has its tables elsewhere, 3.30 shorter ones)
    case ${W16_DOS:-}$want in *.img*.ifs) sed -E -i '/ 43=/{s/ (45|46|47|48|54|55)=../ \1=../g; s/( 50=..).*/\1/}' "$out/$n.$red.want" "$out/$n.$red.got" ;; esac
    # (Windows for Workgroups stops during its start now and then, with Microsoft's drivers alone, too: said, not hidden)
    again=$(grep -c 'did not start' "$out/$n.$red.txt" || :)
    [ "$again" = 0 ] && again= || again=" ($again starts failed)"
    if grep -q ' not done$' "$want"; then echo "FAIL $4: the DOS session did not run ($want)"
    elif [ "$(wc -l < "$want")" -lt 3 ]; then echo "FAIL $4: no result of Microsoft's ($out/$n.ref.txt)"
    elif diff "$out/$n.$red.want" "$out/$n.$red.got" > "$out/$n.$red.diff"; then echo "ok   $4: $(wc -l < "$want") lines the same$again"
    else echo "FAIL $4: $(grep -c '^[<>]' "$out/$n.$red.diff") lines differ ($out/$n.$red.diff)$again"; fi
    exit 0
fi
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
if [ $# = 0 ]; then
    for n in conn files dirs share mslot pipes print lost ifs ifs2 ifs3 ifs4 rap uinfo svcs vfat vfat2 vfatpt vfatfs vfatfs1 vfatfd vfatopen vfatread vfatsmart vfatlazy vfatlazy1 vfatmap vfatsubst vfatjoin vfatown vfatraw nohelp badhelp badtime badtime1 badtime2 inidrv vfatdos dosvm dosend evvm; do
        # (Microsoft's own Windows does not start with that driver on MS-DOS 3.30 and 5.00)
        case ${W16_DOS:-}:$n in *.img:badhelp) continue ;; esac
        set -- "$@" "ms:$n" "w16:$n"
    done
    set -- "$@" w16:vxx
fi
ref=${IFSCMP_REF:-$out/ref}; mkdir -p "$ref"; ref=$(cd "$ref" && pwd)
"$root/tests/mk.sh" build/win386/IFSMGR.386 build/win386/VREDIR.386 build/dos/SMBCLI.EXE build/dos/VXX.386 build/dos/VXFS.386 build/dos/RAWDISK.COM build/dos/BADHLP.SYS build/dos/HOLDER.COM build/dos/SMARTST.COM build/dos/EVVM.COM build/dos/VXN.386 build/dos/SUBSTIT.COM build/dos/OWNBLK.COM build/dos/NETDOS.EXE > /dev/null
# (a machine each, idle most of the time)
jobs() { n=$(($(nproc) / 3)); [ "$n" -ge 4 ] || n=4; [ "$n" -le 12 ] || n=12; echo "$n"; }
# (Microsoft's first: two cases want the same one)
for c; do echo "ref:${c#*:}"; done | sort -u | xargs -P "${IFSCMP_JOBS:-$(jobs)}" -I '{}' "$0" -one "$out" "$ref" '{}'
printf '%s\n' "$@" | xargs -P "${IFSCMP_JOBS:-$(jobs)}" -I '{}' "$0" -one "$out" "$ref" '{}' | tee "$out/result.txt"
exit "$(grep -c '^FAIL' "$out/result.txt")"
