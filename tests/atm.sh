#!/bin/sh
# Adobe Type Manager 3.0 on w16's install tree and on Windows 3.1 (386
# Enhanced mode, DOSBox-X), and Acrobat Reader 2.0 with it.
#
#   usage: tests/atm.sh [-o OUTDIR] [install] [acro] [reader]
#
#   install  the installer (INSTALL.EXE) run from C:\INSTALL\ATM\DISK1 with
#            the second disk's files in C:\INSTALL\ATM\DISK2 (keys:
#            tests/scripts/input/atminst.txt), Windows restarted with ATM
#            and ended. Both sides must leave SYSTEM.INI's system.drv=
#            atmsys.drv and atm.system.drv=system.drv, the same files
#            under C:\PSFONTS (names and sizes), the same ATM.INI and
#            ATMSYS.DRV and ATM16/ATM32 in the system directory; w16 must
#            restart Windows (code 0042) and end it without an exception.
#            Before the fixes the installer stopped at once with "The
#            Installer Configuration file is missing the following entry:
#            ':*'" (KERNEL's lstrcpy, TK84) and ATM.INI named the font
#            files in capitals (USER's LB_DIR, US42)
#   acro     Acrobat Reader 2.0 (from $W16_ACROREAD_DIR, as tests/acroread.sh
#            takes it) started from File > Run with its HELP\HELP_R.PDF on
#            the drive each side's install left, with Reader's own ATM
#            fonts added (the Multiple Master faces it needs: the
#            ZX______, ZY______ and ZD______ .PFB files in
#            $W16_ACROREAD_DIR/FONTS and their .PFM and .MMM files in
#            FONTS/PFM, put in the Windows directory and listed in
#            ATM.INI's [Fonts] and [MMFonts] as Reader's Setup does).
#            Both sides must show the document (3.1's links, red text in
#            a Type 1 face that ATM draws, in the document pane), and the
#            document pane, 490x380+148+70 (the page, the vertical
#            scroll bar), must be the same pixel for pixel but for the
#            pointer's square in the screen's middle (OUTDIR/acro-cmp.png
#            has the two screens side by side, acro-diff.png the pane's
#            differences). Then Alt+F4
#            closes Reader and Alt+F4 and Return end Windows: both sides
#            must end Windows, w16 without an exception and with code
#            0000 (Reader's document window faulted in its window
#            procedure as it was destroyed: USER sent each child
#            WM_NCDESTROY right after its WM_DESTROY, US44). Before
#            ATM's interoperability interface (ARCHITECTURE.md 11.13:
#            LoadModule's and CreateDC's entries, the first instructions
#            of the GDI functions it hooks) Reader said "Adobe Type
#            Manager was not found." on w16; then its page sat 9 pixels
#            lower and to the right without its vertical scroll bar and
#            status bar (USER's WM_NCCALCSIZE, US45), its text was
#            TrueType's, not ATM's (GDI's device fonts), and coloured
#            text lost runs of letters (VGA.DRV's BitBlt)
#   reader   Acrobat Reader 2.0's own private ATM 3.01, as Reader's Setup
#            installs it, without ATM 3.0: $W16_ACROATM_DIR (default
#            ~/Downloads/acroatm) holds what Setup left on the drive,
#            ACROREAD\ (Reader, its HELP\HELP_R.PDF) and the Windows
#            directory's files in a directory of any name (W16 or
#            WINDOWS: the one with ATM.INI, Version=3.01, Private=On,
#            and SYSTEM\ATMSYS.DRV and ATM32.NDL, the fonts and PFM\,
#            ACROREAD.INI); ATM.INI's paths are made each side's, and
#            SYSTEM.INI gets Setup's system.drv=atmsys.drv and
#            atm.system.drv=system.drv. Reader started, closed and
#            Windows ended as in acro; its document is compared by its
#            red link text's pixels (w16 within 10% of 3.1): with no
#            Times or Helvetica Type 1 face Reader draws them with
#            Multiple Master instances taken from the TrueType faces
#            they map to, w16's own on w16 (OUTDIR/reader-cmp.png,
#            reader-diff.png). Before w16's GDI
#            exports had the frame ATM 3.01 decodes and moves
#            (ARCHITECTURE.md 11.13:
#            mov bp,sp as 8B EC, no AX load after it) it said "Cannot
#            install ATM system hooks." on w16; with the first alone w16
#            faulted in Escape called through ATM's copy of its frame
#
# The disks are never in the repository: $W16_ATM_DIR (default
# ~/Downloads/atm) must hold DISK1.IMG and DISK2.IMG, the two 1.44 MB
# disk images; their files are taken out with mtools' mcopy. Install
# and acro are skipped without them (acro without Reader too), reader
# without its set. Prints "ok", "xfail", "FAIL" or "skip" lines;
# OUTDIR/install-ref and install-w16 (inputrun.sh's, the drives),
# acro-ref and acro-w16, reader-ref and reader-w16.
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/.." && pwd)
out=
while getopts o: opt; do
    case $opt in
    o) out=$OPTARG ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
parts=${*:-install acro reader}
atm=${W16_ATM_DIR:-$HOME/Downloads/atm}
acro=${W16_ACROREAD_DIR:-$HOME/Downloads/acroread}
rset=${W16_ACROATM_DIR:-$HOME/Downloads/acroatm}
if [ ! -f "$atm/DISK1.IMG" ] || [ ! -f "$atm/DISK2.IMG" ]; then
    # (reader needs no disks)
    np=
    for p in $parts; do case $p in install|acro) ;; *) np="$np $p" ;; esac; done
    if [ -z "$np" ] || [ ! -f "$rset/ACROREAD/ACROREAD.EXE" ]; then
        echo "skip atm: no Adobe Type Manager disk images at $atm (W16_ATM_DIR)"
        exit 0
    fi
    # shellcheck disable=SC2086
    [ "$np" = "$(printf ' %s' $parts)" ] ||
        echo "skip atm install: no Adobe Type Manager disk images at $atm (W16_ATM_DIR)"
    parts=$np
fi
[ -n "$out" ] || out=$(mktemp -d "${TMPDIR:-/tmp}/atm.XXXXXX")
mkdir -p "$out"
out=$(cd "$out" && pwd)
export INPUTRUN_KEYDELAY=${INPUTRUN_KEYDELAY:-150}
rc=0

# the disks' files, for C:\INSTALL\ATM\DISKn
rm -rf "$out/disks"
[ ! -f "$atm/DISK1.IMG" ] || for d in 1 2; do
    mkdir -p "$out/disks/DISK$d"
    mcopy -s -n -i "$atm/DISK$d.IMG" '::*' "$out/disks/DISK$d/" > /dev/null
done
# -f options for every file under DIR at C:\PREFIX (paths without blanks)
files() {
    (cd "$1" && find . -type f) | sed 's|^\./||' | while read -r f; do
        printf ' -f %s=%s/%s' "$1/$f" "$2" "$(printf '%s' "$f" | tr a-z A-Z)"
    done
}
side() { [ "$1" = ref ] && echo "-r -3" || echo "-T $root/build/w16 -3"; }
windir() { [ "$1" = ref ] && echo WINDOWS || echo W16; }
# Reader's document on both sides (part P, the ATM named N): both must
# show it (3.1's links, red text in its Type 1 face drawn through ATM),
# and the document pane (the page, its outline-pane edge, the vertical
# scroll bar) must be the same pixel for pixel: no w16 artwork in it; the
# status bar's and the captions' text is in w16's own fonts. With
# Reader's own ATM (part reader, no Times or Helvetica among its Type 1
# faces) Reader takes the Multiple Master instances it draws them with
# from the TrueType fonts Times New Roman, Arial and Helvetica map to
# (w16's own faces, Microsoft's on 3.1), so its text there differs
# slightly in weight and width: the red link text's pixels are counted
# instead (w16 within 10% of 3.1). Then Reader closed and Windows ended
# on both, w16 without a fault
pane=490x380+148+70
red() { convert "$1" -crop $pane +repage -fill white +opaque red \
            -fill black -opaque red -negate -format '%[fx:round(w*h*mean)]' info: 2>/dev/null ||
            echo 0; }
document() {
    a=$out/$1-ref/01-reader.png b=$out/$1-w16/01-reader.png
    if [ ! -f "$a" ] || [ ! -f "$b" ]; then echo "FAIL atm $1: no screens ($out/$1-ref, $1-w16)"; rc=1
    elif grep -q '^w16: exception' "$out/$1-w16/work/c/OUT.TXT" 2>/dev/null; then
        echo "FAIL atm $1: $(grep -m1 '^w16: exception' "$out/$1-w16/work/c/OUT.TXT")"; rc=1
    elif ! grep -q '^Windows ended' "$out/$1-ref/input.log" 2>/dev/null; then
        echo "FAIL atm $1: Windows 3.1 did not end after Reader was closed ($out/$1-ref)"; rc=1
    elif ! grep -q '^Windows ended' "$out/$1-w16/input.log" 2>/dev/null ||
         ! grep -q '^w16: back to DOS, code 0000' "$out/$1-w16/work/c/OUT.TXT" 2>/dev/null; then
        echo "FAIL atm $1: Reader closed and Windows ended on 3.1, not on w16 ($out/$1-w16, 02-closed.png)"; rc=1
    else
        convert "$a" "$b" +append "$out/$1-cmp.png" 2>/dev/null || :
        ra=$(red "$a")
        # (the pointer masked: it stays where DOSBox-X put it, the screen's
        # middle, on the page; real mouse motion does not reach the guest
        # there, TESTING.md)
        for s in ref w16; do
            convert "$out/$1-$s/01-reader.png" -fill black -draw 'rectangle 296,216 343,263' \
                -crop $pane +repage "$out/$1-$s-pane.png" 2>/dev/null || :
        done
        nd=$(compare -metric AE "$out/$1-ref-pane.png" "$out/$1-w16-pane.png" null: 2>&1 | sed 's/ .*//') || :
        compare "$out/$1-ref-pane.png" "$out/$1-w16-pane.png" "$out/$1-diff.png" 2>/dev/null || :
        rb=$(red "$b")
        if [ "$ra" -lt 1000 ]; then
            echo "FAIL atm $1: 3.1 shows no document ($a)"; rc=1
        elif [ "$1" = reader ]; then
            if [ $((rb * 10)) -lt $((ra * 9)) ] || [ $((rb * 10)) -gt $((ra * 11)) ]; then
                echo "FAIL atm $1: Reader shows no document through $2 on w16 ($rb red pixels of link text, 3.1 $ra; $out/$1-cmp.png)"; rc=1
            else
                echo "ok   atm $1: Acrobat Reader 2.0 shows its help document through $2 as on 3.1 ($rb red pixels of link text, 3.1 $ra; the pane ${nd:-?} pixels off, $out/$1-diff.png), closes, Windows ends"
            fi
        elif [ "$nd" != 0 ]; then
            echo "FAIL atm $1: Reader's document pane differs from 3.1's in ${nd:-?} pixels ($out/$1-diff.png, $out/$1-cmp.png)"; rc=1
        else
            echo "ok   atm $1: Acrobat Reader 2.0 shows its help document through $2 as on 3.1, the document pane pixel for pixel ($ra red pixels of link text; $out/$1-cmp.png), closes, Windows ends"
        fi
    fi
}

for p in $parts; do
case $p in
install)
    for s in ref w16; do
        rm -rf "$out/install-$s"
        # shellcheck disable=SC2046
        timeout 2400 "$root/tests/inputrun.sh" -s -b 150 -t 1800 \
            "$root/tests/scripts/input/atminst.txt" "$out/install-$s" -p 386 -c "WIN /3 /B" \
            $(side $s) $(files "$out/disks" INSTALL/ATM) > "$out/install-$s.txt" 2>&1 &
    done
    wait
    r=ok
    for s in ref w16; do
        c=$out/install-$s/work/c w=$(windir $s)
        tr -d '\r' < "$c/$w/SYSTEM.INI" > "$out/install-$s.sysini" 2>/dev/null || :
        grep -qix 'system.drv=atmsys.drv' "$out/install-$s.sysini" &&
            grep -qix 'atm.system.drv=system.drv' "$out/install-$s.sysini" ||
            { r="$s: SYSTEM.INI has no system.drv=atmsys.drv ($c/$w/SYSTEM.INI)"; break; }
        # (ATMFONTS.QLC, ATM's font list, is written by ATM when it runs:
        # on 3.1 after the restart, not on w16, see acro)
        (cd "$c/PSFONTS" 2>/dev/null && find . -type f ! -iname ATMFONTS.QLC -printf '%s %p\n' | sort -k2) > "$out/install-$s.fonts"
        # (ATM16.NDL and ATM32.NDL become .DLL when ATM first runs: on 3.1
        # at the restart, not yet on w16)
        ls "$c/$w/SYSTEM" | tr a-z A-Z | grep '^ATM' | sed 's/\.NDL$/.DLL/' > "$out/install-$s.sys" || :
    done
    w=$out/install-w16/work/c
    if [ "$r" = ok ]; then
        if [ ! -s "$out/install-ref.fonts" ]; then r="3.1 installed no fonts ($out/install-ref)"
        elif ! diff "$out/install-ref.fonts" "$out/install-w16.fonts" > "$out/install-fonts.diff"; then
            r="the files under C:\\PSFONTS differ from 3.1's ($out/install-fonts.diff)"
        elif ! diff "$out/install-ref.sys" "$out/install-w16.sys" > "$out/install-sys.diff"; then
            r="ATM's files in the system directory differ from 3.1's ($out/install-sys.diff)"
        elif ! cmp -s "$out/install-ref/work/c/WINDOWS/ATM.INI" "$w/W16/ATM.INI"; then
            r="ATM.INI differs from 3.1's ($w/W16/ATM.INI)"
        elif grep -q '^w16: exception' "$w/OUT.TXT" 2>/dev/null; then
            r="$(grep -m1 '^w16: exception' "$w/OUT.TXT") ($w/OUT.TXT)"
        elif ! grep -q '^w16: back to DOS, code 0042' "$w/OUT.TXT" ||
             ! grep -q '^w16: back to DOS, code 0000' "$w/OUT.TXT"; then
            r="w16 did not restart Windows and end it ($w/OUT.TXT)"
        fi
    fi
    if [ "$r" = ok ]; then echo "ok   atm install: Adobe Type Manager 3.0 installs as on 3.1 (fonts, ATM.INI, SYSTEM.INI), Windows restarts with ATMSYS.DRV"
    else echo "FAIL atm install: $r"; rc=1; fi ;;
acro)
    if [ ! -f "$acro/ACROREAD.EXE" ] || [ ! -f "$acro/FONTS/ZX______.PFB" ]; then
        echo "skip atm acro: no Acrobat Reader with FONTS at $acro (W16_ACROREAD_DIR)"
        continue
    fi
    [ -d "$out/install-ref/work/c/PSFONTS" ] && [ -d "$out/install-w16/work/c/PSFONTS" ] ||
        { echo "FAIL atm acro: no installed drives (run the install part first)"; rc=1; continue; }
    for s in ref w16; do
        w=$(windir $s) cov=$out/acro-$s.cover
        rm -rf "$cov" "$out/acro-$s"
        cp -a "$out/install-$s/work/c" "$cov"
        rm -f "$cov/OUT.TXT" "$cov/W16DBG.LOG"
        # w16's tree comes from the build, not the cover (its INI and group files stay)
        [ $s = ref ] || (cd "$root/build/w16" && find . -type f ! -iname '*.ini' ! -iname '*.grp') |
            while read -r f; do rm -f "$cov/W16/$f"; done
        mkdir -p "$cov/ACROREAD" "$cov/$w/PFM"
        (cd "$acro" && find . -type f ! -path './FONTS/*') | sed 's|^\./||' | while read -r f; do
            case $(printf '%s' "$f" | tr a-z A-Z) in
            ACROREAD.INI) cp "$acro/$f" "$cov/$w/ACROREAD.INI" ;;
            *) mkdir -p "$cov/ACROREAD/$(dirname "$f")"; cp "$acro/$f" "$cov/ACROREAD/$f" ;;
            esac
        done
        cp "$acro"/FONTS/*.PFB "$cov/$w/"; cp "$acro"/FONTS/PFM/* "$cov/$w/PFM/"
        python3 -I "$root/tests/scripts/atmfonts.py" "$cov/$w/ATM.INI" "C:\\$w\\"
        # shellcheck disable=SC2046
        DROPIN_COVER=$cov timeout 1200 "$root/tests/inputrun.sh" -s -b 150 -t 600 \
            "$root/tests/scripts/input/atmacro.txt" "$out/acro-$s" -p 386 -c "WIN /3 /B" \
            $(side $s) > "$out/acro-$s.txt" 2>&1 &
    done
    wait
    document acro "ATM 3.0" ;;
reader)
    if [ ! -f "$rset/ACROREAD/ACROREAD.EXE" ]; then
        echo "skip atm reader: no Acrobat Reader with its ATM at $rset (W16_ACROATM_DIR)"
        continue
    fi
    # the set's Windows directory: the one with ATM.INI
    rw=$(cd "$rset" && for d in */; do [ -f "$d/ATM.INI" ] && echo "${d%/}"; done | head -n 1)
    if [ -z "$rw" ] || [ ! -f "$rset/$rw/SYSTEM/ATMSYS.DRV" ]; then
        echo "FAIL atm reader: no ATM.INI and SYSTEM/ATMSYS.DRV in a directory of $rset"; rc=1
        continue
    fi
    for s in ref w16; do
        w=$(windir $s) d=$out/reader-$s.in
        rm -rf "$d" "$out/reader-$s"
        mkdir -p "$d/$w"
        cp -a "$rset/ACROREAD" "$d/"
        cp -a "$rset/$rw/." "$d/$w/"
        python3 -I "$root/tests/scripts/atmfonts.py" -d "$d/$w/ATM.INI" "$rw" "$w"
        # shellcheck disable=SC2046
        timeout 1200 "$root/tests/inputrun.sh" -s -b 150 -t 600 \
            "$root/tests/scripts/input/atmacro.txt" "$out/reader-$s" -p 386 -c "WIN /3 /B" \
            $(side $s) -i boot:system.drv=atmsys.drv -i boot:atm.system.drv=system.drv \
            $(files "$d/ACROREAD" ACROREAD) $(files "$d/$w" "$w") > "$out/reader-$s.txt" 2>&1 &
    done
    wait
    document reader "its own ATM 3.01" ;;
*) echo "atm.sh: no part $p" >&2; exit 2 ;;
esac
done
exit $rc
