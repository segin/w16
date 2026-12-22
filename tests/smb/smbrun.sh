#!/bin/sh
# Windows for Workgroups 3.11's file server (VSERVER.386) under QEMU, asked
# from the host with SMB requests over TCP (tests/smb/smbprobe.py).
#   usage: tests/smb/smbrun.sh OUTDIR [SCENARIO...]
# SMBRUN_VSERVER=FILE: that VSERVER.386 in place of Microsoft's (w16's:
# build/win386/VSERVER.386). SMBRUN_PROBE=1: with the probe VxD VXN.386
# (tests/vxd/vxn.c), what the server says to the drivers around it in
# run/com1.txt. SMBRUN_FILES="FILE ...": more files for C:\. The reference is WfW 3.11 with TCP/IP-32
# (.tools/ref/wfw311t, tests/wfwnetsetup.sh), sharing turned on. Output:
# smb.txt (the replies; not masked yet: session keys, challenges and
# times vary), smb.err, run/ (the QEMU run: screen.ppm, com1.txt).
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1; shift
rm -rf "$out"; mkdir -p "$out"
out=$(cd "$out" && pwd)
port=${SMBRUN_PORT:-$((20000 + $$ % 20000))}
name=W16REFER
python3 -I "$root/tests/smb/smbprobe.py" 127.0.0.1 "$port" $name "$@" > "$out/smb.txt" 2> "$out/smb.err" &
probe=$!
files=${SMBRUN_FILES:-} probeini=
[ -z "${SMBRUN_VSERVER:-}" ] || files="$files $SMBRUN_VSERVER=WINDOWS/SYSTEM/VSERVER.386"
if [ -n "${SMBRUN_PROBE:-}" ]; then
    make -C "$root" build/dos/VXN.386 >/dev/null
    files="$files $root/build/dos/VXN.386=WINDOWS/SYSTEM/VXN.386"
    probeini='386Enh:+device=vxn.386'
fi
# shellcheck disable=SC2086
OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" \
    OWNRUN_HOSTFWD="tcp:127.0.0.1:$port-:139" OWNRUN_SECS=${SMBRUN_SECS:-150} \
    OWNRUN_SYSINI="network:FileSharing=Yes network:PrintSharing=Yes network:EnableSharing=yes $probeini ${SMBRUN_SYSINI:-}" \
    "$root/tests/win32s/ownrun.sh" "$out/run" "${SMBRUN_PROG:-$root/build/dos/CLOCK.EXE}" -- $files > "$out/run.txt" 2>&1 || true
kill $probe 2>/dev/null || true
wait $probe 2>/dev/null || true
grep -c '' "$out/smb.txt" | sed 's/$/ lines/'
