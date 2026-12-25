; vnbtd.asm - VNBT.386's DDB, entry points and dynamic links (w16's own;
; ARCHITECTURE.md 12.39). DDB as the specification of Microsoft TCP/IP-32
; 3.11b's has it: "VNBT", device 049Bh, 3.00, SDK 3.10, init order 5400C000h
; (behind VTCP and VDHCP), one service, one API for V86 and protected mode.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VNBT_DDB, _VNBT_DDB
VNBT_DDB:
_VNBT_DDB:
        dd 0
        dw 030Ah
        dw 049Bh
        db 3, 0
        dw 0
        db 'VNBT    '
        dd 5400C000h
        dd nbt_ctl
        dd nbt_api, nbt_api, 0, 0, 0
        dd services
        dd 1
services:
        dd version

        ENTRY nbt_ctl, _vnbt_control
        ENTRY nbt_api, _vnbt_api
        ENTRY files_event_, _files_event        ; in the System VM
global _p_files_event
_p_files_event: dd files_event_
        ENTRY nbt_ncb, _vnbt_ncb                ; from VNETBIOS: EBX a command
global _p_ncb
_p_ncb: dd nbt_ncb
version:
        mov ax, 100h
        clc
        ret

; call_post(procedure, ncb): a POST routine, EBX its command
global _call_post
_call_post:
        pushad
        mov ebx, [esp + 40]
        call dword [esp + 36]
        popad
        ret

        VXDCALL _vmm_cur_vm, 1, 1
        VXDCALL _vmm_get_sys_vm, 1, 3
        VXDCALL _vmm_priority_event, 1, 14h
        VXDCALL _vmm_begin_crit, 1, 1Fh
        VXDCALL _vmm_end_crit, 1, 20h
        VXDCALL _vmm_time, 1, 3Fh
        VXDCALLC _vmm_sel_flat, 1, 6Eh, 3
        VXDCALL _vmm_nest_v86, 1, 82h
        VXDCALL _vmm_exec_int, 1, 84h
        VXDCALL _vmm_nest_end, 1, 86h
        VXDCALL _vmm_save_client, 1, 8Dh
        VXDCALL _vmm_restore_client, 1, 8Eh
        VXDCALLC _vmm_alloc_global_v86, 1, 0A8h, 2
        VXDCALL _vmm_profile_int, 1, 0ABh
        VXDCALL _vmm_profile_hex, 1, 0AFh
        VXDCALL _vmm_profile_string, 1, 0B3h
        VXDCALL _vmm_config_dir, 1, 0B7h
        VXDCALL _dosmgr_indos, 15h, 4
        VXDCALL _vnetbios_register, 14h, 1
        VXDCALL _real_version, 484h, 0
        VXDCALLC _real_getheap, 484h, 0Dh, 1
        VXDCALLC _real_retheap, 484h, 0Eh, 1
        VXDCALLC _real_fillspare, 484h, 11h, 0
        VXDCALLC _heap_vmm, 1, 4Fh, 2
        VXDCALL _vtdi_version, 488h, 0
        VXDCALLC _td_start, 488h, 1, 4
        VXDCALLC _td_schedule, 488h, 3, 2
        VXDCALLC _td_block, 488h, 5, 1
        VXDCALLC _td_signal, 488h, 6, 2
        VXDCALLC _td_lookup, 488h, 8, 1
        VXDCALL _vdhcp_version, 49Ah, 0
        VXDCALLC _dhcp_query, 49Ah, 1, 4
        VXDCALLC _dhcp_request, 49Ah, 2, 4
