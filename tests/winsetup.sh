#!/bin/sh
# winsetup.sh - w16's Setup at work: CSP.EXE (tests/apps/csp.c) starts it
# on w16's install tree under QEMU, chooses in its menu and boxes by a
# script, and what is on the disk afterwards is looked at.
#   usage: tests/winsetup.sh OUTDIR SCRIPT FILE...
#          tests/winsetup.sh OUTDIR check
# check: every script of tests/scripts/winsetup, what the program saw
# against SCRIPT.want beside it and what Setup wrote; one line per script,
# exit code = failures. WINSETUP_UPDATE=1 makes the .want files anew.
# SCRIPT: a file of tests/scripts/winsetup. FILE: files of the disk to be
# copied to OUTDIR/files afterwards (W16/SYSTEM.INI). WINSETUP_EXTRA: more
# files for C:\, as tools/mkhdd.py takes them. Output: CSP.LOG, run/.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
out=$1 script=$2; shift 2
if [ "$script" = check ]; then
    rm -rf "$out"; mkdir -p "$out/x"; out=$(cd "$out" && pwd) x=$out/x fails=0
    make -s -C "$root" build/dos/CSP.EXE build/dos/CCP.EXE install-tree > /dev/null
    # an OEM's disk with a mouse driver (w16's own), DOS programs that end at once
    printf '[disks]\r\n1 = .,"OEM Mouse driver disk #1"\r\n[pointing.device]\r\noemmouse = 1:oemmouse.drv,"OEM Mouse driver",*vmd,oemmore\r\n[oemmore]\r\n1:oemhelp.txt,0:,win.ini,oemmouse,,"Speed=3"\r\n' > "$x/OEMSETUP.INF"
    cp "$root/build/dos/MOUSE.DRV" "$x/OEMMOUSE.DRV"; echo help > "$x/OEMHELP.TXT"
    printf '\270\000\114\315\041' > "$x/EDIT.COM"; cp "$x/EDIT.COM" "$x/ODD.COM"
    W=$root/build/w16
    "$0" "$out/look" look > "$out/look.txt" 2>&1 &
    WINSETUP_EXTRA="$x/OEMSETUP.INF=OEM/OEMSETUP.INF $x/OEMMOUSE.DRV=OEM/OEMMOUSE.DRV $x/OEMHELP.TXT=OEM/OEMHELP.TXT" \
        "$0" "$out/settings" settings W16/SYSTEM.INI W16/WIN.INI W16/OEMHELP.TXT > "$out/settings.txt" 2>&1 &
    WINSETUP_EXTRA="$W/KLONDIKE.EXE=SRC/KLONDIKE.EXE $W/CARDS.DLL=SRC/CARDS.DLL $W/REVERSI.EXE=SRC/REVERSI.EXE" \
        "$0" "$out/comps" comps W16/GAMES.GRP > "$out/comps.txt" 2>&1 &
    WINSETUP_EXTRA="$x/EDIT.COM=DOSP/EDIT.COM $x/ODD.COM=DOSP/ODD.COM $root/build/dos/CCP.EXE=WAPP/CCP.EXE" \
        "$0" "$out/apps" apps W16/EDIT.PIF W16/ODD.PIF W16/PROGMAN.INI W16/APPLICAT.GRP > "$out/apps.txt" 2>&1 &
    WINSETUP_SYSINI="boot:SetupState=1" \
        "$0" "$out/first" first CONFIG.SYS AUTOEXEC.BAT CONFIG.OLD AUTOEXEC.OLD W16/WIN.INI W16/SYSTEM.INI > "$out/first.txt" 2>&1 &
    wait
    # in the file: is the text there?
    has() { grep -a -q -i -- "$2" "$out/$s/files/$1" 2>/dev/null || echo "no \"$2\" in $1"; }
    for s in look settings comps apps first; do
        # (numbers that vary: sizes, memory, the disk's)
        sed -E 's/Static [0-9,]+( KB Free| %? ?Free|% Free)? @/Static N @/; s/([A-Z]:.*\.(EXE|DLL|DRV): )[0-9]+ .*/\1there/' "$out/$s/CSP.LOG" > "$out/$s.got" 2>/dev/null || :
        w=$root/tests/scripts/winsetup/$s.want
        [ -z "${WINSETUP_UPDATE:-}" ] || cp "$out/$s.got" "$w"
        r=
        case $s in
        settings) r=$(has SYSTEM.INI '^display.drv=svga.drv'; has SYSTEM.INI '^Width=800'; has SYSTEM.INI '^type=3'
                      has SYSTEM.INI '^mouse.drv=oemmouse.drv'; has WIN.INI '^Speed=3'; has OEMHELP.TXT help) ;;
        apps) r=$(has EDIT.PIF 'DOSP.EDIT.COM'; has ODD.PIF 'DOSP.ODD.COM'; has APPLICAT.GRP 'MS-DOS Editor'; has APPLICAT.GRP 'WAPP.CCP.EXE') ;;
        comps) r=$(has GAMES.GRP Reversi) ;;
        first) r=$(has CONFIG.SYS '^STACKS=9,256'; has AUTOEXEC.BAT '^SET TEMP=C:.W16.TEMP'; has CONFIG.OLD '^FILES'; has AUTOEXEC.OLD '^PATH'
                   has WIN.INI '^DefName=A Name'; ! grep -qi SetupState "$out/$s/files/SYSTEM.INI" || echo "SetupState stayed") ;;
        esac
        if ! diff "$w" "$out/$s.got" > "$out/$s.diff"; then r="$(grep -c '^[<>]' "$out/$s.diff") lines differ ($out/$s.diff) $r"; fi
        if [ -z "$r" ]; then echo "ok   $s: $(wc -l < "$out/$s.got") lines"; else echo "FAIL $s: $r" | tr '\n' ' '; echo; fails=$((fails + 1)); fi
    done
    exit $fails
fi
case $script in */*) ;; *) script=$root/tests/scripts/winsetup/$script.txt ;; esac
rm -rf "$out"; mkdir -p "$out/files"; out=$(cd "$out" && pwd)
make -s -C "$root" build/dos/CSP.EXE >/dev/null
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
sed 's/$/\r/' "$script" > "$tmp/CSP.TXT"
# shellcheck disable=SC2086
OWNRUN_SECS=${WINSETUP_SECS:-120} OWNRUN_SYSINI="${WINSETUP_SYSINI:-}" \
    "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/CSP.EXE" -- "$tmp/CSP.TXT" ${WINSETUP_EXTRA:-} > "$out/run.txt" 2>&1 || true
tr -d '\r' < "$out/run/CSP.LOG" > "$out/CSP.LOG" 2>/dev/null || true
for f; do MTOOLS_SKIP_CHECK=1 mcopy -n -i "$out/run/hdd.img@@32256" "::/$f" "$out/files/" 2>/dev/null || echo "winsetup: no $f"; done
rm -rf "$out/run/tree"
[ -n "${WINSETUP_KEEP:-}" ] || rm -f "$out/run/hdd.img"
if grep -q 'still running' "$out/run.txt"; then echo "winsetup: Windows did not end ($out/run/screen.ppm)"; exit 1; fi
