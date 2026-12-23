; srvd.asm - VSERVER.386's DDB, entry points and dynamic links (w16's own;
; ARCHITECTURE.md 12.28). DDB as the specification of Windows for
; Workgroups 3.11's has it: "SERVER", device 0032h, 3.01, SDK 3.11, init
; order A0030000h (after VREDIR), 5 services, a V86 API (the server's
; virtual machine) and a protected-mode API (File Manager and the others).

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global SERVER_DDB, _SERVER_DDB
SERVER_DDB:
_SERVER_DDB:
        dd 0
        dw 030Bh
        dw 0032h
        db 3, 1
        dw 0
        db 'SERVER  '
        dd 0A0030000h
        dd srv_ctl
        dd srv_v86
        dd srv_pm
        dd 0, 0, 0
        dd svc_table
        dd 5

        ENTRY srv_ctl, _srv_control
        ENTRY srv_v86, _srv_v86_api
        ENTRY srv_pm, _srv_pm_api
        SERVICES _srv_service, 5

; the procedures others call back: an NCB's POST (EBX the NCB, AL its
; code; at interrupt time too), a global event, a time-out
        ENTRY nb_post_, _nb_post
        ENTRY wake_event_, _wake_event
        ENTRY tick_, _tick
        ENTRY print_event_, _print_event
        ENTRY nw_event_, _nw_event
global _p_nb_post, _p_wake_event, _p_tick, _p_print_event, _p_nw_event
_p_nw_event:    dd nw_event_
_p_print_event: dd print_event_
_p_nb_post:     dd nb_post_
_p_wake_event:  dd wake_event_
_p_tick:        dd tick_

        VXDCALLC __HeapAllocate, 1, 4Fh, 2
        VXDCALLC __HeapFree, 1, 51h, 2
        VXDCALLC __SelectorMapFlat, 1, 6Eh, 3
        VXDCALLC __Allocate_LDT_Selector, 1, 78h, 5
        VXDCALLC __Free_LDT_Selector, 1, 79h, 3
        VXDCALL _vmm_priority_event, 1, 14h
        VXDCALL _vmm_sim_far_call, 1, 48h
        VXDCALL _vmm_sim_push, 1, 4Dh
        VXDCALL _vmm_nest, 1, 83h
        VXDCALL _vmm_get_cur_vm, 1, 01h
        VXDCALL _vmm_get_sys_vm, 1, 03h
        VXDCALL _vmm_call_global_event, 1, 10h
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_adjust_prio, 1, 1Eh
        VXDCALL _vmm_create_sem, 1, 25h
        VXDCALL _vmm_wait_sem, 1, 27h
        VXDCALL _vmm_signal_sem, 1, 28h
        VXDCALL _vmm_set_slice, 1, 33h
        VXDCALL _vmm_time_out, 1, 3Ch
        VXDCALL _vmm_system_time, 1, 3Fh
        VXDCALL _vmm_exec_time, 1, 40h
        VXDCALL _vmm_nest_v86, 1, 82h
        VXDCALL _vmm_exec_int, 1, 84h
        VXDCALL _vmm_resume_exec, 1, 85h
        VXDCALL _vmm_end_nest, 1, 86h
        VXDCALL _vmm_save_client, 1, 8Dh
        VXDCALL _vmm_restore_client, 1, 8Eh
        VXDCALL _vmm_system_control, 1, 93h
        VXDCALL _vmm_profile_string, 1, 0B3h
        VXDCALL _vmm_config_dir, 1, 0B7h
        VXDCALL _vnetbios_version, 14h, 0
        VXDCALL _vnetbios_submit, 14h, 2
        VXDCALL _vnetbios_enum, 14h, 3
        VXDCALL _ifs_net_time, 484h, 6
; a server's DOS call for the file systems IFSMGR knows (EBX the machine,
; EAX and ESI its block); carry: not one of theirs, DOS does it
        VXDCALL _ifs_dos_call, 484h, 0Ah
; the network's share-level passwords: vnetsup_answer(the 8 bytes sent, the
; password (capitals, 14 bytes), 24 bytes for what a client answers)
        VXDCALLC _vnetsup_answer, 480h, 5, 3
; vnetsup_status(310h: started, the driver's version, 0 and its number and 12)
        VXDCALLC _vnetsup_status, 480h, 3, 3
        VXDCALL _vnetsup_config, 480h, 1
; VREDIR's announcer (ARCHITECTURE.md 12.27, "The browser")
        VXDCALL _vredir_version, 481h, 0
        VXDCALLC _vredir_versions, 481h, 1, 2
        VXDCALLC _vredir_type, 481h, 2, 3
        VXDCALLC _vredir_changed, 481h, 3, 1
        VXDCALLC _vredir_announce, 481h, 4, 2
        VXDCALLC _vredir_hooks, 481h, 5, 3
        VXDCALLC _vredir_master, 481h, 6, 2
; NWLINK's IPX interface: function EBX, block ESI
        VXDCALL _nwlink_version, 487h, 0
        VXDCALL _nwlink_call, 487h, 1
