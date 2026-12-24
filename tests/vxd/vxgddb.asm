; vxgddb.asm - VXG.386, the probe VxD that logs what TCP/IP-32's drivers say
; to the transport "MSTCP" (w16's own, test only; tests/vxd/vxg.c): its DDB
; and the stubs put in the transport's dispatch table and in the callers'
; procedures. No device ID; init order between VTCP's and VDHCP's.

        bits 32
        cpu 386
%include "vxdrt.inc"

NSTUB   equ 160                         ; procedures logged (vxg.c's NSTUB)
NRET    equ 64                          ; calls inside at once (vxg.c's NRET)

segment _TEXT public align=16 class=CODE use32 flat
global VXG_DDB
VXG_DDB:
        dd 0
        dw 030Ah
        dw 0
        db 1, 0
        dw 0
        db 'VXG     '
        dd 5400A800h
        dd vxg_ctl
        dd 0, 0, 0, 0, 0
        dd 0, 0

        ENTRY vxg_ctl, _vxg_control
        VXDCALLC _td_lookup, 488h, 8, 1
        VXDCALL _vmm_get_profile_hex, 1, 0AFh

global _vxg_prev, _vxg_stub, _vxg_ret
extern _vxg_called, _vxg_returned
_vxg_prev:      times NSTUB dd 0
_vxg_stub:
%assign i 0
%rep NSTUB
        dd stub_ %+ i
%assign i i+1
%endrep
_vxg_ret:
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
; [number][return address][arguments]: vxg_called(number, &return address)
; may change both; then on to the procedure itself
called: pushfd
        pushad
        cld
        lea eax, [esp + 40]
        push eax
        push dword [esp + 40]
        call _vxg_called
        add esp, 8
        mov eax, [esp + 36]
        mov eax, [_vxg_prev + eax * 4]
        mov [esp + 36], eax
        popad
        popfd
        ret                             ; to the procedure, the stack as it came
%assign i 0
%rep NRET
ret_ %+ i:
        push dword i
        jmp returned
%assign i i+1
%endrep
; vxg_returned(number, EAX) gives the real return address
returned:
        pushfd
        pushad
        cld
        push dword [esp + 28]
        push dword [esp + 40]
        call _vxg_returned
        add esp, 8
        mov [esp + 36], eax
        popad
        popfd
        ret
