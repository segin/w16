#!/bin/sh
# Windows for Workgroups 3.11's redirector (VREDIR.386) under QEMU, against
# an SMB server on the host (tests/smb/smbsrv.py), which only this guest
# reaches: at 10.0.2.100 on QEMU's user-mode network, through a guestfwd
# address (tests/smb/smbrelay.py), named W16HOST in the guest's LMHOSTS.
#   usage: tests/smb/clirun.sh OUTDIR SCRIPT
# SCRIPT: a file of tests/scripts/smbcli, carried out by SMBCLI.EXE
# (tests/apps/smbcli.c), after which Windows ends. CLIRUN_VREDIR=FILE: that
# VREDIR.386 in place of Microsoft's (w16's: build/win386/VREDIR.386).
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
CLIRUN_SRV="$(sed -n 's/^#srv //p' "$script") ${CLIRUN_SRV:-}"
# (and #keys SECS:KEY..., as OWNRUN_KEYS)
[ -n "${OWNRUN_KEYS:-}" ] || export OWNRUN_KEYS="$(sed -n 's/^#keys //p' "$script")"
tmp=$(mktemp -d)
srv=
trap 'rm -rf "$tmp"; [ -z "$srv" ] || kill $srv 2>/dev/null' EXIT
sed 's/$/\r/' "$script" > "$tmp/SMBCLI.TXT"
printf '10.0.2.100 W16HOST #PRE\r\n10.0.2.100 W16HOST2 #PRE\r\n' > "$tmp/LMHOSTS"
# (and the script's: #lmhosts LINE)
sed -n 's/^#lmhosts //p' "$script" | sed 's/$/\r/' >> "$tmp/LMHOSTS"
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
port=${CLIRUN_PORT:-$((20000 + $$ % 20000))}
# (the reference stops during start-up now and then: tried again)
for try in 1 2 3 4 5 6; do
    : > "$out/srv.log"
    # shellcheck disable=SC2086
    python3 "$root/tests/smb/smbsrv.py" "$port" "$out/srv.log" $CLIRUN_SRV > "$out/srv.err" 2>&1 &
    srv=$!
    # shellcheck disable=SC2086
    OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" \
        OWNRUN_GUESTFWD="tcp:10.0.2.100:139-cmd:$root/tests/smb/smbrelay.py" SMBRELAY_PORT=$port \
        OWNRUN_SECS=${CLIRUN_SECS:-75} OWNRUN_SYSINI="NBT:LmHostFile=C:\\WINDOWS\\LMHOSTS $sysini" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/SMBCLI.EXE" \
        -- "$tmp/SMBCLI.TXT" "$tmp/LMHOSTS=WINDOWS/LMHOSTS" $files > "$out/run.txt" 2>&1 || true
    kill $srv 2>/dev/null || true
    srv=
    [ ! -s "$out/run/SMBCLI.LOG" ] || break
    [ -z "${CLIRUN_ONCE:-}" ] || break
    echo "clirun: Windows did not start (try $try)"
done
tr -d '\r' < "$out/run/SMBCLI.LOG" > "$out/SMBCLI.LOG" 2>/dev/null || true
# (all of it, its last command being VER, or none: a session that was ended
# has left whatever DOS had written by then)
if grep -q 'DOS Version' "$out/run/SMBCLI.OUT" 2>/dev/null; then
    tr -d '\r\032' < "$out/run/SMBCLI.OUT" >> "$out/SMBCLI.LOG"
fi
[ -n "${CLIRUN_KEEP:-}" ] || rm -rf "$out/run/tree" "$out/run/hdd.img"
if grep -q 'still running' "$out/run.txt"; then echo "clirun: Windows did not end ($out/run/screen.ppm)"; exit 1; fi
