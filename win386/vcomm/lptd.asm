; lptd.asm - w16's LPT.386: DDB, entry points and dynamic links
; (win386/vcomm/lpt.c; ARCHITECTURE.md 12.33). DDB as Windows for
; Workgroups 3.11's: "LPT", no device number, 1.00, init order 80000000h,
; no services, no API.

        bits 32
        cpu 386
%include "vcomm.inc"

segment _TEXT public align=16 class=CODE use32 flat
global LPT_DDB
LPT_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'LPT     '
        dd 80000000h
        dd lpt_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY lpt_ctl, _lpt_control
        ENTRY lpt_tick, _lpt_tick_proc

        NOTIFIER _notify

; VMM
        REGCALL _vmm_get_system_time, 1, 3Fh
        REGCALL _vmm_set_global_time_out, 1, 3Ch
        REGCALL _vmm_cancel_time_out, 1, 3Eh
        VXDCALLC _vmm_heap_alloc, 1, 4Fh, 2
        VXDCALLC _vmm_heap_free, 1, 51h, 2
; VCOMM
        REGCALL _vcomm_get_version, 2Bh, 0
        VXDCALLC _vcomm_register_driver, 2Bh, 1, 1
        VXDCALLC _vcomm_add_port, 2Bh, 25, 3
