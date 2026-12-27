; vnetsupd.asm - VNETSUP.386's DDB, services and dynamic links (w16's own;
; ARCHITECTURE.md 12.50; vnetsup.c has the rest). The DDB is Windows for
; Workgroups 3.11's: "VNetSup", device 0480h, 3.00, SDK 3.11, init order
; A0018000h (after IFSMGR, before VREDIR), 6 services, one procedure for the
; V86 and the protected-mode API.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VNETSUP_DDB
VNETSUP_DDB:
        dd 0
        dw 030Bh
        dw 0480h
        db 3, 0
        dw 0
        db 'VNetSup '
        dd 0A0018000h
        dd vns_ctl
        dd vns_api
        dd vns_api
        dd 0, 0, 0
        dd svc_table
        dd 6

        ENTRY vns_ctl, _vnetsup_control
        ENTRY vns_api, _vnetsup_api

; 0 and 1 answer in registers, 4 does nothing; the others have their
; arguments on the stack
extern _vnetsup_shutdown_add, _vnetsup_report, _vnetsup_answer, _settings, _settings_ok
svc_table:
        dd svc_version, svc_settings, _vnetsup_shutdown_add, _vnetsup_report, svc_nothing, _vnetsup_answer
svc_version:
        mov eax, 86h
        clc
svc_nothing:
        ret
svc_settings:                           ; EAX the block; carry: something in it is wrong
        mov eax, _settings
        cmp byte [_settings_ok], 1      ; (0: below, 1: equal)
        ret

        VXDCALL _vmm_test_sys_vm, 1, 04h
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_config_dir, 1, 0B7h
        VXDCALL _vmm_profile_string, 1, 0B3h
        VXDCALLC __HeapAllocate, 1, 4Fh, 2
        VXDCALL _ifs_version, 484h, 0
        VXDCALLC _ifs_message, 484h, 28h, 3
