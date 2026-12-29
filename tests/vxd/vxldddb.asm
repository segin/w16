; vxldddb.asm - VXLD.386, the probe VxD that asks VXDLDR.386 for its services
; (w16's own, test only; tests/vxd/vxld.c). No device ID, no services, no API;
; init order after VXDLDR.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXLD_DDB
VXLD_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'VXLD    '
        dd 0E0000000h
        dd vxld_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxld_ctl, _vxld_control
        VXDCALL _ldr_0, 27h, 0
        VXDCALL _ldr_1, 27h, 1
        VXDCALL _ldr_2, 27h, 2
        VXDCALL _ldr_3, 27h, 3
        VXDCALL _ldr_4, 27h, 4
        VXDCALL _ldr_5, 27h, 5
        VXDCALL _vmm_profile_dec, 1, 0ABh
