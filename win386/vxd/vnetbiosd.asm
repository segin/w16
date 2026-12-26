; vnetbiosd.asm - w16's VNETBIOS module (the virtual NetBIOS device): DDB,
; service table, entry points, dynamic links and the real-mode part
; (ARCHITECTURE.md 12.8; vnetbios.c has the rest).
; The DDB is Windows for Workgroups 3.11's: "VNETBIOS", device 0014h, 3.00,
; SDK 3.11, init order 54000000h, 4 services, no V86 or PM API.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VNETBIOS_DDB
VNETBIOS_DDB:
        dd 0
        dw 030Bh
        dw 0014h
        db 3, 0
        dw 0
        db 'VNETBIOS'
        dd 54000000h
        dd vnb_ctl
        dd 0                    ; no V86 API
        dd 0                    ; no PM API
        dd 0, 0, 0
        dd svc_table
        dd 4

        ENTRY vnb_ctl, _vnetbios_control
        SERVICES _vnetbios_service, 4

        ENTRY vnb_pm2a, _vnetbios_pm2a
        ENTRY vnb_pm5c, _vnetbios_pm5c
        ENTRY vnb_v862a, _vnetbios_v862a
        ENTRY vnb_v865c, _vnetbios_v865c
        ENTRY vnb_passed, _vnetbios_passed
        ENTRY vnb_done, _vnetbios_done
        ENTRY vnb_rmdone, _vnetbios_rmdone
        ENTRY vnb_deliver, _vnetbios_deliver
        ENTRY vnb_hung, _vnetbios_hung
global _p_pm2a, _p_pm5c, _p_v862a, _p_v865c, _p_passed, _p_done, _p_rmdone, _p_deliver, _p_hung
_p_pm2a:    dd vnb_pm2a
_p_pm5c:    dd vnb_pm5c
_p_v862a:   dd vnb_v862a
_p_v865c:   dd vnb_v865c
_p_passed:  dd vnb_passed
_p_done:    dd vnb_done
_p_rmdone:  dd vnb_rmdone
_p_deliver: dd vnb_deliver
_p_hung:    dd vnb_hung

        VXDCALL _vmm_get_cur_vm, 1, 01h
        VXDCALL _vmm_get_sys_vm, 1, 03h
        VXDCALL _vmm_alloc_v86_cb, 1, 0Bh
        VXDCALL _vmm_alloc_pm_cb, 1, 0Ch
        VXDCALL _vmm_when_vm_returns, 1, 0Dh
        VXDCALL _vmm_priority_event, 1, 14h
        VXDCALL _vmm_enable_ints, 1, 1Ah
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_begin_crit, 1, 1Fh
        VXDCALL _vmm_end_crit, 1, 20h
        VXDCALL _vmm_nuke_vm, 1, 2Eh
        VXDCALL _vmm_slice_info, 1, 36h
        VXDCALL _vmm_release_slice, 1, 38h
        VXDCALL _vmm_wake_vm, 1, 39h
        VXDCALL _vmm_time_out, 1, 3Ch
        VXDCALL _vmm_cancel_time_out, 1, 3Eh
        VXDCALL _vmm_hook_v86_int, 1, 41h
        VXDCALL _vmm_get_v86_int_vector, 1, 42h
        VXDCALL _vmm_set_v86_int_vector, 1, 43h
        VXDCALL _vmm_get_pm_int_vector, 1, 44h
        VXDCALL _vmm_set_pm_int_vector, 1, 45h
        VXDCALL _vmm_simulate_iret, 1, 47h
        VXDCALL _vmm_far_jmp, 1, 49h
        VXDCALL _vmm_build_int, 1, 4Ch
        VXDCALLC _vmm_heap_alloc, 1, 4Fh, 2
        VXDCALLC _vmm_test_global, 1, 5Fh, 3
        VXDCALLC _vmm_page_lock, 1, 63h, 3
        VXDCALLC _vmm_page_unlock, 1, 64h, 3
        VXDCALLC _vmm_first_v86_page, 1, 6Bh, 0
        VXDCALLC _vmm_sel_flat, 1, 6Eh, 3
        VXDCALL _vmm_nest_v86, 1, 82h
        VXDCALL _vmm_nest, 1, 83h
        VXDCALL _vmm_exec_int, 1, 84h
        VXDCALL _vmm_resume, 1, 85h
        VXDCALL _vmm_nest_end, 1, 86h
        VXDCALL _vmm_save_client, 1, 8Dh
        VXDCALL _vmm_restore_client, 1, 8Eh
        VXDCALL _vmm_system_control, 1, 93h
        VXDCALLC _vmm_alloc_cb_area, 1, 0A7h, 2
        VXDCALLC _vmm_alloc_global_v86, 1, 0A8h, 2
        VXDCALL _vmm_profile_int, 1, 0ABh
        VXDCALL _vmm_profile_fixed, 1, 0ADh
        VXDCALL _vmm_profile_bool, 1, 0B1h
        VXDCALL _vmm_profile_string, 1, 0B3h
        VXDCALL _vmm_machine_info, 1, 0BBh
        VXDCALLC _vmm_last_v86_page, 1, 0D5h, 0
        VXDCALL _vdmad_reserve, 4, 0Dh
        VXDCALL _v86mm_set_mapping, 6, 04h
        VXDCALL _v86mm_map_pages, 6, 0Dh
        VXDCALL _v86mm_free_map, 6, 0Eh
        VXDCALL _dosmgr_crit, 15h, 08h
        VXDCALL _shell_sysmodal, 17h, 03h
        VXDCALL _shell_message, 17h, 04h

; The real-mode initialisation (the LE's entry; BX: 1 and 2 this device is
; there already): EDX back for Sys_Critical_Init, bit n: a real-mode NetBIOS
; answers for LANA n. Asked with ADAPTER STATUS for '*', which none may
; refuse: there when the return code changed and the answer is not all
; zeros. A driver that does not look at the LANA gives LANA 0's answer for
; all: one with the same answer, the counters aside, is not another LANA.
segment _RCODE public align=16 class=RCODE use16
        bits 16
STATUS  equ 96                          ; bytes of an answer looked at

global vnb_rminit
vnb_rminit:
        test bx, 3
        jz .first
        mov ax, 8001h                   ; there already: not this one, no message
        jmp .none
.first: push ds
        push es
        push cs
        pop ds
        mov ax, 355Ch
        int 21h
        mov ax, es
        or ax, bx
        jz .end                         ; no INT 5Ch at all
        xor dl, dl
.next:  mov di, answer
        or dl, dl
        jz .ask
        mov di, answer + STATUS
.ask:   push dx
        call ask
        pop dx
        jz .no
        or dl, dl
        jz .yes
        push ds
        pop es
        mov si, answer
        mov di, answer + STATUS
        mov cx, STATUS / 2
        repe cmpsw
        je .no
.yes:   mov cl, dl
        mov al, 1
        shl al, cl
        or [found], al
.no:    inc dl
        cmp dl, 8
        jb .next
.end:   movzx edx, byte [found]
        pop es
        pop ds
        xor ax, ax                      ; load it
.none:  xor bx, bx                      ; no pages, no instance data
        xor si, si
        ret

; LANA DL's adapter status to DI (in this segment), the counters in it (22
; bytes from 10 on) cleared; ZF set: nobody there
ask:    push ds
        pop es
        cld
        push di
        mov cx, STATUS / 2
        xor ax, ax
        rep stosw
        mov di, block
        mov cx, 32
        rep stosw
        pop di
        push di
        mov byte [block], 33h
        mov byte [block + 1], 23h       ; (no driver: it stays)
        mov [block + 4], di
        mov [block + 6], ds
        mov word [block + 8], STATUS
        mov byte [block + 0Ah], '*'
        mov [block + 30h], dl
        mov bx, block
        int 5Ch
        push cs
        pop ds
        push cs
        pop es
        cld
        pop di
        or al, al
        jnz .code
        mov al, [block + 1]
.code:  cmp al, 23h
        je .ret
        push di
        mov cx, STATUS / 2
        xor ax, ax
        repe scasw
        pop di
        je .ret
        add di, 10
        mov cx, 11
        rep stosw
        or di, di                       ; (not 0: ZF clear)
.ret:   ret

        align 2
found:  db 0, 0
block:  times 64 db 0
answer: times 2 * STATUS db 0
