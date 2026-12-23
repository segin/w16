#!/bin/sh
# File Manager in a networked Windows for Workgroups 3.11 (the reference
# with networking, tests/wfwnetsetup.sh) under QEMU, file sharing on: a
# SNAP script run there, with Microsoft's WINFILE.EXE or another, and an SMB
# server (tests/smb/smbsrv.py: \\W16HOST, shares DATA, RO, PW) that only
# this guest reaches. tests/wfobs.sh's counterpart where a network driver is
# needed (Share As, network drives).
#   usage: tests/wfnetobs.sh SCRIPT.txt OUTDIR
# WFOBS_EXE=FILE: that WINFILE.EXE; WFOBS_COMMCTRL=FILE: that COMMCTRL.DLL.
# Script directives: "; wfini: SEC:KEY=VALUE" a WINFILE.INI key, "; sysini:
# SEC:KEY=VALUE" a SYSTEM.INI key (no blanks), "; cli: COMMAND" a line of
# SMBCLI.EXE's script (tests/apps/smbcli.c; run it with "run
# C:\SMBCLI.EXE"), "; secs: N" the longest it takes (150), "; put:
# SRC=DEST" a file of the checkout as C:\DEST, "; get: PATH" a file to bring
# back. The script ends with
# "exitwin". C:\WFTEST is tests/scripts/winfile/mktree.py's.
# OUTDIR gets the screens (*.BMP), log.txt (SNAP's), WINFILE.INI, srv.log
# (what the server was asked), run/ (QEMU's).
set -eu
unset DISPLAY WAYLAND_DISPLAY     # headless only: never the user's desktop
root=$(cd "$(dirname "$0")/.." && pwd)
script=$1 out=$2
rm -rf "$out"; mkdir -p "$out"
out=$(cd "$out" && pwd)
make -s -C "$root" build/dos/SNAP.EXE build/dos/SMBCLI.EXE > /dev/null
ref=$root/.tools/ref/wfw311t/cdrive
tmp=$(mktemp -d)
srv=
trap 'rm -rf "$tmp"; [ -z "$srv" ] || kill $srv 2>/dev/null' EXIT
sed 's/$/\r/' "$script" > "$tmp/SNAP.TXT"
printf '10.0.2.100 W16HOST #PRE\r\n' > "$tmp/LMHOSTS"
files="$tmp/SNAP.TXT $tmp/LMHOSTS=WINDOWS/LMHOSTS"
{ sed -n 's/^; cli: *//p' "$script"; echo stay; } | sed 's/$/\r/' > "$tmp/SMBCLI.TXT"
files="$files $tmp/SMBCLI.TXT $root/build/dos/SMBCLI.EXE"
printf '\r\n' > "$tmp/WINFILE.INI"
sed -n 's/^; wfini: *//p' "$script" | while IFS= read -r s; do
    python3 -I "$root/tests/scripts/iniset.py" "$tmp/WINFILE.INI" "$s"
done
files="$files $tmp/WINFILE.INI=WINDOWS/WINFILE.INI"
sysini="network:FileSharing=Yes network:PrintSharing=Yes network:EnableSharing=yes"
sysini="$sysini $(sed -n 's/^; sysini: *//p' "$script" | tr '\n' ' ')"
if [ -n "${WFOBS_EXE:-}" ]; then
    # (padded to the original's size: both list the same bytes)
    cp "$WFOBS_EXE" "$tmp/WINFILE.EXE"
    ms=$(stat -c %s "$ref/WINDOWS/WINFILE.EXE")
    [ "$(stat -c %s "$tmp/WINFILE.EXE")" -gt "$ms" ] || truncate -s "$ms" "$tmp/WINFILE.EXE"
    files="$files $tmp/WINFILE.EXE=WINDOWS/WINFILE.EXE"
    sysini="$sysini w16:FileManagerWfW=1"
fi
[ -z "${WFOBS_COMMCTRL:-}" ] || files="$files $WFOBS_COMMCTRL=WINDOWS/SYSTEM/COMMCTRL.DLL"
for p in $(sed -n 's/^; put: *//p' "$script"); do files="$files $root/${p%%=*}=${p#*=}"; done
python3 -I "$root/tests/scripts/winfile/mktree.py" "$tmp/tree" > /dev/null
files="$files $tmp/tree/WFTEST=WFTEST"
secs=$(sed -n 's/^; secs: *//p' "$script")
export MTOOLS_SKIP_CHECK=1
# (the reference stops during start-up now and then: tried again)
for try in 1 2 3; do
    port=$((20000 + ($$ + try) % 20000))
    : > "$out/srv.log"
    # shellcheck disable=SC2086
    python3 "$root/tests/smb/smbsrv.py" "$port" "$out/srv.log" > "$out/srv.err" 2>&1 &
    srv=$!
    # shellcheck disable=SC2086
    OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$ref" SMBRELAY_PORT=$port \
        OWNRUN_GUESTFWD="tcp:10.0.2.100:139-cmd:$root/tests/smb/smbrelay.py" \
        OWNRUN_SECS=${secs:-150} OWNRUN_SYSINI="NBT:LmHostFile=C:\\WINDOWS\\LMHOSTS $sysini" \
        "$root/tests/win32s/ownrun.sh" "$out/run" "$root/build/dos/SNAP.EXE" -- $files > "$out/run.txt" 2>&1 || true
    kill $srv 2>/dev/null || true
    srv=
    img=$out/run/hdd.img@@32256
    mcopy -n -i "$img" ::TK.LOG "$tmp/" 2>/dev/null && break
    echo "wfnetobs: Windows did not start (try $try)"
done
[ -f "$tmp/TK.LOG" ] || exit 1
tr -d '\r' < "$tmp/TK.LOG" > "$out/log.txt"
mcopy -n -i "$img" '::*.BMP' "$out/" 2>/dev/null || true
mcopy -n -i "$img" ::WINDOWS/WINFILE.INI "$out/" 2>/dev/null || true
for f in $(sed -n 's/^; get: *//p' "$script"); do mcopy -n -i "$img" "::$f" "$out/" 2>/dev/null || true; done
mcopy -n -i "$img" ::SMBCLI.LOG "$out/" 2>/dev/null || true
rm -rf "$out/run/hdd.img" "$out/run/tree"
grep 'still running' "$out/run.txt" || true
