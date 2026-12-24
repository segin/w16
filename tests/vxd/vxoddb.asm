; vxoddb.asm - VXO.386, VCOMM's probe VxD (w16's own, test only;
; tests/vxd/vxo.c has what it does): its DDB, entry points and dynamic
; links. Device ID 7E57h (nobody's), an API for V86 and PM.

        bits 32
        cpu 386
%include "vxdrt.inc"

segment _TEXT public align=16 class=CODE use32 flat
global VXO_DDB
VXO_DDB:
        dd 0
        dw 030Ah
        dw 7E57h
        db 1, 0
        dw 0
        db 'VXO     '
        dd 70000100h            ; after VCOMM and SERIAL
        dd vxo_ctl
        dd vxo_api, vxo_api
        dd 0, 0, 0
        dd 0, 0

        ENTRY vxo_ctl, _vxo_control
        ENTRY vxo_api, _vxo_api_proc

; vu32 vcomm_call(vu32 svc, vu32 *args): VCOMM's service svc with six
; arguments on the stack (more than any service but 7 takes: they are the
; caller's to take off)
global _vcomm_call
_vcomm_call:
        push ebx
        push esi
        push edi
        push ebp
        mov ebp, esp
        sti                             ; (SERIAL waits with the clock's help)
        mov eax, [ebp+20]
        mov esi, [ebp+24]
        cmp eax, 25
        ja svc_done
        test eax, eax
        jz near .go
        cmp eax, 1                      ; (one argument given, one there)
        je .one
        push dword [esi+20]
        push dword [esi+16]
        push dword [esi+12]
        push dword [esi+8]
        push dword [esi+4]
.one:   push dword [esi]
.go:    jmp [svcs+eax*4]
svc_done:   mov esp, ebp
        pop ebp
        pop edi
        pop esi
        pop ebx
        ret

svcs:
%assign i 0
%rep 26
        dd svc_ %+ i
%assign i i+1
%endrep
%assign i 0
%rep 26
svc_ %+ i:
        int 20h
        dd 002B0000h | i
        jmp svc_done
%assign i i+1
%endrep

; VMM
        VXDCALL _vmm_map_flat, 1, 1Ch
        VXDCALL _vmm_get_time, 1, 3Fh
