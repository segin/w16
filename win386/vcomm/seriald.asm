; seriald.asm - w16's SERIAL.386: DDB, entry points and dynamic links
; (win386/vcomm/serial.c; ARCHITECTURE.md 12.35). DDB as Windows for
; Workgroups 3.11's: "SERIAL", no device number, 1.00, init order 30000000h,
; no services, no API.

        bits 32
        cpu 386
%include "vcomm.inc"

segment _TEXT public align=16 class=CODE use32 flat
global SERIAL_DDB
SERIAL_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'SERIAL  '
        dd 30000000h
        dd ser_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY ser_ctl, _ser_control
        ENTRY ser_tick, _ser_tick_proc
        ENTRY ser_hw_0, _ser_hw0        ; the interrupt handlers, COM1 to COM4
        ENTRY ser_hw_1, _ser_hw1
        ENTRY ser_hw_2, _ser_hw2
        ENTRY ser_hw_3, _ser_hw3
global _ser_hw
_ser_hw:
        dd ser_hw_0, ser_hw_1, ser_hw_2, ser_hw_3

        NOTIFIER _notify

; VMM
        REGCALL _vmm_get_system_time, 1, 3Fh
        REGCALL _vmm_get_last_time, 1, 0CFh
        REGCALL _vmm_set_global_time_out, 1, 3Ch
        REGCALL _vmm_cancel_time_out, 1, 3Eh
        REGCALL _vmm_profile_dec, 1, 0ABh
        REGCALL _vmm_profile_hex, 1, 0AFh
        VXDCALLC _vmm_heap_alloc, 1, 4Fh, 2
        VXDCALLC _vmm_heap_free, 1, 51h, 2
; VPICD
        REGCALL _vpicd_virtualize, 3, 1
        REGCALL _vpicd_phys_eoi, 3, 4
        REGCALL _vpicd_phys_unmask, 3, 9
        REGCALL _vpicd_default, 3, 11h
; SHELL
        REGCALL _shell_message, 17h, 4
; VCOMM
        REGCALL _vcomm_get_version, 2Bh, 0
        VXDCALLC _vcomm_register_driver, 2Bh, 1, 1
        VXDCALLC _vcomm_acquire_port, 2Bh, 2, 4
        VXDCALLC _vcomm_release_port, 2Bh, 3, 2
        VXDCALLC _vcomm_steal_port, 2Bh, 22, 2
        VXDCALLC _vcomm_add_port, 2Bh, 25, 3
