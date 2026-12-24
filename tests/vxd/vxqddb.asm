; vxqddb.asm - VXQ.386, the COM port device's probe VxD (w16's own, test
; only; tests/vxd/vxq.c has what it does): its DDB, entry points and
; dynamic links. Device ID 7E56h (nobody's), an API for V86 and PM.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXQ_DDB
VXQ_DDB:
        dd 0
        dw 030Ah
        dw 7E56h
        db 1, 0
        dw 0
        db 'VXQ     '
        dd 70000000h            ; after VCD and VMD, before COMBUFF
        dd vxq_ctl
        dd vxq_api, vxq_api
        dd 0, 0, 0
        dd 0, 0

        ENTRY vxq_ctl, _vxq_control
        ENTRY vxq_api, _vxq_api_proc
        ENTRY vxq_msgcb, _vxq_msg_done

; the hooks (vxq.c: hook), one entry each
%assign i 0
%rep 16
        ENTRY vxq_h_ %+ i, _vxq_hook_ %+ i
%assign i i+1
%endrep

; the port procedures handed to VCD_Virtualize_Port (service 3)
%assign i 0
%rep 20
        ENTRY vxq_p_ %+ i, _vxq_vps_ %+ i
%assign i i+1
%endrep

global _vxq_ptab, _vxq_htab
_vxq_ptab:
%assign i 0
%rep 20
        dd vxq_p_ %+ i
%assign i i+1
%endrep
_vxq_htab:
%assign i 0
%rep 16
        dd vxq_h_ %+ i
%assign i i+1
%endrep

; the procedure VCD's API hands the serial driver (CX:EDI): its calls, which
; come from a bimodal interrupt handler with whatever DS and ES, logged
; (vxq_cb_log(regs, stack)), then gone on with, registers and stack as
; they were
global _vxq_cb
extern _vxq_cb_log, _vxq_cb_orig
_vxq_cb:
        pushfd
        pushad
        push ds
        push es
        push ss
        pop ds
        push ss
        pop es
        cld
        lea eax, [esp+8]
        push eax
        call _vxq_cb_log
        add esp, 4
        mov eax, [_vxq_cb_orig]
        mov [cb_to], eax
        pop es
        pop ds
        popad
        popfd
        push cs                         ; (it returns far, 32-bit)
        call [cs:cb_to]
        pushfd
        pushad
        push ds
        push es
        push ss
        pop ds
        push ss
        pop es
        cld
        lea eax, [esp+8]
        push eax
        call _vxq_cb_done
        add esp, 4
        pop es
        pop ds
        popad
        popfd
        retf
cb_to:  dd 0
extern _vxq_cb_done

; VMM
        VXDCALL _vmm_get_cur_vm, 1, 1
        VXDCALL _vmm_get_sys_vm, 1, 3
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_get_time, 1, 3Fh
        VXDCALL _vmm_profile_dec, 1, 0ABh
        VXDCALL _vmm_install_io, 1, 96h
        VXDCALL _vmm_hook_svc, 1, 90h
        VXDCALL _vmm_hook_pm_api, 1, 92h
        VXDCALL _vmm_system_control, 1, 93h
; VPICD
        VXDCALL _vpicd_set_req, 3, 2
        VXDCALL _vpicd_clear_req, 3, 3
        VXDCALL _vpicd_phys_eoi, 3, 4
        VXDCALL _vpicd_irq_status, 3, 0Bh
; VCD, every service by number
%assign i 0
%rep 9
        VXDCALL _vcd_ %+ i, 0Eh, i
%assign i i+1
%endrep
