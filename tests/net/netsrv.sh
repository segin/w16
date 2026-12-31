#!/bin/bash
# netsrv.sh - NET.EXE's commands for a network, with one: a Windows for
# Workgroups 3.11 server and MS-DOS with Microsoft's NET START FULL, both under
# QEMU on a private network (tests/smb/lan.py). The command lines of
# tests/net/srv/SCRIPT.txt ("@NET": the NET.EXE that is tested) must print
# the same and end with the same codes with Microsoft's NET.EXE and w16's.
#   usage: tests/net/netsrv.sh OUTDIR SCRIPT...
# NETSRV_REF=DIR: Microsoft's results are kept there and used again.
# NETCMP_NET=FILE: the other NET.EXE; without one only Microsoft's are made.
# NETSRV_LOG=1: what the program asks of the network goes to
# OUTDIR/SCRIPT.*.d/lan/CLI/com1.txt (tests/dos/netlog.asm). (A password
# is read from the input until Enter: with NUL Microsoft's never ends.)
# NETSRV_KEYS=T:KEY+KEY;...: keys typed at those seconds (after @screen).
# SCRIPT.cli: calls on files instead (tests/net/filecli.c), which compare the redirectors
# themselves: Microsoft's BASIC, and w16's NETRDR.EXE on Microsoft's NetBEUI, started by w16's NET.EXE.
# NETSRV_RDR=1: w16's redirector for w16's NET.EXE in the other scripts, too: the small one, with =FULL the large one.
# NETSRV_NBF=1: and on w16's NetBEUI (NETBEUI.EXE), without Microsoft's there.
# NETSRV_REDIR=BASIC: the small redirector (another OUTDIR, then).
# Errors' texts are w16's own: the numbers are compared. SCRIPT.fix (sed): what is another on purpose. Exit code = failures.
set -u
root=$(cd "$(dirname "$0")/../.." && pwd)
mkdir -p "$1"; out=$(cd "$1" && pwd); shift
ref=${NETSRV_REF:-$out}; mkdir -p "$ref"
NETSRV_KEYS=${NETSRV_KEYS:-} RDR=${NETSRV_RDR:-}
"$root/tests/mk.sh" build/dos/NET.EXE build/dos/NETRUN.EXE build/dos/FILECLI.EXE build/dos/SMBSHARE.EXE build/dos/NETRDR.EXE build/dos/NETFULL.EXE build/dos/NETPOP.EXE build/dos/NETBEUI.EXE build/dos/PROTMAN.DOS build/dos/NDISHLP.SYS build/dos/NE2000.DOS > /dev/null
own=${NETCMP_NET:-$root/build/dos/NET.EXE}
secs=${NETSRV_SECS:-420}
run() {                                 # SCRIPT ms|own
    run1 "$1" "$2"
    # (the server's Windows does not always start: then the commands were never reached)
    [ -s "$out/$1.$2" ] || { echo "     netsrv:$1: the server did not come up; again"; run1 "$1" "$2"; }
    grep -q '^# end' "$out/$1.$2"
}
run1() {
    d=$out/$1.$2.d; rm -rf "$d"; mkdir -p "$d"
    extra=; prog='C:\\WINDOWS\\NET.EXE'
    [ "$2" = ms ] || { extra=",file=$own=WINDOWS/WNET.EXE"; prog='C:\\WINDOWS\\WNET.EXE'; }
    [ -z "${NETSRV_LOG:-}" ] || { nasm -f bin -o "$d/NETLOG.COM" "$root/tests/dos/netlog.asm"; extra=$extra,file=$d/NETLOG.COM; }
    [ ! -f "$root/tests/net/srv/$1.txt" ] || sed "s/^@NET /$prog /; s/\$/\r/" "$root/tests/net/srv/$1.txt" > "$d/NETRUN.TXT"
    sed "s/START FULL/START ${NETSRV_REDIR:-FULL}/" "$root/tests/net/srv/go.bat" > "$d/GO.BAT"
    if [ -f "$root/tests/net/srv/$1.cli" ]; then
        sed 's/$/\r/' "$root/tests/net/srv/$1.cli" > "$d/SCRIPT.CLI"
        extra=$extra,file=$root/build/dos/FILECLI.EXE,file=$d/SCRIPT.CLI
        grep -q '^#full' "$root/tests/net/srv/$1.cli" || sed -i 's/START FULL/START BASIC/' "$d/GO.BAT"
        printf '%s\r\n' "$( [ "$2" = ms ] && echo 'C:\WINDOWS\NET.EXE' || echo 'C:\WINDOWS\WNET.EXE') USE T: \\\\SRV\\SMBT" 'C:\FILECLI.EXE C:\SCRIPT.CLI' > "$d/NETRUN.TXT"
    fi
    if [ "$2" = own ] && { [ -n "$RDR" ] || [ -f "$root/tests/net/srv/$1.cli" ]; }; then    # (w16's redirector, with its NET.EXE)
        r=BASIC; { [ "$RDR" != FULL ] && ! grep -qs '^#full' "$root/tests/net/srv/$1.cli"; } || r=FULL
        extra=$extra,file=$root/build/dos/NETPOP.EXE=WINDOWS/NETPOP.EXE,file=$root/build/dos/NETFULL.EXE=WINDOWS/NETFULL.EXE,file=$root/build/dos/NETRDR.EXE
        extra=$extra=WINDOWS/NETRDR.EXE
        # (NETSRV_NBF=1: on w16's NetBEUI, and Microsoft's is not there to take its place)
        if [ -n "${NETSRV_NBF:-}" ]; then extra=$extra,file=$root/build/dos/NETBEUI.EXE=WINDOWS/NETBEUI.EXE
        else extra=$extra,file=$root/.tools/ref/wfw311t/cdrive/WINDOWS/NET.EXE=WINDOWS/NETMS.EXE; fi
        sed -i "s/NET.EXE START BASIC/NET.EXE START FULL/; s/NET.EXE START FULL/NET.EXE START $r/" "$d/GO.BAT"
        sed -i ' s/NET.EXE \(START\|LOGON\|USE\)/WNET.EXE \1/' "$d/GO.BAT"
    fi
    # (#windows NAME: then Windows is started, and SMBCLI.EXE does tests/scripts/smbcli/NAME.txt in it)
    win=$(sed -n 's/^#windows //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null | head -1)
    if [ -n "$win" ]; then
        "$root/tests/mk.sh" build/dos/SMBCLI.EXE > /dev/null
        sed '/^use /d; s/$/\r/' "$root/tests/scripts/smbcli/$win.txt" > "$d/SMBCLI.TXT"
        extra=$extra,prog=$root/build/dos/SMBCLI.EXE,file=$d/SMBCLI.TXT
        if [ -f "$root/tests/scripts/smbcli/$win.bat" ]; then     # (a DOS session in it, as tests/smb/clirun.sh has them)
            "$root/tests/mk.sh" build/dos/NETDOS.EXE > /dev/null
            sed 's/$/\r/' "$root/tests/scripts/smbcli/$win.bat" > "$d/DAY.BAT"
            printf '@ECHO OFF\r\nC:\\COMMAND /C C:\\DAY.BAT > C:\\SMBCLI.OUT\r\nECHO x > C:\\DONE\r\n' > "$d/SMBDAY.BAT"
            python3 "$root/tools/mkpif.py" "$root/.tools/ref/wfw311t/cdrive/WINDOWS/DOSPRMPT.PIF" "$d/SMBCLI.PIF" \
                title=DAY 'program=C:\SMBDAY.BAT' 'dir=C:\' windowed=1 background=1 allowclose=1
            extra=$extra,file=$d/DAY.BAT,file=$d/SMBDAY.BAT,file=$d/SMBCLI.PIF,file=$root/build/dos/NETDOS.EXE
        fi
        # (its notice that DOS has the network. With a DOS session nothing is pressed later: whatever goes on beside one
        # makes it likelier that KVM loses what the BIOS reads for it, ARCHITECTURE.md 12.52, and it stands still)
        times='30 40 50 60 70 80 90 100 110'
        [ ! -f "$root/tests/scripts/smbcli/$win.bat" ] || times='26 28 30'
        for t in $times; do extra=$extra,keys=$t:ret; done
        printf '%s\n' 'CD \WINDOWS' 'PATH C:\WINDOWS' 'WIN /3 > C:\WIN.OUT' 'CD \' 'C:\FILECLI.EXE C:\SCRIPT.CLI > C:\AFTER.OUT' 'COPY /B C:\NETRUN.OUT+C:\WIN.OUT+C:\SMBCLI.LOG'"$([ ! -f "$root/tests/scripts/smbcli/$win.bat" ] || printf '+C:\\SMBCLI.OUT')"'+C:\AFTER.OUT C:\ALL.OUT > NUL' 'COPY /B C:\ALL.OUT C:\NETRUN.OUT > NUL' > "$d/win.bat"
        sed -i "/^C:.NETRUN.EXE/r $d/win.bat" "$d/GO.BAT"
        sed -i 's/ T: / X: /; s/T:/X:/' "$d/NETRUN.TXT"
    fi
    # (#srv OPTION=VALUE... in the script: the server is smbsrv.py, W16HOST, with NetBEUI alone)
    srv=$(sed -n 's/^#srv //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null | head -1)
    guests="SRV,stop=$secs,prog=$root/build/dos/SMBSHARE.EXE"; late=45
    if [ -n "$srv" ]; then
        guests=; late=0; export LAN_SMBSRV="$srv"
        sed -i 's/ \([TX]\): \\\\SRV\\SMBT/ \1: \\\\W16HOST\\DATA/; s/READY.TXT/HELLO.TXT/' "$d/GO.BAT" "$d/NETRUN.TXT"
    fi
    # (#ipx: the server has IPX alone; the client IPX (tests/dos/ipxtest.asm) on that cable, NetBEUI on one that goes nowhere;
    # "only": no NetBIOS at all)
    if grep -qs '^#ipx' "$root/tests/net/srv/$1".[ct][lx][it]; then
        # ("late": the server comes after the client. Windows for Workgroups' does not answer a client that came after it
        # when that asks who has the workgroup's list, Microsoft's neither)
        l=; ! grep -qs '^#ipx.* late' "$root/tests/net/srv/$1".[ct][lx][it] || l=start=55,
        guests="SRV,ipx,nonbf,${l}stop=$secs,prog=$root/build/dos/SMBSHARE.EXE"
        nasm -f bin -o "$d/IPXTEST.COM" "$root/tests/dos/ipxtest.asm"
        extra=$extra,card2=10,file=$d/IPXTEST.COM
        crowd=$(sed -n 's/^#crowd //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null | head -1)     # (lan.py's LAN_CROWD)
        [ -z "$crowd" ] || export LAN_CROWD=$crowd
        ! grep -qs '^#ipx only' "$root/tests/net/srv/$1".[ct][lx][it] || extra=$extra,transport=none
        sed -i 's/^@ECHO OFF.*/&\nC:\\IPXTEST.COM\r/' "$d/GO.BAT"
    fi
    # (NETSRV_PM=1: w16's PROTMAN.DOS, for both)
    [ -z "${NETSRV_PM:-}" ] || extra=$extra,file=$root/build/dos/PROTMAN.DOS=WINDOWS/PROTMAN.DOS
    # (NETSRV_NH=1: w16's NDISHLP.SYS, for both)
    [ -z "${NETSRV_NH:-}" ] || extra=$extra,file=$root/build/dos/NDISHLP.SYS=WINDOWS/NDISHLP.SYS
    # (NETSRV_NE=1: w16's card driver, for both)
    [ -z "${NETSRV_NE:-}" ] || extra=$extra,file=$root/build/dos/NE2000.DOS=WINDOWS/NE2000.DOS
    # (#ini SECTION:KEY=VALUE: in the client's SYSTEM.INI; #keys T:KEY+KEY)
    for i in $(sed -n 's/^#ini //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null); do extra=$extra,ini=$i; done
    for i in $(sed -n 's/^#keys //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null); do extra=$extra,keys=$i; done
    # (#cli CALL;CALL: C:\\MORE.CLI, for FILECLI.EXE)
    more=$(sed -n 's/^#cli //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null | head -1)
    if [ -n "$more" ]; then
        printf '%s\n' "$more" | tr ';' '\n' | sed 's/$/\r/' > "$d/MORE.CLI"
        extra=$extra,file=$root/build/dos/FILECLI.EXE,file=$d/MORE.CLI
    fi
    # (#netbeui KEY=V...: in PROTOCOL.INI's [NETBEUI])
    nb=$(sed -n 's/^#netbeui //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null | head -1)
    if [ -n "$nb" ]; then
        tr -d '\r' < "$root/.tools/ref/wfw311t/cdrive/WINDOWS/PROTOCOL.INI" | awk -v nb="$nb" '{ s = tolower($0) }
            s ~ /^\[/ { in_it = s ~ /^\[netbeui\]/ } { if (!(in_it && s ~ /^(lanabase|timer_1c)=/)) print }
            s ~ /^\[netbeui\]/ { n = split(nb, a, " "); for (i = 1; i <= n; i++) print a[i] }' | sed 's/$/\r/' > "$d/PROTOCOL.INI"
        extra=$extra,file=$d/PROTOCOL.INI=WINDOWS/PROTOCOL.INI
    fi
    # (#card2 IRQ DRIVERNAME: a second card, at 320h, the only one with the server on its cable)
    c2=$(sed -n 's/^#card2 //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null | head -1)
    if [ -n "$c2" ]; then
        [ -f "$d/PROTOCOL.INI" ] || cp "$root/.tools/ref/wfw311t/cdrive/WINDOWS/PROTOCOL.INI" "$d/PROTOCOL.INI"
        sed -i '/^\[NETBEUI\]/,/^\[MST/s/^BINDINGS=MS$NE2CLONE/&,SECOND/; /^\[MS$NDISHLP\]/,/^\[NETB/s/^BINDINGS=MS$NE2CLONE/&,SECOND/' "$d/PROTOCOL.INI"
        printf '\r\n[SECOND]\r\nDriverName=%s\r\nINTERRUPT=%s\r\nIOBASE=0x320\r\n' "${c2#* }" "${c2% *}" >> "$d/PROTOCOL.INI"
        extra=$extra,card2=${c2% *},netcard=ne2000.dos+ne2000.dos
        case $extra in *=WINDOWS/PROTOCOL.INI*) ;; *) extra=$extra,file=$d/PROTOCOL.INI=WINDOWS/PROTOCOL.INI ;; esac
    fi
    # (#rules NAME=V...: the administrator's, in WFWSYS.CFG)
    rules=$(sed -n 's/^#rules //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null | head -1)
    if [ -n "$rules" ]; then
        "$root/tests/net/pwlset.py" "$root/.tools/ref/wfw311t/cdrive/WINDOWS/WFWSYS.CFG" "$d/WFWSYS.CFG" SYSTEM 23skidoo $rules
        extra=$extra,file=$d/WFWSYS.CFG=WINDOWS/WFWSYS.CFG
    fi
    # (#logon PASSWORD; #full: the large redirectors)
    pw=$(sed -n 's/^#logon //p' "$root/tests/net/srv/$1".[ct][lx][it] 2>/dev/null | head -1)
    [ -z "$pw" ] || sed -i "s/LOGON CLI PW/LOGON CLI $pw/" "$d/GO.BAT"
    LAN_PORT=$((21000 + $(printf %s "$out$1$2" | cksum | cut -d' ' -f1) % 20000)) LAN_UNTIL=CLI \
    LAN_FETCH="NETRUN.OUT START.LOG WIN.OUT" "$root/tests/smb/lan.py" "$d/lan" "$secs" \
        $guests "CLI,start=$late,dos=$d/GO.BAT,file=$root/build/dos/NETRUN.EXE,file=$d/NETRUN.TXT$extra${NETSRV_KEYS:+,keys=}${NETSRV_KEYS//;/,keys=}" > "$d/run.txt" 2>&1
    # (clocks: two runs are never at the same time)
    tr -d '\r' < "$d/lan/CLI/NETRUN.OUT" 2>/dev/null | sed -E 's/^C:\\WINDOWS\\W?NET\.EXE /@NET /
        s/[0-9]+-[0-9]+-[0-9]+ +[0-9]+:[0-9]+ ?[AP]M/DATE AND TIME/g; s/[0-9]+\/[0-9]+\/[0-9]+ +[0-9]+:[0-9]+ ?[AP]M/DATE AND TIME/g; s/[0-9]+-[0-9]+-[0-9]+ +[0-9]+:[0-9]+[ap]$/DATE AND TIME/' > "$out/$1.$2"
    rm -rf "$d"/lan/*/tree "$d"/lan/*/hdd.img
}
# (Windows for Workgroups' server gives what was on the disk for a file's gap: "read 1 200")
# (*Shares=: Microsoft's NET START writes it, for a file server)
# (a password's stars, which Microsoft's writes into a file, and the line's end after it, which it does not)
same() {
    sed -E 's/^(Error [0-9]+): .*/\1/; s/^(Redirector version +[0-9.]+) +$/\1/; s/^(ioctld T: ok ).*/\1????/; s/^(read 1 200: ok 10d bytes, sum ).*/\1????/; /^\*+$/d; /^\*Shares=/d
        s/(password:|password for .*:|may be created:|typing it again:)(.)/\1\n\2/g' |
        sed -Ez 's/((password|password for [^\n]*|may be created|typing it again):\n)\n/\1/g; s/\n\n(The password is invalid)/\n\1/g'
}
one() {
    if [ -f "$root/tests/net/srv/$1.want" ]; then       # (Microsoft's cannot do it: seen to be right)
        [ "$ref" = "$out" ] || mkdir -p "$ref"
        cp "$root/tests/net/srv/$1.want" "$ref/$1.ms"; touch "$ref/$1.ms"
    elif ! grep -qs '^# end' "$ref/$1.ms" || [ "$root/tests/net/srv/$1.txt" -nt "$ref/$1.ms" ] || [ "$root/tests/net/srv/$1.cli" -nt "$ref/$1.ms" ]; then
        run "$1" ms || { echo "FAIL netsrv:$1: Microsoft's did not end ($out/$1.ms)"; return 1; }
        [ "$ref" = "$out" ] || cp "$out/$1.ms" "$ref/$1.ms"
    fi
    [ -f "$own" ] && [ "$own" != none ] || { echo "     netsrv:$1: $(wc -l < "$ref/$1.ms") lines of Microsoft's"; return 0; }
    run "$1" own
    want=$ref/$1.ms
    [ ! -f "$root/tests/net/srv/$1.fix" ] || { sed -E -f "$root/tests/net/srv/$1.fix" "$want" > "$out/$1.want"; want=$out/$1.want; }
    same < "$want" > "$out/$1.a"; same < "$out/$1.own" > "$out/$1.b"
    if diff "$out/$1.a" "$out/$1.b" > "$out/$1.diff"; then echo "ok   netsrv:$1: $(wc -l < "$want") lines the same"
    else echo "FAIL netsrv:$1: $(grep -c '^[<>]' "$out/$1.diff") lines differ ($out/$1.diff)"; return 1; fi
}
pids=; bad=0
for s; do one "$s" & pids="$pids $!"; done
for p in $pids; do wait "$p" || bad=$((bad + 1)); done
exit $bad
