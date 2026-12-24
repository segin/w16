; vxjddb.asm - VXJ.386, the probe VxD that logs what is said to NDIS 3.0
; (NDIS.386) and which settings are read (w16's own, test only;
; tests/vxd/vxj.c): its DDB and stubs. No device ID; before the protocols.

        bits 32
        cpu 386
%include "vxdrt.inc"

NSTUB   equ 256                         ; vxj.c's NSTUB
NRET    equ 64                          ; vxj.c's NRET

segment _TEXT public align=16 class=CODE use32 flat
global VXJ_DDB
VXJ_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'VXJ     '
        dd 54005000h
        dd vxj_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxj_ctl, _vxj_control
        VXDCALL _vmm_hook_service, 1, 90h
        VXDCALL _ndis_version, 28h, 0

global _vxj_prev, _vxj_stub, _vxj_ret
extern _vxj_called, _vxj_returned
_vxj_prev:      times NSTUB dd 0
_vxj_stub:
%assign i 0
%rep NSTUB
        dd stub_ %+ i
%assign i i+1
%endrep
_vxj_ret:
%assign i 0
%rep NRET
        dd ret_ %+ i
%assign i i+1
%endrep
%assign i 0
%rep NSTUB
stub_ %+ i:
        push dword i
        jmp called
%assign i i+1
%endrep
; [number][return address][arguments]: vxj_called(number, &return address,
; registers); then on to the procedure itself
called: pushfd
        pushad
        cld
        push esp                        ; the registers
        lea eax, [esp + 44]
        push eax
        push dword [esp + 44]
        call _vxj_called
        add esp, 12
        mov eax, [esp + 36]
        mov eax, [_vxj_prev + eax * 4]
        mov [esp + 36], eax
        popad
        popfd
        ret
%assign i 0
%rep NRET
ret_ %+ i:
        push dword i
        jmp returned
%assign i i+1
%endrep
returned:                               ; vxj_returned(number, registers)
        pushfd
        pushad
        cld
        push esp
        push dword [esp + 40]
        call _vxj_returned
        add esp, 8
        mov [esp + 36], eax
        popad
        popfd
        ret
