; vxmkddb.asm - VXMK.386, the probe VxD that plays a MIDI keyboard (w16's own, test only;
; tests/vxd/vxmk.c): the DDB and the dynamic links. No device ID, no services.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXMK_DDB
VXMK_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'VXMK    '
        dd 60000000h
        dd vxmk_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxmk_ctl, _vxmk_control
        ENTRY vxmk_time, _vxmk_timer
        ENTRY vxmk_io, _vxmk_ports
global _p_timer, _p_io
_p_timer: dd vxmk_time
_p_io:  dd vxmk_io
        VXDCALL _vmm_time_out, 1, 3Ch
        VXDCALL _vmm_install_io, 1, 96h
