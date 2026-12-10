; blockdevddb.asm - w16's BLOCKDEV module (the block device device): DDB,
; service table, entry points and dynamic links (ARCHITECTURE.md 12.25).
; DDB as Windows 3.1's BLOCKDEV's (docs/win386-services.md): "BLOCKDEV",
; device 0010h, 3.10, init order 40000000h, 7 services, no API procedures.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global BLOCKDEV_DDB
BLOCKDEV_DDB:
        dd 0
        dw 030Ah
        dw 0010h
        db 3, 10
        dw 0
        db 'BLOCKDEV'
        dd 40000000h
        dd blockdev_ctl
        dd 0, 0, 0, 0, 0
        dd svc_table
        dd 7

        ENTRY blockdev_ctl, _blockdev_control
        ENTRY blockdev_i13, _blockdev_int13
        SERVICES _blockdev_service, 7

        VXDCALL _vmm_hook_v86_int, 1, 41h
        VXDCALL _int13_svc0, 20h, 00h       ; Int13_Get_Version
        VXDCALL _int13_svc1, 20h, 01h       ; Int13_Device_Registered
        VXDCALL _int13_svc2, 20h, 02h       ; Int13_Translate_VM_Int
