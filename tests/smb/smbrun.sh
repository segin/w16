#!/bin/sh
# Windows for Workgroups 3.11's file server (VSERVER.386) under QEMU, asked
# from the host with SMB requests over TCP (tests/smb/smbprobe.py).
#   usage: tests/smb/smbrun.sh OUTDIR [SCENARIO...]
# SMBRUN_VSERVER=FILE: that VSERVER.386 in place of Microsoft's (w16's:
# build/win386/VSERVER.386). SMBRUN_PROBE=1: with the probe VxD VXN.386
# (tests/vxd/vxn.c), what the server says to the drivers around it in
# run/com1.txt. The program started with Windows (SMBRUN_PROG, with
# SMBRUN_ARGS) is SMBSHARE.EXE, which makes the shares. SMBRUN_SECS: the
# most a run takes (300); it ends when the scenarios are done.
# SMBRUN_FILES="FILE ...": more files for C:\. The reference is WfW 3.11 with TCP/IP-32
# (.tools/ref/wfw311t, tests/wfwnetsetup.sh), sharing turned on. Output:
# smb.txt (the replies), SMBSHARE.LOG (the API's answers), AUDIT.LOG
# (the event log, auditread.py; with [network] AuditEnabled=1), smb.err, run/ (the QEMU run: screen.ppm, com1.txt).
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1; shift
rm -rf "$out"; mkdir -p "$out"
out=$(cd "$out" && pwd)
port=${SMBRUN_PORT:-$((20000 + $$ % 20000))}
name=W16REFER
files=${SMBRUN_FILES:-} probeini=
[ -z "${SMBRUN_VSERVER:-}" ] || files="$files $SMBRUN_VSERVER=WINDOWS/SYSTEM/VSERVER.386"
if [ -n "${SMBRUN_PROBE:-}" ]; then
    "$root/tests/mk.sh" build/dos/VXN.386 >/dev/null
    files="$files $root/build/dos/VXN.386=WINDOWS/SYSTEM/VXN.386"
    probeini='386Enh:+device=vxn.386'
fi
[ -n "${SMBRUN_PROG:-}" ] || "$root/tests/mk.sh" build/dos/SMBSHARE.EXE >/dev/null
# (the reference stops during start-up now and then: tried again)
for try in 1 2 3; do
    rm -f "$out/done"
    { python3 -I "$root/tests/smb/smbprobe.py" 127.0.0.1 "$port" $name "$@" > "$out/smb.txt" 2> "$out/smb.err" || true
      sleep "${SMBRUN_AFTER:-3}"; : > "$out/done"; } &
    probe=$!
    # shellcheck disable=SC2086
    OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" OWNRUN_STOP=$out/done \
        OWNRUN_HOSTFWD="tcp:127.0.0.1:$port-:139" OWNRUN_SECS=${SMBRUN_SECS:-300} \
        OWNRUN_SYSINI="network:FileSharing=Yes network:PrintSharing=Yes network:EnableSharing=yes $probeini ${SMBRUN_SYSINI:-}" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "${SMBRUN_PROG:-$root/build/dos/SMBSHARE.EXE}" ${SMBRUN_ARGS:-} -- $files > "$out/run.txt" 2>&1 || true
    pkill -P $probe 2>/dev/null || true
    kill $probe 2>/dev/null || true
    wait $probe 2>/dev/null || true
    grep -q '^no server' "$out/smb.txt" || [ ! -s "$out/smb.txt" ] || break
    [ -z "${SMBRUN_ONCE:-}" ] || break
    echo "smbrun: no server (try $try)"
done
cp "$out/run/SMBSHARE.LOG" "$out/" 2>/dev/null || true
MTOOLS_SKIP_CHECK=1 mcopy -n -i "$out/run/hdd.img@@32256" ::/WINDOWS/AUDIT.LOG "$out/AUDIT.LOG" 2>/dev/null || true
grep -c '' "$out/smb.txt" | sed 's/$/ lines/'
