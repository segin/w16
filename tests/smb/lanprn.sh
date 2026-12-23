#!/bin/sh
# w16's Print Manager with a real network: two Windows for Workgroups 3.11
# under QEMU on a private network (tests/smb/lan.py), one sharing a printer
# (SMBSHARE.EXE's SMBLPT), the other with LPT1 connected to it, w16's
# PRINTMAN.EXE and the job PRJ.EXE makes (tests/scripts/smb/LANPRN.txt). To
# be looked at: OUTDIR/CLIP/TK.LOG, CMP.LOG and L*.BMP.
#   usage: tests/smb/lanprn.sh OUTDIR
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
make -s -C "$root" build/dos/PRJ.EXE build/dos/PRINTMAN.EXE build/dos/PSCRIPT.DRV build/dos/SMBSHARE.EXE build/dos/SNAP.EXE
t=${LANPRN_LOGON:-70}
export OWNRUN_WININI="devices:W16PS=pscript,LPT1: PrinterPorts:W16PS=pscript,LPT1:,15,45"
LAN_FETCH="CMP.LOG L1.BMP L2.BMP L3.BMP L4.BMP" "$root/tests/smb/lan.py" "$1" "${LANPRN_SECS:-260}" \
    "SRVR,prog=$root/build/dos/SMBSHARE.EXE,file=$root/build/dos/PSCRIPT.DRV=WINDOWS/SYSTEM/PSCRIPT.DRV" \
    "CLIP,start=5,script=$root/tests/scripts/smb/LANPRN.txt,file=$root/build/dos/PRJ.EXE,file=$root/build/dos/PRINTMAN.EXE=PMW16.EXE,file=$root/build/dos/PSCRIPT.DRV=WINDOWS/SYSTEM/PSCRIPT.DRV,keys=$t:ret,keys=$((t + 6)):ret,keys=$((t + 12)):ret,keys=$((t + 18)):ret"
