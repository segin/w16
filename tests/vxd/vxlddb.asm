; vxlddb.asm - VXL.386, the probe VxD that is a NetBIOS provider (w16's
; own, test only; tests/vxd/vxl.c): the DDB, the entries and the dynamic
; links. No device ID, no services, no API; init order 60000000h, after
; the virtual NetBIOS device's.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXL_DDB
VXL_DDB:
        dd 0
        dw 030Ah
        dw 0                            ; Undefined_Device_ID
        db 1, 0
        dw 0
        db 'VXL     '
        dd 60000000h
        dd vxl_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxl_ctl, _vxl_control
        ENTRY vxl_ncb, _vxl_command
        ENTRY vxl_time, _vxl_timeout
        ENTRY vxl_post, _vxl_posted
global _p_ncb, _p_time, _p_post
_p_ncb:  dd vxl_ncb
_p_time: dd vxl_time
_p_post: dd vxl_post

        VXDCALL _vnb_version, 14h, 0
        VXDCALL _vnb_register, 14h, 1
        VXDCALL _vnb_submit, 14h, 2
        VXDCALL _vnb_enum, 14h, 3
        VXDCALL _vmm_time_out, 1, 3Ch
        VXDCALL _vmm_nest, 1, 83h
        VXDCALL _vmm_nest_end, 1, 86h
        VXDCALL _vmm_ints, 1, 1Ah
        VXDCALL _vmm_resume, 1, 85h
