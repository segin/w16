; wstcpd.asm - WSTCP.386's DDB and dynamic links (w16's own; ARCHITECTURE.md
; 12.37). DDB as the specification of Microsoft TCP/IP-32 3.11b's has it:
; "WSTCP", device 0495h, 0.00, SDK 3.11, init order 5400C000h (behind WSOCK
; and VTCP), one service, no API.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global WSTCP_DDB, _WSTCP_DDB
WSTCP_DDB:
_WSTCP_DDB:
        dd 0
        dw 030Bh
        dw 0495h
        db 0, 0
        dw 0
        db 'WSTCP   '
        dd 5400C000h
        dd wt_ctl
        dd 0, 0, 0, 0, 0
        dd services
        dd 1
services:
        dd version

        ENTRY wt_ctl, _wstcp_control
version:
        xor ax, ax                      ; (carry clear too)
        ret

        VXDCALL _real_version, 484h, 0
        VXDCALLC _real_getheap, 484h, 0Dh, 1
        VXDCALLC _real_retheap, 484h, 0Eh, 1
        VXDCALLC _real_fillspare, 484h, 11h, 0
        VXDCALLC _heap_vmm, 1, 4Fh, 2
        VXDCALL _vtdi_version, 488h, 0
        VXDCALLC _td_lookup, 488h, 8, 1
        VXDCALL _vip_version, 489h, 0
        VXDCALLC _vip_echo, 489h, 5, 4
        VXDCALL _wsock_version, 3Eh, 0
        VXDCALL _wsock_register, 3Eh, 1
        VXDCALLC _ws_signal, 3Eh, 3, 3
