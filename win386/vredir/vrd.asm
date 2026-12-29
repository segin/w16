; vrd.asm - VREDIR.386's DDB, entry points and dynamic links (w16's own;
; ARCHITECTURE.md 12.29). DDB as the specification of Windows for
; Workgroups 3.11's has it: "VRedir", device 0481h, 3.00, SDK 3.11, init
; order A0021000h (after IFSMGR and VNETSUP, before SERVER), 9 services,
; no API: programs come through IFSMGR.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VREDIR_DDB, _VREDIR_DDB
extern _vr_hooked
VREDIR_DDB:
_VREDIR_DDB:
        dd 0
        dw 030Bh
        dw 0481h
        db 3, 0
        dw 0
        db 'VRedir  '
        dd 0A0021000h
        dd vr_ctl
        dd 0, 0, 0, 0, 0
        dd svc_table
        dd 9

        ENTRY vr_ctl, _vr_control

; the services: 0 with registers (the version), 1 to 8 with C's calling
; convention, their arguments on the stack
extern _vr_service1, _vr_service2, _vr_service3, _vr_service4
extern _vr_service5, _vr_service6, _vr_service7, _vr_service8
svc_table:
        dd vr_version
        dd _vr_service1, _vr_service2, _vr_service3, _vr_service4
        dd _vr_service5, _vr_service6, _vr_service7, _vr_service8
vr_version:
        mov eax, 86h
        clc
        ret

; what others call back: an NCB's POST (EBX the NCB, AL its code; at
; interrupt time too), a global event
        ENTRY nb_post_, _nb_post
        ENTRY nb_event_, _nb_event
        ENTRY nw_esr_, _nw_esr          ; (a packet's: EAX its event control block)
global _p_nb_post, _p_nb_event, _p_nw_esr
_p_nw_esr:      dd nw_esr_
_p_nb_post:     dd nb_post_
_p_nb_event:    dd nb_event_

; IFSMGR's service 26h (the network functions of INT 21h and 2Fh), hooked:
; _vr_netfunction(request block, client's registers, provider) returns 1 for a
; call that is not ours, which then goes to the previous procedure, 2 for one
; that is done and goes on all the same
global _vr_hook26, _vr_hook26_prev
extern _vr_netfunction
_vr_hook26_prev: dd 0
_vr_hook26:
        push dword [esp + 12]
        push dword [esp + 12]
        push dword [esp + 12]
        call _vr_netfunction
        add esp, 12
        cmp eax, 1
        je .chain
        cmp eax, 2
        je .both
        ret
.both:  push dword [esp + 12]
        push dword [esp + 12]
        push dword [esp + 12]
        call [_vr_hook26_prev]
        add esp, 12
        mov eax, [esp + 4]              ; (nobody else's: ours was enough)
        mov word [eax + 1Ah], 0
        xor eax, eax
        ret
.chain: jmp [_vr_hook26_prev]

; vr_dos_name(name, number): DOS is told the computer's name (INT 21h
; AX=5E01h, Exec_VxD_Int: DS:EDX flat); only while Windows starts
global _vr_dos_name
_vr_dos_name:
        push ebx
        push esi
        push edi
        push ebp
        mov edx, [esp + 20]
        mov ecx, [esp + 24]
        mov ch, 1
        mov eax, 5E01h
        mov [saved_esp], esp
        push dword 21h
        int 20h
        dd 1008Fh
        mov esp, [saved_esp]
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret
saved_esp: dd 0

; vr_dos_redirector(): is LAN Manager's redirector loaded in DOS already (INT
; 21h AX=5F30h, its version, succeeds)? Only while Windows starts
global _vr_dos_redirector
_vr_dos_redirector:
        push ebx
        push esi
        push edi
        push ebp
        mov eax, 5F30h
        stc
        mov [saved_esp], esp
        push dword 21h
        int 20h
        dd 1008Fh
        mov esp, [saved_esp]
        setnc al
        movzx eax, al
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret

; REGCALL name, device, service: as vxdrt.inc's VXDCALL, a dynamic link with
; the block's registers, but the caller's interrupt flag stays as it was
; (the file system's procedures run with interrupts on)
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

        VXDCALLC __HeapAllocate, 1, 4Fh, 2
        VXDCALLC __HeapFree, 1, 51h, 2
        VXDCALLC __SelectorMapFlat, 1, 6Eh, 3
        REGCALL _vmm_get_cur_vm, 1, 01h
        REGCALL _vmm_get_sys_vm, 1, 03h
        REGCALL _vmm_call_global_event, 1, 0Eh
        REGCALL _vmm_map_flat, 1, 1Ch
        REGCALL _vmm_config_dir, 1, 0B7h
        REGCALL _vmm_system_time, 1, 3Fh
        REGCALL _vmm_hook_service, 1, 90h
        REGCALL _vmm_profile_string, 1, 0B3h
        REGCALL _vnetbios_version, 14h, 0
        REGCALL _vnetbios_submit, 14h, 2
        REGCALL _vnetbios_enum, 14h, 3
        REGCALL _vnetsup_version, 480h, 0
        REGCALL _vnetsup_config, 480h, 1
        VXDCALLC _vnetsup_shutdown, 480h, 2, 1
        VXDCALLC _vnetsup_status, 480h, 3, 3
        VXDCALLC _vnetsup_answer, 480h, 5, 3
        VXDCALLC _ifs_register_net, 484h, 2, 2
        VXDCALLC _ifs_register_mailslot, 484h, 3, 2
        REGCALL _ifs_net_time, 484h, 6
        VXDCALLC _ifs_block, 484h, 12h, 1
        VXDCALLC _ifs_wakeup, 484h, 13h, 1
        VXDCALLC _ifs_yield, 484h, 14h, 0
        VXDCALLC _ifs_sched_event, 484h, 15h, 2
        VXDCALLC _ifs_queue_event, 484h, 16h, 1
        VXDCALLC _ifs_free_ioreq, 484h, 18h, 1
        VXDCALLC _ifs_make_mailslot, 484h, 19h, 3
        VXDCALLC _ifs_write_mailslot, 484h, 1Bh, 6
        VXDCALLC _ifs_deregister, 484h, 30h, 2
        VXDCALLC _ifs_mount_name, 484h, 2Eh, 3
        REGCALL _nwlink_version, 487h, 0
        REGCALL _nwlink_call, 487h, 1
        REGCALL _server_version, 32h, 0
        REGCALL _server_register, 32h, 1
