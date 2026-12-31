#!/bin/sh
# Windows for Workgroups 3.11's redirector (VREDIR.386) under QEMU, against
# an SMB server on the host (tests/smb/smbsrv.py), which only this guest
# reaches: at 10.0.2.100 on QEMU's user-mode network, through a guestfwd
# address (tests/smb/smbrelay.py), named W16HOST in the guest's LMHOSTS.
#   usage: tests/smb/clirun.sh OUTDIR SCRIPT
# SCRIPT: a file of tests/scripts/smbcli, carried out by SMBCLI.EXE
# (tests/apps/smbcli.c), after which Windows ends. CLIRUN_VREDIR=FILE: that
# VREDIR.386 in place of Microsoft's (w16's: build/win386/VREDIR.386).
# CLIRUN_OWN=1: on w16's own tree, WIN386.EXE and all, with w16's network drivers, instead of the reference.
# CLIRUN_SNAP=FILE: SNAP.EXE with that script instead (its pictures: run/NAME.png), SCRIPT is not used then.
# CLIRUN_SRV="OPTION=VALUE ...": the server's options (smbsrv.py).
# CLIRUN_PROBE=1: with the probe VxD VXN.386 (tests/vxd/vxn.c), its log in
# run/com1.txt. CLIRUN_SECS (75): the longest a run takes. CLIRUN_SYSINI,
# CLIRUN_FILES as ownrun.sh takes them. Output: SMBCLI.LOG (what the
# program saw), srv.log (the requests the server got), run/ (QEMU's).
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 script=$2
case $script in */*) ;; *) script=$root/tests/scripts/smbcli/$script.txt ;; esac
rm -rf "$out"; mkdir -p "$out"
out=$(cd "$out" && pwd)
"$root/tests/mk.sh" build/dos/SMBCLI.EXE >/dev/null
sysini=${CLIRUN_SYSINI:-} files=${CLIRUN_FILES:-}
[ -z "${CLIRUN_VREDIR:-}" ] || files="$files $CLIRUN_VREDIR=WINDOWS/SYSTEM/VREDIR.386"
if [ -n "${CLIRUN_PROBE:-}" ]; then
    "$root/tests/mk.sh" build/dos/VXN.386 >/dev/null
    files="$files $root/build/dos/VXN.386=WINDOWS/SYSTEM/VXN.386"
    sysini="$sysini 386Enh:+device=vxn.386 386Enh:VXNFor=481"
fi
# (the script's own: #srv OPTION=VALUE... for the server)
CLIRUN_SRV="$(sed -n 's/^#srv //p' "$script" ${CLIRUN_SNAP:+"$CLIRUN_SNAP"}) ${CLIRUN_SRV:-}"
# (and #keys SECS:KEY..., as OWNRUN_KEYS)
[ -n "${OWNRUN_KEYS:-}" ] || export OWNRUN_KEYS="$(sed -n 's/^#keys //p' "$script")"
tmp=$(mktemp -d)
srv=
trap 'rm -rf "$tmp"; [ -z "$srv" ] || kill $srv 2>/dev/null' EXIT
sed 's/$/\r/' "$script" > "$tmp/SMBCLI.TXT"
printf '10.0.2.100 W16HOST #PRE\r\n10.0.2.100 W16HOST2 #PRE\r\n' > "$tmp/LMHOSTS"
# (and the script's: #lmhosts LINE)
sed -n 's/^#lmhosts //p' "$script" ${CLIRUN_SNAP:+"$CLIRUN_SNAP"} | sed 's/$/\r/' >> "$tmp/LMHOSTS"
# (NAME.bat beside NAME.txt: batch lines "run C:\SMBCLI.PIF" carries out in a
# DOS session of their own, with NETDOS.EXE at hand, their output added to
# SMBCLI.LOG. Not SMBCLI.BAT: MS-DOS 3.30 runs SMBCLI.EXE for that)
if [ -f "${script%.txt}.bat" ]; then
    "$root/tests/mk.sh" build/dos/NETDOS.EXE >/dev/null
    sed 's/$/\r/' "${script%.txt}.bat" > "$tmp/DAY.BAT"
    printf '@ECHO OFF\r\nC:\\COMMAND /C C:\\DAY.BAT > C:\\SMBCLI.OUT\r\nECHO x > C:\\DONE\r\n' > "$tmp/SMBDAY.BAT"
    python3 "$root/tools/mkpif.py" "$root/.tools/ref/wfw311t/cdrive/WINDOWS/DOSPRMPT.PIF" "$tmp/SMBCLI.PIF" \
        title=DAY 'program=C:\SMBDAY.BAT' 'dir=C:\' windowed=1 background=1 allowclose=1
    files="$files $tmp/DAY.BAT $tmp/SMBDAY.BAT $tmp/SMBCLI.PIF $root/build/dos/NETDOS.EXE"
fi
wd=WINDOWS ref=1
if [ -n "${CLIRUN_OWN:-}" ]; then
    wd=W16 ref=
    drivers="NDIS NE2000 VTDI VIP VDHCP VTCP VNBT VNETBIOS WSOCK WSTCP IFSMGR VNETSUP VREDIR"
    # shellcheck disable=SC2046
    "$root/tests/mk.sh" build/win386/WIN386.EXE $(for f in $drivers; do echo "build/win386/$f.386"; done) > /dev/null
    for f in $drivers; do files="$files $root/build/win386/$f.386=W16/SYSTEM/$f.386"; done
    printf '%s\r\n' '[NE2000]' 'Adapters=NE2000CARD' '' '[NE2000CARD]' 'IOBASE=0x300' 'INTERRUPT=3' > "$tmp/PROTOCOL.INI"
    files="$files $tmp/PROTOCOL.INI=W16/PROTOCOL.INI $root/build/win386/WIN386.EXE=W16/SYSTEM/WIN386.EXE"
    "$root/tests/mk.sh" build/dos/W16NET.DRV > /dev/null
    files="$files $root/build/dos/W16NET.DRV=W16/SYSTEM/W16NET.DRV"
    sysini="$sysini boot:network.drv=w16net.drv"
    for i in network=vnetbios.386,vnetsup.386,vredir.386 netmisc=ndis.386 netcard=ne2000.386 transport=vip.386,vdhcp.386,vtdi.386,vtcp.386,vnbt.386 \
        netmisc=wsock.386 netmisc=wstcp.386 device=ifsmgr.386; do sysini="$sysini 386Enh:+$i"; done
    sysini="$sysini MSTCP:Interfaces=NE2000CARD0 NE2000CARD0:Binding=NE2000CARD NE2000CARD0:IPAddress=0.0.0.0 NE2000CARD0:IPMask=0.0.0.0
        NBT:LANABASE=0 NBT:EnableDNS=0 DNS:HostName=w16 Network:ComputerName=W16TEST Network:Workgroup=WORKGROUP Network:UserName=W16TEST"
fi
prog=SMBCLI.EXE log=SMBCLI.LOG
if [ -n "${CLIRUN_SNAP:-}" ]; then
    "$root/tests/mk.sh" build/dos/SNAP.EXE > /dev/null
    prog=SNAP.EXE log=TK.LOG
    sed '/^#/d; s/$/\r/' "$CLIRUN_SNAP" > "$tmp/SNAP.TXT"
    files="$files $tmp/SNAP.TXT"
fi
port=${CLIRUN_PORT:-$((20000 + $$ % 20000))}
# (the reference stops during start-up now and then: tried again)
for try in 1 2 3 4 5 6; do
    : > "$out/srv.log"
    # shellcheck disable=SC2086
    python3 "$root/tests/smb/smbsrv.py" "$port" "$out/srv.log" $CLIRUN_SRV > "$out/srv.err" 2>&1 &
    srv=$!
    # shellcheck disable=SC2086
    OWNRUN_REF=$ref OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" \
        OWNRUN_GUESTFWD="tcp:10.0.2.100:139-cmd:$root/tests/smb/smbrelay.py" SMBRELAY_PORT=$port \
        OWNRUN_SECS=${CLIRUN_SECS:-75} OWNRUN_SYSINI="NBT:LmHostFile=C:\\$wd\\LMHOSTS $sysini" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/$prog" \
        -- "$tmp/SMBCLI.TXT" "$tmp/LMHOSTS=$wd/LMHOSTS" $files > "$out/run.txt" 2>&1 || true
    kill $srv 2>/dev/null || true
    srv=
    if [ $prog = SNAP.EXE ]; then
        MTOOLS_SKIP_CHECK=1 mcopy -n -o -i "$out/run/hdd.img@@32256" ::TK.LOG "::*.BMP" "$out/run" 2>/dev/null || true
        MTOOLS_SKIP_CHECK=1 mcopy -n -o -i "$out/run/hdd.img@@32256" ::W16/WIN.INI "$out/run" 2>/dev/null || true
        for f in "$out/run/"*.BMP; do if [ -f "$f" ]; then magick "$f" "${f%.BMP}.png" && rm "$f"; fi; done
    fi
    [ ! -s "$out/run/$log" ] || break
    [ -z "${CLIRUN_ONCE:-}" ] || break
    echo "clirun: Windows did not start (try $try)"
done
tr -d '\r' < "$out/run/$log" > "$out/$log" 2>/dev/null || true
# (all of it, its last command being VER, or none: a session that was ended
# has left whatever DOS had written by then)
if grep -q 'DOS Version' "$out/run/SMBCLI.OUT" 2>/dev/null; then
    tr -d '\r\032' < "$out/run/SMBCLI.OUT" >> "$out/SMBCLI.LOG"
fi
[ -n "${CLIRUN_KEEP:-}" ] || rm -rf "$out/run/tree" "$out/run/hdd.img"
if grep -q 'still running' "$out/run.txt"; then echo "clirun: Windows did not end ($out/run/screen.ppm)"; exit 1; fi
