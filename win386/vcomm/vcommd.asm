; vcommd.asm - w16's VCOMM.386: DDB, service table, entry points and dynamic
; links (win386/vcomm/vcomm.c; ARCHITECTURE.md 12.34). DDB as Windows for
; Workgroups 3.11's: "VCOMM", device 002Bh, 1.00, init order 2FFFFFFFh, 26
; services, one API procedure for V86 and protected mode.

        bits 32
        cpu 386
%include "vcomm.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VCOMM_DDB
VCOMM_DDB:
        dd 0
        dw 030Ah
        dw 002Bh
        db 1, 0
        dw 0
        db 'VCOMM   '
        dd 2FFFFFFFh
        dd vc_ctl
        dd vc_api_e, vc_api_e
        dd 0, 0, 0
        dd vc_services
        dd 26

        ENTRY vc_ctl, _vc_control
        ENTRY vc_api_e, _vc_api
        ENTRY vc_event, _vc_event_proc
        ENTRY vc_version_e, _vc_get_version

; Get_Version takes registers; the others are called the C way (arguments
; on the stack, the caller takes them off): the C functions themselves
%macro SVC 1
extern %1
        dd %1
%endmacro
vc_services:
        dd vc_version_e
        SVC _vc_register_driver
        SVC _vc_acquire_port
        SVC _vc_release_port
        SVC _vc_open
        SVC _vc_set_state
        SVC _vc_get_state
        SVC _vc_setup
        SVC _vc_tx_char
        SVC _vc_close
        SVC _vc_queue_status            ; 10
        SVC _vc_clear_error
        SVC _vc_modem_status
        SVC _vc_properties
        SVC _vc_escape
        SVC _vc_purge
        SVC _vc_set_events
        SVC _vc_get_events
        SVC _vc_write
        SVC _vc_read
        SVC _vc_notify                  ; 20
        SVC _vc_last_error
        SVC _vc_steal_port
        SVC _vc_read_cb
        SVC _vc_write_cb
        SVC _vc_add_port

; vu32 driver_call(proc, a1 ... a6) in C: a port driver's function called
; with six arguments (more than most take: they are the caller's to take
; off), every register but EAX kept (Microsoft's LPT.386 keeps not all)
global _driver_call
_driver_call:
        push ebp
        mov ebp, esp
        push ebx
        push ecx
        push edx
        push esi
        push edi
%assign i 32
%rep 6
        push dword [ebp+i]
%assign i i-4
%endrep
        call [ebp+8]
        cld
        lea esp, [ebp-20]
        pop edi
        pop esi
        pop edx
        pop ecx
        pop ebx
        pop ebp
        ret

; VMM
        REGCALL _vmm_schedule_vm_event, 1, 0Fh
        REGCALL _vmm_map_flat, 1, 1Ch
        REGCALL _vmm_simulate_far_call, 1, 48h
        REGCALL _vmm_begin_nest_exec, 1, 83h
        REGCALL _vmm_resume_exec, 1, 85h
        REGCALL _vmm_end_nest_exec, 1, 86h
        REGCALL _vmm_save_client_state, 1, 8Dh
        REGCALL _vmm_restore_client_state, 1, 8Eh
        VXDCALLC _vmm_heap_alloc, 1, 4Fh, 2
        VXDCALLC _vmm_heap_free, 1, 51h, 2
; VCD
        REGCALL _vcd_get_version, 0Eh, 0
        REGCALL _vcd_acquire, 0Eh, 4
        REGCALL _vcd_free, 0Eh, 5
        REGCALL _vcd_acquire_win, 0Eh, 6
        REGCALL _vcd_free_win, 0Eh, 7
        REGCALL _vcd_steal_win, 0Eh, 8
; SHELL
        REGCALL _shell_message, 17h, 4
