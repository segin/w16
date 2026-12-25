; vdhcpd.asm - VDHCP.386's DDB, entry points and dynamic links (w16's own;
; ARCHITECTURE.md 12.33). DDB as the specification of Microsoft TCP/IP-32
; 3.11b's has it: "VDHCP", device 049Ah, 3.00, SDK 3.11, init order 5400B500h
; (after VTCP, before VNBT), 3 services, one API for V86 and protected mode.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VDHCP_DDB, _VDHCP_DDB
VDHCP_DDB:
_VDHCP_DDB:
        dd 0
        dw 030Bh
        dw 049Ah
        db 3, 0
        dw 0
        db 'VDHCP   '
        dd 5400B500h
        dd dhcp_ctl
        dd dhcp_api, dhcp_api, 0, 0, 0
        dd services
        dd 3
; services 1 and 2 have the C calling convention
extern _svc_query, _svc_request
services:
        dd version, _svc_query, _svc_request

        ENTRY dhcp_ctl, _vdhcp_control
        ENTRY dhcp_api, _vdhcp_api
        ENTRY msg_done, _said
global _p_said
_p_said: dd msg_done
version:
        mov ax, 100h
        clc
        ret

        VXDCALL _vmm_cur_vm, 1, 1
        VXDCALL _vmm_sys_vm, 1, 3
        VXDCALL _vmm_enable_ints, 1, 1Ah
        VXDCALL _vmm_disable_ints, 1, 1Bh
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
        VXDCALL _vmm_profile_string, 1, 0B3h
        VXDCALL _vmm_config_dir, 1, 0B7h
        VXDCALL _vtd_real_time, 5, 7
        VXDCALL _dosmgr_indos, 15h, 4
        VXDCALL _shell_message, 17h, 4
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
        VXDCALLC _ip_setaddr, 489h, 4, 3
        VXDCALLC _ip_setdhcp, 489h, 6, 1
