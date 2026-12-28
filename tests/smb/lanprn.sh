#!/bin/sh
# w16's Print Manager with a real network: two Windows for Workgroups 3.11
# under QEMU on a private network (tests/smb/lan.py), one sharing a printer
# (SMBSHARE.EXE's SMBLPT), the other with LPT1 connected to it, w16's
# PRINTMAN.EXE and the job PRJ.EXE makes (tests/scripts/smb/LANPRN.txt). To
# be looked at: OUTDIR/CLIP/TK.LOG, CMP.LOG and L*.BMP.
#   usage: tests/smb/lanprn.sh OUTDIR
# LANPRN_MANAGER=1: WfW's Print Manager runs on the sharing machine, shares
# the printer and holds its queue (tests/scripts/smb/LANPRNS.txt). It is what
# holds, lets go and deletes jobs: without it the server has nobody to pass
# that on to. LANPRN_SCRIPT=FILE: another script for the client.
set -eu
root=$(cd "$(dirname "$0")/../.." && pwd)
"$root/tests/mk.sh" build/dos/PRJ.EXE build/dos/PRINTMAN.EXE build/dos/PSCRIPT.DRV build/dos/SMBSHARE.EXE build/dos/SNAP.EXE
t=${LANPRN_LOGON:-70}
export OWNRUN_WININI="devices:W16PS=pscript,LPT1: PrinterPorts:W16PS=pscript,LPT1:,15,45"
srv="prog=$root/build/dos/SMBSHARE.EXE"
[ -z "${LANPRN_MANAGER:-}" ] || srv="script=$root/tests/scripts/smb/LANPRNS.txt"
cli=${LANPRN_SCRIPT:-$root/tests/scripts/smb/LANPRN.txt}
LAN_FETCH="CMP.LOG L1.BMP L2.BMP L3.BMP L4.BMP" "$root/tests/smb/lan.py" "$1" "${LANPRN_SECS:-260}" \
    "SRVR,$srv,file=$root/build/dos/PSCRIPT.DRV=WINDOWS/SYSTEM/PSCRIPT.DRV" \
    "CLIP,start=5,script=$cli,file=$root/build/dos/PRJ.EXE,file=$root/build/dos/PRINTMAN.EXE=PMW16.EXE,file=$root/build/dos/PSCRIPT.DRV=WINDOWS/SYSTEM/PSCRIPT.DRV,keys=$t:ret,keys=$((t + 6)):ret,keys=$((t + 12)):ret,keys=$((t + 18)):ret"
