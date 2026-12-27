; vxzddb.asm - VXZ.386, the probe VxD that shows what VNETSUP has for the
; other network drivers (w16's own, test only; tests/vxd/vxz.c). No device
; ID, no services, no API; init order after all of them.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXZ_DDB
VXZ_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'VXZ     '
        dd 0E0000000h
        dd vxz_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxz_ctl, _vxz_control
        VXDCALL _ns_version, 480h, 0
        VXDCALL _ns_settings, 480h, 1
        VXDCALLC _ns_answer, 480h, 5, 3
