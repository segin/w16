; rtl8139d.asm - RTL8139.386's DDB, entry point and links to NDIS (w16's own;
; ARCHITECTURE.md 12.49): init order 54004000h, behind NDIS, before the
; protocols. No services, no API, no device number.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global RTL8139_DDB, _RTL8139_DDB
RTL8139_DDB:
_RTL8139_DDB:
        dd 0
        dw 030Bh
        dw 0
        db 3, 0
        dw 0
        db 'RTL8139 '
        dd 54004000h
        dd rtl_ctl
        dd 0, 0, 0, 0, 0
        dd 0
        dd 0

        ENTRY rtl_ctl, _card_control

%include "cardlink.inc"
        VXDCALLC _nd_alloc_shared, 28h, 48h, 5
        VXDCALLC _nd_free_shared, 28h, 49h, 5
