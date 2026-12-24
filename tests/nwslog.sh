#!/bin/bash
# nwslog.sh - what WfW 3.11's Network Setup and TCP/IP-32's setup DLL
# (TCP32UI.DLL) say to each other, while TCP/IP is installed
# (tests/wfwnetsetup.sh): recorded by tests/apps/nwslog.c and nwswrap.c, for
# w16's TCP32UI.DLL (shell/tcp32ui; ARCHITECTURE.md 15.25).
#   usage: tests/nwslog.sh OUTDIR [TCP32UI.DLL]
# Without a file: Microsoft's, a scratch copy whose imports of WFWSETUP lead to
# the recorder. Left in OUTDIR: nwslog.txt, setup/ (wfwnetsetup.sh's, with the
# screens). NWSLOG_STEPS: other steps. NWSLOG_FROM=OUTDIR: go on from an
# earlier run's installation.
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
rm -rf "$1"; mkdir -p "$1/files" "$1/add"; out=$(cd "$1" && pwd)
make -s -C "$root" build/dos/WFWSETLG.DLL build/dos/NWSWRAP.DLL > /dev/null
ui=${2:-}
[ -n "$ui" ] || ui=$(find "$root/.tools/tcpip32/" -name TCP32UI.DLL | head -1)
cp "$ui" "$out/add/TCP32UO.DLL"; chmod u+w "$out/add/TCP32UO.DLL"
python3 "$root/tools/nerename.py" "$out/add/TCP32UO.DLL" --import WFWSETUP=WFWSETLG
cp "$root/build/dos/WFWSETLG.DLL" "$out/add/"
cp "$root/build/dos/NWSWRAP.DLL" "$out/files/TCP32UI.DLL"
[ -z "${NWSLOG_FROM:-}" ] || { export WFWNETSETUP_REF=$(cd "$NWSLOG_FROM" && pwd)/setup/c; rm -f "$WFWNETSETUP_REF/NWSLOG.TXT"; }
WFWNETSETUP_FILES=$out/files WFWNETSETUP_ADD=$out/add WFWNETSETUP_STEPS=${NWSLOG_STEPS:-} \
    "$root/tests/wfwnetsetup.sh" "$out/setup" > "$out/setup.txt" 2>&1 || cat "$out/setup.txt"
cp "$out/setup/c/NWSLOG.TXT" "$out/nwslog.txt"
