#!/bin/sh
# Compare w16's WIN.COM with Windows 3.1's (black-box; ARCHITECTURE.md 9.5).
#
# Each scenario runs twice in headless DOSBox-X, in scratch copies of the
# reference install (.tools/ref/win31/cdrive): once with Microsoft's
# WIN.COM, once with build/dos/WIN.COM. What is compared:
#   - the text screen, exit code and video mode after each WIN (WC2.COM);
#   - what WIN.COM writes to standard output (redirected to C:\O*.TXT);
#   - what the programs it starts were given: command tail, FCBs,
#     environment, video mode, vectors (WC1.COM standing in for WSWAP.EXE,
#     DOSX.EXE, WIN386.EXE or KRNL386.EXE);
#   - the switcher block WSWAP reads (WC4.COM as WSWAP.EXE).
# Values that depend on where things are in memory (segments, offsets of
# WIN.COM's handler and data, free memory) are left out of the comparison.
# w16's messages call the product "w16" where Microsoft's say "Windows"
# (ARCHITECTURE.md 3, branding): "w16" is read as "Windows" in the screen
# rows and in what WIN.COM wrote (Microsoft's never has "w16"), so every
# other byte is still compared; likewise "DOS prompt" for "MS-DOS prompt"
# in its already-running messages (commit 4cf1a06e).
#
#   usage: tests/wincom.sh [-k] [-v] [SCENARIO...]
#     -k  keep the scratch directories (printed)
#     -v  show both outputs, not just the differences
# Scenario names: see the list below (default: all). Needs dosbox-x and
# `make dos wcprobes`. Prints PASS/FAIL per scenario; exit code = failures.
# WINCOM_JOBS scenarios run at once (default: the host's threads / 2, at
# most 12; each runs two DOSBox-X, Microsoft's WIN.COM and w16's, in
# scratch directories of its own); the output keeps the scenarios' order.
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
ref=$root/.tools/ref/win31/cdrive
dos=$root/build/dos
keep= verbose=
while getopts kv opt; do
    case $opt in
    k) keep=1 ;;
    v) verbose=1 ;;
    *) sed -n '2,/^set -eu/p' "$0" | sed '$d'; exit 2 ;;
    esac
done
shift $((OPTIND - 1))
[ -f "$ref/WINDOWS/WIN.COM" ] || { echo "no reference install at $ref" >&2; exit 2; }
for f in WIN.COM WC1.COM WC2.COM WC4.COM WC6.COM WC7.COM WC8.COM WCE.COM SW2.COM; do
    [ -f "$dos/$f" ] || { echo "missing $dos/$f (make dos wcprobes)" >&2; exit 2; }
done
work=$(mktemp -d)
[ -n "$keep" ] && echo "scratch: $work" || trap 'rm -rf "$work"' EXIT

# ---- scenarios: NAME|options|DOS commands (";" separates lines) ----
# options: standin (WC1 as WSWAP, DOSX, WIN386), krnl (WC1 as KRNL386:
# Microsoft's WSWAP, DOSX, WIN386 run), wc4 (WC4 as WSWAP), mem=N (MB),
# cpu=T, nohimem (no XMS), dos=V (DOS version), rm=PATH (delete a file),
# ini=SEC:KEY=VAL (SYSTEM.INI), tsr=N (WC7 N first: Windows "running"),
# bad=PATH (an .EXE there that DOS cannot load: an MZ header asking for
# FFFFh paragraphs, so EXEC fails), machine=M (DOSBox-X's machine=, e.g.
# ega, cga, hercules), ddrive (an empty D: drive too), wc6 (WC6 as WSWAP;
# the commands write its C:\WC6.TXT), sw2 (SW2.COM in C:\; C:\SW2.LOG
# is compared), wce (WCE.COM in C:\), w16only (where w16 differs from
# Windows 3.1 on purpose, as 3.1 hangs or corrupts: only w16's WIN.COM runs,
# and each want=TEXT, "_" for a blank, must be in its record), files=N
# (DOS's FILES=), nodoshma (DOS not in the HMA: XMS can give it out),
# ems=V (DOSBox-X's [dos] ems=: false, true, emm386).
# WC2 "!..." resets the video mode to 3 after recording.
scenarios='
switches|standin|WIN /? > C:\O1.TXT;C:\WC2 !help;WIN /R > C:\O2.TXT;C:\WC2 !real;WIN /S;C:\WC2 !S;WIN /3;C:\WC2 !3;WIN;C:\WC2 !none;WIN /2 /B X  y;C:\WC2 !2 B X y;WIN calc;C:\WC2 !calc
switches2|standin|WIN /3 x;C:\WC2 !a;WIN -3;C:\WC2 !b;WIN /3 /D:F;C:\WC2 !c;WIN /3/D:F;C:\WC2 !d;WIN /x /s /3;C:\WC2 !e;WIN x /3;C:\WC2 !f;WIN /3 /R;C:\WC2 !g;WIN /S/3;C:\WC2 !h;WIN /3 /S;C:\WC2 !i;WIN /3 /2;C:\WC2 !j;WIN :;C:\WC2 !k;WIN /S /?;C:\WC2 !l;WIN -s -3 x;C:\WC2 !m
rc|standin|echo 5> C:\WCRC.TXT;WIN /3;C:\WC2 !rc5 3;WIN /S;C:\WC2 !rc5 S;echo 66 7> C:\WCRC.TXT;WIN /3;C:\WC2 !rc66 7
places|standin|CD \;WINDOWS\WIN /3 a;C:\WC2 !root;MD C:\W2;COPY C:\WINDOWS\WIN.COM C:\W2\WIN.COM > NUL;CD \W2;SET PATH=C:\WINDOWS\;WIN /3;C:\WC2 !path;WIN /S;C:\WC2 !pathS
noxms|standin nohimem|WIN > C:\O1.TXT;C:\WC2 !none;WIN /3 > C:\O2.TXT;C:\WC2 !3;WIN /? > C:\O3.TXT;C:\WC2 !help
noext|standin mem=1|WIN > C:\O1.TXT;C:\WC2 !none;WIN /S > C:\O2.TXT;C:\WC2 !S
cpu8086|standin cpu=8086|WIN > C:\O1.TXT;C:\WC2 !none;WIN /3 > C:\O2.TXT;C:\WC2 !3;WIN /? > C:\O3.TXT;C:\WC2 !help
cpu286|standin cpu=286|WIN;C:\WC2 !none;WIN /3 > C:\O1.TXT;C:\WC2 !3;WIN /? > C:\O2.TXT;C:\WC2 !help
mem2|standin mem=2|WIN;C:\WC2 !none;WIN /3;C:\WC2 !3;WIN /? > C:\O1.TXT;C:\WC2 !help
xms1020|standin mem=3|C:\WC8 577 > NUL;WIN /? > C:\O1.TXT;C:\WC2 !help;WIN;C:\WC2 !none
xms1024|standin mem=3|C:\WC8 576 > NUL;WIN /? > C:\O1.TXT;C:\WC2 !help;WIN;C:\WC2 !none
dos30|standin dos=3.0|WIN > C:\O1.TXT;C:\WC2 !none
dos310|standin dos=3.1|WIN;C:\WC2 !none
nowswap|standin rm=WINDOWS/SYSTEM/WSWAP.EXE|WIN /S > C:\O1.TXT;C:\WC2 !S;WIN /S x > C:\O2.TXT;C:\WC2 !S x
nodosx|standin rm=WINDOWS/SYSTEM/DOSX.EXE|WIN /S > C:\O1.TXT;C:\WC2 !S;WIN;C:\WC2 !none
nowin386|standin rm=WINDOWS/SYSTEM/WIN386.EXE|WIN /3 > C:\O1.TXT;C:\WC2 !3;WIN;C:\WC2 !none
running1|standin tsr=1|WIN > C:\O1.TXT;C:\WC2 !none
running2|standin tsr=2|WIN /S > C:\O1.TXT;C:\WC2 !S
running3|standin tsr=3|WIN > C:\O1.TXT;C:\WC2 !none
running5|standin tsr=5|WIN /3 > C:\O1.TXT;C:\WC2 !3
switcher4|standin tsr=6|WIN;C:\WC2 !none
block|wc4|WIN /S;WIN /S /B X  y;MD C:\TMP;SET TEMP=C:\TMP;WIN /S z
blockini|wc4 ini=NonWindowsApp:SwapDisk=C:\WINDOWS|WIN /S
block286|wc4 cpu=286|WIN /S
execfail|standin bad=WINDOWS/SYSTEM/WIN386.EXE|WIN /3 > C:\O1.TXT;C:\WC2 !3;WIN /3 x > C:\O2.TXT;C:\WC2 !3 x
execfails|standin bad=WINDOWS/SYSTEM/WSWAP.EXE|WIN /S > C:\O1.TXT;C:\WC2 !S;WIN /S x > C:\O2.TXT;C:\WC2 !S x
ring|wc6|echo =0431 0043> C:\WC6.TXT;echo =045A 0000>> C:\WC6.TXT;echo =0463 0041>> C:\WC6.TXT;echo =048C 0000>> C:\WC6.TXT;echo =0495 0042>> C:\WC6.TXT;echo =04BE 0000>> C:\WC6.TXT;echo =04F1 000C>> C:\WC6.TXT;echo =045B 000F>> C:\WC6.TXT;echo =017E 000F>> C:\WC6.TXT;echo 4A05 0006 0000 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0001 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0002 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0003 0000 W B>> C:\WC6.TXT;echo 4A05 0007 0001 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0000 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0001 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0002 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0003 0000 W B>> C:\WC6.TXT;echo =0431 0043>> C:\WC6.TXT;echo =045A 0000>> C:\WC6.TXT;echo =0463 0041>> C:\WC6.TXT;echo =048C 0000>> C:\WC6.TXT;echo =0495 0042>> C:\WC6.TXT;echo =04BE 0000>> C:\WC6.TXT;echo =04F1 000C>> C:\WC6.TXT;echo =045B 000F>> C:\WC6.TXT;echo =017E 000C>> C:\WC6.TXT;echo 4A05 0006 0000 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0001 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0002 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0003 0000 W B>> C:\WC6.TXT;echo 4A05 0007 0001 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0000 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0001 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0002 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0003 0000 W B>> C:\WC6.TXT;echo =0431 0043>> C:\WC6.TXT;echo =045A 0000>> C:\WC6.TXT;echo =0463 0041>> C:\WC6.TXT;echo =048C 0000>> C:\WC6.TXT;echo =0495 0042>> C:\WC6.TXT;echo =04BE 0000>> C:\WC6.TXT;echo =04F1 000C>> C:\WC6.TXT;echo =045B 000F>> C:\WC6.TXT;echo =017E 000F>> C:\WC6.TXT;echo 4A05 0006 0000 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0001 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0002 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0003 0000 W B>> C:\WC6.TXT;echo 4A05 0007 0000 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0000 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0001 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0002 0000 W B>> C:\WC6.TXT;echo 4A05 0006 0003 0000 W B>> C:\WC6.TXT;WIN /S
dfclient|standin sw2|C:\SW2 G > NUL;WIN /S;C:\WC2 !S;C:\SW2 D
emptyenv|standin wce w16only want=env_[windir=C:\5CWINDOWS] want=envcount=0001 want=video_mode=12|C:\WCE -e C:\WINDOWS\WIN.COM /S;C:\WC2 !S;C:\WCE -e C:\WINDOWS\WIN.COM /3 a;C:\WC2 !3
dfstart|standin wce w16only want=tail=02_[_\08] want=tail=05_[____a] want=video_mode=12|C:\WCE -d C:\WINDOWS\WIN.COM /S;C:\WC2 !S;C:\WCE -d C:\WINDOWS\WIN.COM /3 a;C:\WC2 !3
otherdrive|wc4 ddrive|MD D:\TMP;MD D:\SW;SET TEMP=D:\TMP;WIN /S;CD D: > C:\O1.TXT;CD D:\;WIN /S x;CD D: > C:\O2.TXT
otherdrive2|wc4 ddrive ini=NonWindowsApp:SwapDisk=D:\SW|MD D:\TMP;MD D:\SW;SET TEMP=D:\TMP;WIN /S;CD D: > C:\O1.TXT
otherdrive3|wc4 ddrive ini=NonWindowsApp:SwapDisk=D:\SW|MD D:\SW;WIN /S;CD D: > C:\O1.TXT
ega|standin machine=ega|WIN /S;C:\WC2 !S;WIN /3;C:\WC2 !3
cga|standin machine=cga|WIN /S;C:\WC2 !S
hercules|standin machine=hercules|WIN /S;C:\WC2 !S
helprun1|standin tsr=1|WIN /? > C:\O1.TXT;C:\WC2 !help
helprun3|standin tsr=3|WIN /? > C:\O1.TXT;C:\WC2 !help
helpnone|standin rm=WINDOWS/SYSTEM/WIN386.EXE rm=WINDOWS/SYSTEM/DOSX.EXE|WIN /? > C:\O1.TXT;C:\WC2 !help
helpnodosx|standin rm=WINDOWS/SYSTEM/DOSX.EXE cpu=286|WIN /? > C:\O1.TXT;C:\WC2 !help
winpmt|standin|SET WINPMT=[$p]$g;SET PROMPT=$p$g;WIN /S;C:\WC2 !S;WIN /3;C:\WC2 !3;SET PROMPT=;WIN /S;C:\WC2 !S1
files20|standin files=20|WIN /S;C:\WC2 !S;WIN /3;C:\WC2 !3
files40|standin files=40|WIN /S;C:\WC2 !S
gheap|standin ini=NonWindowsApp:GlobalHeapSize=8|WIN /S;C:\WC2 !S;WIN /3;C:\WC2 !3
gheapbig|standin ini=NonWindowsApp:GlobalHeapSize=70|WIN /S > C:\O1.TXT;C:\WC2 !S
minspace|wc4 ini=NonWindowsApp:MinUserDiskSpace=500|WIN /S
minspace2|wc4 ini=NonWindowsApp:MinUserDiskSpace=500_300|WIN /S
rows50|standin|MODE CON LINES=50 > NUL;WIN /3;C:\WC2 !3;MODE CON LINES=50 > NUL;WIN /S;C:\WC2 !S;MODE CON LINES=43 > NUL;WIN /3 x;C:\WC2 !3x
hma1020|standin mem=3 nodoshma|C:\WC8 577 > NUL;WIN /? > C:\O1.TXT;C:\WC2 !help;WIN;C:\WC2 !none
hma997|standin mem=3 nodoshma|C:\WC8 600 > NUL;WIN /? > C:\O1.TXT;C:\WC2 !help;WIN;C:\WC2 !none
noems|standin ems=false|WIN;C:\WC2 !none;WIN /S;C:\WC2 !S;WIN /3;C:\WC2 !3
emm386|standin ems=emm386|WIN > C:\O1.TXT;C:\WC2 !none;WIN /S > C:\O2.TXT;C:\WC2 !S;WIN /3 > C:\O3.TXT;C:\WC2 !3
chain|krnl|echo 7> C:\WCRC.TXT;WIN /S /B X  y;C:\WC2 !S7;WIN /3 a b;C:\WC2 !3 7;echo 66 9> C:\WCRC.TXT;WIN /S c;C:\WC2 !S 66 9;echo 66 8> C:\WCRC.TXT;WIN /3 d;C:\WC2 !3 66 8
'

run_one() {   # run_one DIR WINCOM OPTIONS COMMANDS
    d=$1 wincom=$2 opts=$3 cmds=$4
    mkdir -p "$d"
    cp -r "$ref" "$d/c"
    cp "$wincom" "$d/c/WINDOWS/WIN.COM"
    cp "$dos/WC2.COM" "$dos/WC7.COM" "$dos/WC8.COM" "$d/c/"
    mem=16 cpu=386 xms=true ver= machine=svga_s3 ddrive= dosx=
    for o in $opts; do
        case $o in
        standin) for f in WSWAP DOSX WIN386; do cp "$dos/WC1.COM" "$d/c/WINDOWS/SYSTEM/$f.EXE"; done ;;
        krnl) cp "$dos/WC1.COM" "$d/c/WINDOWS/SYSTEM/KRNL386.EXE" ;;
        wc4) cp "$dos/WC4.COM" "$d/c/WINDOWS/SYSTEM/WSWAP.EXE" ;;
        mem=*) mem=${o#mem=} ;;
        cpu=*) cpu=${o#cpu=} ;;
        nohimem) xms=false ;;
        dos=*) ver="ver=${o#dos=}" ;;
        rm=*) rm -f "$d/c/${o#rm=}" ;;
        ini=*) python3 "$root/tests/scripts/iniset.py" "$d/c/WINDOWS/SYSTEM.INI" "$(printf "%s" "${o#ini=}" | tr _ " ")" ;;
        tsr=*) cmds="C:\\WC7 ${o#tsr=};$cmds" ;;
        bad=*) printf 'MZ\040\000\001\000\000\000\002\000\377\377\377\377\000\000\000\001\000\000\000\000\000\000\034\000\000\000\000\000\000\000' > "$d/c/${o#bad=}" ;;
        machine=*) machine=${o#machine=} ;;
        files=*) dosx="${dosx}files=${o#files=}
" ;;
        nodoshma) dosx="${dosx}dos in hma=false
" ;;
        ems=*) dosx="${dosx}ems=${o#ems=}
" ;;
        ddrive) mkdir -p "$d/d"; ddrive="mount d \"$d/d\"" ;;
        wc6) cp "$dos/WC6.COM" "$d/c/WINDOWS/SYSTEM/WSWAP.EXE" ;;
        sw2) cp "$dos/SW2.COM" "$d/c/" ;;
        wce) cp "$dos/WCE.COM" "$d/c/" ;;
        esac
    done
    {
        printf '[sdl]\noutput=surface\n[dosbox]\nquit warning=false\nmachine=%s\nmemsize=%s\n' "$machine" "$mem"
        printf '[cpu]\ncore=normal\ncputype=%s\ncycles=max\n' "$cpu"
        printf '[dos]\nxms=%s\n%s\n%s' "$xms" "$ver" "$dosx"
        printf '[mixer]\nnosound=true\n[speaker]\npcspeaker=false\n'
        printf '[autoexec]\nmount c "%s/c"\n%s\nc:\ncd \\WINDOWS\nCLS\n' "$d" "$ddrive"
        printf '%s\n' "$cmds" | tr ';' '\n'
        printf 'exit\n'
    } > "$d/dosbox.conf"
    SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy timeout "${WINCOM_TIMEOUT:-90}" \
        dosbox-x -nogui -fastlaunch -conf "$d/dosbox.conf" >/dev/null 2>&1 || true
    # the record, without what depends on memory layout
    {
        [ -f "$d/c/WC.LOG" ] && tr -d '\r' < "$d/c/WC.LOG" | LC_ALL=C sed \
            -e '/^|/s/w16/Windows/g' -e '/^|/s/this DOS prompt/this MS-DOS prompt/g' \
            -e 's/^psp=.*parentprog=[^ ]* \(top=[0-9A-F]*\).*/\1/' \
            -e 's/^\(envseg\)=.*/\1/' \
            -e 's/^parenttail=80 .*/parenttail=(WIN386 reuses its PSP)/' \
            -e 's/ parentenv=[0-9A-F]*//' \
            -e 's/ 22=[0-9A-F:]*//' -e 's/ 2F=0[0-9A-F:]*//' \
            -e 's/^\(4A05\/5 ax bx cx dx si di es:\).*/\1/' \
            -e 's/^\(4B05 ax es:bx\).*/\1/' -e 's/^\(instance list at\).*/\1/' \
            -e 's/^\(  0000: 0300000000000000 000000000000\)[0-9A-F]* /\1(list) /' \
            -e 's/^|\(.*\)\\5CWC2 !.*/|\1\\5CWC2 .../' \
            -e 's:\[/N\] ::' -e '/^|\/N    Starts /d' \
            -e 's/^\(ax si bx cx dx di:\).*\( block+160h:\)/\1 (regs)\2/' \
            -e 's/ dx:cx [0-9A-F]*$/ dx:cx (masked)/' |
        # vectors into programs loaded after WIN.COM (WSWAP, DOSX) move
        # with WIN.COM's size; under WIN386 (a virtual machine) they point
        # into WIN386: only those into the BIOS and DOS are compared
        awk '/^vec /{v=$0; next}
             /^i2f1600=/{if ($1 == "i2f1600=0A03") v = "vec (in a WIN386 VM)"
                         else { n = split(v, a, " "); v = "vec"
                                for (i = 2; i <= n; i++) {
                                    if (a[i] !~ /=(F000|C000|0701|C401):/) sub(/=.*/, "=(loaded)", a[i])
                                    v = v " " a[i] } }
                         print v}
             {print}' |
        # (WIN /? is a line longer with /N: the blank one above it may have
        # gone off the screen)
        awk '$0 == "|" {if (b) print "|"; b = 1; next}
             b && !/^\|Starts Windows\.$/ {print "|"}
             {b = 0; print}
             END {if (b) print "|"}'
        if [ -f "$d/c/SW2.LOG" ]; then
            echo "== SW2.LOG"
            tr -d '\r' < "$d/c/SW2.LOG"
        fi
        for o in "$d"/c/O*.TXT; do
            [ -f "$o" ] || continue
            echo "== $(basename "$o")"
            # (/N is WfW 3.11's: not in 3.1's help)
            LC_ALL=C sed -e 's:\[/N\] ::' -e '/^\/N    Starts w16/d' -e 's/w16/Windows/g' -e 's/this DOS prompt/this MS-DOS prompt/g' "$o" | od -An -c
        done
    } > "$d/result.txt"
}

# scenario NAME: run it both ways and judge; the verdict to $work/NAME.out,
# 1 in $work/NAME.fail when it failed
scenario() {
    n=$1
    line=$(printf '%s\n' "$scenarios" | grep "^$n|")
    opts=$(printf '%s' "$line" | cut -d'|' -f2)
    cmds=$(printf '%s' "$line" | cut -d'|' -f3-)
    only=
    case " $opts " in *" w16only "*) only=1 ;; esac
    [ -n "$only" ] || run_one "$work/$n/ms" "$ref/WINDOWS/WIN.COM" "$opts" "$cmds" &
    run_one "$work/$n/w16" "$dos/WIN.COM" "$opts" "$cmds" &
    wait
    {
        if [ -n "$only" ]; then
            miss=
            for o in $opts; do
                case $o in
                want=*) w=$(printf '%s' "${o#want=}" | tr _ ' ')
                        grep -qF -- "$w" "$work/$n/w16/result.txt" || miss="$miss [$w]" ;;
                esac
            done
            if [ -z "$miss" ]; then echo "PASS $n"
            else
                echo "FAIL $n (w16's record lacks$miss)"
                sed 's/^/    /' "$work/$n/w16/result.txt"
                echo 1 > "$work/$n.fail"
            fi
        elif [ ! -s "$work/$n/ms/result.txt" ]; then
            echo "FAIL $n (no record from Windows 3.1's WIN.COM)"
            echo 1 > "$work/$n.fail"
        elif diff -u "$work/$n/ms/result.txt" "$work/$n/w16/result.txt" > "$work/$n/diff.txt"; then
            echo "PASS $n"
        else
            echo "FAIL $n"
            sed 's/^/    /' "$work/$n/diff.txt"
            echo 1 > "$work/$n.fail"
        fi
        [ -n "$verbose" ] && { echo "---- $n (Windows 3.1)"; cat "$work/$n/ms/result.txt"; }
    } > "$work/$n.out.new"
    mv "$work/$n.out.new" "$work/$n.out"
}

failures=0
names=$(printf '%s\n' "$scenarios" | sed -n 's/^\([a-z0-9]*\)|.*/\1/p')
[ $# -gt 0 ] && names=$*
for n in $names; do
    printf '%s\n' "$scenarios" | grep -q "^$n|" || { echo "no scenario $n" >&2; exit 2; }
done
jobs=${WINCOM_JOBS:-$(n=$(nproc 2>/dev/null || echo 2); n=$((n / 2)); [ $n -lt 1 ] && n=1; [ $n -gt 12 ] && n=12; echo $n)}
pids=
running() {
    r=0
    for p in $pids; do kill -0 "$p" 2>/dev/null && r=$((r + 1)); done
    echo $r
}
for n in $names; do
    while [ "$(running)" -ge "$jobs" ]; do sleep 0.2; done
    scenario "$n" < /dev/null &
    pids="$pids $!"
done
for n in $names; do
    while [ ! -f "$work/$n.out" ]; do sleep 0.2; done
    cat "$work/$n.out"
    [ ! -f "$work/$n.fail" ] || failures=$((failures + 1))
done
wait
echo "wincom: $failures failure(s)"
exit $failures
