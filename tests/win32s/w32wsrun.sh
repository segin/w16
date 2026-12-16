#!/bin/sh
# W32WS (tests/win32s/w32ws.c: WSOCK32) built, then run under QEMU on 3.1
# with Microsoft's Win32s (ref) and on w16's own (own), each with the fake
# WINSOCK.DLL (tests/win32s/wsfake.c) in the Windows directory (W32WSRUN_NOWS=1:
# without one); each run's C:\W32WS.LOG and C:\W32WS.WSF kept in
# OUTDIR/<which>, and with both, compared.
#   usage: tests/win32s/w32wsrun.sh OUTDIR [ref|own]   (default both)
# W32WSRUN_TCP=1: on a real Windows Sockets instead, WfW 3.11 with Win32s and
# Microsoft's TCP/IP-32 (.tools/ref/wfw311t, tests/wfwnetsetup.sh) on QEMU's
# user-mode network, a HOSTS file naming the probe's hosts 10.0.2.2, the
# probe's TCP connection to the test host's SSH (10.0.2.2:22): "ref"
# with Microsoft's Win32s, "own" with w16's whole Win32s in its place (its
# W32S device on Microsoft's VMM, w16's WSOCK32 on TCP/IP-32's WINSOCK).
# W32WSRUN_VMM=1 (with W32WSRUN_TCP): on w16's WIN386 in place of WfW's,
# with what w16 does not run yet left out of SYSTEM.INI: VSHARE.386, VRedir
# and SERVER (no VNETBIOS of w16's) and so WfW's network driver.
set -eu
unset DISPLAY WAYLAND_DISPLAY
root=$(cd "$(dirname "$0")/../.." && pwd)
out=$1 which=${2:-both}
mkdir -p "$out"
out=$(cd "$out" && pwd)
W=${WATCOM:-/opt/watcom}
make -C "$root" build/tests/WINSOCK.DLL >/dev/null
PATH=$W/binl64:$PATH WATCOM=$W wcc386 -q -bt=nt -zl -s -3s -ox -oi -ecc -ei -i="$W/h" -i="$W/h/nt" \
    -fo="$out/w32ws.obj" "$root/tests/win32s/w32ws.c"
PATH=$W/binl64:$PATH WATCOM=$W wlink option quiet system nt_win runtime windows=3.10 \
    name "$out/W32WS.EXE" file "$out/w32ws.obj" option start=_w32wsmain \
    library kernel32,user32 libpath "$W/lib386/nt"
if [ -n "${W32WSRUN_TCP:-}" ]; then
    make -C "$root" build/dos/WSOCK32.DLL >/dev/null
    printf '10.0.2.2 example.w16 async.w16\r\n' > "$out/HOSTS"
fi
for k in ref own; do
    [ "$which" = both ] || [ "$which" = $k ] || continue
    if [ -n "${W32WSRUN_TCP:-}" ]; then
        files="-- $out/HOSTS=WINDOWS/HOSTS"
        if [ $k = own ]; then
            # w16's Win32s in for Microsoft's (its device, W32SYS, WIN32S16,
            # WIN32S.EXE and every Win32 DLL of w16's, WSOCK32 among them)
            make -C "$root" build/win386/W32S.386 >/dev/null
            files="$files $root/build/dos/W32SYS.DLL=WINDOWS/SYSTEM/W32SYS.DLL"
            files="$files $root/build/dos/WIN32S16.DLL=WINDOWS/SYSTEM/WIN32S16.DLL"
            files="$files $root/build/dos/WIN32S.EXE=WINDOWS/SYSTEM/WIN32S/WIN32S.EXE"
            files="$files $root/build/win386/W32S.386=WINDOWS/SYSTEM/WIN32S/W32S.386"
            for f in W32SKRNL.DLL USER32.DLL GDI32.DLL SHELL32.DLL ADVAPI32.DLL COMDLG32.DLL LZ32.DLL VERSION.DLL \
                     WINMM.DLL OLECLI32.DLL OLESVR32.DLL OLE32.DLL OLEAUT32.DLL COMCTL32.DLL WINSPOOL.DRV \
                     NETAPI32.DLL CRTDLL.DLL OLEDLG.DLL RICHED32.DLL WSOCK32.DLL MPR.DLL; do
                make -C "$root" "build/dos/$f" >/dev/null
                files="$files $root/build/dos/$f=WINDOWS/SYSTEM/WIN32S/$f"
            done
        fi
        [ -z "${W32WSRUN_ASYNC:-}" ] || { : > "$out/W32WS.ASY"; files="$files $out/W32WS.ASY"; }
        sysini=${W32WSRUN_SYSINI:-}
        if [ -n "${W32WSRUN_VMM:-}" ]; then
            make -C "$root" build/win386/WIN386.EXE >/dev/null
            files="$files $root/build/win386/WIN386.EXE=WINDOWS/SYSTEM/WIN386.EXE"
            sysini="$sysini 386Enh:-device=vshare.386 386Enh:network=*vnetbios,*vwc,vnetsup.386 boot:network.drv="
        fi
        # shellcheck disable=SC2086
        env OWNRUN_REF=1 OWNRUN_NET=1 W16_WIN32S_REF="$root/.tools/ref/wfw311t/cdrive" OWNRUN_SYSINI="$sysini" \
            OWNRUN_WININI="w32ws:host=10.0.2.2 w32ws:port=22 ${W32WSRUN_WININI:-}" \
            OWNRUN_SECS=${W32WSRUN_SECS:-180} "$root/tests/win32s/ownrun.sh" "$out/$k" "$out/W32WS.EXE" $files \
            > "$out/$k.txt" 2>&1 || true
        continue
    fi
    # (the Windows directory: the reference's WINDOWS, w16's W16)
    if [ $k = ref ]; then set -- OWNRUN_REF=1; wd=WINDOWS; else set --; wd=W16; fi
    files=
    [ -n "${W32WSRUN_NOWS:-}" ] || files="-- $root/build/tests/WINSOCK.DLL=$wd/WINSOCK.DLL"
    # W32WSRUN_ASYNC=1: WINSOCK's asynchronous answers waited for too (3.1's
    # WSOCK32 ends the program when one comes: w16's alone, then)
    if [ -n "${W32WSRUN_ASYNC:-}" ]; then : > "$out/W32WS.ASY"; files="$files $out/W32WS.ASY"; fi
    # shellcheck disable=SC2086
    [ -z "${W32WSRUN_NOWS:-}" ] || set -- "$@" OWNRUN_KEYS="60:ret"
    env "$@" OWNRUN_WININI="${W32WSRUN_WININI:-}" OWNRUN_SECS=${W32WSRUN_SECS:-120} \
        "$root/tests/win32s/ownrun.sh" "$out/$k" "$out/W32WS.EXE" $files \
        > "$out/$k.txt" 2>&1 || true
done
[ "$which" = both ] || exit 0
bad=0
for f in W32WS.LOG W32WS.WSF; do
    [ -f "$out/ref/$f" ] || continue
    if cmp -s "$out/ref/$f" "$out/own/$f"; then echo "ok   $f as 3.1's"
    else echo "FAIL $f: $(diff "$out/ref/$f" "$out/own/$f" 2>/dev/null | grep -c '^<') lines differ"; bad=1; fi
done
exit $bad
