; vxnddb.asm - VXN.386, the probe VxD that logs what Windows for Workgroups
; 3.11's file server (SERVER, 0032h) says to the drivers around it and what
; programs say to it (w16's own, test only; tests/vxd/vxn.c has what it
; logs): the DDB and the hooks. No device ID, no services, no API; init
; order A0028000h, between VREDIR's and SERVER's.

        bits 32
        cpu 386
%include "vxdrt.inc"

NSVC    equ 512                         ; hooked services (vxn.c's NSVC)
NRET    equ 128                         ; calls inside a service at once (vxn.c's NRET)

segment _TEXT public align=16 class=CODE use32 flat
global VXN_DDB, _VXN_DDB
VXN_DDB:
_VXN_DDB:
        dd 0
        dw 030Ah
        dw 0                            ; Undefined_Device_ID
        db 1, 0
        dw 0
        db 'VXN     '
        dd 0A0028000h
        dd vxn_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxn_ctl, _vxn_control
        VXDCALLC __CopyPageTable, 1, 61h, 4
        VXDCALL _vmm_hook_service, 1, 90h
        VXDCALL _vmm_hook_v86_api, 1, 91h
        VXDCALL _vmm_hook_pm_api, 1, 92h
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_get_profile_hex, 1, 0AFh

; the hooked services: stub i pushes i, vxn_called(struct vregs *) logs the
; call (arg = i, the caller's return address above it) and may point that
; return address at a ret_stub, then on to the previous procedure with the
; registers, the flags and the stack arguments as they came
global _vxn_prev, _vxn_stub, _vxn_ret_stub
extern _vxn_called, _vxn_returned
_vxn_prev:      times NSVC dd 0
_vxn_stub:
%assign i 0
%rep NSVC
        dd stub_ %+ i
%assign i i+1
%endrep
_vxn_ret_stub:
%assign i 0
%rep NRET
        dd ret_ %+ i
%assign i i+1
%endrep
%assign i 0
%rep NSVC
stub_ %+ i:
        push dword i
        jmp called
%assign i i+1
%endrep
%assign i 0
%rep NRET
ret_ %+ i:
        push dword i                    ; (where the return address was)
        jmp returned
%assign i i+1
%endrep
called: pushfd
        cli
        pushad
        cld
        push esp
        call _vxn_called
        add esp, 4
        popad
        popfd
        xchg eax, [esp]                 ; (the index; flags kept)
        mov eax, [_vxn_prev + eax * 4]
        xchg eax, [esp]
        ret
returned:
        pushfd
        cli
        pushad
        cld
        push esp
        call _vxn_returned              ; the address the call was to return to
        add esp, 4
        mov [esp + 36], eax
        popad
        popfd
        ret

; the hooked API procedures: vxn_api_in(struct vregs *), the previous
; procedure, vxn_api_out(struct vregs *); arg 0 the PM API, 1 the V86 API
; (EBX and EBP, which the client's registers are found with, are kept for
; vxn_api_out in the stack)
global _vxn_pm_prev, _vxn_v86_prev, _vxn_pm_entry, _vxn_v86_entry
extern _vxn_api_in, _vxn_api_out
_vxn_pm_prev:   dd 0
_vxn_v86_prev:  dd 0
%macro API 3
%1:     push ebx
        push ebp
        push dword %3
        pushfd
        cli
        pushad
        cld
        push esp
        call _vxn_api_in
        add esp, 4
        popad
        popfd
        lea esp, [esp + 4]
        call [%2]
        xchg ebp, [esp]                 ; the client's again, the callee's kept
        xchg ebx, [esp + 4]
        push dword %3
        pushfd
        cli
        pushad
        cld
        push esp
        call _vxn_api_out
        add esp, 4
        popad
        popfd
        lea esp, [esp + 4]
        pop ebp
        pop ebx
        ret
%endmacro
        API _vxn_pm_entry, _vxn_pm_prev, 0
        API _vxn_v86_entry, _vxn_v86_prev, 1
