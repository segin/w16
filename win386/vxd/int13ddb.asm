; int13ddb.asm - w16's INT13 module (the INT 13h translation device): DDB,
; service table, entry points and dynamic links (ARCHITECTURE.md 12.25).
; DDB as Windows 3.1's INT13's (docs/win386-services.md): "INT13", device
; 0020h, 3.10, init order 42000000h, 5 services, no API procedures.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global INT13_DDB
INT13_DDB:
        dd 0
        dw 030Ah
        dw 0020h
        db 3, 10
        dw 0
        db 'INT13   '
        dd 42000000h
        dd int13_ctl
        dd 0, 0, 0, 0, 0
        dd svc_table
        dd 5

        ENTRY int13_ctl, _int13_control
        ENTRY int13_cplt, _int13_complete
        SERVICES _int13_service, 5

        VXDCALL _blockdev_send, 10h, 04h    ; BlockDev_Send_Command
        VXDCALLC _vmm_lin_page_lock, 1, 63h, 3      ; _LinPageLock
        VXDCALLC _vmm_lin_page_unlock, 1, 64h, 3    ; _LinPageUnlock
