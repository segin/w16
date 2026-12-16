; vnetbiosd.asm - w16's VNETBIOS module (the virtual NetBIOS device): DDB,
; service table, entry points and dynamic links (ARCHITECTURE.md 12.8).
; DDB as the specification of Windows for Workgroups 3.11's VNETBIOS has
; it: "VNETBIOS", device 0014h, 3.00, SDK 3.11, init order 54000000h,
; 4 services, no V86 or PM API.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VNETBIOS_DDB
VNETBIOS_DDB:
        dd 0
        dw 030Bh
        dw 0014h
        db 3, 0
        dw 0
        db 'VNETBIOS'
        dd 54000000h
        dd vnb_ctl
        dd 0                    ; no V86 API
        dd 0                    ; no PM API
        dd 0, 0, 0
        dd svc_table
        dd 4

        ENTRY vnb_ctl, _vnetbios_control
        SERVICES _vnetbios_service, 4

        VXDCALL _vmm_get_v86_int_vector, 1, 42h
        VXDCALL _vmm_set_v86_int_vector, 1, 43h
        VXDCALLC _vmm_alloc_global_v86, 1, 0A8h, 2
