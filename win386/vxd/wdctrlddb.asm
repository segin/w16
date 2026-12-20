; wdctrlddb.asm - w16's WDCTRL module (the 32-bit disk access FastDisk for
; WD1003-compatible controllers): DDB, entry points and dynamic links
; (ARCHITECTURE.md 12.25). DDB as Windows 3.1's WDCTRL's: "WDCTRL",
; device 0 (undefined), 3.10, init order A8000000h, no services, no API
; procedures.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global WDCTRL_DDB
WDCTRL_DDB:
        dd 0
        dw 030Ah
        dw 0000h
        db 3, 10
        dw 0
        db 'WDCTRL  '
        dd 0A8000000h
        dd wdctrl_ctl
        dd 0, 0, 0, 0, 0
        dd 0
        dd 0

        ENTRY wdctrl_ctl, _wdctrl_control
        ENTRY wd_sync, _wdctrl_sync
        ENTRY wd_cmd, _wdctrl_command
        ENTRY wd_hw_int, _wdctrl_hw_int
        ENTRY wd_io, _wdctrl_io
        ENTRY wd_watchdog, _wdctrl_watchdog

        VXDCALL _vmm_set_global_time_out, 1, 3Ch
        VXDCALL _vmm_simulate_io, 1, 94h
        VXDCALL _vmm_install_io_handler, 1, 96h
        VXDCALL _vmm_get_profile_decimal_int, 1, 0ABh
        VXDCALL _vmm_fatal_error_handler, 1, 0BEh
        VXDCALL _vmm_get_last_updated_system_time, 1, 0CFh
        VXDCALL _vpicd_phys_eoi, 3, 04h
        VXDCALL _blockdev_register_device, 10h, 01h
        VXDCALL _blockdev_command_complete, 10h, 05h
        VXDCALL _shell_sysmodal_message, 17h, 03h
