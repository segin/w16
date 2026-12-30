; vxdiddb.asm - VXDI.386, the probe VxD that fails (w16's own, test only;
; tests/vxd/vxdi.c): the DDB and the dynamic links. No device ID, no services.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXDI_DDB
VXDI_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'VXDI    '
        dd 60000000h
        dd vxdi_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxdi_ctl, _vxdi_control
        ENTRY vxdi_time, _vxdi_timer
        ENTRY vxdi_int13, _vxdi_disk
global _p_timer, _p_disk
_p_timer: dd vxdi_time
_p_disk:  dd vxdi_int13
        VXDCALL _vmm_hook_int, 1, 41h
        VXDCALL _vmm_profile_dec, 1, 0ABh
        VXDCALL _vmm_time_out, 1, 3Ch
        VXDCALL _vmm_fatal, 1, 0BEh
        VXDCALL _vmm_crash, 1, 2Fh
