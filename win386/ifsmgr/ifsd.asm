; ifsd.asm - IFSMGR.386's DDB, services, entry points and dynamic links
; (w16's own; ARCHITECTURE.md 12.52). The DDB is Windows for Workgroups
; 3.11's: "IFSMgr", device 0484h, 3.00, SDK 3.11, init order A0011000h
; (before VNETSUP, VREDIR and SERVER), 61 services, an API for V86 mode only.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global IFSMGR_DDB
IFSMGR_DDB:
        dd 0
        dw 030Bh
        dw 0484h
        db 3, 0
        dw 0
        db 'IFSMgr  '
        dd 0A0011000h
        dd ifs_ctl
        dd ifs_v86api
        dd 0, 0, 0, 0
        dd svc_table
        dd 61

; REGENTRY label, cfunc: as vxdrt.inc's ENTRY, but with interrupts on: what
; is called may wait
%macro REGENTRY 2
global %1
extern %2
%1:     push dword %2
        jmp regentry
%endmacro
regentry:
        push dword 0
        pushfd
        sti
        jmp regcall_
; the control procedure: interrupts as they are (off while Windows is left: a
; network card's interrupt then would find nobody to serve it)
global ifs_ctl
extern _ifs_control
ifs_ctl:
        push dword _ifs_control
        push dword 0
        pushfd
regcall_:
        pushad
        cld
        push esp
        call [esp + 4 + 32 + 4 + 4]
        add esp, 4
        popad
        popfd
        lea esp, [esp + 8]
        ret

        REGENTRY ifs_v86api, _ifs_api
        REGENTRY ifs_int21, _dos_int21
        REGENTRY ifs_int2f, _redir_int2f
        REGENTRY ifs_int17, _print_int17
        REGENTRY ifs_int2a, _dos_int2a
        REGENTRY ifs_timeout, _event_timeout
        REGENTRY ifs_event, _event_run
global _p_int21, _p_int2a, _p_int2f, _p_int17, _p_timeout, _p_event
_p_int21:   dd ifs_int21
_p_int2a:   dd ifs_int2a
_p_int2f:   dd ifs_int2f
_p_int17:   dd ifs_int17
_p_timeout: dd ifs_timeout
_p_event:   dd ifs_event

; ---- the services: C's calling convention but where registers are named ----
extern _svc_register_local, _svc_register_net, _svc_register_mail
extern _svc_connect, _svc_unmount, _svc_complete, _svc_reclaim
extern _svc_getheap, _svc_retheap, _svc_block, _svc_wakeup, _svc_sched, _svc_queue
extern _svc_kill, _svc_freereq, _svc_make_mailslot, _svc_write_mailslot, _svc_upper
extern _svc_netfunction, _svc_remove, _svc_message, _svc_find_message
extern _svc_mount, _svc_drop_drive, _svc_mount_name, _svc_check_dir, _svc_deregister
extern _svc_fillheap, _svc_yield, _net_time, _dos_time, _upcase_table
extern _drive_info
extern _svc_dos_handler, _svc_path_handler

; ---- handlers of other drivers (services 2Ah, 2Bh; dos.c) ----
; int call_path(proc, vu32 r[7]): a handler for names, with EAX EBX ECX EDX ESI
; EDI EBP of r and the zero flag set; r[0] and r[1] get EAX and EDX back; its
; flags: 1 carry, 40h zero
global _call_path
_call_path:
        push ebx
        push esi
        push edi
        push ebp
        mov edx, [esp + 24]
        push edx
        push dword [esp + 24]           ; the procedure
        mov eax, [edx]
        mov ebx, [edx + 4]
        mov ecx, [edx + 8]
        mov esi, [edx + 16]
        mov edi, [edx + 20]
        mov ebp, [edx + 24]
        mov edx, [edx + 12]
        cmp esp, esp                    ; (zero, no carry)
        call [esp]
        cld
        pushfd
        pop ebx
        pop ecx                         ; (the procedure)
        pop ecx
        mov [ecx], eax
        mov [ecx + 4], edx
        mov eax, ebx
        and eax, 41h
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret
global _p_dos_default, _p_path_default, _dos_asked, _call_handler
_p_dos_default:  dd dos_default
_p_path_default: dd path_default
_dos_asked:      dd 0
dos_default:                            ; "as ever"
        mov dword [_dos_asked], 1
path_default:
        stc
        ret
; int call_handler(proc, vm, function, client registers): its carry
_call_handler:
        push ebx
        push esi
        push edi
        push ebp
        mov ebx, [esp + 24]
        mov ecx, [esp + 28]
        mov ebp, [esp + 32]
        mov eax, [esp + 20]
        or esi, -1
        xor edx, edx
        call eax
        sbb eax, eax
        cld
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret

svc_table:
        dd s_version                    ; 00
        dd _svc_register_local, _svc_register_net, _svc_register_mail
        dd s_no1, s_no1                 ; 04, 05
        dd s_time, s_dostime            ; 06, 07
        dd _svc_connect, _svc_unmount   ; 08, 09
        dd s_servercall                 ; 0A
        dd _svc_complete, _svc_reclaim  ; 0B, 0C
        dd _svc_getheap, _svc_retheap   ; 0D, 0E
        dd s_zero, s_zero               ; 0F, 10
        dd s_fillheap                   ; 11
        dd _svc_block, _svc_wakeup      ; 12, 13
        dd s_yield                      ; 14
        dd _svc_sched, _svc_queue, _svc_kill    ; 15 to 17
        dd _svc_freereq                 ; 18
        dd _svc_make_mailslot           ; 19
        dd s_zero                       ; 1A
        dd _svc_write_mailslot          ; 1B
        dd s_nothing                    ; 1C
        dd _svc_upper                   ; 1D
        dd s_table                      ; 1E
        dd s_nothing                    ; 1F
        times 6 dd s_zero               ; 20 to 25
        dd _svc_netfunction             ; 26
        dd _svc_remove                  ; 27
        dd _svc_message, _svc_find_message      ; 28, 29
        dd _svc_dos_handler, _svc_path_handler  ; 2A, 2B
        dd _svc_mount, _svc_drop_drive  ; 2C, 2D
        dd _svc_mount_name              ; 2E
        dd _svc_check_dir               ; 2F
        dd _svc_deregister              ; 30
        dd s_zero                       ; 31
        dd s_nothing                    ; 32
        times 4 dd s_carry              ; 33 to 36
        dd s_minus1                     ; 37
        dd s_nothing, s_nothing         ; 38, 39
        dd s_driveinfo                  ; 3A
        dd s_nothing, s_nothing         ; 3B, 3C

s_version:
        mov eax, 16h
        clc
s_nothing:
        ret
s_no1:  mov eax, 1
s_carry:
        stc
        ret
s_zero: xor eax, eax
        ret
s_minus1:
        or eax, -1
        ret
; what a server asks for its clients, ESI the block INT 21h AX=5D00h takes and
; three flat addresses, EBX its VM. Carry: DOS's affair (INT 21h AX=5D00h, which
; the caller then does; files that are not DOS's come back by INT 2Fh)
extern _net_server_call
s_servercall:
        cmp word [esi], 5F88h
        jne s_carry
        pushad
        cld
        push ebx
        push esi
        call _net_server_call
        add esp, 8
        popad
        clc
        ret
; EAX seconds since 1970, EDX milliseconds
s_time: push ebx
        sub esp, 4
        push esp
        call _net_time
        add esp, 4
        pop edx
        pop ebx
        mov ecx, 1000
        ret
s_dostime:
        push ecx
        push edx
        call _dos_time
        pop edx
        pop ecx
        ret
s_fillheap:
        pushad
        cld
        call _svc_fillheap
        popad
        ret
s_yield:
        pushad
        cld
        call _svc_yield
        popad
        cld
        ret
s_table:
        mov ebx, _upcase_table
        ret
; AL a drive (0 = A:): EDX its volume (an address in any case), CL what it
; is, EAX its provider; carry: no drive
s_driveinfo:
        cmp al, 26
        jae s_carry
        push ecx
        push dword 0
        push dword 0
        push esp
        movzx eax, al
        push eax
        call _drive_info                ; (drive, two dwords): CL, EDX
        add esp, 8
        pop ecx
        pop edx
        xchg ecx, [esp]
        mov cl, [esp]
        lea esp, [esp + 4]
        clc
        ret

; ---- a virtual machine that is to be killed (Nuke_VM, hooked) ----
; Microsoft's IFSMGR makes it a Close_VM of ten seconds (observed at that
; service: EAX 10000, ECX 1): DOS ends the VM's programs, and their files on
; the network are closed by the VM itself, while it is still there. Without
; it Microsoft's VREDIR loses the session its RECEIVE in that VM belongs to.
; EBX the VM. The System VM, the current one, one that is being closed and
; one that cannot be are killed as asked for.
global ifs_nuke_vm, _p_nuke_vm, _nuke_vm_prev
extern _sys_vm
_p_nuke_vm:     dd ifs_nuke_vm
_nuke_vm_prev:  dd 0
VMSTAT_CLOSING  equ 10000h
ifs_nuke_vm:
        test dword [ebx], VMSTAT_CLOSING        ; CB_VM_Status
        jnz .kill
        cmp ebx, [_sys_vm]
        je .kill
        int 20h
        dd 00010002h                    ; Test_Cur_VM_Handle
        je .kill
        push eax
        push ecx
        mov eax, 10000                  ; ms
        mov ecx, 1                      ; CVF_Continue_Exec
        int 20h
        dd 000100ECh                    ; Close_VM
        pop ecx
        pop eax
        jc .kill
        ret
.kill:  jmp [_nuke_vm_prev]

; ---- the VMM and other devices ----
; REGCALL name, device, service: as vxdrt.inc's VXDCALL, a dynamic link with
; the block's registers, but the caller's interrupt flag stays as it was
%macro REGCALL 3
global %1
%1:     push ebx
        push esi
        push edi
        push ebp
        pushfd
        mov ebp, [esp + 24]
        push ebp
        mov eax, [ebp+28]
        mov ebx, [ebp+16]
        mov ecx, [ebp+24]
        mov edx, [ebp+20]
        mov esi, [ebp+4]
        mov edi, [ebp+0]
        mov ebp, [ebp+8]
        int 20h
        dd ((%2) << 16) | (%3)
        xchg ebp, [esp]
        mov [ebp+28], eax
        mov [ebp+16], ebx
        mov [ebp+24], ecx
        mov [ebp+20], edx
        mov [ebp+4], esi
        mov [ebp+0], edi
        pop dword [ebp+8]
        pushfd
        pop dword [ebp+32]
        cld
        popfd
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret
%endmacro

        REGCALL _vmm_version, 1, 00h
        REGCALL _vmm_get_cur_vm, 1, 01h
        REGCALL _vmm_hook_service, 1, 90h
        REGCALL _vmm_get_sys_vm, 1, 03h
        REGCALL _vmm_reenter_count, 1, 06h
        REGCALL _vmm_priority_event, 1, 14h
        REGCALL _vmm_cancel_event, 1, 15h
        REGCALL _vmm_map_flat, 1, 1Ch
        REGCALL _vmm_enable_ints, 1, 1Ah
        REGCALL _vmm_begin_crit, 1, 1Fh
        REGCALL _vmm_end_crit, 1, 20h
        REGCALL _vmm_create_sem, 1, 25h
        REGCALL _vmm_wait_sem, 1, 27h
        REGCALL _vmm_signal_sem, 1, 28h
        REGCALL _vmm_next_vm, 1, 3Bh
        REGCALL _vmm_time_out, 1, 3Ch
        REGCALL _vmm_cancel_time_out, 1, 3Eh
        REGCALL _vmm_system_time, 1, 3Fh
        REGCALL _vmm_hook_v86_int, 1, 41h
        REGCALL _vmm_begin_nest_v86, 1, 82h
        REGCALL _vmm_exec_int, 1, 84h
        REGCALL _vmm_resume_exec, 1, 85h
        REGCALL _vmm_end_nest, 1, 86h
        REGCALL _vmm_save_client, 1, 8Dh
        REGCALL _vmm_restore_client, 1, 8Eh
        VXDCALLC _vmm_temp_v86, 1, 0A9h, 2
        VXDCALLC _vmm_temp_v86_free, 1, 0AAh, 0
        REGCALL _vmm_profile_dec, 1, 0ABh
        REGCALL _vmm_profile_bool, 1, 0B1h
        REGCALL _vmm_profile_string, 1, 0B3h
        REGCALL _shell_message, 17h, 3
        REGCALL _blockdev_find, 10h, 02h
        VXDCALLC __HeapAllocate, 1, 4Fh, 2
        VXDCALLC __HeapFree, 1, 51h, 2
; our own service 26h through the VMM, so that a redirector's hook gets it
        VXDCALLC _ifs_netfunction, 484h, 26h, 3
